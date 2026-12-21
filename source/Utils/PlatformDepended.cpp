#include "PlatformDepended.h"

#include "Logs.h"
#include "PathUtils.h"

#if defined( __EMSCRIPTEN__ ) && !defined( __EMSCRIPTEN_PTHREADS__ )
#include <emscripten.h>
#else
#include "MRPch/MRTBB.h"
#endif

#include "MRMesh/MRStringConvert.h"
#include "MRMesh/MRSystem.h"
#include "MRMesh/MRSystemPath.h"

// We undefined this in the PCH, need to redefine it here.
#define interface __STRUCT__

#ifdef _WIN32
#pragma warning( push )
#pragma warning( disable : 4005 )

#include <Windows.h>

#undef max
#undef min
#undef small
#undef interface

#pragma warning( pop )
#else
#include <unistd.h>
#include <dlfcn.h>
#endif

#include <assert.h>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <set>
#include <thread>

#if defined( __EMSCRIPTEN__ )
#include <emscripten/emscripten.h>
#endif

namespace Utils
{

namespace Platform
{

std::filesystem::path resourceDir()
{
#ifdef __APPLE__
    return MR::SystemPath::getResourcesDirectory();
#elif defined( EMSCRIPTEN )
    return {};
#else
    return exeDir();
#endif
}

std::filesystem::path userResourceDir()
{
#ifdef EMSCRIPTEN
    const auto resourceDir = u8"resource";
#else
    const auto resourceDir = MR::getUserConfigDir() / u8"resource";
#endif
    std::error_code ec;
    if ( !std::filesystem::is_directory( resourceDir, ec ) )
    {
        if ( !std::filesystem::create_directories( resourceDir, ec ) )
        {
            Logs::error( "Cannot create folder {}", PathUtils::pathToString( resourceDir ) );
            return {};
        }
    }
    return resourceDir;
}

std::filesystem::path exeDir()
{
    auto exeFolderSearchResult = MR::SystemPath::getExecutableDirectory();
    if ( exeFolderSearchResult )
        return exeFolderSearchResult.value();
    return "";
}

std::filesystem::path fontsDir()
{
#ifdef EMSCRIPTEN
    return MR::SystemPath::getResourcesDirectory();
#else
    return MR::SystemPath::getFontsDirectory();
#endif
}

namespace
{

std::vector<std::filesystem::path> sFontFolders( const FontSource source )
{
    std::vector<std::filesystem::path> folders;
    if ( source == FontSource::All )
        folders.push_back( userResourceDir() / u8"fonts" );
    folders.push_back( resourceDir() / u8"resource" / u8"fonts" );
    folders.push_back( fontsDir() );
    return folders;
}

} // namespace

std::filesystem::path findFontFile( const std::filesystem::path& fontName, const FontSource source )
{
    const auto fileName = fontName.filename();
    const auto ours = resourceDir() / u8"resource" / u8"fonts" / fileName;
    for ( const auto& folder : sFontFolders( source ) )
    {
        const auto candidate = folder / fileName;
        std::error_code ec;
        if ( std::filesystem::exists( candidate, ec ) )
            return candidate;
    }
    // none there: the error of whoever opens it names the folder the font belongs in
    return ours;
}

std::vector<std::string> listFontFiles( const FontSource source )
{
    std::set<std::string> names;
    for ( const auto& folder : sFontFolders( source ) )
    {
        std::error_code ec;
        for ( const auto& entry : std::filesystem::directory_iterator( folder, ec ) )
        {
            const auto ext = MR::toLower( PathUtils::pathToString( entry.path().extension() ) );
            if ( entry.is_regular_file( ec ) && ( ext == ".ttf" || ext == ".otf" || ext == ".ttc" ) )
                names.insert( PathUtils::pathToString( entry.path().filename() ) );
        }
    }
    return { names.begin(), names.end() };
}

void loadLibraries( const std::vector<std::string>& libraries )
{
    auto ll = []( const std::string& libraryName )
    {
#if defined( EMSCRIPTEN )
        (void)libraryName;
#elif defined( _WIN32 )
        std::filesystem::path pluginLib = exeDir() / libraryName;
        auto result = LoadLibraryW( pluginLib.wstring().c_str() );
        if ( !result )
        {
            auto error = GetLastError();
            Logs::error( "Load library {} error: {}", MR::utf8string( pluginLib ), error );
            assert( false );
        }
#else
        std::filesystem::path pluginLib = exeDir() / libraryName;
        auto result = dlopen( MR::utf8string( pluginLib ).c_str(), RTLD_NOW | RTLD_GLOBAL );
        if ( !result )
        {
            Logs::error( "Load library {} error: {}", MR::utf8string( pluginLib ), dlerror() );
            assert( false );
        }
#endif
    };

    for ( auto& library : libraries )
        ll( library );
}

std::filesystem::path getExecutableFilePath()
{
#ifndef __EMSCRIPTEN__
    // MeshLib's: no /proc on macOS, and never throws
    return MR::SystemPath::getExecutablePath().value_or( std::filesystem::path() );
#else
    return "/";
#endif
}

#ifdef EMSCRIPTEN

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdollar-in-identifier-extension"

std::function<void()> sCallbackAfterSyncronized;

extern "C"
{
EMSCRIPTEN_KEEPALIVE void syncronizedCallback()
{
    Logs::info( "App folders synchronized" );

    if ( sCallbackAfterSyncronized )
        sCallbackAfterSyncronized();
}
}
#endif

void mountFolder( const std::filesystem::path& folder, std::function<void()> callbackAfterSyncronized )
{
    // the application waits for the callback to consider itself initialized, so report even the cases
    // where there is nothing to synchronize
    if ( folder.empty() )
    {
        Logs::error( "Mount folder is empty, nothing to synchronize" );
        if ( callbackAfterSyncronized )
            callbackAfterSyncronized();
        return;
    }

#ifdef EMSCRIPTEN
    sCallbackAfterSyncronized = callbackAfterSyncronized;

    // clang-format off
    MAIN_THREAD_EM_ASM({
        try {
            FS.mount(IDBFS, {autoPersist: true}, UTF8ToString($0));
        } catch (err) {
            console.error("Error mounting filesystem:", err);
            Module.ccall("syncronizedCallback", null, [], []);
            return;
        }
        FS.syncfs(true, function(err) {
            if (err)
                console.error("Error syncing filesystem:", err);
            else
                console.log("Synchronized after mount!");
            // reported on a failure as well: the application would never finish initializing otherwise
            Module.ccall("syncronizedCallback", null, [], []);
        });
    }, PathUtils::pathToString( folder ).c_str() );
    // clang-format on
#else
    if ( callbackAfterSyncronized )
        callbackAfterSyncronized();
#endif
}

void unmountFolder( const std::filesystem::path& folder )
{
    if ( folder.empty() )
        return;

#ifdef EMSCRIPTEN
    MAIN_THREAD_EM_ASM( FS.unmount( UTF8ToString( $0 ) ), PathUtils::pathToString( folder ).c_str() );
#endif
}

std::string getLocalStorageItem( const char* key )
{
#ifdef EMSCRIPTEN
    // clang-format off
    char* value = static_cast<char*>( MAIN_THREAD_EM_ASM_PTR({
        var value = localStorage.getItem(UTF8ToString($0));
        return stringToNewUTF8(value === null ? "" : value);
    }, key ) );
    // clang-format on
    std::string item = value ? std::string( value ) : std::string{};
    free( value );
    return item;
#else
    (void)key;
    return {};
#endif
}

void removeLocalStorageItem( const char* key )
{
#ifdef EMSCRIPTEN
    MAIN_THREAD_EM_ASM( localStorage.removeItem( UTF8ToString( $0 ) ), key );
#else
    (void)key;
#endif
}

size_t combineHash( size_t h1, size_t h2 ) noexcept
{
#ifdef EMSCRIPTEN
    // 32-bit version for WebAssembly: avoids slow 64-bit ops
    constexpr uint32_t golden = 0x9e3779b9u; // 32-bit golden ratio constant
    return static_cast<uint32_t>( h1 ^ ( h2 + golden + ( h1 << 6 ) + ( h1 >> 2 ) ) );
#else
    // 64-bit version for native builds: better distribution for 64-bit hashes
    constexpr uint64_t golden = 0x9e3779b97f4a7c15ULL; // 64-bit golden ratio constant
    return h1 ^ ( h2 + golden + ( h1 << 6 ) + ( h1 >> 2 ) );
#endif
}

void syncFolder()
{
#ifdef EMSCRIPTEN
    // clang-format off
    MAIN_THREAD_EM_ASM({
        FS.syncfs(function(err) {
            if (err) {
                console.error("Error syncing filesystem:", err);
                return;
            }
            console.log("Synchronized!");
        });
    });
    // clang-format on
#endif
}

#ifdef EMSCRIPTEN
#pragma clang diagnostic pop
#endif

struct TaskLoop::Impl
{
#if defined( __EMSCRIPTEN__ ) && !defined( __EMSCRIPTEN_PTHREADS__ )
    struct TaskData
    {
        std::function<bool()> callback;
        bool cancelled = false;
        bool running = false;
        int repeatEveryMs = 0;
    };
    std::shared_ptr<TaskData> taskData;
    struct LoopState
    {
        std::shared_ptr<TaskData> taskData;
    };
    static void loop_tick( void* arg )
    {
        LoopState* state = static_cast<LoopState*>( arg );
        if ( state->taskData->cancelled || !state->taskData->callback() )
        {
            state->taskData->running = false;
            state->taskData->callback = nullptr;
            delete state;
            return;
        }
        emscripten_async_call( loop_tick, state, state->taskData->repeatEveryMs );
    }
#else
    tbb::task_group worker;
    std::atomic_bool stopSignal = false;
    std::atomic_bool runLastAndStop = false;
#endif
};

TaskLoop::TaskLoop() : impl_( std::make_unique<Impl>() )
{}

TaskLoop::~TaskLoop()
{
    stop();
}

void TaskLoop::start( std::function<bool()> callback, const int repeatEveryMs )
{
#if defined( EMSCRIPTEN ) && !defined( __EMSCRIPTEN_PTHREADS__ )
    // a stopped loop ends on its next tick, which may be far off: a new one starts at once, as stop() lets it on the
    // desktop, and the old tick finds its own data cancelled
    if ( impl_->taskData && impl_->taskData->running && !impl_->taskData->cancelled )
        return;

    Impl::LoopState* state = new Impl::LoopState();
    impl_->taskData = std::make_shared<Impl::TaskData>();
    impl_->taskData->callback = std::move( callback );
    impl_->taskData->cancelled = false;
    impl_->taskData->running = true;
    impl_->taskData->repeatEveryMs = repeatEveryMs;
    state->taskData = impl_->taskData;
    emscripten_async_call( Impl::loop_tick, state, 200 );
#else
    // reset before run, not inside task: stop() that comes before task begins must end it,
    // or wait() of stop() would run task itself and never return
    impl_->stopSignal = false;
    impl_->worker.run(
        [this, callback, repeatEveryMs]()
        {
            std::optional<std::chrono::time_point<std::chrono::system_clock>> timeLastCall;
            while ( true )
            {
                if ( impl_->runLastAndStop )
                {
                    callback();
                    return;
                }

                if ( impl_->stopSignal )
                    return;

                const auto now = std::chrono::system_clock::now();
                // run task first time and every repeatEveryMs
                if ( !timeLastCall ||
                     std::chrono::duration_cast<std::chrono::milliseconds>( now - *timeLastCall ).count() >=
                         repeatEveryMs )
                {
                    const auto isStopTask = !callback();
                    if ( isStopTask )
                        return;

                    timeLastCall = std::chrono::system_clock::now();
                }
                else if ( repeatEveryMs > 0 )
                {
                    std::this_thread::sleep_for( std::chrono::milliseconds( std::min( repeatEveryMs, 50 ) ) );
                }
            }
        } );
#endif
}

void TaskLoop::stop()
{
#if defined( __EMSCRIPTEN__ ) && !defined( __EMSCRIPTEN_PTHREADS__ )
    if ( impl_->taskData )
        impl_->taskData->cancelled = true;
#else
    impl_->stopSignal = true;
    impl_->worker.wait();
#endif
}

void TaskLoop::runLastAndStop()
{
#if defined( __EMSCRIPTEN__ ) && !defined( __EMSCRIPTEN_PTHREADS__ )
    if ( impl_->taskData )
    {
        impl_->taskData->cancelled = true;
        impl_->taskData->callback();
    }
#else
    impl_->runLastAndStop = true;
    impl_->worker.wait();
    impl_->stopSignal = true;
#endif
}

} // namespace Platform

} // namespace Utils
