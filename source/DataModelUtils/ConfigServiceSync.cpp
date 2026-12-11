#include "ConfigServiceSync.h"

#include "Application.h"
#include "ConfigServiceManager.h"
#include "LibrariesManager.h"
#include "TaskDownload.h"
#include "WebServices/ConfigurationService.h"
#include "WebServices/WebAuthorization.h"

#include "Settings/AppConfig.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"

namespace
{

// The account's config goes first: what the application behaves by. The rest are ordered by whoever registers them
constexpr int cConfigPriority = 106;
// What the service says about the files comes before any of them
constexpr int cInfoPriority = 107;
constexpr int cAttemptsAfterFail = 3;

// The cache of the files lives in the data folder: in wasm it is there only once IndexedDB is mounted, and the fetch
// waits for the folders. On the desktop it is there from the start, and the files are fetched as soon as the token
// comes - while the window is still being made: only applying them needs it, and that goes by the main thread
#ifdef __EMSCRIPTEN__
constexpr bool cFetchWaitsForFolders = true;
#else
constexpr bool cFetchWaitsForFolders = false;
#endif

// What the task of the info ends in: the answer about every file, in the order asked
struct ConfigurationsInfoResult : public TaskManager::ITaskResult
{
    std::vector<WebServices::ConfigService::ConfigurationAnswer> answers;
};

MR::Expected<std::shared_ptr<TaskManager::ITaskResult>> sConfigurationsInfoResult(
    const MR::Expected<std::vector<WebServices::ConfigService::ConfigurationAnswer>>& answers )
{
    if ( !answers )
        return MR::unexpected( answers.error() );
    auto result = std::make_shared<ConfigurationsInfoResult>();
    result->answers = *answers;
    return result;
}

// What the service says about all the files at once
class TaskConfigurationsInfo : public TaskManager::ITask
{
public:
    TaskConfigurationsInfo( std::vector<std::string> names, std::string token )
      : names_( std::move( names ) ), token_( std::move( token ) )
    {}

    virtual MR::Expected<std::shared_ptr<TaskManager::ITaskResult>> run() override
    {
        return sConfigurationsInfoResult(
            WebServices::ConfigService::getConfigurations(
                Application::name(), names_, Application::version(), token_ ) );
    }
    // Restarted from the panel of tasks, it would queue every file again, each applied twice: its failure has already
    // left the files to ask by themselves
    virtual bool restartable() const override { return false; }
    // wasm, both builds: the request comes back by a callback, no worker waits for it
    virtual bool runsAsync() const override
    {
#ifdef __EMSCRIPTEN__
        return true;
#else
        return false;
#endif
    }
    virtual void runAsync( OnRun onDone ) override
    {
        WebServices::ConfigService::getConfigurationsAsync(
            Application::name(), names_, Application::version(), token_,
            [onDone = std::move( onDone )](
                const MR::Expected<std::vector<WebServices::ConfigService::ConfigurationAnswer>>& answers )
            { onDone( sConfigurationsInfoResult( answers ) ); } );
    }
private:
    std::vector<std::string> names_;
    std::string token_;
};

} // namespace

ConfigServiceSync& ConfigServiceSync::instance()
{
    static auto* instance = new ConfigServiceSync;
    return *instance;
}

void ConfigServiceSync::registerFile( File file )
{
    std::scoped_lock lock( mutex_ );
    if ( started_ )
    {
        Logs::error( "Configuration file {} registered after the sync started: not fetched", file.name );
        return;
    }
    files_.push_back( std::move( file ) );
}

void ConfigServiceSync::setOnRequiredFailed( std::function<void( const std::string& error )> onFailed )
{
    std::scoped_lock lock( mutex_ );
    onRequiredFailed_ = std::move( onFailed );
}

void ConfigServiceSync::setMainThread( const Threading::MainThread& mainThread )
{
    std::scoped_lock lock( mutex_ );
    mainThread_ = mainThread;
}

void ConfigServiceSync::start()
{
    {
        std::scoped_lock lock( mutex_ );
        if ( connection_.connected() )
            return;
    }
    // before the token is listened for: one that comes at once finds the account's config among the files
    registerFile(
        { .name = WebServices::ConfigService::getConfigFileName(),
          .priority = cConfigPriority,
          .apply = []( const std::filesystem::path& path, const std::shared_ptr<MR::UniqueTemporaryFolder>& folder )
          {
              // file that does not parse throws out of AppConfig::load, and wasm catches nothing: ours stands,
              // and its copy leaves cache, so next start downloads it
              if ( const auto error = MLHelpers::GlobalConfig::jsonFileError( path ); !error.empty() )
              {
                  const auto name = WebServices::ConfigService::getConfigFileName();
                  Logs::error( "Web {} does not parse, not applied: {}", name, error );
                  Libraries::removeOtherCachedCopies( Application::folderConfiguration(), name, {} );
                  return false;
              }
              AppConfig::Files::setWebConfig( { path }, folder );
              AppConfig::load( true );
              DataModel::signal()( Event::Type::ConfigParamsChanged );
              return true;
          } } );
    std::scoped_lock lock( mutex_ );
    connection_ = DataModel::signal().connect( [this]( const Event& event ) { onEvent_( event ); } );
}

void ConfigServiceSync::onEvent_( const Event& event )
{
    if ( event.type() == Event::Type::AccessTokenReceived )
    {
        // may come on a worker, and again with every renewed token. Not under the lock of WebAuthorization - only the
        // patient viewer's setPublicToken sends it so, and it has no sync - so the fetch may ask for the token here
        bool launch = false;
        {
            std::scoped_lock lock( mutex_ );
            if ( tokenReceived_ )
                return;
            tokenReceived_ = true;
            launch = foldersSynchronized_ || !cFetchWaitsForFolders;
        }
        if ( launch )
            launch_();
    }
    else if ( event.type() == Event::Type::AppFolderSynchronized )
    {
        bool launch = false;
        {
            std::scoped_lock lock( mutex_ );
            if ( foldersSynchronized_ )
                return;
            foldersSynchronized_ = true;
            launch = tokenReceived_;
        }
        if ( !WebServices::isWebAuthorizationEnabled() || !WebServices::isWebConfigurationServiceEnabled() )
            Logs::info(
                "Configuration files are not fetched; webAuthorization: {}, WebConfigurationService: {}",
                WebServices::isWebAuthorizationEnabled(), WebServices::isWebConfigurationServiceEnabled() );
        if ( launch )
            launch_();
        // the folders are a part of the initialization, and may well be its last piece
        currentMainThread_().post( [this]() { initializeIfReady_(); } );
    }
}

void ConfigServiceSync::launch_()
{
    // once, from whichever event comes last - or from the token alone on the desktop
    const bool serviceOn = WebServices::isWebConfigurationServiceEnabled();
    std::vector<File> files;
    {
        std::scoped_lock lock( mutex_ );
        if ( started_ )
            return;
        started_ = true;
        launched_ = serviceOn;
        files = files_;
    }
    Logs::info( "Run synchronization with Config Server using cache" );
    ConfigServiceManager::loadDataFromServer();
    if ( !serviceOn )
    {
        // nothing to fetch: the folders may already be all the start waits for
        currentMainThread_().post( [this]() { initializeIfReady_(); } );
        return;
    }

    const auto folder = std::make_shared<MR::UniqueTemporaryFolder>();
    const auto token = WebServices::WebAuthorization::instance().getAccessToken();
    std::vector<std::string> names;
    names.reserve( files.size() );
    for ( const auto& file : files )
        names.push_back( file.name );

    auto info = std::make_shared<TaskConfigurationsInfo>( std::move( names ), token );
    info->name = "Configuration files info";
    info->priority = cInfoPriority;
    // not tried again: each file asked about by itself has attempts of its own, and asks at once
    info->countAttemptsAfterFail = 0;
    info->onFinished = [this, files, folder]( std::shared_ptr<TaskManager::ITaskResult> result )
    {
        // no answers, whatever came instead: each file asks by itself, and none is left unsettled
        const auto got = std::dynamic_pointer_cast<ConfigurationsInfoResult>( result );
        if ( !got )
            Logs::error( "Configuration files info brought no answers: the files are asked for one by one" );
        queueFiles_( files, folder, got ? std::optional( got->answers ) : std::nullopt );
    };
    // TaskManager logs the error itself; the files are asked about one by one then, each with its own attempts
    info->onErrorAfterAllAttempts = [this, files, folder]( const std::string& error )
    {
        Logs::warn( "Configuration files are asked for one by one: the bulk request failed: {}", error );
        queueFiles_( files, folder, std::nullopt );
    };
    TaskManager::instance().addTask( std::move( info ) );
}

void ConfigServiceSync::queueFiles_(
    const std::vector<File>& files, const std::shared_ptr<MR::UniqueTemporaryFolder>& folder,
    const std::optional<std::vector<WebServices::ConfigService::ConfigurationAnswer>>& answers )
{
    // taken now, not at the launch: a bulk request that failed on a token renewed meanwhile leaves the files the new
    // one
    const auto token = WebServices::WebAuthorization::instance().getAccessToken();
    std::vector<std::shared_ptr<TaskManager::ITask>> tasks;
    tasks.reserve( files.size() );
    for ( size_t i = 0; i < files.size(); ++i )
    {
        std::optional<WebServices::ConfigService::ConfigurationAnswer> answer;
        if ( answers )
        {
            // Not provided, or its copy in the cache: settled now, not by a task waiting for a place among the
            // downloads of a case, which come first. No request is sent for it
            const auto path = std::filesystem::path( *folder ) / files[i].name;
            if ( const auto outcome = WebServices::ConfigService::takeConfigurationFileWithoutDownload(
                     Application::name(), files[i].name, ( *answers )[i], path, Application::folderConfiguration() ) )
            {
                const bool taken = *outcome == WebServices::ConfigService::DownloadOutcome::TakenFromCache;
                currentMainThread_().post(
                    [this, file = files[i], folder, path = taken ? path : std::filesystem::path()]()
                    { applyAndSettle_( file, folder, path ); } );
                continue;
            }
            if ( ( *answers )[i] )
                answer = ( *answers )[i];
            else
                Logs::warn(
                    "Configuration '{}' failed in the bulk request, asked for by itself: {}", files[i].name,
                    ( *answers )[i].error() );
        }
        tasks.push_back( fileTask_( files[i], folder, std::move( answer ), token ) );
    }
    TaskManager::instance().addTasks( std::move( tasks ) );
}

std::shared_ptr<TaskManager::ITask> ConfigServiceSync::fileTask_(
    const File& file, const std::shared_ptr<MR::UniqueTemporaryFolder>& folder,
    std::optional<WebServices::ConfigService::ConfigurationAnswer> answer, const std::string& token )
{
    auto task = std::make_shared<TaskDownload>();
    task->name = "Download " + file.name;
    task->priority = file.priority;
    task->countAttemptsAfterFail = cAttemptsAfterFail;

    TaskDownload::DownloadData data;
    data.type = TaskDownload::FileForDownloadType::Config;
    data.folder = *folder;
    data.cacheFolder = Application::folderConfiguration();
    data.name = file.name;
    data.authToken = token;
    data.configAnswer = std::move( answer );
    task->setData( std::move( data ) );

    // The download finishes on a worker - on the main thread in the single threaded build, which has none; the folder
    // is held until the file has been applied, since the file lives in it
    task->onFinished = [this, file, folder]( std::shared_ptr<TaskManager::ITaskResult> result )
    {
        // no file, whatever came instead, is settled as one not sent: the start does not wait for it for ever
        const auto downloaded = std::dynamic_pointer_cast<TaskDownload::DownloadResult>( result );
        if ( !downloaded )
            Logs::error( "Configuration '{}' download brought no result", file.name );
        currentMainThread_().post(
            [this, file, folder, path = downloaded ? downloaded->filePath : std::filesystem::path()]()
            { applyAndSettle_( file, folder, path ); } );
    };
    // each failed attempt is logged by TaskManager itself; an optional file that never arrives still counts as settled,
    // or an account without a mark would never see the splash screen go
    task->onErrorAfterAllAttempts = [this, file]( const std::string& error )
    {
        const auto message = fmt::format( "{} download failed. Error: {}", file.name, error );
        if ( file.required )
        {
            std::function<void( const std::string& )> onFailed;
            {
                std::scoped_lock lock( mutex_ );
                onFailed = onRequiredFailed_;
            }
            // whoever is told logs it
            if ( onFailed )
                onFailed( message );
            else
                Logs::error( "{}", message );
            return;
        }
        Logs::warn( "{}", message );
        currentMainThread_().post( [this, file]() { settle_( file ); } );
    };
    return task;
}

void ConfigServiceSync::applyAndSettle_(
    const File& file, const std::shared_ptr<MR::UniqueTemporaryFolder>& folder, const std::filesystem::path& path )
{
    // an empty path is the service saying this account has no such file; ours stands
    if ( !path.empty() && file.apply && file.apply( path, folder ) )
        Logs::info( "Web {} applied: {}", file.name, PathUtils::pathToString( path ) );
    settle_( file );
}

void ConfigServiceSync::settle_( const File& file )
{
    {
        // a failed task restarted from the panel of tasks settles its file once more: counted once
        std::scoped_lock lock( mutex_ );
        if ( !settledFiles_.insert( file.name ).second )
            return;
    }
    if ( file.settled )
        file.settled();
    initializeIfReady_();
}

void ConfigServiceSync::initializeIfReady_()
{
    {
        std::scoped_lock lock( mutex_ );
        if ( initialized_ || !foldersSynchronized_ )
            return;
        // Once started, what it decided stands: the account's config it applies may turn the service off, and the
        // files already on their way are still waited for. Not started yet - no token - the configuration says whether
        // anything is to come; the account's own is not in it yet. With the service off the folders are all
        if ( started_ ? launched_ && settledFiles_.size() < files_.size()
                      : WebServices::isWebAuthorizationEnabled() && WebServices::isWebConfigurationServiceEnabled() )
            return;
        initialized_ = true;
    }
    // already on the main thread: every caller is posted there
    Application::markInitialized();
}

Threading::MainThread ConfigServiceSync::currentMainThread_()
{
    std::scoped_lock lock( mutex_ );
    return mainThread_;
}
