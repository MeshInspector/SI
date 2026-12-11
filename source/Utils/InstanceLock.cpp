#include "InstanceLock.h"

#include "Logs.h"
#include "PathUtils.h"

#if defined( _WIN32 )
// We undefined this in the PCH, need to redefine it here.
#define interface __STRUCT__

#pragma warning( push )
#pragma warning( disable : 4005 )

#include <Windows.h>

#undef max
#undef min
#undef small
#undef interface

#pragma warning( pop )
#elif defined( __EMSCRIPTEN__ )
#include <emscripten.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#endif

#include <cerrno>
#include <chrono>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

#ifdef __EMSCRIPTEN__

// clang-format off

// The lock is asked for and kept by a promise that resolves only when the instance lets it go; a closed or crashed tab
// lets it go by itself. A name already held by this tab is not asked for again.
EM_JS(void, instance_lock_hold, (const char* name), {
    const nameStr = UTF8ToString(Number(name));
    if (!navigator.locks) {
        console.warn("[Locks] Web Locks not supported:", nameStr);
        return;
    }
    globalThis.siInstanceLocks = globalThis.siInstanceLocks || new Map();
    if (globalThis.siInstanceLocks.has(nameStr))
        return;
    let release;
    const held = new Promise(resolve => { release = resolve; });
    globalThis.siInstanceLocks.set(nameStr, release);
    navigator.locks.request(nameStr, () => held).catch(err => console.error("[Locks] Lock error:", nameStr, err));
});

// The same, without waiting: { ifAvailable: true } answers at once with no lock when another tab has it. A name this
// tab holds already is not available either - another lock of this tab owns it. Answers through the callback once:
// 1 taken, 0 held by another, 2 not taken for an error of its own
EM_JS(void, instance_lock_try_hold, (const char* name, const char* token), {
    const nameStr = UTF8ToString(Number(name));
    const tokenStr = UTF8ToString(Number(token));
    let answered = false;
    const answer = result => {
        if (answered)
            return;
        answered = true;
        ccall("emsInstanceLockTryCallback", "number", ["number","string"], [result, tokenStr]);
    };
    if (!navigator.locks) {
        console.warn("[Locks] Web Locks not supported:", nameStr);
        answer(1);
        return;
    }
    globalThis.siInstanceLocks = globalThis.siInstanceLocks || new Map();
    if (globalThis.siInstanceLocks.has(nameStr)) {
        answer(0);
        return;
    }
    let release;
    const held = new Promise(resolve => { release = resolve; });
    navigator.locks.request(nameStr, {ifAvailable: true}, lock => {
        if (!lock) {
            answer(0);
            return;
        }
        // another lock of this tab took name meanwhile: its request waits for this one, which goes at once
        if (globalThis.siInstanceLocks.has(nameStr)) {
            answer(0);
            return;
        }
        globalThis.siInstanceLocks.set(nameStr, release);
        answer(1);
        return held;
    }).catch(err => {
        console.error("[Locks] Lock error:", nameStr, err);
        answer(2);
    });
});

EM_JS(void, instance_lock_release, (const char* name), {
    const nameStr = UTF8ToString(Number(name));
    const release = globalThis.siInstanceLocks?.get(nameStr);
    if (!release)
        return;
    globalThis.siInstanceLocks.delete(nameStr);
    release();
});

// Every lock any tab of the origin holds now, one name per line
EM_JS(void, instance_lock_query, (const char* token), {
    const tokenStr = UTF8ToString(Number(token));
    (async () => {
        let names = [];
        try {
            if (navigator.locks)
                names = ((await navigator.locks.query()).held || []).map(l => l.name);
        } catch (err) {
            console.error("[Locks] Query error:", err);
        }
        ccall("emsInstanceLockQueryCallback", "number", ["string","string"], [names.join("\n"), tokenStr]);
    })();
});

// clang-format on

#endif

namespace
{

#ifdef __EMSCRIPTEN__

struct PendingQuery
{
    std::vector<std::string> names;
    std::function<void( const std::set<std::string>& held )> onDone;
};

std::mutex sQueriesMutex;
std::map<std::string, PendingQuery> sQueries;
std::map<std::string, std::function<void( int result )>> sTakes; // results of instance_lock_try_hold
int sQueryCount = 0;

#else

// sIsFileLocked of another instance holds the lock for a moment while it checks, so taking it is tried a few times
constexpr int cTakeAttempts = 5;
constexpr std::chrono::milliseconds cTakeRetryPause{ 10 };

// Whether another holder keeps @p file locked; a file that is not there is held by nobody
bool sIsFileLocked( const std::filesystem::path& file )
{
    std::error_code ec;
    if ( !std::filesystem::exists( file, ec ) )
        return false;
#ifdef _WIN32
    // the holder opened it sharing nothing, so an open of any kind fails while it lives
    const HANDLE handle =
        CreateFileW( file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr );
    if ( handle == INVALID_HANDLE_VALUE )
        return GetLastError() == ERROR_SHARING_VIOLATION;
    CloseHandle( handle );
    return false;
#else
    const int fd = open( file.c_str(), O_RDONLY | O_CLOEXEC );
    if ( fd < 0 )
        return false;
    // held only when another holder has it; a file system without flock tells nothing either way
    const bool locked = flock( fd, LOCK_EX | LOCK_NB ) != 0 && errno == EWOULDBLOCK;
    if ( !locked )
        flock( fd, LOCK_UN );
    close( fd );
    return locked;
#endif
}

#endif

} // namespace

#ifdef __EMSCRIPTEN__
extern "C"
{
EMSCRIPTEN_KEEPALIVE int emsInstanceLockQueryCallback( const char* heldNames, const char* token )
{
    PendingQuery query;
    {
        std::lock_guard lock( sQueriesMutex );
        const auto it = sQueries.find( token );
        if ( it == sQueries.end() )
            return 0;
        query = std::move( it->second );
        sQueries.erase( it );
    }
    std::set<std::string> allHeld;
    std::istringstream stream( heldNames );
    for ( std::string name; std::getline( stream, name ); )
        allHeld.insert( name );

    std::set<std::string> held;
    for ( const auto& name : query.names )
    {
        if ( allHeld.contains( name ) )
            held.insert( name );
    }
    if ( query.onDone )
        query.onDone( held );
    return 0;
}

EMSCRIPTEN_KEEPALIVE int emsInstanceLockTryCallback( const int result, const char* token )
{
    std::function<void( int )> onDone;
    {
        std::lock_guard lock( sQueriesMutex );
        const auto it = sTakes.find( token );
        if ( it == sTakes.end() )
            return 0;
        onDone = std::move( it->second );
        sTakes.erase( it );
    }
    if ( onDone )
        onDone( result );
    return 0;
}

} // extern "C"
#endif

namespace Utils
{

InstanceLock::InstanceLock( InstanceLockId id ) : id_( std::move( id ) )
{
#if defined( __EMSCRIPTEN__ )
    instance_lock_hold( id_.name.c_str() );
#elif defined( _WIN32 )
    std::error_code ec;
    std::filesystem::create_directories( id_.file.parent_path(), ec );
    // shared with nobody, and gone with the last handle, the process's own end included
    HANDLE handle = INVALID_HANDLE_VALUE;
    for ( int attempt = 0; attempt < cTakeAttempts && handle == INVALID_HANDLE_VALUE; ++attempt )
    {
        if ( attempt > 0 )
            std::this_thread::sleep_for( cTakeRetryPause );
        handle = CreateFileW(
            id_.file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS,
            FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, nullptr );
    }
    if ( handle == INVALID_HANDLE_VALUE )
    {
        const auto error = GetLastError();
        // shared with nobody by its holder: an open of any kind fails so; any other error is the file's own
        heldElsewhere_ = error == ERROR_SHARING_VIOLATION;
        Logs::warn( "Instance lock {} is not taken, error {}", PathUtils::pathToString( id_.file ), error );
        return;
    }
    handle_ = handle;
#else
    std::error_code ec;
    std::filesystem::create_directories( id_.file.parent_path(), ec );
    // not inherited: a child the instance starts - a browser by xdg-open - would hold the lock after a crash
    const int fd = open( id_.file.c_str(), O_CREAT | O_RDWR | O_CLOEXEC, 0644 );
    bool taken = false;
    int error = fd < 0 ? errno : 0;
    for ( int attempt = 0; fd >= 0 && attempt < cTakeAttempts && !taken; ++attempt )
    {
        if ( attempt > 0 )
            std::this_thread::sleep_for( cTakeRetryPause );
        taken = flock( fd, LOCK_EX | LOCK_NB ) == 0;
        if ( !taken )
            error = errno;
    }
    if ( !taken )
    {
        // held only when another holder has it; a file that cannot be opened or a file system without flock is not
        heldElsewhere_ = fd >= 0 && error == EWOULDBLOCK;
        Logs::warn( "Instance lock {} is not taken, error {}", PathUtils::pathToString( id_.file ), error );
        if ( fd >= 0 )
            close( fd );
        return;
    }
    fd_ = fd;
#endif
}

InstanceLock::~InstanceLock()
{
#if defined( __EMSCRIPTEN__ )
    instance_lock_release( id_.name.c_str() );
#elif defined( _WIN32 )
    if ( handle_ )
        CloseHandle( static_cast<HANDLE>( handle_ ) );
#else
    // the file stays: unlinked, another instance that had opened it could flock a file nobody else sees, while a third
    // flocks a new one by the same path - two holders. An unlocked file holds nothing
    if ( fd_ >= 0 )
        close( fd_ );
#endif
}

void InstanceLock::tryTake(
    InstanceLockId id, std::function<void( std::unique_ptr<InstanceLock> lock, bool heldElsewhere )> onDone )
{
#ifdef __EMSCRIPTEN__
    const auto name = id.name;
    std::string token;
    {
        std::lock_guard lock( sQueriesMutex );
        token = std::to_string( ++sQueryCount );
        sTakes[token] = [id = std::move( id ), onDone = std::move( onDone )]( const int result )
        {
            if ( result == 1 )
                onDone( std::unique_ptr<InstanceLock>( new InstanceLock( id, Adopted{} ) ), false );
            else
                onDone( nullptr, result == 0 );
        };
    }
    instance_lock_try_hold( name.c_str(), token.c_str() );
#else
    auto lock = std::make_unique<InstanceLock>( std::move( id ) );
    if ( lock->held() )
    {
        onDone( std::move( lock ), false );
        return;
    }
    const bool heldElsewhere = lock->heldElsewhere_;
    lock.reset();
    onDone( nullptr, heldElsewhere );
#endif
}

bool InstanceLock::held() const
{
#if defined( __EMSCRIPTEN__ )
    return true;
#elif defined( _WIN32 )
    return handle_ != nullptr;
#else
    return fd_ >= 0;
#endif
}

void queryHeldInstanceLocks(
    const std::vector<InstanceLockId>& ids, std::function<void( const std::set<std::string>& held )> onDone )
{
#ifdef __EMSCRIPTEN__
    PendingQuery query{ .onDone = std::move( onDone ) };
    for ( const auto& id : ids )
        query.names.push_back( id.name );
    std::string token;
    {
        std::lock_guard lock( sQueriesMutex );
        token = std::to_string( ++sQueryCount );
        sQueries[token] = std::move( query );
    }
    instance_lock_query( token.c_str() );
#else
    std::set<std::string> held;
    for ( const auto& id : ids )
    {
        if ( sIsFileLocked( id.file ) )
            held.insert( id.name );
    }
    if ( onDone )
        onDone( held );
#endif
}

} // namespace Utils
