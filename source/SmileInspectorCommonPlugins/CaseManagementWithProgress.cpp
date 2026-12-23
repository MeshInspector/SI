#include "CaseManagementWithProgress.h"

#include "PluginsManager.h"
#include "ProgressBarStages.h"
#include "UIShowModal.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CasePrefetch.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/Threading.h"

#include "Utils/FatalErrors.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonMenu.h"

namespace
{

// The callbacks of a dialog, called by what its operation returned
template <typename T>
std::function<void( const MR::Expected<T>& )> sCallBack(
    std::function<void( const T& )> callbackSuccess, std::function<void( const std::string& )> callbackError )
{
    return [callbackSuccess = std::move( callbackSuccess ),
            callbackError = std::move( callbackError )]( const MR::Expected<T>& done )
    {
        if ( done )
        {
            if ( callbackSuccess )
                callbackSuccess( *done );
        }
        else if ( callbackError )
        {
            callbackError( done.error() );
        }
    };
}

// The same for an operation that returns nothing
std::function<void( const MR::Expected<void>& )> sCallBackVoid(
    std::function<void()> callbackSuccess, std::function<void( const std::string& )> callbackError )
{
    return [callbackSuccess = std::move( callbackSuccess ),
            callbackError = std::move( callbackError )]( const MR::Expected<void>& done )
    {
        if ( done )
        {
            if ( callbackSuccess )
                callbackSuccess();
        }
        else if ( callbackError )
        {
            callbackError( done.error() );
        }
    };
}

// The stages of a dialog for an operation answering in callbacks, which outlives its task: the dialog goes on until
// the operation ends. Copies of the callbacks live on in the requests of the operation after it, so they hold the
// stages and do nothing once reset() has dropped them - before the dialog finishes, as in a task
struct StagesAfterTask
{
    std::shared_ptr<std::unique_ptr<ProgressBarStages>> stages;
    OnProgressStage onStage;
    MR::ProgressCallback progress;

    void reset() const { stages->reset(); }
};

StagesAfterTask sStagesAfterTask()
{
    auto stages = std::make_shared<std::unique_ptr<ProgressBarStages>>( std::make_unique<ProgressBarStages>() );
    return {
        .stages = stages,
        .onStage =
            [stages]( const ProgressStage& stage )
        {
            if ( *stages )
                ( *stages )->onStage()( stage );
        },
        .progress = [stages]( const float p ) { return *stages ? ( *stages )->progress()( p ) : true; },
    };
}

// The first stage of opening a case whose files are on their way: the dialog shows their download, in the share a
// download of its own would take
void sWaitForPrefetch(
    const CasePrefetch& prefetch, const OnProgressStage& onStage, const MR::ProgressCallback& progressCb )
{
    onStage( { .name = _t( "Synchronizing case" ), .cancelable = false } );
    prefetch.setProgressCallback( MR::subprogress( progressCb, 0.f, .4f ) );
}

// What to open once the prefetching has ended: what it brought; what it did not, the opening fetches itself
CaseManagement::OpenCaseFromServerParams sWithPrefetched(
    CaseManagement::OpenCaseFromServerParams params, const CaseManagement::PrefetchedCase& prefetched )
{
    if ( !prefetched.file )
        Logs::warn(
            "Case {}: the file prefetched did not come, it is downloaded again: {}", params.desc.code,
            prefetched.fileError );
    params.prefetched = prefetched;
    return params;
}

// The approval or the rejection of a revision behind a progress dialog with no Cancel: the waiting operation in the
// task, the one answering in callbacks in the single threaded build. The approval status of the case it may bring is
// not shown - it is logged when it fails
void sOrderRevisionStatus(
    const std::function<CaseManagement::RevisionStatusResult( const MR::ProgressCallback& )>& saveSync,
    const std::function<void( CaseManagement::OnRevisionStatusSaved, const MR::ProgressCallback& )>& saveAsync,
    const std::function<void( const MR::Expected<void>& )>& onDone )
{
    const auto toDone = []( const CaseManagement::RevisionStatusResult& saved ) -> MR::Expected<void>
    {
        if ( !saved )
            return MR::unexpected( saved.error() );
        return {};
    };

    if ( Threading::isSingleThread() )
    {
        // the summary and the requests after it go by callbacks: waited for, they would hold the browser
        MR::ProgressBar::orderWithManualFinish(
            _tr( "Save Revision Summary" ),
            [saveAsync, onDone, toDone]()
            {
                saveAsync(
                    [onDone, toDone]( const CaseManagement::RevisionStatusResult& saved )
                    {
                        onDone( toDone( saved ) );
                        MR::ProgressBar::finish();
                    },
                    MR::ProgressBar::simpleCallBackSetProgress );
            } );
        return;
    }

    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Save Revision Summary" ),
        [saveSync, onDone, toDone]() -> std::function<void()>
        {
            // the upload runs to its end: no Cancel
            const auto done = toDone( saveSync( MR::ProgressBar::simpleCallBackSetProgress ) );
            return [onDone, done]()
            {
                onDone( done );
            };
        } );
}

} // namespace

namespace CaseManagement
{

void createCaseWithProgress(
    const bool onServer, const std::vector<Scan>& scans, const bool uploadScans,
    const std::optional<CbctUploadData>& cbctData, const std::vector<std::filesystem::path>& supplementaryFiles,
    std::function<void()> callbackSuccess, std::function<void( const std::string& )> callbackError )
{
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Create Case" ),
        [onServer, scans, uploadScans, cbctData, supplementaryFiles, callbackSuccess,
         callbackError]() -> std::function<void()>
        {
            // no Cancel: what is uploaded already would stay on the server
            ProgressBarStages stages;
            const auto onStage = stages.onStage();
            onStage( { .name = _t( "Create Case" ), .cancelable = false } );
            // the CBCT folder outweighs the scans many times over
            const bool withCbct = onServer && cbctData;
            const float createdEnd = withCbct ? .3f : 1.f;
            const auto created = createCaseSync(
                onServer, scans, uploadScans, cbctData, supplementaryFiles,
                MR::subprogress( stages.progress(), 0.f, createdEnd ) );

            // the case stands without its CBCT: a failed upload is told apart and the case is created anyway
            std::optional<MR::Expected<void>> cbctUploaded;
            if ( created && withCbct )
            {
                onStage( { .name = _t( "Upload CBCT Data" ), .cancelable = false } );
                cbctUploaded =
                    uploadCBCTScansOnServerSync( *cbctData, MR::subprogress( stages.progress(), createdEnd, 1.f ) );
            }
            return [cbctData, callbackSuccess, callbackError, created, cbctUploaded]()
            {
                if ( !created )
                {
                    if ( callbackError )
                        callbackError( created.error() );
                    return;
                }
                if ( cbctUploaded )
                {
                    if ( *cbctUploaded && cbctData->callbackSuccess )
                        cbctData->callbackSuccess();
                    else if ( !*cbctUploaded && cbctData->callbackError )
                        cbctData->callbackError( cbctUploaded->error() );
                }
                if ( callbackSuccess )
                    callbackSuccess();
            };
        } );
}

void saveCaseWithProgress(
    const SaveCaseParams& params, std::function<void()> callbackSuccess,
    std::function<void( const std::string& )> callbackError )
{
    if ( !DataModel::isCaseOpened() )
        return;

    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Save case" ),
        [params, callbackSuccess, callbackError]() -> std::function<void()>
        {
            std::string error;
            ProgressBarStages stages;
            if ( const auto res = saveCaseSync( params, stages.onStage(), stages.progress() ); !res )
                error = res.error();

            return [callbackSuccess, callbackError, error]()
            {
                if ( error.empty() )
                {
                    DataModel::Case::instance().setLastSavedTime( std::chrono::system_clock::now() );
                    if ( callbackSuccess )
                        callbackSuccess();

                    DataModel::signal()( Event::Type::CaseSaved );
                }
                else
                {
                    if ( callbackError )
                        callbackError( error );
                }
            };
        } );
}

void restoreCaseFromBackupWithProgress(
    const std::filesystem::path& folder, const std::optional<WebServices::CaseDataResult>& card,
    const CloneAfterOpen& cloneAfterOpen,
    std::function<void( const MR::Expected<std::string, RestoreFromBackupError>& restored )> onDone )
{
    // the single-threaded build - the viewers - never gets here: autosave is off there
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Restore Case" ),
        [folder, card, cloneAfterOpen, onDone = std::move( onDone )]() -> std::function<void()>
        {
            ProgressBarStages stages;
            auto restored = restoreCaseFromBackupSync(
                folder, card, cloneAfterOpen, Threading::MainThread::viewer(), stages.onStage(), stages.progress() );
            return [onDone, restored = std::move( restored )]()
            {
                if ( onDone )
                    onDone( restored );
            };
        } );
}

void closeCaseWithProgress(
    const bool unlockAfterClose, const std::optional<CaseStatus> setCaseStatus, std::function<void()> onDone )
{
    // the single-threaded build - the viewers - never gets here: they close no case
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Close Case" ),
        [unlockAfterClose, setCaseStatus, onDone = std::move( onDone )]() -> std::function<void()>
        {
            // a case half closed is not to be had: no Cancel
            ProgressBarStages stages;
            stages.onStage()( { .name = _t( "Close Case" ), .cancelable = false } );
            closeCaseSync( unlockAfterClose, setCaseStatus, Threading::MainThread::viewer() );
            return onDone;
        } );
}

void disablePluginsSaveAndCloseCaseWithProgress(
    std::function<void()> onClosed, std::function<void( const std::string& error )> onSaveError,
    std::function<bool()> beforeSave )
{
    PluginsManager::disableAllPlugins(
        [onClosed = std::move( onClosed ), onSaveError = std::move( onSaveError ),
         beforeSave = std::move( beforeSave )]()
        {
            // closed meanwhile - by inactivity, while a tool asked: nothing to save, what follows goes at once
            if ( !DataModel::isCaseOpened() )
            {
                if ( onClosed )
                    onClosed();
                return;
            }
            if ( beforeSave && !beforeSave() )
                return;
            saveAndCloseCaseWithProgress(
                { .saveViewerPreviewFile = isSaveViewerPreviewFileEveryCaseSaving(),
                  .previews = Previews::BeforeClose },
                !Application::isDoctorViewer(), {}, onClosed,
                [onSaveError]( const std::string& error )
                {
                    showSaveError( error );
                    if ( onSaveError )
                        onSaveError( error );
                } );
        },
        PluginsManager::getPluginsNotDisabledWhenClosingCase() );
}

void disablePluginsAndCloseCaseWithProgress( std::function<void()> onClosed, std::function<void()> beforeClose )
{
    PluginsManager::disableAllPlugins(
        [onClosed = std::move( onClosed ), beforeClose = std::move( beforeClose )]()
        {
            // no case to close - New Case asks with none open, or it was closed meanwhile: what follows goes at once
            if ( !DataModel::isCaseOpened() )
            {
                if ( onClosed )
                    onClosed();
                return;
            }
            if ( beforeClose )
                beforeClose();
            // what follows the close - the next case, the end of the application - waits for the server to be told:
            // a case opened meanwhile could lose its lock to the unlock of this one, an application ended keep it
            closeCaseWithProgress( !Application::isDoctorViewer(), {}, onClosed );
        },
        PluginsManager::getPluginsNotDisabledWhenClosingCase() );
}

void showSaveError( const std::string& error, std::function<void()> onClosed )
{
    MR::pushNotification( { .text = error, .type = MR::NotificationType::Error } );
    HelpersUI::ImGuiShowModalDialog( {
        .dialogType = HelpersUI::ModalDialogType::Error,
        .name = s_tr( "Save Case Error!" ),
        .texts = { error },
        .okYesCallback = onClosed,
        .cancelCallback = onClosed,
    } );
}

void saveAndCloseCaseWithProgress(
    const SaveCaseParams& params, const bool unlockAfterClose, const std::optional<CaseStatus> setCaseStatus,
    std::function<void()> onClosed, std::function<void( const std::string& error )> onSaveError,
    std::function<void()> beforeClose )
{
    // closed meanwhile - by the forced close, while a plugin's dialog held the Save: what follows the close goes on
    if ( !DataModel::isCaseOpened() )
    {
        if ( onClosed )
            onClosed();
        return;
    }

    // the single-threaded build - the viewers - never gets here: they neither save nor close a case
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Save case" ),
        [params, unlockAfterClose, setCaseStatus, onClosed = std::move( onClosed ),
         onSaveError = std::move( onSaveError ), beforeClose = std::move( beforeClose )]() -> std::function<void()>
        {
            ProgressBarStages stages;
            const auto mainThread = Threading::MainThread::viewer();
            // the save takes nearly all of the bar, the close its end
            if ( const auto saved =
                     saveCaseSync( params, stages.onStage(), MR::subprogress( stages.progress(), 0.f, .95f ) );
                 !saved )
            {
                return [onSaveError, error = saved.error()]()
                {
                    if ( onSaveError )
                        onSaveError( error );
                };
            }
            // heard as after a save of its own - autosave lets its copy go - and before the case goes; then what the
            // caller puts between the save and the close
            mainThread.runAndWait(
                [&beforeClose]()
                {
                    DataModel::Case::instance().setLastSavedTime( std::chrono::system_clock::now() );
                    DataModel::signal()( Event::Type::CaseSaved );
                    if ( beforeClose )
                        beforeClose();
                } );
            // a case half closed is not to be had: no Cancel from here on
            stages.onStage()( { .name = _t( "Close Case" ), .cancelable = false } );
            closeCaseSync( unlockAfterClose, setCaseStatus, mainThread );
            (void)MR::reportProgress( stages.progress(), 1.f );
            return onClosed;
        } );
}

void openCaseLocalWithProgress(
    const std::filesystem::path& path, std::function<void()> callbackSuccess,
    std::function<void( const std::string& )> callbackError, const bool sendCaseOpened )
{
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Load case" ),
        [path, callbackSuccess, callbackError, sendCaseOpened]() -> std::function<void()>
        {
            const auto opened = openCaseSync(
                path, DataModel::CaseFileType::Default, /*openCaseLocally=*/true, Threading::MainThread::viewer(),
                sendCaseOpened, MR::ProgressBar::callBackSetProgress );
            return [opened, callbackSuccess, callbackError]()
            {
                if ( opened )
                {
                    if ( callbackSuccess )
                        callbackSuccess();
                }
                else if ( callbackError )
                {
                    callbackError( opened.error() );
                }
            };
        } );
}

void openCaseFromServerWithProgress(
    const OpenCaseFromServerParams& params, std::shared_ptr<const CasePrefetch> prefetch,
    std::function<void( const std::string& )> callbackSuccess, std::function<void( const std::string& )> callbackError )
{
    const auto onDone = sCallBack( std::move( callbackSuccess ), std::move( callbackError ) );
    if ( Threading::isSingleThread() )
    {
        // the case file comes by fetch: a synchronous request for it would hold the browser for the whole download
        Logs::info( "Async open case file in single thread" );
        MR::ProgressBar::orderWithManualFinish(
            _tr( "Load case" ),
            [params, prefetch, onDone]()
            {
                // the dialog goes on until the file comes and the case is open
                const auto stages = sStagesAfterTask();
                const auto open = [onDone, stages]( const OpenCaseFromServerParams& withPrefetched )
                {
                    openCaseFromServerAsync(
                        withPrefetched, Threading::MainThread::viewer(),
                        [onDone, stages]( const MR::Expected<std::string>& opened )
                        {
                            stages.reset();
                            onDone( opened );
                            MR::ProgressBar::finish();
                        },
                        stages.onStage, stages.progress );
                };
                if ( !prefetch )
                {
                    open( params );
                    return;
                }
                sWaitForPrefetch( *prefetch, stages.onStage, stages.progress );
                prefetch->whenDone( [params, open]( const PrefetchedCase& prefetched )
                                    { open( sWithPrefetched( params, prefetched ) ); } );
            } );
        return;
    }

    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Load case" ),
        [params, prefetch, onDone]() -> std::function<void()>
        {
            ProgressBarStages stages;
            auto withPrefetched = params;
            if ( prefetch )
            {
                sWaitForPrefetch( *prefetch, stages.onStage(), stages.progress() );
                withPrefetched = sWithPrefetched( params, prefetch->wait() );
                // the stages end with this task, and the fetching has ended already
                prefetch->setProgressCallback( {} );
            }
            const auto fromServer = openCaseFromServerSync(
                withPrefetched, Threading::MainThread::viewer(), stages.onStage(), stages.progress() );
            const MR::Expected<std::string> opened =
                fromServer ? MR::Expected<std::string>( fromServer->warning ) : MR::unexpected( fromServer.error() );
            return [onDone, opened]()
            {
                onDone( opened );
            };
        } );
}

void openNewCaseFromScansOnServerWithProgress(
    const WebServices::CaseDataResult& caseInfo, const Utils::CaseType caseType,
    std::function<void( const std::string& )> callbackSuccess, std::function<void( const std::string& )> callbackError )
{
    const auto onDone = sCallBack( std::move( callbackSuccess ), std::move( callbackError ) );
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Initialize case" ),
        [caseInfo, caseType, onDone]() -> std::function<void()>
        {
            ProgressBarStages stages;
            const auto made = openNewCaseFromScansOnServerSync(
                caseInfo, caseType, Threading::MainThread::viewer(), stages.onStage(), stages.progress() );
            const MR::Expected<std::string> done =
                made ? MR::Expected<std::string>( std::string{} ) : MR::unexpected( made.error() );
            return [onDone, done]()
            {
                onDone( done );
            };
        } );
}

void savePreviewPatientWithProgress(
    const std::string& revisionUid,
    std::function<void( const WebServices::PatientService::UploadedPreview& )> callbackSuccess,
    std::function<void( const std::string& )> callbackError )
{
    const auto onDone = sCallBack( std::move( callbackSuccess ), std::move( callbackError ) );
    if ( Threading::isSingleThread() )
    {
        // the file goes up by callbacks: a synchronous upload would hold the browser for the whole of it
        MR::ProgressBar::orderWithManualFinish(
            _tr( "Save Patient Viewer File" ),
            [revisionUid, onDone]()
            {
                savePreviewPatientAsync(
                    revisionUid, {},
                    [onDone]( const MR::Expected<WebServices::PatientService::UploadedPreview>& saved )
                    {
                        onDone( saved );
                        MR::ProgressBar::finish();
                    },
                    MR::ProgressBar::callBackSetProgress );
            } );
        return;
    }

    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Save Patient Viewer File" ),
        [revisionUid, onDone]() -> std::function<void()>
        {
            const auto saved = savePreviewPatientSync( revisionUid, {}, MR::ProgressBar::callBackSetProgress );
            return [onDone, saved]()
            {
                onDone( saved );
            };
        } );
}

void exportRevisionWithProgress(
    const std::string& revisionUid, std::function<void()> callbackSuccess,
    std::function<void( const std::string& )> callbackError )
{
    if ( !DataModel::isCaseOpened() )
        return;

    const auto onDone = sCallBackVoid( std::move( callbackSuccess ), std::move( callbackError ) );
    if ( Threading::isSingleThread() )
    {
        // the file goes up by callbacks: a synchronous upload would hold the browser for the whole of it
        MR::ProgressBar::orderWithManualFinish(
            _tr( "Save setup" ),
            [revisionUid, onDone]()
            {
                // the dialog goes on until the upload ends
                const auto stages = sStagesAfterTask();
                exportRevisionAsync(
                    revisionUid,
                    [onDone, stages]( const MR::Expected<void>& exported )
                    {
                        stages.reset();
                        onDone( exported );
                        MR::ProgressBar::finish();
                    },
                    stages.onStage, stages.progress );
            } );
        return;
    }

    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Save setup" ),
        [revisionUid, onDone]() -> std::function<void()>
        {
            ProgressBarStages stages;
            const auto exported = exportRevisionSync( revisionUid, stages.onStage(), stages.progress() );
            return [onDone, exported]()
            {
                onDone( exported );
            };
        } );
}

void importRevisionWithProgress(
    const WebServices::CMSFileInfo& desc, std::function<void()> callbackSuccess,
    std::function<void( const std::string& )> callbackError )
{
    const auto onDone = sCallBackVoid( std::move( callbackSuccess ), std::move( callbackError ) );
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Import Revision" ),
        [desc, onDone]() -> std::function<void()>
        {
            const auto imported =
                importRevisionSync( desc, Threading::MainThread::viewer(), MR::ProgressBar::callBackSetProgress );
            return [onDone, imported]()
            {
                onDone( imported );
            };
        } );
}

void saveRevisionsSummaryWithProgress(
    std::function<void()> callbackSuccess, std::function<void( const std::string& )> callbackError )
{
    if ( !DataModel::isCaseOpened() )
        return;

    const auto onDone = sCallBackVoid( std::move( callbackSuccess ), std::move( callbackError ) );
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Save Revision Summary" ),
        [onDone]() -> std::function<void()>
        {
            // the upload runs to its end: no Cancel
            const auto saved = saveRevisionsSummarySync( MR::ProgressBar::simpleCallBackSetProgress );
            return [onDone, saved]()
            {
                onDone( saved );
            };
        } );
}

void approveRevisionWithProgress(
    const std::string& revisionName, const std::string& revisionUid, std::function<void()> callbackSuccess,
    std::function<void( const std::string& )> callbackError )
{
    if ( !DataModel::isCaseOpened() )
        return;

    sOrderRevisionStatus(
        [revisionName, revisionUid]( const MR::ProgressCallback& progress )
        { return approveRevisionSync( revisionName, revisionUid, progress ); },
        [revisionName, revisionUid]( OnRevisionStatusSaved onDone, const MR::ProgressCallback& progress )
        { approveRevisionAsync( revisionName, revisionUid, std::move( onDone ), progress ); },
        sCallBackVoid( std::move( callbackSuccess ), std::move( callbackError ) ) );
}

void rejectRevisionWithProgress(
    const std::string& revisionName, const std::string& revisionUid, const bool wasApproved, const std::string& comment,
    std::function<void()> callbackSuccess, std::function<void( const std::string& )> callbackError )
{
    if ( !DataModel::isCaseOpened() )
        return;

    sOrderRevisionStatus(
        [revisionName, revisionUid, wasApproved, comment]( const MR::ProgressCallback& progress )
        { return rejectRevisionSync( revisionName, revisionUid, wasApproved, comment, progress ); },
        [revisionName, revisionUid, wasApproved,
         comment]( OnRevisionStatusSaved onDone, const MR::ProgressCallback& progress )
        { rejectRevisionAsync( revisionName, revisionUid, wasApproved, comment, std::move( onDone ), progress ); },
        sCallBackVoid( std::move( callbackSuccess ), std::move( callbackError ) ) );
}

void getFilesByExtensionsWithProgress(
    const std::vector<std::string>& extensions, const std::filesystem::path& folder,
    std::function<void( const std::vector<WebServices::CMSFileDownloadResult>& )> callbackSuccess,
    std::function<void( const std::string& error )> callbackError, const bool ignoreLock,
    const std::function<bool( const WebServices::CMSFileInfo& )>& pickPredicate )
{
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Loading files from case" ),
        [extensions, folder, callbackSuccess = std::move( callbackSuccess ), callbackError = std::move( callbackError ),
         ignoreLock, pickPredicate]() -> std::function<void()>
        {
            const auto downloaded = getFilesByExtensionsSync(
                extensions, folder, ignoreLock, pickPredicate, MR::ProgressBar::callBackSetProgress );
            return [callbackSuccess, callbackError, downloaded]()
            {
                if ( downloaded )
                {
                    if ( callbackSuccess )
                        callbackSuccess( *downloaded );
                    return;
                }
                // the reason is translated: the log gets that it failed, the caller gets why
                if ( downloaded.error() != MR::stringOperationCanceled() )
                    Logs::error( "Loading files of the case by extensions failed" );
                if ( callbackError )
                    callbackError( downloaded.error() );
            };
        } );
}

void saveFilesToCaseWithProgress(
    const std::vector<SaveFileData>& filesData, std::function<void()> callbackSuccess,
    std::function<void( const std::string& error )> callbackError, const bool ignoreLock )
{
    if ( !Threading::isMainThread() )
        MLHelpers::fatalError( "saveFilesToCaseWithProgress() called off the main thread: use saveFilesToCaseSync()" );

    // the files are sent after this returns, when the caller may have removed them already - a report it wrote
    // into a temporary folder of its own; so they are taken over first, and sent from there
    const auto stagingFolder = std::make_shared<MR::UniqueTemporaryFolder>( MR::FolderCallback{} );
    const auto staged = stageFilesToFolder( *stagingFolder, filesData );
    const auto onDone = sCallBackVoid( std::move( callbackSuccess ), std::move( callbackError ) );
    if ( !staged )
    {
        Logs::error( "Files to save to the case could not be taken over into a temporary folder" );
        onDone( MR::unexpected( staged.error() ) );
        return;
    }

    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Saving files to case" ),
        [stagingFolder, stagedFiles = *staged, ignoreLock, onDone]() -> std::function<void()>
        {
            const auto saved = saveFilesToCaseSync( stagedFiles, ignoreLock, MR::ProgressBar::callBackSetProgress );
            // the staged files go with the folder once the dialog is done with them
            return [stagingFolder, onDone, saved]()
            {
                onDone( saved );
            };
        } );
}

void saveFileToCaseWithProgress(
    const std::filesystem::path& filePath, std::function<void()> callbackSuccess,
    std::function<void( const std::string& error )> callbackError, const bool ignoreLock )
{
    saveFilesToCaseWithProgress(
        { SaveFileData{ .path = filePath, .pathOnServer = PathUtils::pathToString( filePath.filename() ) } },
        std::move( callbackSuccess ), std::move( callbackError ), ignoreLock );
}

void mergeRevisionsWithProgress(
    const std::vector<WebServices::CMSFileInfo>& revisionsFiles, const bool lockRevision,
    const RevisionSummaryInfo& revisionsSummaryJson, const bool saveCaseAfterMerge, std::function<void()> callbackAfter,
    const CloneAfterOpen& cloneAfterOpen )
{
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Merging Setups" ),
        [revisionsFiles, lockRevision, revisionsSummaryJson, saveCaseAfterMerge, callbackAfter,
         cloneAfterOpen]() -> std::function<void()>
        {
            ProgressBarStages stages;
            mergeRevisionsSync(
                revisionsFiles, lockRevision, revisionsSummaryJson, /*downloadedAhead=*/{}, saveCaseAfterMerge,
                cloneAfterOpen, Threading::MainThread::viewer(), stages.onStage(), stages.progress() );
            return callbackAfter;
        } );
}

} // namespace CaseManagement
