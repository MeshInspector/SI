#include "CaseManagementOpenCase.h"

#include "CaseManagement.h"
#include "CasePrefetch.h"
#include "i18n.h"
#include "Threading.h"
#include "WebServices/LCSCommunication.h"

#include "Utils/FatalErrors.h"
#include "Utils/SensitiveLogger.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"

namespace
{

// How far opening a case from the server has got before its file is read
struct ServerCaseSession
{
    bool locked = false; // by this opening, so given back if it fails
    std::string warning; // for the user, empty when there is none
};

// the half of CaseManagement::loadCaseSync / openCaseSync that has to run on the main thread
MR::Expected<void> sAttachOnMainThread(
    const CaseManagement::ParsedCase& parsed, const bool toScene, const bool sendSignal,
    const Threading::MainThread& mainThread )
{
    MR::Expected<void> res;
    // runs at once when the caller is already the main thread, so it costs nothing there
    mainThread.runAndWait(
        [&]()
        {
            if ( toScene )
            {
                res = CaseManagement::attachCase( parsed, sendSignal );
                if ( res )
                    Logs::Sensitive::debug(
                        "Manifest json: {}", DataModel::Case::instance().getManifestJson().toStyledString() );
                return;
            }
            res = DataModel::Case::instance().loadFromRoot(
                parsed.caseTree, parsed.fileName, parsed.caseFolder, parsed.caseFileType );
            if ( !res )
                res = MR::unexpected( translateError( res.error() ) );
        } );
    return res;
}

// deprecated file name ( for backward compatibility )
std::filesystem::path sComposeCaseFilePreviewNameForCMSWithExtensionDepr( const std::string& cloudId )
{
    return MR::asU8String( DataModel::composeCaseFileNameForCMS( cloudId, DataModel::CaseFileType::PreviewDoctor ) ) +
        u8".sip";
}

void sDownloadCaseFileFromServerAsync(
    const std::string& cloudId, const bool previewFile, const bool ignoreLock, const std::filesystem::path& folder,
    std::function<void( const std::optional<WebServices::CMSFileDownloadResult>&, const bool, const std::string& )>
        callbackAfterDownload,
    MR::ProgressCallback progress )
{
    const auto caseFileName =
        DataModel::composeCaseFileNameForCMSWithExtension( cloudId, DataModel::CaseFileType::Default );
    const auto caseFilePreviewName =
        DataModel::composeCaseFileNameForCMSWithExtension( cloudId, DataModel::CaseFileType::PreviewDoctor );
    const auto caseFilePreviewNameDepr = sComposeCaseFilePreviewNameForCMSWithExtensionDepr( cloudId );

    const auto tryDownload = [=]( auto self, std::filesystem::path fileName ) -> void
    {
        CaseManagement::getFileFromCaseOnServerAsync(
            cloudId, folder, MR::utf8string( fileName ),
            [=]( const std::optional<WebServices::CMSFileDownloadResult>& result, const std::string& error )
            {
                if ( result )
                {
                    const bool resPreviewFile = fileName != caseFileName;
                    callbackAfterDownload( result, resPreviewFile, {} );
                }
                else if ( fileName == caseFileName )
                {
                    callbackAfterDownload( {}, false, error );
                }
                else if ( fileName == caseFilePreviewName )
                {
                    Logs::warn(
                        "Can't download Preview file {}, error: {}", PathUtils::pathToString( fileName ), error );
                    self( self, caseFilePreviewNameDepr );
                }
                else if ( fileName == caseFilePreviewNameDepr )
                {
                    Logs::warn(
                        "Can't download Preview file {}, error: {}", PathUtils::pathToString( fileName ), error );
                    self( self, caseFileName );
                }
            },
            ignoreLock, MR::subprogress( progress, 0.1f, 1.0f ) );
    };

    tryDownload( tryDownload, previewFile ? caseFilePreviewName : caseFileName );
}

MR::Expected<WebServices::CMSFileDownloadResult> sDownloadCaseFileFromServerSync(
    const std::string& cloudId, const bool previewFile, const bool ignoreLock, const std::filesystem::path& folder,
    bool& resPreviewFile, MR::ProgressCallback progress )
{
    WebServices::CMSFileDownloadResult downloadResult;
    std::string error;

    const auto caseFileName =
        DataModel::composeCaseFileNameForCMSWithExtension( cloudId, DataModel::CaseFileType::Default );
    const auto caseFilePreviewName =
        DataModel::composeCaseFileNameForCMSWithExtension( cloudId, DataModel::CaseFileType::PreviewDoctor );
    const auto caseFilePreviewNameDepr = sComposeCaseFilePreviewNameForCMSWithExtensionDepr( cloudId );

    auto tryGet = [&]( std::filesystem::path fileName ) -> bool
    {
        const auto res = CaseManagement::getFileFromCaseOnServerSync(
            cloudId, folder, MR::utf8string( fileName ), ignoreLock, MR::subprogress( progress, 0.1f, 1.0f ) );
        if ( res )
            downloadResult = res.value();
        else
        {
            if ( caseFileName != fileName )
            {
                Logs::warn(
                    "Can't download Preview file {}, error: {}", PathUtils::pathToString( fileName ), res.error() );
            }
            error = res.error();
        }
        return res.has_value();
    };

    if ( previewFile )
    {
        resPreviewFile = true;
        tryGet( caseFilePreviewName ) || tryGet( caseFilePreviewNameDepr );
    }
    if ( !previewFile || downloadResult.path.empty() )
    {
        resPreviewFile = false;
        tryGet( caseFileName );
    }

    if ( downloadResult.path.empty() )
        return MR::unexpected( error );

    return downloadResult;
}

// technical.OpenCase.MergeRevisions: false - no revision is looked for, fetched or merged
bool sMergeRevisions()
{
    return MLHelpers::getConfig<bool, "technical.OpenCase.MergeRevisions">();
}

// A worker: what the opening takes, fetched now by the tasks of CasePrefetch; the file shows its progress in the share
// of a download, and a Cancel while it comes stops them all. The revisions after it are waited for with no Cancel
CaseManagement::PrefetchedCase sPrefetchNow(
    const CaseManagement::OpenCaseFromServerParams& params, const OnProgressStage& onStage,
    const MR::ProgressCallback& progressCb )
{
    const auto prefetch =
        CasePrefetch::start( params.desc.code, params.previewFile, params.ignoreLock, sMergeRevisions() );
    prefetch->setProgressCallback( MR::subprogress( progressCb, 0.f, .4f ) );
    prefetch->waitFile();
    // the callback is the caller's, and the file has come
    prefetch->setProgressCallback( {} );
    if ( onStage )
        onStage( { .name = _t( "Synchronizing case" ), .cancelable = false } );
    return prefetch->wait();
}

// The file of the case fetched ahead of the opening, null when it was not
const CaseManagement::DownloadedCaseFile* sPrefetchedFile( const CaseManagement::OpenCaseFromServerParams& params )
{
    return params.prefetched && params.prefetched->file ? &*params.prefetched->file : nullptr;
}

void sComposeWarning( std::string& warning, const std::string& next )
{
    if ( warning.empty() )
        warning = next;
    else
        warning += ". " + next;
}

// A worker: CasePreload, then the lock unless the case is opened without one
MR::Expected<ServerCaseSession> sLockForOpening( const std::string& cloudId, const bool ignoreLock )
{
    EventDataCasePreload eventData{ cloudId };
    DataModel::signal()( { Event::Type::CasePreload, &eventData } );

    ServerCaseSession session;
    if ( !ignoreLock )
    {
        const auto res = WebServices::lockCase( cloudId );
        if ( !res )
            return MR::unexpected( res.error() );
        if ( res->isAlreadyLockedByCurrentUser )
            sComposeWarning( session.warning, fmt::format( f_tr( CASE_ALREADY_LOCKED_BY_CURRENT_USER_FMT ), cloudId ) );
        else
            session.locked = true;
    }
    // set token in LCS
    (void)WebServices::LCS::bootstrapToken();
    return session;
}

// Opening failed after CasePreload: the lock it took is given back, and whoever heard of the case hears it is gone
std::string sFailOpening(
    const std::string& cloudId, const bool locked, const Threading::MainThread& mainThread, std::string error )
{
    if ( locked )
    {
        if ( const auto resUnlock = WebServices::unlockCase( cloudId ); !resUnlock )
            Logs::warn( "Case {} is not unlocked: {}", cloudId, resUnlock.error() );
    }
    mainThread.runAndWait( []() { DataModel::signal()( { Event::Type::CasePostClosed } ); } );
    return error;
}

// The case file read and attached to the scene on the main thread, the card of the server over its metadata; the error
// is the one to fail the opening with
MR::Expected<void> sReadAndAttach(
    const CaseManagement::OpenCaseFromServerParams& params, const WebServices::CMSFileDownloadResult& download,
    const bool isPreview, const std::optional<WebServices::ApplicationLinks>& links,
    const Threading::MainThread& mainThread, const MR::ProgressCallback& progressCb )
{
    const auto caseFileType = isPreview ? DataModel::CaseFileType::PreviewDoctor : DataModel::CaseFileType::Default;
    const auto parsed = CaseManagement::readCase( download.path, caseFileType, /*openCaseLocally=*/false, progressCb );
    if ( !parsed )
        return MR::unexpected( parsed.error() );

    MR::Expected<void> attached;
    mainThread.runAndWait(
        [&attached, &parsed, &params, &download, &links]()
        {
            attached = CaseManagement::attachCase( *parsed );
            if ( !attached )
                return;
            auto& theCase = DataModel::Case::instance();
            theCase.setCloudCMSId( params.desc.code );
            theCase.setCaseFileName( download.path.filename() );
            CaseManagement::updateMetadataFromServer( params.desc );
            CaseManagement::setApplicationLinks( links );
            // Manifest is materialized lazily on first getManifest(); no eager fake here.
            Logs::Sensitive::debug( "Manifest json: {}", theCase.getManifestJson().toStyledString() );
        } );
    return attached;
}

// What opening a case of the CMS takes from the server besides the case: the revisions of other people it does not hold
// yet, and the statuses of them all
struct RevisionsToMerge
{
    std::vector<WebServices::CMSFileInfo> files;
    CaseManagement::RevisionSummaryInfo summary;
    std::vector<WebServices::CMSFileDownloadResult> downloaded; // the files that came ahead
    std::shared_ptr<MR::UniqueTemporaryFolder> folder; // holds them
    bool summaryToFetch = false; // prefetched without the summary the case has
};

// A worker, before the case is read, so that the progress knows whether merging takes a share of it. With
// @p removeOldFiles the versions a newer one replaces are deleted from the server; what cannot be had goes to @p
// warning
RevisionsToMerge sCollectRevisionsToMerge(
    const std::string& cloudId, const bool ignoreLock, const bool removeOldFiles, std::string& warning )
{
    RevisionsToMerge revisions;
    if ( !sMergeRevisions() )
        return revisions;
    if ( auto res = CaseManagement::collectRevisionsToMerge( cloudId, removeOldFiles ) )
        revisions.files = std::move( *res );
    else
        sComposeWarning( warning, res.error() );

    const auto tmpFolder = MR::UniqueTemporaryFolder();
    if ( auto res = CaseManagement::getRevisionsSummaryJson( cloudId, tmpFolder, ignoreLock, removeOldFiles ) )
        revisions.summary = std::move( *res );
    else
        sComposeWarning( warning, res.error() );
    return revisions;
}

// The revisions prefetched for the opening, if they were; with @p removeOldFiles the older files listed are deleted
// from the server, as collecting them would
std::optional<RevisionsToMerge> sPrefetchedRevisions(
    const CaseManagement::OpenCaseFromServerParams& params, const bool removeOldFiles )
{
    if ( !sMergeRevisions() || !params.prefetched || !params.prefetched->revisions )
        return {};
    const auto& prefetched = *params.prefetched->revisions;
    if ( removeOldFiles && !prefetched.oldFiles.empty() )
    {
        if ( const auto deleted = WebServices::deleteFilesOnServer( params.desc.code, prefetched.oldFiles ); !deleted )
            Logs::error( "Can't delete old revisons files, error: {}", deleted.error() );
    }
    return RevisionsToMerge{
        .files = prefetched.toMerge,
        .summary = prefetched.summary,
        .downloaded = prefetched.downloaded,
        .folder = prefetched.folder,
        .summaryToFetch = prefetched.summaryToFetch };
}

// A worker: the summary that did not come ahead, fetched as collecting the revisions would; what fails goes to @p
// warning
void sFetchSummaryIfMissing(
    RevisionsToMerge& revisions, const std::string& cloudId, const bool ignoreLock, std::string& warning )
{
    if ( !revisions.summaryToFetch )
        return;
    const auto tmpFolder = MR::UniqueTemporaryFolder();
    if ( auto res =
             CaseManagement::getRevisionsSummaryJson( cloudId, tmpFolder, ignoreLock, /*removeOldFiles=*/false ) )
        revisions.summary = std::move( *res );
    else
        sComposeWarning( warning, res.error() );
}

// A worker, once the case file is here: reads it, attaches it on the main thread, merges in the revisions of other
// people and sends CaseOpened. The value is the warning for the user
MR::Expected<std::string> sOpenDownloadedCase(
    const CaseManagement::OpenCaseFromServerParams& params, ServerCaseSession session,
    const WebServices::CMSFileDownloadResult& download, const bool isPreview, const Threading::MainThread& mainThread,
    const OnProgressStage& onStage, const MR::ProgressCallback& progressCb )
{
    const std::string& cloudId = params.desc.code;
    if ( download.status == "REUPLOAD" )
        sComposeWarning( session.warning, s_tr( CASE_WAS_SAVED_INCORRECT ) );

    // the doctor viewer offers no Cancel
    if ( onStage )
        onStage( { .name = _t( "Open case" ), .cancelable = !params.previewFile } );

    // only holder of lock writes to server: merged case saved, replaced revisions deleted
    const bool writeToServer = !params.previewFile && !params.ignoreLock;
    const bool removeOldFiles = writeToServer;
    auto prefetched = sPrefetchedRevisions( params, removeOldFiles );
    if ( prefetched )
        sFetchSummaryIfMissing( *prefetched, cloudId, params.ignoreLock, session.warning );
    const auto revisions = prefetched
        ? std::move( *prefetched )
        : sCollectRevisionsToMerge( cloudId, params.ignoreLock, removeOldFiles, session.warning );

    // most cases have nothing to merge or copy: then reading takes the whole bar
    const bool mayMerge = !revisions.files.empty() || !params.cloneAfterOpen.parentUid.empty();
    const float readShare = mayMerge ? .5f : 1.f;
    // waited for here, on the worker: links are in place by the time CaseOpened is heard
    const auto links = CaseManagement::getApplicationLinksSync( cloudId );
    if ( const auto attached = sReadAndAttach(
             params, download, isPreview, links, mainThread, MR::subprogress( progressCb, 0.f, readShare ) );
         !attached )
        return MR::unexpected( sFailOpening( cloudId, session.locked, mainThread, attached.error() ) );

    // a preview is the doctor's: what is merged into it is locked, and it is not saved
    CaseManagement::mergeRevisionsSync(
        revisions.files, /*lockRevision=*/params.previewFile, revisions.summary, revisions.downloaded,
        /*saveCaseAfterMerge=*/writeToServer, params.cloneAfterOpen, mainThread, onStage,
        MR::subprogress( progressCb, readShare, 1.f ) );

    mainThread.runAndWait( []() { DataModel::signal()( Event::Type::CaseOpened ); } );
    return session.warning;
}

// What opening a downloaded preview carries from one callback to the next, all of them on the main thread
struct OpenDownloadedCaseState
{
    CaseManagement::OpenCaseFromServerParams params;
    ServerCaseSession session;
    WebServices::CMSFileDownloadResult download;
    bool isPreview = false;
    std::shared_ptr<MR::UniqueTemporaryFolder> folder; // holds the case file until it is read
    Threading::MainThread mainThread;
    OnProgressStage onStage;
    MR::ProgressCallback progressCb;
    std::function<void( const MR::Expected<std::string>& opened )> onDone;
    std::vector<WebServices::CMSFileInfo> revisionsFiles;
    std::vector<WebServices::CMSFileDownloadResult> revisionsDownloaded; // the files that came ahead
};

// Once the summary is here: reads the case, attaches it, merges in the revisions and sends CaseOpened
void sReadAndMergeAsync(
    const std::shared_ptr<OpenDownloadedCaseState>& state, const CaseManagement::RevisionSummaryInfo& summary )
{
    const auto& s = *state;
    const bool mayMerge = !s.revisionsFiles.empty() || !s.params.cloneAfterOpen.parentUid.empty();
    const float readShare = mayMerge ? .5f : 1.f;
    // no links: main thread may not wait for them, and preview of doctor viewer shows none
    if ( const auto attached = sReadAndAttach(
             s.params, s.download, s.isPreview, {}, s.mainThread, MR::subprogress( s.progressCb, 0.f, readShare ) );
         !attached )
    {
        s.onDone(
            MR::unexpected( sFailOpening( s.params.desc.code, s.session.locked, s.mainThread, attached.error() ) ) );
        return;
    }

    // a preview is the doctor's: what is merged into it is locked
    CaseManagement::mergeRevisionsAsync(
        s.revisionsFiles, /*lockRevision=*/true, summary, s.revisionsDownloaded, s.params.cloneAfterOpen,
        [state]()
        {
            DataModel::signal()( Event::Type::CaseOpened );
            state->onDone( state->session.warning );
        },
        s.onStage, MR::subprogress( s.progressCb, readShare, 1.f ) );
}

// sOpenDownloadedCase without waiting, for a preview only: nothing is deleted on the server and nothing is saved
void sOpenDownloadedCaseAsync( std::shared_ptr<OpenDownloadedCaseState> state )
{
    if ( state->download.status == "REUPLOAD" )
        sComposeWarning( state->session.warning, s_tr( CASE_WAS_SAVED_INCORRECT ) );

    if ( state->onStage )
        state->onStage( { .name = _t( "Open case" ), .cancelable = false } ); // a preview: the doctor viewer's

    if ( !sMergeRevisions() )
    {
        sReadAndMergeAsync( state, {} );
        return;
    }
    // a preview: nothing is deleted on the server
    if ( auto prefetched = sPrefetchedRevisions( state->params, /*removeOldFiles=*/false ) )
    {
        state->revisionsFiles = std::move( prefetched->files );
        state->revisionsDownloaded = std::move( prefetched->downloaded );
        if ( !prefetched->summaryToFetch )
        {
            sReadAndMergeAsync( state, prefetched->summary );
            return;
        }
        // the summary that did not come ahead, fetched as collecting the revisions would
        CaseManagement::getRevisionsSummaryJsonAsync(
            state->params.desc.code, state->params.ignoreLock,
            [state]( const MR::Expected<CaseManagement::RevisionSummaryInfo>& summary )
            {
                if ( !summary )
                    sComposeWarning( state->session.warning, summary.error() );
                sReadAndMergeAsync( state, summary.value_or( CaseManagement::RevisionSummaryInfo{} ) );
            } );
        return;
    }

    const std::string cloudId = state->params.desc.code;
    CaseManagement::collectRevisionsToMergeAsync(
        cloudId,
        [state]( const MR::Expected<std::vector<WebServices::CMSFileInfo>>& revisions )
        {
            if ( revisions )
                state->revisionsFiles = *revisions;
            else
                sComposeWarning( state->session.warning, revisions.error() );

            CaseManagement::getRevisionsSummaryJsonAsync(
                state->params.desc.code, state->params.ignoreLock,
                [state]( const MR::Expected<CaseManagement::RevisionSummaryInfo>& summary )
                {
                    if ( !summary )
                    {
                        sComposeWarning( state->session.warning, summary.error() );
                        sReadAndMergeAsync( state, {} );
                        return;
                    }
                    sReadAndMergeAsync( state, *summary );
                } );
        } );
}

} // namespace

namespace CaseManagement
{

void updateMetadataFromServer( const WebServices::CaseDataResult& desc )
{
    auto& metadata = DataModel::Case::instance().getCaseMetadataRef();

    const auto assignIfSet = []( std::string& field, const std::optional<std::string>& value )
    {
        if ( value )
            field = *value;
    };
    assignIfSet( metadata.caseName, desc.caseName );
    assignIfSet( metadata.patientFirstName, desc.patientFirstName );
    assignIfSet( metadata.patientLastName, desc.patientLastName );
    assignIfSet( metadata.doctorFirstName, desc.doctorFirstName );
    assignIfSet( metadata.doctorLastName, desc.doctorLastName );
    assignIfSet( metadata.externalId, desc.externalId );
    assignIfSet( metadata.comment, desc.description );
    assignIfSet( metadata.status, desc.status );
    assignIfSet( metadata.createdAt, desc.createdAt );

    // linkedCases is authoritative: no REFINED_CASE link means the case is not a refinement any more
    metadata.parentCaseCMSId = parentCaseCode( desc );
}

std::optional<WebServices::ApplicationLinks> getApplicationLinksSync( [[maybe_unused]] const std::string& cloudId )
{
#ifdef VIEWER_ONLY
    return {};
#else
    if ( cloudId.empty() )
        return {};

    auto links = WebServices::getApplicationLinks( cloudId );
    if ( !links )
    {
        // server of older deployment has no such request, and links are built from config then: no warning
        Logs::info( "Application links of case {} not received: {}", cloudId, links.error() );
        return {};
    }
    Logs::info( "Application links of case {}: app {}, viewer {}", cloudId, links->appLink, links->viewerLink );
    return std::move( *links );
#endif
}

void setApplicationLinks( const std::optional<WebServices::ApplicationLinks>& links )
{
    if ( !links )
        return;

    auto& metadata = DataModel::Case::instance().getCaseMetadataRef();
    if ( !links->appLink.empty() )
        metadata.appLink = links->appLink;
    if ( !links->viewerLink.empty() )
        metadata.viewerLink = links->viewerLink;
}

MR::Expected<ParsedCase> readCase(
    const std::filesystem::path& path, const DataModel::CaseFileType caseFileType, const bool openCaseLocally,
    const MR::ProgressCallback& progressCb )
{
    auto res = DataModel::loadFromFile( path, caseFileType, progressCb );
    if ( !res )
        return MR::unexpected( translateError( res.error() ) );

    return ParsedCase{
        .caseTree = std::move( res.value() ),
        .fileName = path.filename(),
        .caseFolder = openCaseLocally ? path.parent_path() : std::filesystem::path{},
        .caseFileType = caseFileType };
}

MR::Expected<void> attachCase( const ParsedCase& parsed, const bool sendSignal )
{
    if ( const auto res = DataModel::Case::instance().loadFromRoot(
             parsed.caseTree, parsed.fileName, parsed.caseFolder, parsed.caseFileType );
         !res )
        return MR::unexpected( translateError( res.error() ) );

    if ( const auto res = DataModel::Case::instance().open( sendSignal ); !res )
        return MR::unexpected( translateError( res.error() ) );
    return {};
}

MR::Expected<void> loadCaseSync(
    const std::filesystem::path& path, const DataModel::CaseFileType caseFileType, const bool openCaseLocally,
    const Threading::MainThread& mainThread, const MR::ProgressCallback& progressCb )
{
    const auto parsed = readCase( path, caseFileType, openCaseLocally, progressCb );
    if ( !parsed )
        return MR::unexpected( parsed.error() );

    return sAttachOnMainThread( *parsed, /*toScene=*/false, /*sendSignal=*/false, mainThread );
}

MR::Expected<void> openCaseSync(
    const std::filesystem::path& path, const DataModel::CaseFileType caseFileType, const bool openCaseLocally,
    const Threading::MainThread& mainThread, const bool sendSignal, const MR::ProgressCallback& progressCb )
{
    const auto parsed = readCase( path, caseFileType, openCaseLocally, progressCb );
    if ( !parsed )
        return MR::unexpected( parsed.error() );

    return sAttachOnMainThread( *parsed, /*toScene=*/true, sendSignal, mainThread );
}

MR::Expected<DownloadedCaseFile> downloadCaseFileFromServerSync(
    const std::string& cloudId, const bool previewFile, const bool ignoreLock, const MR::ProgressCallback& progressCb )
{
    auto folder = std::make_shared<MR::UniqueTemporaryFolder>();
    bool isPreview = false;
    auto download = sDownloadCaseFileFromServerSync( cloudId, previewFile, ignoreLock, *folder, isPreview, progressCb );
    if ( !download )
        return MR::unexpected( download.error() );
    return DownloadedCaseFile{
        .download = std::move( *download ), .isPreview = isPreview, .folder = std::move( folder ) };
}

void downloadCaseFileFromServerAsync(
    const std::string& cloudId, const bool previewFile, const bool ignoreLock, OnCaseFileDownloaded onDone,
    const MR::ProgressCallback& progressCb )
{
    auto folder = std::make_shared<MR::UniqueTemporaryFolder>();
    sDownloadCaseFileFromServerAsync(
        cloudId, previewFile, ignoreLock, *folder,
        [folder, onDone = std::move( onDone )](
            const std::optional<WebServices::CMSFileDownloadResult>& download, const bool isPreview,
            const std::string& error )
        {
            if ( !download )
            {
                onDone( MR::unexpected( error ) );
                return;
            }
            onDone( DownloadedCaseFile{ .download = *download, .isPreview = isPreview, .folder = folder } );
        },
        progressCb );
}

MR::Expected<OpenedFromServer> openCaseFromServerSync(
    const OpenCaseFromServerParams& params, const Threading::MainThread& mainThread, const OnProgressStage& onStage,
    const MR::ProgressCallback& progressCb )
{
    const std::string& cloudId = params.desc.code;
    // Cancel while the case file comes, in the main application only; the doctor viewer offers none
    if ( onStage )
        onStage( { .name = _t( "Synchronizing case" ), .cancelable = !params.previewFile } );
    auto session = sLockForOpening( cloudId, params.ignoreLock );
    if ( !session )
        return MR::unexpected( sFailOpening( cloudId, false, mainThread, session.error() ) );

    // nothing fetched ahead - the main application, a case not of the link: the file and the revisions are fetched now
    // that the case is locked, by the tasks of TaskManager, side by side
    auto withPrefetched = params;
    const bool prefetchedNow = !withPrefetched.prefetched;
    if ( prefetchedNow )
        withPrefetched.prefetched = sPrefetchNow( params, onStage, progressCb );
    if ( withPrefetched.prefetched->canceled )
        return MR::unexpected( sFailOpening( cloudId, session->locked, mainThread, MR::stringOperationCanceled() ) );

    // a file that did not come just now is not asked for again: the same requests would fail the same way. One
    // fetched ahead may have failed long before, and is
    const auto* prefetchedFile = sPrefetchedFile( withPrefetched );
    const auto downloaded = prefetchedFile ? MR::Expected<DownloadedCaseFile>( *prefetchedFile )
        : prefetchedNow ? MR::Expected<DownloadedCaseFile>( MR::unexpected( withPrefetched.prefetched->fileError ) )
                        : downloadCaseFileFromServerSync(
                              cloudId, params.previewFile, params.ignoreLock, MR::subprogress( progressCb, 0.f, .4f ) );
    if ( !downloaded )
        return MR::unexpected( sFailOpening( cloudId, session->locked, mainThread, downloaded.error() ) );

    const bool locked = session->locked;
    auto warning = sOpenDownloadedCase(
        withPrefetched, std::move( *session ), downloaded->download, downloaded->isPreview, mainThread, onStage,
        MR::subprogress( progressCb, .4f, 1.f ) );
    if ( !warning )
        return MR::unexpected( std::move( warning.error() ) );
    return OpenedFromServer{ .warning = std::move( *warning ), .locked = locked };
}

void openCaseFromServerAsync(
    const OpenCaseFromServerParams& params, const Threading::MainThread& mainThread,
    std::function<void( const MR::Expected<std::string>& opened )> onDone, const OnProgressStage& onStage,
    const MR::ProgressCallback& progressCb )
{
    // the case itself would have to be saved after the merge, and nothing here may wait for that
    if ( !params.previewFile )
        MLHelpers::fatalError( "openCaseFromServerAsync opens a preview only" );

    const std::string& cloudId = params.desc.code;
    // a preview: the doctor viewer's, which offers no Cancel
    if ( onStage )
        onStage( { .name = _t( "Synchronizing case" ), .cancelable = false } );
    auto session = sLockForOpening( cloudId, params.ignoreLock );
    if ( !session )
    {
        onDone( MR::unexpected( sFailOpening( cloudId, false, mainThread, session.error() ) ) );
        return;
    }

    const bool locked = session->locked;
    const auto open = [params, session = std::move( *session ), mainThread, onDone, onStage,
                       progressCb]( DownloadedCaseFile downloaded )
    {
        sOpenDownloadedCaseAsync(
            std::make_shared<OpenDownloadedCaseState>( OpenDownloadedCaseState{
                .params = params,
                .session = session,
                .download = std::move( downloaded.download ),
                .isPreview = downloaded.isPreview,
                .folder = std::move( downloaded.folder ),
                .mainThread = mainThread,
                .onStage = onStage,
                .progressCb = MR::subprogress( progressCb, .4f, 1.f ),
                .onDone = onDone } ) );
    };
    if ( const auto file = sPrefetchedFile( params ) )
    {
        open( *file );
        return;
    }

    downloadCaseFileFromServerAsync(
        cloudId, params.previewFile, params.ignoreLock,
        [open, cloudId, locked, mainThread, onDone]( const MR::Expected<DownloadedCaseFile>& downloaded )
        {
            if ( !downloaded )
            {
                onDone( MR::unexpected( sFailOpening( cloudId, locked, mainThread, downloaded.error() ) ) );
                return;
            }
            open( *downloaded );
        },
        MR::subprogress( progressCb, 0.f, .4f ) );
}

MR::Expected<std::string, RestoreFromBackupError> restoreCaseFromBackupSync(
    const std::filesystem::path& folder, const std::optional<WebServices::CaseDataResult>& card,
    const CloneAfterOpen& cloneAfterOpen, const Threading::MainThread& mainThread, const OnProgressStage& onStage,
    const MR::ProgressCallback& progressCb )
{
    const std::string cloudId = card ? card->code : std::string{};
    ServerCaseSession session;
    if ( card )
    {
        if ( onStage )
            onStage( { .name = _t( "Synchronizing case" ), .cancelable = false } );
        auto locked = sLockForOpening( cloudId, /*ignoreLock=*/false );
        if ( !locked )
        {
            Logs::warn(
                "Case {} of autosave backup {} is not locked: {}", cloudId, PathUtils::pathToString( folder ),
                locked.error() );
            return MR::unexpected(
                RestoreFromBackupError{ .error = sFailOpening( cloudId, false, mainThread, locked.error() ) } );
        }
        session = std::move( *locked );
    }
    // the log gets the English line here, the caller the translation. CasePostClosed answers the CasePreload of a case
    // of the CMS; a local copy sent none
    const auto unreadable = [&]( const std::string& error )
    {
        Logs::error( "Autosave backup {} is not restored: {}", PathUtils::pathToString( folder ), error );
        auto translated = translateError( error );
        if ( card )
            translated = sFailOpening( cloudId, session.locked, mainThread, std::move( translated ) );
        return MR::unexpected( RestoreFromBackupError{ .error = std::move( translated ), .copyUnreadable = true } );
    };

    // not stopped: a read cut short would count the copy as unreadable, and it would go
    if ( onStage )
        onStage( { .name = _t( "Open case" ), .cancelable = false } );

    // the revisions others uploaded while the copy lay, their statuses and the copy of a setup the link asks for go in
    // as opening merges them - but nothing on the server is touched: no older file deleted, the case not saved. The
    // user may only look at the copy; it reaches the cloud when they save it, and a merged revision is not merged again
    // then, the case holding its upload
    RevisionsToMerge revisions;
    if ( card )
        revisions =
            sCollectRevisionsToMerge( cloudId, /*ignoreLock=*/false, /*removeOldFiles=*/false, session.warning );
    const bool mayMerge = !revisions.files.empty() || ( card && !cloneAfterOpen.parentUid.empty() );
    const float readShare = mayMerge ? .5f : 1.f;

    auto tree = DataModel::loadFromFolder(
        folder, DataModel::CaseFileType::Autosave, MR::subprogress( progressCb, 0.f, readShare ) );
    if ( !tree )
        return unreadable( tree.error() );
    // without server links of backup stay
    const auto links = getApplicationLinksSync( cloudId );
    // attached on the main thread as attachCase does, but with the error still in English
    std::string attachError;
    mainThread.runAndWait(
        [&]()
        {
            auto& theCase = DataModel::Case::instance();
            if ( const auto res = theCase.loadFromRoot( *tree, {}, {}, DataModel::CaseFileType::Autosave ); !res )
            {
                attachError = res.error();
                return;
            }
            // the server owns the card: what changed there while the copy lay is taken, as opening the case takes it
            if ( card )
                updateMetadataFromServer( *card );
            setApplicationLinks( links );
            // heard open once the merge is done, as an opened case is: a subscriber sees the final revisions
            if ( const auto opened = theCase.open( /*sendSignal=*/false ); !opened )
                attachError = opened.error();
        } );
    if ( !attachError.empty() )
        return unreadable( attachError );

    if ( card )
        mergeRevisionsSync(
            revisions.files, /*lockRevision=*/false, revisions.summary, revisions.downloaded,
            /*saveCaseAfterMerge=*/false, cloneAfterOpen, mainThread, onStage,
            MR::subprogress( progressCb, readShare, 1.f ) );

    mainThread.runAndWait( []() { DataModel::signal()( Event::Type::CaseOpened ); } );
    return session.warning;
}

void closeCaseSync(
    const bool unlockAfterClose, const std::optional<CaseManagement::CaseStatus> setCaseStatus,
    const Threading::MainThread& mainThread )
{
    // the scene and the case are the main thread's: what is closed there, and the case of the CMS it was
    bool opened = false;
    std::string cloudId;
    mainThread.runAndWait(
        [&]()
        {
            if ( !DataModel::isCaseOpened() )
                return;
            opened = true;
            // the history of the case goes with it in the application, on CaseClosed and CasePostClosed
            // (CaseHistoryCleaner of BasicUtils): a console has none
            auto& stageController = DataModel::StageController::instance();
            stageController.keepOnlyInitialAndFinal();
            (void)stageController.switchTo( { 0 } );
            DataModel::signal()( Event::Type::CaseClosed );
            if ( DataModel::isCaseOpenedFromCMS() )
                cloudId = DataModel::Case::instance().getCloudCMSId();
        } );
    if ( !opened )
        return;

    // the server is told here, where this runs - off the main thread but for closeCase; before the case is reset and
    // CasePostClosed heard, as it always was
    if ( !cloudId.empty() )
    {
        if ( unlockAfterClose )
        {
            if ( const auto res = WebServices::unlockCase( cloudId ); !res )
                Logs::warn( "Case {} is not unlocked: {}", cloudId, res.error() );
        }
        if ( setCaseStatus )
        {
            if ( const auto res =
                     WebServices::setCaseStatus( cloudId, CaseManagement::getCaseStatusAsString( *setCaseStatus ) );
                 !res )
                Logs::warn( "Case status {} is not updated: {}", cloudId, res.error() );
        }
    }

    mainThread.runAndWait(
        []()
        {
            DataModel::Case::instance().reset();
            DataModel::signal()( { Event::Type::CasePostClosed } );
        } );
}

void closeCase( const bool unlockAfterClose, const std::optional<CaseManagement::CaseStatus> setCaseStatus )
{
    // right where it is called: the main thread of a window, or the thread of a console with no loop of a viewer
    closeCaseSync( unlockAfterClose, setCaseStatus, Threading::MainThread{} );
}

} // namespace CaseManagement
