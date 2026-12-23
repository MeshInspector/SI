#include "CaseManagementRevisions.h"

#include "CaseManagement.h"
#include "DataModelCheckers.h"
#include "i18n.h"
#include "RevisionsUtils.h"
#include "WebServices/CMSCommunication.h"

#include "Utils/FileIO.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"

namespace
{

// The time the server gives, shaped the way a revision keeps it: "T" becomes a space and the zone is
// dropped. The hour is not moved - what comes in as UTC stays UTC, which is why this is only ever compared
// with another value from the server
std::string sGetTimeText( const std::string& timestamp )
{
    int y, m, d;
    int H, M, S;
    int r = sscanf( timestamp.c_str(), "%d-%d-%dT%d:%d:%d", &y, &m, &d, &H, &M, &S );
    if ( r != 6 )
    {
        return timestamp;
    }
    return fmt::format( "{}-{:02}-{:02} {:02}:{:02}:{:02}", y, m, d, H, M, S );
}

// Whether revision already holds that upload. UploadedAt is server's own string, written since 20.10.2026;
// revision merged before has only UpdatedTime, compared as always
bool sHoldsUpload( const DataModel::JawPair& jawPair, const WebServices::CMSFileInfo& fileInfo )
{
    if ( !jawPair.getTimeUploaded().empty() )
        return jawPair.getTimeUploaded() == fileInfo.updatedAt;
    return jawPair.getTimeUpdated() == sGetTimeText( fileInfo.updatedAt );
}

void sCollectRevisionsNeedToMerge(
    const WebServices::CMSFileInfo& fileInfo, std::map<std::string, WebServices::CMSFileInfo>& map,
    std::vector<WebServices::CMSFileInfo>& filesToMerge, std::vector<std::string>& filesToRemove )
{
    if ( fileInfo.status != "UPLOADED" && fileInfo.status != "REUPLOAD" )
        return;

    const auto revisionUid = CaseManagement::revisionUidFromFileName( fileInfo.key );
    if ( revisionUid.empty() )
        return;

    // revisions files are ordered by updated time, desc
    if ( map.contains( revisionUid ) )
    {
        filesToRemove.push_back( fileInfo.key );
        return;
    }
    map[revisionUid] = fileInfo;
    filesToMerge.push_back( fileInfo );
}

MR::Expected<void> sMergeRevision(
    const std::filesystem::path& revisionFilePath, const WebServices::CMSFileInfo& fileInfo, const bool lock )
{
    const auto resMerge = DataModel::Case::instance().mergeRevision(
        revisionFilePath, sGetTimeText( fileInfo.updatedAt ), fileInfo.updatedAt, lock );

    if ( !resMerge )
        return MR::unexpected( translateError( resMerge.error() ) );

    return {};
}

// Failed save after opening: case stays open, so opening goes on; requester of copy hears why it missed server.
// Cancel is user's own and not reported
std::function<void( const std::string& )> sOnSaveAfterOpenFailed(
    std::function<void( const std::string& )> onFailed, std::function<void()> callbackAfter )
{
    return [onFailed = std::move( onFailed ), callbackAfter = std::move( callbackAfter )]( const std::string& error )
    {
        Logs::error( "Saving the case after opening failed: {}", error );
        if ( onFailed && error != MR::stringOperationCanceled() )
            onFailed( error );
        if ( callbackAfter )
            callbackAfter();
    };
}

// The stages of onStage with Cancel hidden: once the case is open, stopping would only leave the server behind it
OnProgressStage sUncancelable( const OnProgressStage& onStage )
{
    return [onStage]( const ProgressStage& stage )
    {
        if ( onStage )
            onStage( { .name = stage.name, .cancelable = false } );
    };
}

// A copy the save of the whole case will not carry. Only the viewer comes here: it alone opens a preview of
// the case, and a preview is what turns that save off - so the copy goes up on its own, the way the viewer
// uploads an edited revision. No url asks the viewer for a copy today; when one does, the page that embeds
// it will want to hear about it as it hears about an edited revision - EmbeddedViewerBridge::notifyRevisionSaved,
// which lives above this layer and is called by whoever asked for the copy
void sKeepCloneWithoutSavingTheCase(
    [[maybe_unused]] const std::shared_ptr<DataModel::JawPair>& cloned,
    [[maybe_unused]] const std::function<void( const std::string& )>& onFailed,
    [[maybe_unused]] const Threading::MainThread& mainThread, [[maybe_unused]] const OnProgressStage& onStage,
    [[maybe_unused]] const MR::ProgressCallback& progressCb )
{
#ifdef VIEWER_ONLY
    // uploaded within the opening, under its dialog: the case is not heard open before its copy is on the server
    const auto exported = CaseManagement::exportRevisionSync( cloned->getUid(), sUncancelable( onStage ), progressCb );
    if ( exported )
        return;
    // the reason is translated, so it goes to whoever asked for the copy and not into the log; a Cancel is the
    // user's own and not reported, as sOnSaveAfterOpenFailed does
    Logs::error( "Clone after open: uploading the copy failed" );
    if ( onFailed && exported.error() != MR::stringOperationCanceled() )
        mainThread.runAndWait( [&onFailed, &exported]() { onFailed( exported.error() ); } );
#else
    Logs::error( "Clone after open: the case is not saved here, the copy stays in this session only" );
#endif
}

// The copy the url asked for, made once the case stands in the scene. Null when nothing was asked or the
// copy could not be made - the case is open either way, and the failure is in the log
std::shared_ptr<DataModel::JawPair> sCloneAfterOpen( const CaseManagement::CloneAfterOpen& cloneAfterOpen )
{
    if ( cloneAfterOpen.parentUid.empty() )
        return {};

    const auto cloned = DataModel::cloneRevisionByParentUid( cloneAfterOpen.parentUid, cloneAfterOpen.newName );
    if ( !cloned )
    {
        // reason already logged in English by cloneRevisionByParentUid; error() is translated
        if ( cloneAfterOpen.onFailed )
            cloneAfterOpen.onFailed( cloned.error() );
        return {};
    }

    if ( cloneAfterOpen.onCloned )
        cloneAfterOpen.onCloned( *cloned );

    return *cloned;
}

// A revision or the summary of the revisions written to a file of its own, ready to go into the case
struct RevisionFile
{
    // kept until the file has gone up, the only reason it is shared
    std::shared_ptr<MR::UniqueTemporaryFolder> folder;
    std::filesystem::path path;
    // where it goes on the server, under revisions/
    std::string pathOnServer;
    bool uploadToServer = false;
    // the share of the progress the writing took
    float progressDone = 1.f;
};

// The part of the export its two versions share: the checks, the name of the file, the file written. Cancel can
// stop it up to here and no further
MR::Expected<RevisionFile> sWriteRevisionFile(
    const std::string& revisionUid, const OnProgressStage& onStage, const MR::ProgressCallback& progressCb )
{
    if ( const auto opened = DataModel::checkCaseOpened(); !opened )
        return MR::unexpected( opened.error() );

    RevisionFile res;
    res.uploadToServer = DataModel::isCaseOpenedFromCMS();
    auto& caseInst = DataModel::Case::instance();
    // looked up in a copy of the setups, as this may be a worker
    const auto jawPairs = caseInst.getJawPairs();
    const auto found = std::ranges::find_if(
        jawPairs, [&revisionUid]( const auto& jawPair ) { return jawPair && jawPair->getUid() == revisionUid; } );
    if ( found == jawPairs.end() )
    {
        Logs::error( "Export of setup {}: no such setup in the case", revisionUid );
        return MR::unexpected( s_tr( "No setup chosen for export." ) );
    }
    const auto jawPair = *found;

    // save case file to temp directory
    std::filesystem::path fileName;
    if ( res.uploadToServer )
        fileName = DataModel::composeCaseFileNameForCMSWithExtension(
            caseInst.getCloudCMSId(), DataModel::CaseFileType::Revision, jawPair->getUid() );
    else
        fileName = DataModel::composeCaseFileNameWithExtension(
            caseInst.getCaseFileName(), DataModel::CaseFileType::Revision, jawPair->getUid() );

    res.folder = std::make_shared<MR::UniqueTemporaryFolder>();
    res.path = *res.folder / fileName;
    res.pathOnServer = "revisions/" + PathUtils::pathToString( fileName );
    if ( onStage )
        onStage( { .name = _t( "Save setup" ), .cancelable = true } );
    res.progressDone = res.uploadToServer ? .5f : 1.f;
    if ( const auto saved =
             caseInst.saveRevision( res.path, *jawPair, MR::subprogress( progressCb, 0.f, res.progressDone ) );
         !saved )
        return MR::unexpected( translateError( saved.error() ) );
    if ( !MR::reportProgress( progressCb, res.progressDone ) )
        return MR::unexpected( MR::stringOperationCanceled() );
    return res;
}

// The part of the save of the summary its two versions share: the checks, the name of the file, the json written,
// the first tenth of the progress
MR::Expected<RevisionFile> sWriteRevisionsSummaryFile( const MR::ProgressCallback& progressCb )
{
    if ( const auto opened = DataModel::checkCaseOpened(); !opened )
        return MR::unexpected( opened.error() );

    RevisionFile res;
    res.uploadToServer = DataModel::isCaseOpenedFromCMS();
    const auto& caseInst = DataModel::Case::instance();

    // save case file to temp directory
    std::filesystem::path fileName;
    if ( res.uploadToServer )
        fileName = DataModel::composeCaseFileNameForCMSWithExtension(
            caseInst.getCloudCMSId(), DataModel::CaseFileType::RevisionsSummary );
    else
        fileName = DataModel::composeCaseFileNameWithExtension(
            caseInst.getCaseFileName(), DataModel::CaseFileType::RevisionsSummary );

    res.folder = std::make_shared<MR::UniqueTemporaryFolder>();
    res.path = *res.folder / fileName;
    res.pathOnServer = "revisions/" + PathUtils::pathToString( fileName );
    res.progressDone = 0.1f;
    if ( const auto saved = DataModel::saveRevisionsInfoJson( res.path ); !saved )
        return MR::unexpected( saved.error() );
    if ( !MR::reportProgress( progressCb, res.progressDone ) )
        return MR::unexpected( MR::stringOperationCanceled() );
    return res;
}

// Of the revision files found on the server, the latest of each revision, to be merged; the older ones of the same
// revision go to @p filesToDelete
std::vector<WebServices::CMSFileInfo> sRevisionsToMerge(
    const std::vector<WebServices::CMSFileInfo>& revisionsFiles, std::vector<std::string>& filesToDelete )
{
    std::map<std::string, WebServices::CMSFileInfo> map;
    std::vector<WebServices::CMSFileInfo> filesToMerge;
    for ( const auto& revisionInfo : revisionsFiles )
        sCollectRevisionsNeedToMerge( revisionInfo, map, filesToMerge, filesToDelete );
    return filesToMerge;
}

// Of the summary files found on the server, ordered by updatedAt desc, the latest one to download; the older ones go
// to @p filesToDelete. Empty when none is in place
std::string sLatestRevisionsSummary(
    const std::vector<WebServices::CMSFileInfo>& summaryFiles, std::string& updatedAt,
    std::vector<std::string>& filesToDelete )
{
    std::string fileToDownload;
    for ( const auto& summaryFile : summaryFiles )
    {
        if ( summaryFile.status != "UPLOADED" && summaryFile.status != "REUPLOAD" )
            continue;
        if ( fileToDownload.empty() )
        {
            fileToDownload = summaryFile.key;
            updatedAt = summaryFile.updatedAt;
            continue;
        }
        filesToDelete.push_back( summaryFile.key );
    }
    return fileToDownload;
}

// The summary read from the file downloaded, or why it could not be
MR::Expected<CaseManagement::RevisionSummaryInfo> sReadRevisionsSummary(
    const MR::Expected<WebServices::CMSFileDownloadResult>& downloaded, const std::string& updatedAt )
{
    if ( !downloaded )
        return MR::unexpected(
            fmt::format( f_tr( "Can't download revisions summary file, error: {}" ), downloaded.error() ) );
    const auto json = Utils::FileIO::loadJsonFromFile( downloaded->path );
    if ( !json )
        return MR::unexpected( fmt::format( f_tr( "Can't parse revisions summary file, error: {}" ), json.error() ) );
    return CaseManagement::RevisionSummaryInfo{ .json = *json, .updatedAt = updatedAt };
}

// What the server is asked for: the revisions, "…_revision_….sir", and their summaries, "…_revisions_summary_….json",
// in one list - all the files of a case run to many pages, one each half a second
constexpr const char* cRevisionFilesSearch = "_revision";

// Of the files of a case, ordered by updatedAt desc, what its opening takes of the revisions: the newest file of each,
// the latest summary and its time, and the older files of both - the urls are not asked for yet
CaseManagement::RevisionsToFetch sPickRevisions( const std::vector<WebServices::CMSFileInfo>& caseFiles )
{
    const auto revisionExtension =
        PathUtils::pathToString( DataModel::getCaseFileExtension( DataModel::CaseFileType::Revision ) );
    std::vector<WebServices::CMSFileInfo> revisions;
    std::vector<WebServices::CMSFileInfo> summaries;
    for ( const auto& file : caseFiles )
    {
        // the same names collectRevisionsToMerge and getRevisionsSummaryJson ask the server for
        if ( file.key.ends_with( revisionExtension ) )
            revisions.push_back( file );
        else if ( file.key.find( "_revisions_summary_" ) != std::string::npos )
            summaries.push_back( file );
    }
    CaseManagement::RevisionsToFetch picked;
    picked.toMerge = sRevisionsToMerge( revisions, picked.oldFiles );
    picked.summaryFile = sLatestRevisionsSummary( summaries, picked.summaryUpdatedAt, picked.oldFiles );
    return picked;
}

// The summary first, then the revisions: one request of urls for them all
std::vector<std::string> sFilesToFetch( const CaseManagement::RevisionsToFetch& picked )
{
    std::vector<std::string> files;
    if ( !picked.summaryFile.empty() )
        files.push_back( picked.summaryFile );
    for ( const auto& revision : picked.toMerge )
        files.push_back( revision.key );
    return files;
}

// Main thread: of the revisions to merge, the files the open case does not hold yet, oldest first
std::vector<std::string> sRevisionFilesToDownload( const std::vector<WebServices::CMSFileInfo>& revisionsFiles )
{
    std::vector<std::string> filesToDownload;
    for ( auto it = revisionsFiles.rbegin(); it != revisionsFiles.rend(); ++it )
    {
        const auto jawPair = DataModel::getJawPairByUid( CaseManagement::revisionUidFromFileName( it->key ) );
        if ( !jawPair || !sHoldsUpload( *jawPair, *it ) )
            filesToDownload.push_back( it->key );
    }
    return filesToDownload;
}

// Of the files to download, those that did not come ahead
std::vector<std::string> sNotDownloadedAhead(
    const std::vector<std::string>& filesToDownload,
    const std::vector<WebServices::CMSFileDownloadResult>& downloadedAhead )
{
    std::vector<std::string> missing;
    for ( const auto& key : filesToDownload )
    {
        if ( std::none_of(
                 downloadedAhead.begin(), downloadedAhead.end(),
                 [&key]( const WebServices::CMSFileDownloadResult& file ) { return file.cmsFile.name == key; } ) )
            missing.push_back( key );
    }
    return missing;
}

// The files to download that came, ahead or now, in the order of the list - the order they are merged in
std::vector<WebServices::CMSFileDownloadResult> sDownloadedInOrder(
    const std::vector<std::string>& filesToDownload,
    const std::vector<WebServices::CMSFileDownloadResult>& downloadedAhead,
    const std::vector<WebServices::CMSFileDownloadResult>& downloadedNow )
{
    std::vector<WebServices::CMSFileDownloadResult> downloaded;
    for ( const auto& key : filesToDownload )
    {
        for ( const auto* files : { &downloadedAhead, &downloadedNow } )
        {
            const auto it = std::find_if(
                files->begin(), files->end(),
                [&key]( const WebServices::CMSFileDownloadResult& file ) { return file.cmsFile.name == key; } );
            if ( it != files->end() )
            {
                downloaded.push_back( *it );
                break;
            }
        }
    }
    return downloaded;
}

// What merging the downloaded revisions into the open case gave
struct MergedRevisions
{
    // the keys of the files merged
    std::vector<std::string> merged;
    // the copy the url asked for, null when none was asked or it could not be made
    std::shared_ptr<DataModel::JawPair> cloned;
};

// Main thread: merges the files that came into the open case, takes the statuses from the summary and makes the copy
// the url asked for. A file that does not merge is only logged
MergedRevisions sMergeDownloadedRevisions(
    const std::vector<WebServices::CMSFileDownloadResult>& downloadedFiles,
    const std::vector<WebServices::CMSFileInfo>& revisionsFiles, const bool lockRevision,
    const CaseManagement::RevisionSummaryInfo& revisionsSummaryJson,
    const CaseManagement::CloneAfterOpen& cloneAfterOpen )
{
    MergedRevisions res;
    for ( const auto& file : downloadedFiles )
    {
        const auto it = std::find_if(
            revisionsFiles.begin(), revisionsFiles.end(),
            [&file]( const WebServices::CMSFileInfo& info ) { return file.cmsFile.name == info.key; } );
        if ( it == revisionsFiles.end() )
        {
            Logs::error( "Can't merge revision's file {}: it is not among the listed ones", file.cmsFile.name );
            continue;
        }

        const auto& fileInfo = *it;
        if ( const auto merged = sMergeRevision( file.path, fileInfo, lockRevision ) )
            res.merged.push_back( fileInfo.key );
        else
            Logs::error( "Can't merge revision's file {}, error: {}", file.cmsFile.name, merged.error() );
    }
    CaseManagement::importRevisionsSummary( revisionsSummaryJson );
    res.cloned = sCloneAfterOpen( cloneAfterOpen );
    return res;
}

// The same as sKeepCloneWithoutSavingTheCase without waiting, for the single threaded build: the copy goes up through
// exportRevisionAsync, and @p onDone is called when it is up or failed
void sKeepCloneWithoutSavingTheCaseAsync(
    [[maybe_unused]] const std::shared_ptr<DataModel::JawPair>& cloned,
    [[maybe_unused]] const std::function<void( const std::string& )>& onFailed,
    [[maybe_unused]] const OnProgressStage& onStage, [[maybe_unused]] const MR::ProgressCallback& progressCb,
    std::function<void()> onDone )
{
#ifdef VIEWER_ONLY
    // uploaded within the opening, under its dialog: the case is not heard open before its copy is on the server
    CaseManagement::exportRevisionAsync(
        cloned->getUid(),
        [onFailed, onDone = std::move( onDone )]( const MR::Expected<void>& exported )
        {
            // the reason is translated, so it goes to whoever asked for the copy and not into the log; a Cancel is the
            // user's own and not reported, as sOnSaveAfterOpenFailed does
            if ( !exported )
            {
                Logs::error( "Clone after open: uploading the copy failed" );
                if ( onFailed && exported.error() != MR::stringOperationCanceled() )
                    onFailed( exported.error() );
            }
            onDone();
        },
        sUncancelable( onStage ), progressCb );
#else
    Logs::error( "Clone after open: the case is not saved here, the copy stays in this session only" );
    onDone();
#endif
}

} // namespace

namespace CaseManagement
{

std::string revisionUidFromFileName( const std::string& pathOnServer )
{
    const auto name = PathUtils::pathToString( PathUtils::stringToPath( pathOnServer ).filename().stem() );
    constexpr std::string_view marker = "_revision_";
    constexpr size_t timeLength = 20; // "2026_10_20_17_04_49_"
    const auto pos = name.find( marker );
    if ( pos == std::string::npos || pos + marker.size() + timeLength >= name.size() )
        return {};
    return name.substr( pos + marker.size() + timeLength );
}

MR::Expected<void> exportRevisionSync(
    const std::string& revisionUid, const OnProgressStage& onStage, const MR::ProgressCallback& progressCb )
{
    const auto written = sWriteRevisionFile( revisionUid, onStage, progressCb );
    if ( !written )
        return MR::unexpected( written.error() );
    const bool uploadToServer = written->uploadToServer;
    const float saveEnd = written->progressDone;
    auto& caseInst = DataModel::Case::instance();

    // save files to case (locally or upload); the upload runs to its end
    if ( onStage && uploadToServer )
        onStage( { .name = _t( "Synchronizing case" ), .cancelable = false } );
    const std::vector<SaveFileData> filesToUpload{
        { .path = written->path, .pathOnServer = written->pathOnServer, .allowDeleteSourceFile = true } };
    const bool ignoreLock = true;
    // the upload is not stopped whatever the caller's callback says: halfway it would leave a broken file
    const MR::ProgressCallback unstoppable = [&progressCb]( const float p )
    {
        (void)MR::reportProgress( progressCb, p );
        return true;
    };
    if ( const auto res = saveFilesToCaseSync(
             filesToUpload, ignoreLock,
             uploadToServer ? MR::subprogress( unstoppable, saveEnd, 1.f ) : MR::ProgressCallback{} );
         !res )
        return MR::unexpected( res.error() );

    // set status IN_PROGRESS if needed
    if ( uploadToServer &&
         caseInst.getCaseStatus() == CaseManagement::getCaseStatusAsString( CaseManagement::CaseStatus::NEW ) )
    {
        const auto resStatus = WebServices::setCaseStatus(
            caseInst.getCloudCMSId(),
            CaseManagement::getCaseStatusAsString( CaseManagement::CaseStatus::IN_PROGRESS ) );
        if ( !resStatus )
            return MR::unexpected( resStatus.error() );
    }

    (void)MR::reportProgress( progressCb, 1.f );
    return {};
}

void exportRevisionAsync(
    const std::string& revisionUid, std::function<void( const MR::Expected<void>& exported )> onDone,
    const OnProgressStage& onStage, const MR::ProgressCallback& progressCb )
{
    // the writing stays synchronous: it is work of the processor, not a request
    const auto written = sWriteRevisionFile( revisionUid, onStage, progressCb );
    if ( !written )
    {
        onDone( MR::unexpected( written.error() ) );
        return;
    }

    // a case of the desktop opened from a folder: the file is only copied there, nothing to wait for
    if ( !written->uploadToServer )
    {
        onDone( saveFilesToCaseSync(
            std::vector<SaveFileData>{
                { .path = written->path, .pathOnServer = written->pathOnServer, .allowDeleteSourceFile = true } },
            /*ignoreLock=*/true ) );
        return;
    }

    if ( onStage )
        onStage( { .name = _t( "Synchronizing case" ), .cancelable = false } );
    // the upload is not stopped whatever the caller's callback says: halfway it would leave a broken file
    const MR::ProgressCallback unstoppable = [progressCb]( const float p )
    {
        (void)MR::reportProgress( progressCb, p );
        return true;
    };
    const auto cloudId = DataModel::Case::instance().getCloudCMSId();
    saveFilesToCaseOnServerAsync(
        cloudId, { { .path = written->path, .pathOnServer = written->pathOnServer } }, /*ignoreLock=*/true,
        [folder = written->folder, cloudId, onDone = std::move( onDone ),
         progressCb]( const MR::Expected<std::vector<WebServices::CMSFile>>& uploaded )
        {
            (void)folder; // held here so that the file outlives its upload
            if ( !uploaded )
            {
                onDone( MR::unexpected( uploaded.error() ) );
                return;
            }
            const auto finish = [onDone, progressCb]()
            {
                (void)MR::reportProgress( progressCb, 1.f );
                onDone( {} );
            };
            // set status IN_PROGRESS if needed
            if ( DataModel::Case::instance().getCaseStatus() != getCaseStatusAsString( CaseStatus::NEW ) )
            {
                finish();
                return;
            }
            WebServices::setCaseStatusAsync(
                cloudId, getCaseStatusAsString( CaseStatus::IN_PROGRESS ),
                [onDone, finish]( const MR::Expected<WebServices::CaseDataResult>& changed )
                {
                    if ( !changed )
                        onDone( MR::unexpected( changed.error() ) );
                    else
                        finish();
                } );
        },
        MR::subprogress( unstoppable, written->progressDone, 1.f ) );
}

MR::Expected<void> importRevisionSync(
    const WebServices::CMSFileInfo& desc, const Threading::MainThread& mainThread,
    const MR::ProgressCallback& progressCb )
{
    // the folder lives until the revision is merged from it
    const MR::UniqueTemporaryFolder tmpFolder;
    const bool ignoreLock = true;
    const auto downloaded = getFileFromCaseSync( tmpFolder, desc.key, ignoreLock, progressCb );
    if ( !downloaded )
        return MR::unexpected( downloaded.error() );

    MR::Expected<void> merged;
    mainThread.runAndWait( [&merged, &downloaded, &desc]()
                           { merged = sMergeRevision( downloaded->path, desc, false ); } );
    return merged;
}

void mergeRevisionsSync(
    const std::vector<WebServices::CMSFileInfo>& revisionsFiles, const bool lockRevision,
    const RevisionSummaryInfo& revisionsSummaryJson,
    const std::vector<WebServices::CMSFileDownloadResult>& downloadedAhead, const bool saveCaseAfterMerge,
    const CloneAfterOpen& cloneAfterOpen, const Threading::MainThread& mainThread, const OnProgressStage& onStage,
    const MR::ProgressCallback& progressCb )
{
    std::string cloudId;
    std::vector<std::string> filesToDownload;
    mainThread.runAndWait(
        [&cloudId, &filesToDownload, &revisionsFiles]()
        {
            cloudId = DataModel::Case::instance().getCloudCMSId();
            filesToDownload = sRevisionFilesToDownload( revisionsFiles );
        } );

    // what fails to come is not merged, while the copy asked for is still made
    std::vector<WebServices::CMSFileDownloadResult> downloadedNow;
    const auto tmpFolder = MR::UniqueTemporaryFolder();
    if ( !filesToDownload.empty() )
    {
        // named only when there is something to merge; not cancelable: a Cancel of the dialog stays for all that
        // follows, the save among it, and the copy asked for would then miss the server with nobody told
        if ( onStage )
            onStage( { .name = _t( "Merging Setups" ), .cancelable = false } );
        if ( const auto missing = sNotDownloadedAhead( filesToDownload, downloadedAhead ); !missing.empty() )
        {
            auto downloaded = getFilesFromCaseOnServerSync(
                cloudId, tmpFolder, missing, /*ignoreLock=*/true, MR::subprogress( progressCb, 0.f, .2f ) );
            if ( downloaded )
                downloadedNow = std::move( *downloaded );
            else
                Logs::error( "Can't download revision's file, error: {}", downloaded.error() );
        }
    }
    const auto downloadedFiles = sDownloadedInOrder( filesToDownload, downloadedAhead, downloadedNow );

    MergedRevisions mergedRevisions;
    mainThread.runAndWait(
        [&]()
        {
            mergedRevisions = sMergeDownloadedRevisions(
                downloadedFiles, revisionsFiles, lockRevision, revisionsSummaryJson, cloneAfterOpen );
        } );
    const auto& merged = mergedRevisions.merged;
    const auto& cloned = mergedRevisions.cloned;

    if ( !saveCaseAfterMerge || ( merged.empty() && !cloned ) )
    {
        if ( cloned )
            sKeepCloneWithoutSavingTheCase(
                cloned, cloneAfterOpen.onFailed, mainThread, onStage, MR::subprogress( progressCb, .2f, 1.f ) );
        // nothing to save: the share of the save is done too, so the bar does not stop short
        (void)MR::reportProgress( progressCb, 1.f );
        return;
    }

    // after the merge the case is open whatever comes of it, so a Cancel could only leave the server behind it;
    // merged files stay on server when save fails: next opening merges them again
    if ( const auto saved = saveCaseSync(
             { .saveViewerPreviewFile = true, .previews = Previews::OnSave }, sUncancelable( onStage ),
             MR::subprogress( progressCb, .2f, 1.f ) );
         !saved )
    {
        // whoever asked for the copy has a screen to tell it on - the main thread's
        mainThread.runAndWait(
            [&cloned, &cloneAfterOpen, &saved]()
            { sOnSaveAfterOpenFailed( cloned ? cloneAfterOpen.onFailed : nullptr, nullptr )( saved.error() ); } );
        return;
    }
    mainThread.runAndWait(
        []()
        {
            DataModel::Case::instance().setLastSavedTime( std::chrono::system_clock::now() );
            DataModel::signal()( Event::Type::CaseSaved );
        } );
    if ( !merged.empty() )
    {
        if ( const auto resDelete = WebServices::deleteFilesOnServer( cloudId, merged ); !resDelete )
            Logs::error( "Can't delete revisons files, error: {}", resDelete.error() );
    }
}

void mergeRevisionsAsync(
    const std::vector<WebServices::CMSFileInfo>& revisionsFiles, const bool lockRevision,
    const RevisionSummaryInfo& revisionsSummaryJson,
    const std::vector<WebServices::CMSFileDownloadResult>& downloadedAhead, const CloneAfterOpen& cloneAfterOpen,
    std::function<void()> onDone, const OnProgressStage& onStage, const MR::ProgressCallback& progressCb )
{
    const auto cloudId = DataModel::Case::instance().getCloudCMSId();
    const auto filesToDownload = sRevisionFilesToDownload( revisionsFiles );

    // after the revisions that came, or none: merge, take the statuses, make the copy, and send it up if one was asked
    const auto mergeAndKeepClone = [revisionsFiles, lockRevision, revisionsSummaryJson, filesToDownload,
                                    downloadedAhead, cloneAfterOpen, onStage, progressCb, onDone = std::move( onDone )](
                                       const std::vector<WebServices::CMSFileDownloadResult>& downloadedNow )
    {
        const auto mergedRevisions = sMergeDownloadedRevisions(
            sDownloadedInOrder( filesToDownload, downloadedAhead, downloadedNow ), revisionsFiles, lockRevision,
            revisionsSummaryJson, cloneAfterOpen );
        const auto finish = [progressCb, onDone]()
        {
            // nothing to save: the share of the save is done too, so the bar does not stop short
            (void)MR::reportProgress( progressCb, 1.f );
            onDone();
        };
        if ( !mergedRevisions.cloned )
        {
            finish();
            return;
        }
        sKeepCloneWithoutSavingTheCaseAsync(
            mergedRevisions.cloned, cloneAfterOpen.onFailed, onStage, MR::subprogress( progressCb, .2f, 1.f ), finish );
    };

    if ( filesToDownload.empty() )
    {
        mergeAndKeepClone( {} );
        return;
    }

    // named only when there is something to merge; not cancelable, as in the synchronous merge
    if ( onStage )
        onStage( { .name = _t( "Merging Setups" ), .cancelable = false } );
    const auto missing = sNotDownloadedAhead( filesToDownload, downloadedAhead );
    if ( missing.empty() )
    {
        mergeAndKeepClone( {} );
        return;
    }
    // what fails to come is not merged, while the copy asked for is still made; the files are read before the folder
    // they come into goes
    const auto folder = std::make_shared<MR::UniqueTemporaryFolder>();
    WebServices::downloadFilesFromServerAsync(
        cloudId, *folder, missing, /*ignoreLock=*/true,
        [folder, mergeAndKeepClone]( const MR::Expected<std::vector<WebServices::CMSFileDownloadResult>>& downloaded )
        {
            if ( !downloaded )
            {
                Logs::error( "Can't download revision's file, error: {}", downloaded.error() );
                mergeAndKeepClone( {} );
                return;
            }
            mergeAndKeepClone( *downloaded );
        },
        MR::subprogress( progressCb, 0.f, .2f ) );
}

MR::Expected<void> deleteRevision(
    const std::string& cloudId, const std::string& revisionUid, std::function<void()> /* callbackAfter*/ )
{
    std::vector<std::string> filesToDelete;
    const auto pickPredicate = [&filesToDelete]( const WebServices::CMSFileInfo& fileInfo )
    {
        if ( !CaseManagement::revisionUidFromFileName( fileInfo.key ).empty() )
        {
            filesToDelete.push_back( fileInfo.key );
            return true;
        }
        return false;
    };

    // get separate revisions
    const auto res = findCaseFilesOnServer( cloudId, revisionUid, pickPredicate );
    if ( !res )
        return MR::unexpected(
            fmt::format( f_tr( "Can't delete revison {} files, error: {}" ), revisionUid, res.error() ) );

    if ( !filesToDelete.empty() )
    {
        const auto resDelete = WebServices::deleteFilesOnServer( cloudId, filesToDelete );
        if ( !resDelete )
            return MR::unexpected(
                fmt::format( f_tr( "Can't delete revison {} files, error: {}" ), revisionUid, resDelete.error() ) );
    }
    return {};
}

MR::Expected<void> deleteAllRevisions( const std::string& cloudId, std::function<void()> /*callbackAfter*/ )
{
    std::vector<std::string> filesToDelete;
    const auto pickPredicate = [&filesToDelete]( const WebServices::CMSFileInfo& fileInfo )
    {
        if ( !CaseManagement::revisionUidFromFileName( fileInfo.key ).empty() )
        {
            filesToDelete.push_back( fileInfo.key );
            return true;
        }
        return false;
    };

    // get separate revisions
    const auto extension = DataModel::getCaseFileExtension( DataModel::CaseFileType::Revision );
    const auto res = findCaseFilesOnServer( cloudId, PathUtils::pathToString( extension ), pickPredicate );
    if ( !res )
        return MR::unexpected( fmt::format( f_tr( "Can't delete revisons files, error: {}" ), res.error() ) );

    if ( !filesToDelete.empty() )
    {
        const auto resDelete = WebServices::deleteFilesOnServer( cloudId, filesToDelete );
        if ( !resDelete )
            return MR::unexpected( fmt::format( f_tr( "Can't delete revisons files, error: {}" ), resDelete.error() ) );
    }
    return {};
}

MR::Expected<void> saveRevisionsSummarySync( const MR::ProgressCallback& progressCb )
{
    const auto written = sWriteRevisionsSummaryFile( progressCb );
    if ( !written )
        return MR::unexpected( written.error() );

    // save files to case (locally or upload)
    const std::vector<SaveFileData> filesToUpload{
        { .path = written->path, .pathOnServer = written->pathOnServer, .allowDeleteSourceFile = true } };
    const bool ignoreLock = true;
    if ( const auto res = saveFilesToCaseSync(
             filesToUpload, ignoreLock, MR::subprogress( progressCb, written->progressDone, 1.f ) );
         !res )
        return MR::unexpected( res.error() );

    // saved already: a Cancel now changes nothing
    (void)MR::reportProgress( progressCb, 1.f );
    return {};
}

void saveRevisionsSummaryAsync(
    std::function<void( const MR::Expected<void>& saved )> onDone, const MR::ProgressCallback& progressCb )
{
    // the writing stays synchronous: it is work of the processor, not a request
    const auto written = sWriteRevisionsSummaryFile( progressCb );
    if ( !written )
    {
        onDone( MR::unexpected( written.error() ) );
        return;
    }

    // a case of the desktop opened from a folder: the file is only copied there, nothing to wait for
    if ( !written->uploadToServer )
    {
        onDone( saveFilesToCaseSync(
            std::vector<SaveFileData>{
                { .path = written->path, .pathOnServer = written->pathOnServer, .allowDeleteSourceFile = true } },
            /*ignoreLock=*/true, MR::subprogress( progressCb, written->progressDone, 1.f ) ) );
        return;
    }

    saveFilesToCaseOnServerAsync(
        DataModel::Case::instance().getCloudCMSId(),
        { { .path = written->path, .pathOnServer = written->pathOnServer } },
        /*ignoreLock=*/true,
        [folder = written->folder, onDone = std::move( onDone ),
         progressCb]( const MR::Expected<std::vector<WebServices::CMSFile>>& uploaded )
        {
            (void)folder; // held here so that the file outlives its upload
            if ( !uploaded )
            {
                onDone( MR::unexpected( uploaded.error() ) );
                return;
            }
            // saved already: a Cancel now changes nothing
            (void)MR::reportProgress( progressCb, 1.f );
            onDone( {} );
        },
        MR::subprogress( progressCb, written->progressDone, 1.f ) );
}

RevisionStatusResult approveRevisionSync(
    const std::string& revisionName, const std::string& revisionUid, const MR::ProgressCallback& progressCb )
{
    if ( const auto saved = saveRevisionsSummarySync( progressCb ); !saved )
        return MR::unexpected( saved.error() );

    // the summary holds the status now; what the server is told after it is only logged when it fails
    const auto cloudId = DataModel::Case::instance().getCloudCMSId();
    if ( cloudId.empty() )
        return {};
    std::optional<WebServices::CaseDataResult> caseCard;
    if ( const auto res = WebServices::setCaseStatusApproval(
             cloudId, getCaseStatusApprovalAsString( CaseStatusApproval::APPROVED ) ) )
        caseCard = *res;
    else
        Logs::error( "Couldn't set case approval status, error: {}", res.error() );
    if ( const auto res = WebServices::revisionApprove( cloudId, revisionName, revisionUid ); !res )
        Logs::warn( "Couldn't save approve status of '{}' to history, error: {}", revisionName, res.error() );
    return caseCard;
}

void approveRevisionAsync(
    const std::string& revisionName, const std::string& revisionUid, OnRevisionStatusSaved onDone,
    const MR::ProgressCallback& progressCb )
{
    saveRevisionsSummaryAsync(
        [revisionName, revisionUid, onDone = std::move( onDone )]( const MR::Expected<void>& saved )
        {
            if ( !saved )
            {
                onDone( MR::unexpected( saved.error() ) );
                return;
            }
            // the summary holds the status now; what the server is told after it is only logged when it fails
            const auto cloudId = DataModel::Case::instance().getCloudCMSId();
            if ( cloudId.empty() )
            {
                onDone( {} );
                return;
            }
            WebServices::setCaseStatusApprovalAsync(
                cloudId, getCaseStatusApprovalAsString( CaseStatusApproval::APPROVED ),
                [cloudId, revisionName, revisionUid, onDone]( const MR::Expected<WebServices::CaseDataResult>& changed )
                {
                    std::optional<WebServices::CaseDataResult> caseCard;
                    if ( changed )
                        caseCard = *changed;
                    else
                        Logs::error( "Couldn't set case approval status, error: {}", changed.error() );
                    WebServices::revisionApproveAsync(
                        cloudId, revisionName, revisionUid,
                        [revisionName, caseCard, onDone]( const MR::Expected<void>& written )
                        {
                            if ( !written )
                                Logs::warn(
                                    "Couldn't save approve status of '{}' to history, error: {}", revisionName,
                                    written.error() );
                            onDone( caseCard );
                        } );
                } );
        },
        progressCb );
}

RevisionStatusResult rejectRevisionSync(
    const std::string& revisionName, const std::string& revisionUid, const bool wasApproved, const std::string& comment,
    const MR::ProgressCallback& progressCb )
{
    if ( const auto saved = saveRevisionsSummarySync( progressCb ); !saved )
        return MR::unexpected( saved.error() );

    // the summary holds the status now; what the server is told after it is only logged when it fails
    const auto cloudId = DataModel::Case::instance().getCloudCMSId();
    if ( cloudId.empty() )
        return {};
    if ( const auto res = WebServices::revisionReject( cloudId, revisionName, revisionUid, comment ); !res )
        Logs::warn( "Couldn't save reject status of '{}' to history, error: {}", revisionName, res.error() );
    if ( !wasApproved )
        return {};
    const auto res =
        WebServices::setCaseStatusApproval( cloudId, getCaseStatusApprovalAsString( CaseStatusApproval::NONE ) );
    if ( !res )
    {
        Logs::error( "Couldn't reset case approval status, error: {}", res.error() );
        return {};
    }
    return std::optional<WebServices::CaseDataResult>( *res );
}

void rejectRevisionAsync(
    const std::string& revisionName, const std::string& revisionUid, const bool wasApproved, const std::string& comment,
    OnRevisionStatusSaved onDone, const MR::ProgressCallback& progressCb )
{
    saveRevisionsSummaryAsync(
        [revisionName, revisionUid, wasApproved, comment,
         onDone = std::move( onDone )]( const MR::Expected<void>& saved )
        {
            if ( !saved )
            {
                onDone( MR::unexpected( saved.error() ) );
                return;
            }
            // the summary holds the status now; what the server is told after it is only logged when it fails
            const auto cloudId = DataModel::Case::instance().getCloudCMSId();
            if ( cloudId.empty() )
            {
                onDone( {} );
                return;
            }
            WebServices::revisionRejectAsync(
                cloudId, revisionName, revisionUid, comment,
                [cloudId, revisionName, wasApproved, onDone]( const MR::Expected<void>& written )
                {
                    if ( !written )
                        Logs::warn(
                            "Couldn't save reject status of '{}' to history, error: {}", revisionName,
                            written.error() );
                    if ( !wasApproved )
                    {
                        onDone( {} );
                        return;
                    }
                    WebServices::setCaseStatusApprovalAsync(
                        cloudId, getCaseStatusApprovalAsString( CaseStatusApproval::NONE ),
                        [onDone]( const MR::Expected<WebServices::CaseDataResult>& changed )
                        {
                            if ( !changed )
                            {
                                Logs::error( "Couldn't reset case approval status, error: {}", changed.error() );
                                onDone( {} );
                                return;
                            }
                            onDone( std::optional<WebServices::CaseDataResult>( *changed ) );
                        } );
                } );
        },
        progressCb );
}

void importRevisionsSummary( const RevisionSummaryInfo& revisionsSummaryJson )
{
    if ( revisionsSummaryJson.json.empty() )
        return;

    if ( DataModel::Case::instance().getRevisionsStatusTimeUpdated() ==
         revisionsSummaryJson.updatedAt ) // file already loaded
    {
        return;
    }

    const auto res = DataModel::loadRevisionsInfoJson( revisionsSummaryJson );
    if ( !res )
        Logs::error( "{}", res.error() );
}

MR::Expected<std::vector<WebServices::CMSFileInfo>> collectRevisionsToMerge(
    const std::string& cloudId, const bool removeOldRevisions )
{
    // get separate revisions
    std::vector<WebServices::CMSFileInfo> revisionsFiles;
    const auto extension = DataModel::getCaseFileExtension( DataModel::CaseFileType::Revision );
    auto res = findCaseFilesOnServer( cloudId, PathUtils::pathToString( extension ) );
    if ( !res )
        return MR::unexpected( fmt::format( f_tr( "Can't find revisions on CMS, error: {}" ), res.error() ) );

    revisionsFiles = std::move( res.value() );
    if ( revisionsFiles.empty() )
        return {};

    std::vector<std::string> filesToDelete;
    auto filesToMerge = sRevisionsToMerge( revisionsFiles, filesToDelete );

    if ( removeOldRevisions && !filesToDelete.empty() )
    {
        const auto resDelete = WebServices::deleteFilesOnServer( cloudId, filesToDelete );
        if ( !resDelete )
            Logs::error( "Can't delete old revisons files, error: {}", resDelete.error() );
    }
    return filesToMerge;
}

void collectRevisionsToMergeAsync(
    const std::string& cloudId,
    std::function<void( const MR::Expected<std::vector<WebServices::CMSFileInfo>>& revisions )> onDone )
{
    const auto extension = DataModel::getCaseFileExtension( DataModel::CaseFileType::Revision );
    findCaseFilesOnServerAsync(
        cloudId, PathUtils::pathToString( extension ), []( const WebServices::CMSFileInfo& ) { return true; },
        [onDone = std::move( onDone )]( const MR::Expected<std::vector<WebServices::CMSFileInfo>>& found )
        {
            if ( !found )
            {
                onDone(
                    MR::unexpected( fmt::format( f_tr( "Can't find revisions on CMS, error: {}" ), found.error() ) ) );
                return;
            }
            // older files of a revision are left on the server: only the full opening, which goes Sync, deletes them
            std::vector<std::string> filesToDelete;
            onDone( sRevisionsToMerge( *found, filesToDelete ) );
        } );
}

MR::Expected<RevisionSummaryInfo> getRevisionsSummaryJson(
    const std::string& cloudId, const std::filesystem::path& tmpFolder, const bool ignoreLock,
    const bool removeOldFiles )
{
    std::vector<WebServices::CMSFileInfo> revisionsSummaryFiles;
    auto res = findCaseFilesOnServer( cloudId, "_revisions_summary_" );
    if ( !res )
        return MR::unexpected(
            fmt::format( f_tr( "Can't find revisions summary files on CMS, error: {}" ), res.error() ) );

    revisionsSummaryFiles = std::move( res.value() );
    if ( revisionsSummaryFiles.empty() )
        return {};

    // files ordered by updatedAt, desc => get first (the latest) file
    std::string updatedAt;
    std::vector<std::string> filesToDelete; // delete temp files
    const auto fileToDownload = sLatestRevisionsSummary( revisionsSummaryFiles, updatedAt, filesToDelete );
    if ( fileToDownload.empty() )
        return {};

    const auto result = sReadRevisionsSummary(
        CaseManagement::getFileFromCaseOnServerSync( cloudId, tmpFolder, fileToDownload, ignoreLock ), updatedAt );
    if ( removeOldFiles && !filesToDelete.empty() ) // delete old files
    {
        const auto resDelete = WebServices::deleteFilesOnServer( cloudId, filesToDelete );
        if ( !resDelete )
            Logs::error( "Can't delete temp revisions summary files, error: {}", resDelete.error() );
    }
    return result;
}

void getRevisionsSummaryJsonAsync(
    const std::string& cloudId, const bool ignoreLock,
    std::function<void( const MR::Expected<RevisionSummaryInfo>& summary )> onDone )
{
    findCaseFilesOnServerAsync(
        cloudId, "_revisions_summary_", []( const WebServices::CMSFileInfo& ) { return true; },
        [cloudId, ignoreLock,
         onDone = std::move( onDone )]( const MR::Expected<std::vector<WebServices::CMSFileInfo>>& found )
        {
            if ( !found )
            {
                onDone(
                    MR::unexpected(
                        fmt::format(
                            f_tr( "Can't find revisions summary files on CMS, error: {}" ), found.error() ) ) );
                return;
            }
            // older summaries are left on the server: only the full opening, which goes Sync, deletes them
            std::string updatedAt;
            std::vector<std::string> filesToDelete;
            const auto fileToDownload = sLatestRevisionsSummary( *found, updatedAt, filesToDelete );
            if ( fileToDownload.empty() )
            {
                onDone( RevisionSummaryInfo{} );
                return;
            }
            // the summary is only read: the folder it comes into lives until then
            const auto folder = std::make_shared<MR::UniqueTemporaryFolder>();
            getFileFromCaseOnServerAsync(
                cloudId, *folder, fileToDownload,
                [folder, updatedAt, onDone](
                    const std::optional<WebServices::CMSFileDownloadResult>& downloaded, const std::string& error )
                {
                    if ( downloaded )
                        onDone( sReadRevisionsSummary( *downloaded, updatedAt ) );
                    else
                        onDone( sReadRevisionsSummary( MR::unexpected( error ), updatedAt ) );
                },
                ignoreLock );
        } );
}

MR::Expected<RevisionsToFetch> listRevisionsToFetchSync( const std::string& cloudId, const bool ignoreLock )
{
    const auto caseFiles = findCaseFilesOnServer( cloudId, cRevisionFilesSearch );
    if ( !caseFiles )
        return MR::unexpected( fmt::format( f_tr( "Can't find revisions on CMS, error: {}" ), caseFiles.error() ) );

    auto picked = sPickRevisions( *caseFiles );
    const auto files = sFilesToFetch( picked );
    if ( files.empty() )
        return picked;
    auto urls = WebServices::getFilesDataFromServer( cloudId, files, ignoreLock );
    if ( !urls )
        return MR::unexpected( urls.error() );
    picked.urls = std::move( *urls );
    return picked;
}

void listRevisionsToFetchAsync( const std::string& cloudId, const bool ignoreLock, OnRevisionsListed onDone )
{
    findCaseFilesOnServerAsync(
        cloudId, cRevisionFilesSearch, []( const WebServices::CMSFileInfo& ) { return true; },
        [cloudId, ignoreLock,
         onDone = std::move( onDone )]( const MR::Expected<std::vector<WebServices::CMSFileInfo>>& caseFiles )
        {
            if ( !caseFiles )
            {
                onDone(
                    MR::unexpected(
                        fmt::format( f_tr( "Can't find revisions on CMS, error: {}" ), caseFiles.error() ) ) );
                return;
            }
            auto picked = sPickRevisions( *caseFiles );
            const auto files = sFilesToFetch( picked );
            if ( files.empty() )
            {
                onDone( picked );
                return;
            }
            WebServices::getFilesDataFromServerAsync(
                cloudId, files, ignoreLock,
                [picked = std::move( picked ),
                 onDone]( const MR::Expected<std::vector<WebServices::S3FileDataResult>>& urls ) mutable
                {
                    if ( !urls )
                    {
                        onDone( MR::unexpected( urls.error() ) );
                        return;
                    }
                    picked.urls = *urls;
                    onDone( picked );
                } );
        } );
}

PrefetchedRevisions prefetchedRevisions(
    const RevisionsToFetch& list, std::shared_ptr<MR::UniqueTemporaryFolder> folder,
    const std::vector<MR::Expected<WebServices::CMSFileDownloadResult>>& downloads )
{
    PrefetchedRevisions res;
    res.toMerge = list.toMerge;
    res.oldFiles = list.oldFiles;
    res.folder = std::move( folder );
    // the summary is the first of the urls, when the case has one
    const bool hasSummary = !list.summaryFile.empty();
    res.summaryToFetch = hasSummary;
    for ( size_t i = 0; i < downloads.size(); ++i )
    {
        const auto& download = downloads[i];
        if ( hasSummary && i == 0 )
        {
            // what did not come or does not read, the opening fetches again and tells the user of
            auto summary = sReadRevisionsSummary( download, list.summaryUpdatedAt );
            if ( summary )
                res.summary = std::move( *summary );
            else
                Logs::warn( "Revisions summary is not prefetched: {}", summary.error() );
            res.summaryToFetch = !summary;
            continue;
        }
        else if ( download )
            res.downloaded.push_back( *download );
        else // the merge downloads it
            Logs::warn( "A revision is not prefetched: {}", download.error() );
    }
    return res;
}

} // namespace CaseManagement
