#include "execute.h"

#include "Logs.h"
#include "PathUtils.h"

#include "MRMesh/MRStringConvert.h"

#include "json/value.h"

#ifndef _WIN32
#include <sys/wait.h>
#endif

#if !defined( _WIN32 ) && !defined( EMSCRIPTEN )
#include <spawn.h>
#include <unistd.h>

#if defined( __APPLE__ )
#include <crt_externs.h>
#define environ ( *_NSGetEnviron() ) // environ is not directly linkable in macOS bundles
#else
extern char** environ;
#endif
#endif

#ifdef EMSCRIPTEN
#include <emscripten.h>
#endif // EMSCRIPTEN

namespace Platform
{

namespace
{

#ifdef _WIN32
static WORD showFlag( bool background )
{
    return background ? SW_FORCEMINIMIZE : SW_SHOW;
}
void quoteArg( std::string& arg )
{
    std::string out = "\"";
    size_t backslashes = 0;
    for ( char c : arg )
    {
        if ( c == '\\' )
        {
            ++backslashes;
        }
        else if ( c == '"' )
        {
            out.append( backslashes * 2 + 1, '\\' ); // double the run, then escape the quote
            out.push_back( '"' );
            backslashes = 0;
        }
        else
        {
            out.append( backslashes, '\\' ); // backslashes not followed by a quote stay as-is
            out.push_back( c );
            backslashes = 0;
        }
    }
    out.append( backslashes * 2, '\\' ); // double trailing backslashes before the closing quote
    out.push_back( '"' );
    arg = std::move( out );
}
#endif
} // namespace

NativePlatformProcessHandle runProcess(
    [[maybe_unused]] const std::filesystem::path& path, [[maybe_unused]] std::vector<std::string> args,
    [[maybe_unused]] bool background )
{
    Json::Value logValue;
    logValue["filePath"] = PathUtils::pathToString( path );
    auto& argsJson = logValue["parameters"];
    std::for_each( args.cbegin(), args.cend(), [&argsJson]( const auto& element ) { argsJson.append( element ); } );
    Logs::info( "Process running {}", logValue.toStyledString() );
#ifdef _WIN32
    // From MSDN article on a `CreateProcess` function:
    // argv[0] should be the program itself. Use the UTF-8 path so the whole
    // command line stays UTF-8 until it is converted to UTF-16 in one shot.
    args.insert( args.begin(), PathUtils::pathToString( path ) );
    std::for_each( args.begin(), args.end(), &quoteArg );
    std::string argsCombined = std::accumulate(
        args.begin(), args.end(), std::string(),
        []( const std::string& acc, const std::string& arg ) { return acc.empty() ? arg : acc + " " + arg; } );

    std::wstring cmdLine = MR::utf8ToWide( argsCombined.c_str() ); // CreateProcessW may modify this buffer in place

    STARTUPINFOW startupInfo{ 0 };
    startupInfo.cb = sizeof( startupInfo );
    startupInfo.dwFlags = STARTF_USESHOWWINDOW;
    startupInfo.wShowWindow = showFlag( background );
    PROCESS_INFORMATION processInformation{};

    // lpApplicationName = nullptr -> CreateProcess takes the program from cmdLine's first token
    // and resolves it like the shell (cwd, system dirs, Windows dir, PATH), matching
    // posix_spawnp's PATH search. argv[0] is already quoted, so paths with spaces stay unambiguous.
    bool res = ::CreateProcessW(
        nullptr, cmdLine.data(), nullptr, nullptr, false, 0, nullptr, nullptr, &startupInfo, &processInformation );

    if ( !res )
    {
        Logs::error(
            "Unable to start application `{}` with arguments `{}`", PathUtils::pathToString( path ), argsCombined );
        return nullptr;
    }

    ::CloseHandle( processInformation.hThread ); // caller does not need the thread handle
    Logs::debug( "Started a new process with id {}", processInformation.dwProcessId );
    return processInformation.hProcess; // ownership passes to the caller
#elif !defined( EMSCRIPTEN )
    // Launch without a shell. Arguments are passed verbatim through argv,
    // so there is no shell metacharacter handling and no quoting needed.
    const std::string program = PathUtils::pathToString( path );

    // argv[0] is conventionally the program itself; the array must be NULL-terminated.
    std::vector<std::string> argvStorage;
    argvStorage.reserve( args.size() + 1 );
    argvStorage.push_back( program );
    for ( auto& a : args )
        argvStorage.push_back( std::move( a ) );

    std::vector<char*> argv;
    argv.reserve( argvStorage.size() + 1 );
    for ( auto& s : argvStorage )
        argv.push_back( s.data() ); // non-const data() is fine since C++17
    argv.push_back( nullptr );

    pid_t pid = 0;
    // posix_spawnp searches PATH when the program name has no slash (e.g. "xdg-open").
    const int rc = ::posix_spawnp( &pid, program.c_str(), nullptr, nullptr, argv.data(), environ );
    if ( rc != 0 )
    {
        Logs::error( "Unable to start application `{}`: error code {}", program, rc );
        return 0;
    }
    Logs::debug( "Started a new process with id {}", pid );
    return pid;
#else
    // Emscripten
    return 0;
#endif // _WIN32
}

std::future<void> runProcessAndWait(
    [[maybe_unused]] const std::filesystem::path& path, [[maybe_unused]] std::vector<std::string> args,
    [[maybe_unused]] bool background )
{
#ifdef _WIN32
    auto handle = runProcess( path, std::move( args ), background );
    return std::async(
        std::launch::async,
        [handle = std::move( handle )]
        {
            if ( handle )
            {
                ::WaitForSingleObject( handle, INFINITE );
                ::CloseHandle( handle ); // close what runProcess handed us
            }
        } );
#elif !defined( EMSCRIPTEN )
    const pid_t pid = runProcess( path, std::move( args ), background );
    return std::async(
        std::launch::async,
        [pid]
        {
            if ( pid > 0 ) // runProcess returns 0 on failure
                ::waitpid( pid, nullptr, 0 );
        } );
#else
    // Emscripten: no subprocesses, return an already-satisfied future.
    std::promise<void> done;
    done.set_value();
    return done.get_future();
#endif
}

// Opens given file in associated application
void openDocument( const std::filesystem::path& path )
{
#ifdef _WIN32
    HINSTANCE result = ShellExecuteW( nullptr, L"open", path.native().c_str(), nullptr, nullptr, showFlag( false ) );
    // "If the function succeeds, it returns a value greater than 32"
    if ( (INT_PTR)result <= 32 )
        Logs::error( "Error opening {}, error code {}", PathUtils::pathToString( path ), (int)(INT_PTR)result );
#elif !defined( EMSCRIPTEN )
#if defined( __APPLE__ )
    const char* opener = "open";
#else
    const char* opener = "xdg-open";
#endif
    runProcess( opener, { PathUtils::pathToString( path ) } ); // logs on failure internally
#endif // _WIN32
}

// Opens given URL in the default browser
void openLink( const std::string& url )
{
#ifdef _WIN32
    HINSTANCE result =
        ShellExecuteW( nullptr, L"open", MR::utf8ToWide( url.c_str() ).c_str(), nullptr, nullptr, SW_SHOWNORMAL );
    // "If the function succeeds, it returns a value greater than 32"
    if ( (INT_PTR)result <= 32 )
        Logs::error( "Error opening link {}, error code {}", url, (int)(INT_PTR)result );
#elif !defined( EMSCRIPTEN )
#if defined( __APPLE__ )
    const char* opener = "open";
#else
    const char* opener = "xdg-open";
#endif
    runProcess( opener, { url } ); // logs on failure internally
#else
    // Emscripten: delegate to JS (open_link() is defined on the JS side).
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdollar-in-identifier-extension"
    EM_ASM( open_link( UTF8ToString( $0 ) ), url.c_str() );
#pragma clang diagnostic pop
#endif // _WIN32
}

void openFolderInFileExplorer( const std::filesystem::path& path, [[maybe_unused]] bool background )
{
    // Non-throwing status() overload: on error it returns file_type::none and sets ec,
    // which also fails the directory check below, so we report and bail out either way.
    std::error_code ec;
    if ( std::filesystem::status( path, ec ).type() != std::filesystem::file_type::directory )
    {
        Logs::error( "Unable to open path in file explorer, not a directory: {}", PathUtils::pathToString( path ) );
        return;
    }
#ifdef _WIN32
    auto result = reinterpret_cast<std::uintptr_t>(
        ::ShellExecuteW( nullptr, L"explore", path.native().c_str(), nullptr, nullptr, showFlag( background ) ) );
    // "If the function succeeds, it returns a value greater than 32"
    if ( result <= 32 )
        Logs::error(
            "Cannot open a file explorer for {}, error code {}", PathUtils::pathToString( path ), (int)result );
#elif !defined( EMSCRIPTEN )
#if defined( __APPLE__ )
    const char* opener = "open";
#else
    const char* opener = "xdg-open";
#endif
    runProcess( opener, { PathUtils::pathToString( path ) } ); // logs on failure internally
#endif // _WIN32
}

} // namespace Platform
