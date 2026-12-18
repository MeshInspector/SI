#if defined( _WIN32 ) && !defined( VIEWER_ONLY )

#include "ProcessDeepLinkWin.h"

#include "../CaseManagementOpenRequest.h"
#include "AuthTokenFile.h"
#include "SharedMemory.h"
#include "SignInLink.h"

#include "Utils/FileIO.h"

#include "MRMesh/MRConfig.h"
#include "MRMesh/MRStringConvert.h"
#include "MRMesh/MRSystem.h"

#include <windows.h>
// CommandLineToArgvW: after windows.h, which it needs and which WIN32_LEAN_AND_MEAN leaves it out of; the condition
// keeps the include sorter from putting it first
#ifdef _WIN32
#include <shellapi.h>
#endif

#include <mutex>

namespace
{

constexpr auto caseCommandFile = "deep_link_command.json";
// a command nobody took in this long answers a click nobody waits for any more
constexpr std::int64_t caseCommandLifetimeSec = 5 * 60;

// Held for the life of a process that takes case links; its name tells a link started later that one runs
HANDLE caseLinksTarget_ = nullptr;
// shared memory the application named, in every interactive run: all of them hear a token handed over, and mark
// their open case by it; only the one holding caseLinksTarget_ takes a case command
std::string caseLinksSharedMemoryName_;

// what a window started for a link carries besides it: it opens the case itself instead of handing the link over
constexpr auto newWindowFlag = "-new-window";

std::wstring sCaseLinksTargetName( const std::string& sharedMemoryName )
{
    return MR::utf8ToWide( ( "Local\\" + sharedMemoryName + ".case-links" ).c_str() );
}

// Another process takes case links already: true. Otherwise this one becomes the one that does. A single
// CreateMutexW checks and claims at once, so of two links started together exactly one process goes on
bool sCaseLinksTakenElsewhere( const std::string& sharedMemoryName )
{
    if ( caseLinksTarget_ )
        return false;
    const HANDLE target = CreateMutexW( nullptr, FALSE, sCaseLinksTargetName( sharedMemoryName ).c_str() );
    if ( GetLastError() == ERROR_ALREADY_EXISTS )
    {
        CloseHandle( target );
        return true;
    }
    caseLinksTarget_ = target;
    caseLinksSharedMemoryName_ = sharedMemoryName;
    return false;
}

// The case this process opens or has open, under a name made of its code, holding the window: a link to it started
// later brings that window forward instead of handing the case over. Taken on a worker at CasePreload, let go on
// the main thread, hence the mutex
std::mutex openCaseMarkMutex_;
HANDLE openCaseMark_ = nullptr;
std::string openCaseMarkCode_;

// One argument of a command line, quoted as CommandLineToArgvW reads it back: a backslash before a quote or at the
// end is doubled, so a link ending in one does not swallow the quote
std::wstring sQuotedArg( const std::wstring& arg )
{
    if ( !arg.empty() && arg.find_first_of( L" \t\n\v\"" ) == std::wstring::npos )
        return arg;
    std::wstring quoted = L"\"";
    for ( auto it = arg.begin();; ++it )
    {
        size_t backslashes = 0;
        while ( it != arg.end() && *it == L'\\' )
        {
            ++it;
            ++backslashes;
        }
        if ( it == arg.end() )
        {
            quoted.append( backslashes * 2, L'\\' );
            break;
        }
        if ( *it == L'"' )
            quoted.append( backslashes * 2 + 1, L'\\' );
        else
            quoted.append( backslashes, L'\\' );
        quoted.push_back( *it );
    }
    quoted.push_back( L'"' );
    return quoted;
}

// Arguments of this process a window started for a link must not repeat: what does a thing once (-resetConfig), what
// takes a port or a file of its own (-mcpPort, -mcpDumpFile), the console of this run (-console)
constexpr std::string_view cOwnOnlyFlags[] = { "-resetConfig", "-console" };
constexpr std::string_view cOwnOnlyFlagsWithValue[] = { "-mcpPort", "-mcpDumpFile" };

// The arguments this process was started with, quoted again, without what asked it for a case (-url, -caseCode, …,
// -new-window) and what is its own alone: a window started for another link runs as this one does - its
// environment, its configuration
std::wstring sOwnArgsWithoutCase()
{
    int argc = 0;
    LPWSTR* const argv = CommandLineToArgvW( GetCommandLineW(), &argc );
    if ( !argv )
        return {};
    std::wstring args;
    for ( int i = 1; i < argc; ++i )
    {
        const std::wstring arg( argv[i] );
        const auto flag = MR::wideToUtf8( arg.c_str() );
        if ( flag == newWindowFlag || std::ranges::find( cOwnOnlyFlags, flag ) != std::end( cOwnOnlyFlags ) )
            continue;
        if ( CaseManagement::isOpenCaseArg( flag ) ||
             std::ranges::find( cOwnOnlyFlagsWithValue, flag ) != std::end( cOwnOnlyFlagsWithValue ) )
        {
            ++i; // its value goes with it
            continue;
        }
        args += L" " + sQuotedArg( arg );
    }
    LocalFree( argv );
    return args;
}

// A window started for a link, while it comes up: its case is marked only from its CasePreload on, after the start,
// the sign-in and the card - a repeat of the link meanwhile is dropped instead of opening the case twice. Main thread
struct StartedWindow
{
    HANDLE process = nullptr;
    std::chrono::steady_clock::time_point startedAt;
};
std::unordered_map<std::string, StartedWindow> startedWindows_;
// longer than any start; a window that never marks its case - it failed to open it - does not hold its links for good
constexpr auto startedWindowHold = std::chrono::minutes( 1 );

// Whether a window started for @p caseCode is still coming up; the ones gone or held long enough are forgotten
bool sWindowStartingFor( const std::string& caseCode )
{
    const auto now = std::chrono::steady_clock::now();
    std::erase_if(
        startedWindows_,
        [now]( const auto& started )
        {
            const bool over = WaitForSingleObject( started.second.process, 0 ) != WAIT_TIMEOUT ||
                now - started.second.startedAt > startedWindowHold;
            if ( over )
                CloseHandle( started.second.process );
            return over;
        } );
    return startedWindows_.contains( caseCode );
}

std::wstring sOpenCaseMarkName( const std::string& sharedMemoryName, const std::string& caseCode )
{
    return MR::utf8ToWide( ( "Local\\" + sharedMemoryName + ".case-" + caseCode ).c_str() );
}

// A running instance marked @p caseCode open: its window comes forward, true. This process the browser started on a
// click may give the focus away, the one that holds the window may not take it
bool sBringCaseWindowForward( const std::string& sharedMemoryName, const std::string& caseCode )
{
    if ( caseCode.find( '\\' ) != std::string::npos )
        return false;
    const HANDLE mark =
        OpenFileMappingW( FILE_MAP_READ, FALSE, sOpenCaseMarkName( sharedMemoryName, caseCode ).c_str() );
    if ( !mark )
        return false;
    std::uint64_t value = 0;
    if ( const auto view = MapViewOfFile( mark, FILE_MAP_READ, 0, 0, sizeof( value ) ) )
    {
        std::memcpy( &value, view, sizeof( value ) );
        UnmapViewOfFile( view );
    }
    CloseHandle( mark );
    // a mark not written yet, or a window gone: the link goes the usual way
    const auto window = reinterpret_cast<HWND>( static_cast<std::uintptr_t>( value ) );
    if ( !window || !IsWindow( window ) )
        return false;
    // asynchronously: a window that hangs does not hang this process with it
    if ( IsIconic( window ) )
        ShowWindowAsync( window, SW_RESTORE );
    SetForegroundWindow( window );
    Logs::info( "Deep link: case {} is open in a running instance, its window comes forward", caseCode );
    return true;
}

// A file written aside replaces @p path: renamed over it, so a reader never sees it half written. A listener reading
// the old one at that moment refuses the replace for a while: tried again a few times. The error when it gave up
std::optional<std::string> sPutInPlace( const std::filesystem::path& written, const std::filesystem::path& path )
{
    constexpr int cAttempts = 5;
    std::error_code ec;
    for ( int attempt = 0; attempt < cAttempts; ++attempt )
    {
        std::filesystem::rename( written, path, ec );
        if ( !ec )
            return std::nullopt;
        Sleep( 20 );
    }
    return ec.message();
}

// next to the saved token; the folder depends on the application name MR::Config was given
std::filesystem::path sCaseCommandPath()
{
    return MR::getUserConfigDir() / caseCommandFile;
}

// Written by a sign-in link beside the token it saves: a call carries nothing to tell a token from a case command,
// and the token file is changed silently too - by a refresh in any instance - so it alone cannot tell one
constexpr auto authHandoverFile = "deep_link_auth_handover.json";
// the stamp of the last hand-over this instance took, or found already there when it started listening
std::atomic<std::int64_t> lastAuthHandover_ = 0;

std::filesystem::path sAuthHandoverPath()
{
    return MR::getUserConfigDir() / authHandoverFile;
}

// The stamp of the last hand-over written; 0 when none was
std::int64_t sReadAuthHandover()
{
    std::error_code ec;
    if ( !std::filesystem::exists( sAuthHandoverPath(), ec ) )
        return 0;
    const auto handover = Utils::FileIO::loadJsonFromFile( sAuthHandoverPath() );
    return handover ? ( *handover )["stamp"].asInt64() : 0;
}

// A hand-over this instance has not taken yet is written: true once for it
bool sTakeNewAuthHandover()
{
    const auto stamp = sReadAuthHandover();
    return stamp != 0 && lastAuthHandover_.exchange( stamp ) != stamp;
}

// Writes aside and renames, as the case command is, so the stamp is never read half written
void sWriteAuthHandover()
{
    Json::Value handover;
    handover["stamp"] = Json::Int64(
        std::chrono::duration_cast<std::chrono::nanoseconds>( std::chrono::system_clock::now().time_since_epoch() )
            .count() );
    const auto path = sAuthHandoverPath();
    auto written = path;
    written += ".tmp";
    if ( !Utils::FileIO::saveUTF8JsonToFile( handover, written ) )
    {
        Logs::error( "Deep link: cannot write the sign-in hand-over {}", PathUtils::pathToString( written ) );
        return;
    }
    if ( const auto error = sPutInPlace( written, path ) )
        Logs::error( "Deep link: cannot put the sign-in hand-over in place: {}", *error );
}

// The running instance reads the command under a lock of its own, not the one notify writes under: the file
// is written aside and renamed, so it is never seen half written
void notifyCaseLink( const std::string& sharedMemoryName, const std::string& url, const std::string& appName )
{
    // Windows lets only the foreground process, or one it allowed, take the focus. This process the browser
    // started on a click may, the running instance may not: without this its window stays behind the browser
    AllowSetForegroundWindow( ASFW_ANY );

    Interprocess::SharedMemory sharedMemory( sharedMemoryName, false );
    sharedMemory.notify(
        [&appName, &url]
        {
            MR::Config::instance().reset( appName );
            Json::Value command;
            command["url"] = url;
            command["time"] = Json::Int64( std::time( nullptr ) );

            const auto path = sCaseCommandPath();
            auto written = path;
            written += ".tmp";
            if ( !Utils::FileIO::saveUTF8JsonToFile( command, written ) )
            {
                Logs::error( "Deep link: cannot write the command {}", PathUtils::pathToString( written ) );
                return;
            }
            if ( const auto error = sPutInPlace( written, path ) )
                Logs::error( "Deep link: cannot put the command in place: {}", *error );
        } );
}

// The case a link started later asks for, if it left a command: true when there was one, taken or dropped
bool sTakeCaseCommand( const std::function<void()>& afterTakeCaseRequest )
{
    // the listener thread on a call and the starting thread right after the listener comes up may both look
    static std::mutex taking;
    std::scoped_lock lock( taking );

    const auto path = sCaseCommandPath();
    std::error_code ec;
    if ( !std::filesystem::exists( path, ec ) )
        return false;

    const auto command = Utils::FileIO::loadJsonFromFile( path );
    std::filesystem::remove( path, ec ); // taken once, whatever it holds
    if ( !command )
    {
        Logs::error( "Deep link: cannot read the command: {}", command.error() );
        return true;
    }

    const auto age = std::time( nullptr ) - ( *command )["time"].asInt64();
    if ( age < 0 || age > caseCommandLifetimeSec )
    {
        Logs::warn( "Deep link: a command {} s old is dropped", age );
        return true;
    }

    const auto url = ( *command )["url"].asString();
    auto request = CaseManagement::parseOpenCaseLink( url );
    if ( !request || request->caseCode.empty() )
    {
        Logs::warn( "Deep link: the command names no case" );
        return true;
    }
    request->deepLink = url;

    Logs::info( "Deep link: case {} is asked for", request->caseCode );
    CaseManagement::setOpenCaseRequest( *request );
    if ( afterTakeCaseRequest )
        afterTakeCaseRequest();
    return true;
}

class DeepLink
{
public:
    explicit DeepLink( const std::string& sharedMemoryName, std::function<void()> onWaitFinished );
    ~DeepLink();
private:
    void startWaitingForNotification_( const std::function<void()>& onWaitFinished );
private:
    Interprocess::SharedMemory sharedMemory_;
    std::jthread thread_;
};

DeepLink::DeepLink( const std::string& sharedMemoryName, std::function<void()> onWaitFinished )
  : sharedMemory_( sharedMemoryName, true )
{
    thread_ = std::jthread( &DeepLink::startWaitingForNotification_, this, std::move( onWaitFinished ) );
}

DeepLink::~DeepLink()
{
    sharedMemory_.stop();
}

void DeepLink::startWaitingForNotification_( const std::function<void()>& onWaitFinished )
{
    sharedMemory_.wait( onWaitFinished );
}

std::unique_ptr<DeepLink> deepLink_;

struct LaunchParams
{
    std::string url;
    int argc{ 0 };
    char** argv{ nullptr };
};

void parseLaunchParams( LaunchParams& params )
{
    bool nextUrl{ false };
    for ( int i = 1; i < params.argc; ++i )
    {
        std::string flag( params.argv[i] );
        if ( nextUrl )
        {
            nextUrl = false;
            params.url = flag;
        }
        else if ( flag == "-url" )
            nextUrl = true;
    }
}

void notifyWebAuth(
    const std::string& sharedMemoryName, const WebServices::SignInLink& signIn, const std::string& appName )
{
    // as for case link: only this process may hand focus over, running instance may not take it
    AllowSetForegroundWindow( ASFW_ANY );

    Interprocess::SharedMemory sharedMemory( sharedMemoryName, false );
    sharedMemory.notify(
        [&appName, &signIn]
        {
            // Set the application name to ensure saveAuthToken() writes to '<AppData>/SmileInspector/.../filename'
            // instead of '<AppData>/.../filename', as getUserConfigDir() depends on the application name.
            MR::Config::instance().reset( appName );
            WebServices::saveAuthToken( { .login = signIn.email, .token = signIn.refreshToken } );
            // what tells the instances this call hands a token over, not a case
            sWriteAuthHandover();
        } );
}

} // namespace

namespace WebServices
{

std::string deepLinkSharedMemoryName( const std::string& appName )
{
    // boost finds data there by name of its type: Interprocess:: misses MR:: of "_1" builds
    return appName + "_2";
}

bool processDeepLink( int argc, char** argv, const std::string& sharedMemoryName, const std::string& appName )
{
    LaunchParams launchParams;
    launchParams.argc = argc;
    launchParams.argv = argv;
    parseLaunchParams( launchParams );

    if ( launchParams.url.empty() )
        return false;

    const auto action = CaseManagement::deepLinkAction( launchParams.url );
    if ( action.empty() )
    {
        // without a token there is nothing to hand over, and an empty one would sign the running instance out
        const auto signIn = parseSignInLink( launchParams.url );
        if ( !signIn )
        {
            Logs::warn( "Deep link: no refresh token, the application starts as usual" );
            return false;
        }
        notifyWebAuth( sharedMemoryName, *signIn, appName );
        return true;
    }

    if ( action == "case" )
    {
        // started by the instance the link was handed to, for a window of its own: the case is opened here
        for ( int i = 1; i < argc; ++i )
            if ( std::string_view( argv[i] ) == newWindowFlag )
                return false;
        // the case is open in a running instance already: its window comes forward, nothing is handed over
        if ( const auto request = CaseManagement::parseOpenCaseLink( launchParams.url );
             request && !request->caseCode.empty() && sBringCaseWindowForward( sharedMemoryName, request->caseCode ) )
            return true;
        // a running instance takes it, or this process becomes the one that opens it
        if ( !sCaseLinksTakenElsewhere( sharedMemoryName ) )
            return false;
        notifyCaseLink( sharedMemoryName, launchParams.url, appName );
        return true;
    }

    Logs::warn( "Deep link: action '{}' is unknown to this version", action );
    // translations are not loaded this early, so the message is English
    MessageBoxW(
        nullptr, L"This link needs a newer version of the application.", MR::utf8ToWide( appName.c_str() ).c_str(),
        MB_OK | MB_ICONWARNING );
    return true;
}

void acceptCaseLinks( const std::string& sharedMemoryName )
{
    caseLinksSharedMemoryName_ = sharedMemoryName;
    // another instance takes them already - one started by hand, or for a link while one ran: this one hears a token
    // and marks its case, but takes no case command; two taking one would both open it, or one refuse it
    if ( sCaseLinksTakenElsewhere( sharedMemoryName ) )
        Logs::info( "Deep link: another instance takes case links, this one only marks the case it opens" );
}

bool openLinkInNewWindow( const std::string& url )
{
    if ( url.empty() )
        return false;
    const auto request = CaseManagement::parseOpenCaseLink( url );
    const auto caseCode = request ? request->caseCode : std::string{};
    if ( !caseCode.empty() && sWindowStartingFor( caseCode ) )
    {
        Logs::info( "Deep link: a window for case {} is starting already, the link is dropped", caseCode );
        return true;
    }
    std::wstring exe( MAX_PATH, L'\0' );
    while ( true )
    {
        const auto length = GetModuleFileNameW( nullptr, exe.data(), DWORD( exe.size() ) );
        if ( length == 0 )
        {
            Logs::error( "Deep link: cannot find the application to start, error {}", GetLastError() );
            return false;
        }
        if ( length < exe.size() )
        {
            exe.resize( length );
            break;
        }
        exe.resize( exe.size() * 2 );
    }
    std::wstring commandLine = sQuotedArg( exe ) + sOwnArgsWithoutCase() + L" -url " +
        sQuotedArg( MR::utf8ToWide( url.c_str() ) ) + L" " + MR::utf8ToWide( newWindowFlag );
    STARTUPINFOW startup{};
    startup.cb = sizeof( startup );
    PROCESS_INFORMATION process{};
    if ( !CreateProcessW(
             exe.c_str(), commandLine.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &startup, &process ) )
    {
        Logs::error( "Deep link: cannot start a window for the link, error {}", GetLastError() );
        return false;
    }
    // the link process let this one take the focus; the new window is let do the same
    AllowSetForegroundWindow( process.dwProcessId );
    CloseHandle( process.hThread );
    if ( caseCode.empty() )
        CloseHandle( process.hProcess );
    else
        startedWindows_[caseCode] = { process.hProcess, std::chrono::steady_clock::now() };
    Logs::info( "Deep link: another case is open here, the link opens in a window of its own" );
    return true;
}

void markOpenCase( const std::string& caseCode, void* const window )
{
    std::scoped_lock lock( openCaseMarkMutex_ );
    // marked at CasePreload already, CaseOpened finds it in place
    if ( openCaseMark_ && openCaseMarkCode_ == caseCode )
        return;
    if ( openCaseMark_ )
    {
        CloseHandle( openCaseMark_ );
        openCaseMark_ = nullptr;
    }
    // a batch run takes no links and marks nothing; nor is a code marked that a name cannot carry
    if ( caseLinksSharedMemoryName_.empty() || caseCode.empty() || caseCode.find( '\\' ) != std::string::npos ||
         !window )
        return;
    const HANDLE mark = CreateFileMappingW(
        INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof( std::uint64_t ),
        sOpenCaseMarkName( caseLinksSharedMemoryName_, caseCode ).c_str() );
    if ( !mark )
    {
        Logs::warn( "Deep link: case {} cannot be marked open here, error {}", caseCode, GetLastError() );
        return;
    }
    // another instance marked it: it has the case open or opening - the lock of the case does not keep two windows of
    // one user from it, and the mark does not either: it only lets a later link find that window. Its mark stays
    if ( GetLastError() == ERROR_ALREADY_EXISTS )
    {
        CloseHandle( mark );
        Logs::warn( "Deep link: case {} is marked open by another instance already", caseCode );
        return;
    }
    const auto view = MapViewOfFile( mark, FILE_MAP_WRITE, 0, 0, sizeof( std::uint64_t ) );
    if ( !view )
    {
        Logs::warn( "Deep link: case {} cannot be marked open here, error {}", caseCode, GetLastError() );
        CloseHandle( mark );
        return;
    }
    const auto value = static_cast<std::uint64_t>( reinterpret_cast<std::uintptr_t>( window ) );
    std::memcpy( view, &value, sizeof( value ) );
    UnmapViewOfFile( view );
    openCaseMark_ = mark;
    openCaseMarkCode_ = caseCode;
}

void unmarkOpenCase()
{
    std::scoped_lock lock( openCaseMarkMutex_ );
    if ( !openCaseMark_ )
        return;
    CloseHandle( openCaseMark_ );
    openCaseMark_ = nullptr;
    openCaseMarkCode_.clear();
}

void runDeepLinkListener( std::function<void()> afterObtainRefreshToken, std::function<void()> afterTakeCaseRequest )
{
    // batch run takes no links: it never called acceptCaseLinks, and handed-over token would restart
    // authorization it got from its own arguments
    if ( deepLink_ || caseLinksSharedMemoryName_.empty() )
        return;
    // a hand-over written before this instance listened is the token it reads at its start anyway
    lastAuthHandover_ = sReadAuthHandover();
    // Every interactive instance hears a call, so a token signed in through the browser reaches each; a case command
    // is the one holding caseLinksTarget_'s alone. A call is taken for a token only when a hand-over it has not seen
    // is written: a case link for another instance, or a token refreshed meanwhile, leaves it where it is
    deepLink_ = std::make_unique<DeepLink>(
        caseLinksSharedMemoryName_,
        [afterObtainRefreshToken, afterTakeCaseRequest]
        {
            if ( caseLinksTarget_ )
                sTakeCaseCommand( afterTakeCaseRequest );
            // looked at after a case command too: two calls rung together wake this listener once
            if ( sTakeNewAuthHandover() && afterObtainRefreshToken )
                afterObtainRefreshToken();
        } );
    // a link started while this instance was still coming up rang before anyone listened: its command waits
    if ( caseLinksTarget_ )
        sTakeCaseCommand( afterTakeCaseRequest );
}

void stopDeepLinkListener()
{
    deepLink_.reset();
}

} // namespace WebServices

#endif
