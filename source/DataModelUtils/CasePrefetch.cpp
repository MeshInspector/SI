#include "CasePrefetch.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"

namespace
{

// above the files of the configuration (ConfigServiceSync, 101-107): the case is what the doctor waits for, its file
// first
constexpr int cCaseFilePriority = 300;
constexpr int cRevisionsPriority = 200;

using Downloads = std::vector<MR::Expected<WebServices::CMSFileDownloadResult>>;

// What the tasks brought, as the opening takes it
CaseManagement::PrefetchedCase sPrefetched(
    const MR::Expected<CaseManagement::DownloadedCaseFile>& file,
    const std::optional<MR::Expected<CaseManagement::PrefetchedRevisions>>& revisions )
{
    CaseManagement::PrefetchedCase prefetched;
    if ( file )
        prefetched.file = *file;
    else
        prefetched.fileError = file.error();
    if ( revisions && *revisions )
        prefetched.revisions = **revisions;
    else if ( revisions )
        Logs::warn( "Revisions are not prefetched: {}", revisions->error() );
    return prefetched;
}

// @p onDone once every task of @p tasks has ended, with what each brought: one after another, as they are all running
void sWhenDownloaded(
    std::vector<std::shared_ptr<TaskDownloadByUrl>> tasks, Downloads downloads,
    std::function<void( const Downloads& downloads )> onDone )
{
    if ( downloads.size() == tasks.size() )
    {
        onDone( downloads );
        return;
    }
    const auto next = tasks[downloads.size()];
    next->whenDone(
        [tasks = std::move( tasks ), downloads = std::move( downloads ),
         onDone = std::move( onDone )]( const TaskDownloadByUrl::Outcome& download ) mutable
        {
            downloads.push_back( download );
            sWhenDownloaded( std::move( tasks ), std::move( downloads ), std::move( onDone ) );
        } );
}

} // namespace

TaskDownloadCaseFile::TaskDownloadCaseFile( std::string cloudId, const bool previewFile, const bool ignoreLock )
  : cloudId_( std::move( cloudId ) ), previewFile_( previewFile ), ignoreLock_( ignoreLock )
{
    name = fmt::format( "Case file {}", cloudId_ );
    priority = cCaseFilePriority;
}

MR::Expected<std::shared_ptr<TaskManager::ITaskResult>> TaskDownloadCaseFile::run()
{
    return finish_(
        CaseManagement::downloadCaseFileFromServerSync( cloudId_, previewFile_, ignoreLock_, progressCallback_() ) );
}

void TaskDownloadCaseFile::runAsync( OnRun onDone )
{
    // the task outlives its callbacks: the manager holds it in onDone
    CaseManagement::downloadCaseFileFromServerAsync(
        cloudId_, previewFile_, ignoreLock_, [this, onDone = std::move( onDone )]( const Outcome& file )
        { onDone( finish_( file ) ); }, progressCallback_() );
}

TaskDownloadByUrl::TaskDownloadByUrl( WebServices::S3FileDataResult url, const std::filesystem::path& folder )
  : url_( std::move( url ) )
{
    name = fmt::format( "Download {}", url_.filePath );
    priority = cRevisionsPriority;
    result_ = WebServices::downloadResultOf( folder, url_ );
}

MR::Expected<std::shared_ptr<TaskManager::ITaskResult>> TaskDownloadByUrl::run()
{
    if ( const auto downloaded = WebServices::downloadFile( url_.url, result_.path, {}, progressCallback_() );
         !downloaded )
        return finish_( MR::unexpected( downloaded.error() ) );
    return finish_( result_ );
}

void TaskDownloadByUrl::runAsync( OnRun onDone )
{
    // the task outlives its callbacks: the manager holds it in onDone
    WebServices::DownloadParams params;
    params.url = url_.url;
    params.filePath = result_.path;
    params.async = true;
    params.progressCb = progressCallback_();
    params.postCollback = [this, onDone = std::move( onDone )]( const std::filesystem::path&, const std::string& error )
    {
        if ( !error.empty() )
        {
            onDone( finish_( MR::unexpected( error ) ) );
            return;
        }
        onDone( finish_( result_ ) );
    };
    WebServices::downloadFile( params );
}

TaskListRevisions::TaskListRevisions( std::string cloudId, const bool ignoreLock )
  : cloudId_( std::move( cloudId ) ), ignoreLock_( ignoreLock )
{
    name = fmt::format( "Revisions of case {}", cloudId_ );
    priority = cRevisionsPriority;
}

MR::Expected<std::shared_ptr<TaskManager::ITaskResult>> TaskListRevisions::run()
{
    return finish_( queueDownloads_( CaseManagement::listRevisionsToFetchSync( cloudId_, ignoreLock_ ) ) );
}

void TaskListRevisions::runAsync( OnRun onDone )
{
    // the task outlives its callbacks: the manager holds it in onDone
    CaseManagement::listRevisionsToFetchAsync(
        cloudId_, ignoreLock_,
        [this, onDone = std::move( onDone )]( const MR::Expected<CaseManagement::RevisionsToFetch>& list )
        { onDone( finish_( queueDownloads_( list ) ) ); } );
}

TaskListRevisions::Outcome TaskListRevisions::queueDownloads_(
    const MR::Expected<CaseManagement::RevisionsToFetch>& list ) const
{
    if ( !list )
        return MR::unexpected( list.error() );
    // stopped meanwhile: nobody waits for the files
    if ( isCanceled() )
        return MR::unexpected( MR::stringOperationCanceled() );
    RevisionsBeingFetched fetching{ .list = *list, .folder = std::make_shared<MR::UniqueTemporaryFolder>() };
    std::vector<std::shared_ptr<TaskManager::ITask>> tasks;
    for ( const auto& url : list->urls )
    {
        auto task = std::make_shared<TaskDownloadByUrl>( url, *fetching.folder );
        fetching.downloads.push_back( task );
        tasks.push_back( std::move( task ) );
    }
    if ( !tasks.empty() )
        TaskManager::instance().addTasks( std::move( tasks ) );
    return fetching;
}

std::shared_ptr<CasePrefetch> CasePrefetch::start(
    const std::string& cloudId, const bool previewFile, const bool ignoreLock, const bool withRevisions )
{
    std::shared_ptr<CasePrefetch> prefetch( new CasePrefetch );
    prefetch->cloudId_ = cloudId;
    prefetch->file_ = std::make_shared<TaskDownloadCaseFile>( cloudId, previewFile, ignoreLock );
    std::vector<std::shared_ptr<TaskManager::ITask>> tasks{ prefetch->file_ };
    if ( withRevisions )
    {
        // as the merge downloads them: the revisions are read whoever holds the lock
        prefetch->revisions_ = std::make_shared<TaskListRevisions>( cloudId, /*ignoreLock=*/true );
        tasks.push_back( prefetch->revisions_ );
    }
    TaskManager::instance().addTasks( std::move( tasks ) );
    return prefetch;
}

void CasePrefetch::whenDone( CaseManagement::OnCasePrefetched onDone ) const
{
    file_->whenDone(
        [self = shared_from_this(), onDone = std::move( onDone )]( const TaskDownloadCaseFile::Outcome& file )
        {
            const auto& revisions = self->revisions_;
            // without the file nothing opens: the revisions are not waited for
            if ( !file )
                self->stop();
            if ( !revisions || !file )
            {
                onDone( sPrefetched( file, {} ) );
                return;
            }
            revisions->whenDone(
                [file, onDone]( const TaskListRevisions::Outcome& fetching )
                {
                    if ( !fetching )
                    {
                        onDone( sPrefetched( file, MR::unexpected( fetching.error() ) ) );
                        return;
                    }
                    sWhenDownloaded(
                        fetching->downloads, {},
                        [file, onDone, fetching = *fetching]( const Downloads& downloads )
                        {
                            onDone( sPrefetched(
                                file,
                                CaseManagement::prefetchedRevisions( fetching.list, fetching.folder, downloads ) ) );
                        } );
                } );
        } );
}

CaseManagement::PrefetchedCase CasePrefetch::wait() const
{
    // canceled while it waited in the queue: the stopped task would be waited for till a place frees for it
    const auto file = file_->isCanceled()
        ? TaskDownloadCaseFile::Outcome( MR::unexpected( MR::stringOperationCanceled() ) )
        : file_->wait();
    // a Cancel of the progress of the file is the user's: the rest is not waited for
    if ( file_->isCanceled() )
    {
        stop();
        CaseManagement::PrefetchedCase canceled;
        canceled.canceled = true;
        return canceled;
    }
    // without the file nothing opens: the revisions are not waited for
    if ( !file )
        stop();
    if ( !revisions_ || !file )
        return sPrefetched( file, {} );
    const auto fetching = revisions_->wait();
    if ( !fetching )
        return sPrefetched( file, MR::unexpected( fetching.error() ) );
    Downloads downloads;
    for ( const auto& download : fetching->downloads )
        downloads.push_back( download->wait() );
    return sPrefetched( file, CaseManagement::prefetchedRevisions( fetching->list, fetching->folder, downloads ) );
}

void CasePrefetch::waitFile() const
{
    (void)file_->wait();
}

void CasePrefetch::stop() const
{
    file_->stop();
    if ( !revisions_ )
        return;
    revisions_->stop();
    // the files are queued once the list has come
    if ( const auto fetching = revisions_->outcomeIfDone(); fetching && *fetching )
    {
        for ( const auto& download : ( *fetching )->downloads )
            download->stop();
    }
}

void CasePrefetch::setProgressCallback( MR::ProgressCallback progressCb ) const
{
    file_->setProgressCallback( std::move( progressCb ) );
}
