#include "TaskDownload.h"

#include "Application.h"
#include "CaseManagement.h"
#include "WebServices/CMSCommunication.h"
#include "WebServices/ConfigurationService.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"

namespace
{

// What a file of the Config Service ends in, for run and runAsync alike
struct ConfigFileOutcome
{
    std::string error;
    // the Config Service has no such file for this account, which is neither a file nor a failure
    bool notProvided = false;
};

ConfigFileOutcome sConfigFileOutcome(
    TaskDownload::DownloadResult& result, const std::filesystem::path& path,
    const MR::Expected<WebServices::ConfigService::DownloadOutcome>& outcome )
{
    if ( !outcome )
        return { .error = outcome.error() };
    if ( *outcome == WebServices::ConfigService::DownloadOutcome::NotProvided )
        return { .notProvided = true };
    result.filePath = path;
    return {};
}

} // namespace

MR::Expected<std::shared_ptr<TaskManager::ITaskResult>> TaskDownload::run()
{
    const auto result = makeResult_();
    const auto folder = folder_( *result );
    std::string error;

    if ( data_.type == FileForDownloadType::Case ) // download from CMS
    {
        const auto resDownload = CaseManagement::getFileFromCaseOnServerSync(
            data_.caseCloudId, folder, data_.name, false, getDownloadProgressCallback_( data_.name ) );
        if ( resDownload )
            result->filePath = resDownload.value().path;
        else
            error = resDownload.error();
    }
    else if ( data_.type == FileForDownloadType::Config ) // download from Config Service
    {
        const auto path = folder / data_.name;
        const auto outcome = sConfigFileOutcome(
            *result, path,
            data_.configAnswer ? WebServices::ConfigService::downloadConfigurationFile(
                                     Application::name(), data_.name, *data_.configAnswer, path, data_.cacheFolder, {},
                                     getDownloadProgressCallback_( data_.name ) )
                               : WebServices::ConfigService::downloadConfigurationFile(
                                     Application::name(), data_.name, Application::version(), path, data_.authToken,
                                     data_.cacheFolder, {}, getDownloadProgressCallback_( data_.name ) ) );
        // the answer given may be what failed - an url expired, a file not as its checksum: the next attempt asks again
        if ( !outcome.error.empty() )
            data_.configAnswer.reset();
        return finish_( result, outcome.error, outcome.notProvided );
    }
    else // download from application S3 bucket
    {
        const auto resDownload = WebServices::downloadFile(
            data_.url, folder / data_.name, data_.authToken, getDownloadProgressCallback_( data_.name ) );
        if ( resDownload )
            result->filePath = folder / data_.name;
        else
            error = resDownload.error();
    }
    return finish_( result, error, false );
}

bool TaskDownload::runsAsync() const
{
#ifdef __EMSCRIPTEN__
    // wasm fetches a file asynchronously whatever the thread: no worker of the multithreaded build waits for it either,
    // and one keeps several in work
    return true;
#else
    return false;
#endif
}

void TaskDownload::runAsync( OnRun onDone )
{
    // the task outlives its callbacks: the manager holds it in onDone
    const auto result = makeResult_();
    const auto folder = folder_( *result );
    if ( data_.type == FileForDownloadType::Case )
    {
        // the server names the file of a case: it is told the folder only
        CaseManagement::getFileFromCaseOnServerAsync(
            data_.caseCloudId, folder, data_.name,
            [this, result, onDone = std::move( onDone )](
                const std::optional<WebServices::CMSFileDownloadResult>& downloaded, const std::string& error )
            {
                if ( downloaded )
                    result->filePath = downloaded->path;
                onDone( finish_( result, error, false ) );
            },
            false, getDownloadProgressCallback_( data_.name ) );
        return;
    }
    const auto path = folder / data_.name;
    if ( data_.type == FileForDownloadType::Config )
    {
        auto onOutcome = [this, result, path, onDone = std::move( onDone )](
                             const MR::Expected<WebServices::ConfigService::DownloadOutcome>& outcome )
        {
            const auto fileOutcome = sConfigFileOutcome( *result, path, outcome );
            // the answer given may be what failed - an url expired, a file not as its checksum: the next attempt asks
            // again
            if ( !fileOutcome.error.empty() )
                data_.configAnswer.reset();
            onDone( finish_( result, fileOutcome.error, fileOutcome.notProvided ) );
        };
        if ( data_.configAnswer )
            WebServices::ConfigService::downloadConfigurationFileAsync(
                Application::name(), data_.name, *data_.configAnswer, path, data_.cacheFolder, {},
                std::move( onOutcome ), getDownloadProgressCallback_( data_.name ) );
        else
            WebServices::ConfigService::downloadConfigurationFileAsync(
                Application::name(), data_.name, Application::version(), path, data_.authToken, data_.cacheFolder, {},
                std::move( onOutcome ), getDownloadProgressCallback_( data_.name ) );
        return;
    }

    WebServices::downloadFile(
        { .url = data_.url,
          .filePath = path,
          .async = true,
          .postCollback =
              [this, result,
               onDone = std::move( onDone )]( const std::filesystem::path& filePath, const std::string& error )
          {
              result->filePath = filePath;
              onDone( finish_( result, error, false ) );
          },
          .token = data_.authToken,
          .progressCb = getDownloadProgressCallback_( data_.name ) } );
}

std::shared_ptr<TaskDownload::DownloadResult> TaskDownload::makeResult_() const
{
    auto result = std::make_shared<DownloadResult>();
    if ( data_.folder.empty() )
        result->tmpFolder = std::make_unique<MR::UniqueTemporaryFolder>();
    return result;
}

std::filesystem::path TaskDownload::folder_( const DownloadResult& result ) const
{
    return result.tmpFolder ? std::filesystem::path( *result.tmpFolder ) : data_.folder;
}

MR::Expected<std::shared_ptr<TaskManager::ITaskResult>> TaskDownload::finish_(
    const std::shared_ptr<DownloadResult>& result, const std::string& error, const bool notProvided ) const
{
    if ( stopSignal_ )
        return MR::unexpected( MR::stringOperationCanceled() );
    if ( result->filePath.empty() && !notProvided )
        return MR::unexpected( error );
    return result;
}

MR::ProgressCallback TaskDownload::getDownloadProgressCallback_( const std::string& fileName )
{
    auto lastPercent = std::make_shared<int>( -1 );
    return [fileName, lastPercent, this]( float progress )
    {
        if ( stopSignal_ )
            return false;

        int percent = static_cast<int>( progress * 100.0f );
        if ( percent > *lastPercent )
        {
            *lastPercent = percent;
            Logs::info( "Downloading \"{}\" - {}%", fileName, percent );
        }
        return true;
    };
}
