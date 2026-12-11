#pragma once
#include "exports.h"

#include "MainThread.h"
#include "TaskManager.h"
#include "WebServices/ConfigurationService.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <vector>

class Event;

namespace MR
{
class UniqueTemporaryFolder;
}

// The files of the account's configuration, fetched from the Configuration Service at the start: one request asks
// about all the files registered, each is then taken from the cache or downloaded by a task of TaskManager and applied
// on the main thread. Once every one is settled and the folders are synchronized, the application is initialized
// (Application::markInitialized). The account's config itself (AppConfigDiff.json) is registered by start; whoever
// draws registers the look - the theme, the icons, the styles, the marks
class ConfigServiceSync
{
public:
    struct File
    {
        std::string name;
        int priority = 0; // among the downloads of TaskManager, the highest first
        // never got at all: the start fails (setOnRequiredFailed); an optional one not got leaves ours as it is
        bool required = true;
        // Main thread, with the file on disk while the call lasts in @p folder, which whoever keeps the file holds. Not
        // called when the account has no such file. False: the file was not applied, and ours stands
        std::function<bool(
            const std::filesystem::path& path, const std::shared_ptr<MR::UniqueTemporaryFolder>& folder )>
            apply;
        // Main thread, once the file is settled: applied, not provided, or an optional one given up on
        std::function<void()> settled;
    };

    // Never destroyed: the slot of DataModel's signal points at it, and DataModel's statics may outlive ours
    DATAMODELUTILS_API static ConfigServiceSync& instance();

    // Before start: what is fetched besides the account's config
    DATAMODELUTILS_API void registerFile( File file );
    // What a required file that never came is told by: @p onFailed gets the English message
    DATAMODELUTILS_API void setOnRequiredFailed( std::function<void( const std::string& error )> onFailed );
    // Where the files are applied and the application initialized: the loop of the viewer unless handed another, as
    // the setup hands it to TaskManager and the others before the sign-in
    DATAMODELUTILS_API void setMainThread( const Threading::MainThread& mainThread );
    // Registers the account's config and listens for the token and for the synchronized folders, which open the sync.
    // Once, by the setup, before the sign-in starts; the files of others are registered before it. With the web
    // authorization or the Configuration Service off, nothing is fetched, and the application is initialized as soon
    // as the folders are synchronized
    DATAMODELUTILS_API void start();
private:
    ConfigServiceSync() = default;

    void onEvent_( const Event& event );
    // After the token - and in wasm the synchronized folders: the manifest, and with the service on one request about
    // all the files, then a task for each
    void launch_();
    // The tasks of all the files, each with its answer of the bulk request; without @p answers each asks by itself
    void queueFiles_(
        const std::vector<File>& files, const std::shared_ptr<MR::UniqueTemporaryFolder>& folder,
        const std::optional<std::vector<WebServices::ConfigService::ConfigurationAnswer>>& answers );
    // The task of one file. With @p answer, what the service already said about it is taken; without it - the bulk
    // request failed, or failed on this file - the file is asked about by itself, with its own attempts
    std::shared_ptr<TaskManager::ITask> fileTask_(
        const File& file, const std::shared_ptr<MR::UniqueTemporaryFolder>& folder,
        std::optional<WebServices::ConfigService::ConfigurationAnswer> answer, const std::string& token );
    // Main thread: the file at @p path applied - none when it is empty, the account having no such file - and settled
    void applyAndSettle_(
        const File& file, const std::shared_ptr<MR::UniqueTemporaryFolder>& folder, const std::filesystem::path& path );
    // Main thread: the file is settled, whatever came of it
    void settle_( const File& file );
    // Main thread. All the files settled and the folders synchronized: the start is over
    void initializeIfReady_();
    Threading::MainThread currentMainThread_();

    std::mutex mutex_;
    std::vector<File> files_;
    std::function<void( const std::string& )> onRequiredFailed_;
    bool tokenReceived_ = false;
    bool foldersSynchronized_ = false;
    bool started_ = false; // the manifest asked for, and the files if the service is on
    bool launched_ = false; // the files of the service are being fetched
    std::set<std::string> settledFiles_; // by name: a file settled again, by a task restarted, is not counted twice
    bool initialized_ = false;
    // where the files are applied; the loop of the viewer unless the setup hands another
    Threading::MainThread mainThread_ = Threading::MainThread::viewer();
    boost::signals2::connection connection_; // never disconnected: the instance is never destroyed
};
