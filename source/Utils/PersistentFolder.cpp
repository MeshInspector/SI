#include "PersistentFolder.h"

#include "PathUtils.h"

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#ifdef __EMSCRIPTEN_PTHREADS__
#include <emscripten/threading.h>
#endif
#endif

#include <cstdlib>
#include <map>
#include <mutex>
#include <set>
#include <sstream>
#include <string>

#ifdef __EMSCRIPTEN__

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdollar-in-identifier-extension"

namespace
{

std::mutex sMutex;
std::set<std::string> sMounted;
std::vector<std::string> sToPersist;
std::map<std::string, std::function<void()>> sMountCallbacks;
std::map<std::string, std::function<void( const std::vector<std::pair<std::filesystem::path, int64_t>>& )>>
    sListCallbacks;
int sTokenCount = 0;

std::string sNextToken()
{
    return std::to_string( ++sTokenCount );
}

// On the main thread, where IDBFS lives: writes back the folders asked for. One asked for while its write runs is
// written again after it, so the last copy is the one kept. Mark of write under way goes with its folder: mark left
// by write that never answers would keep every later write from starting
void sPersistOnMainThread()
{
    std::vector<std::string> paths;
    {
        std::lock_guard lock( sMutex );
        paths.swap( sToPersist );
    }
    for ( const auto& path : paths )
    {
        // clang-format off
        EM_ASM({
            const path = UTF8ToString($0);
            globalThis.siFolderPersists = globalThis.siFolderPersists || new Map();
            const persists = globalThis.siFolderPersists;
            // note that cannot be written goes: stale time would age fresh copy, unknown one keeps it. Not where
            // indexedDB.databases() is missing: there note alone lists folder
            const noteWritten = path => {
                try { localStorage.setItem("siFolder:" + path, String(Date.now())); }
                catch (e) {
                    if (indexedDB.databases)
                        try { localStorage.removeItem("siFolder:" + path); } catch (e2) {}
                }
            };
            // IDBFS.reconcile opens its transaction first thing, and connection closed under write - folder dropped
            // meanwhile - makes that throw out of IndexedDB handler: error for callback of write instead. Relies on
            // syncfs calling IDBFS.reconcile( src, dst, callback ): check again when emsdk is changed
            if (!IDBFS.siReconcileGuarded) {
                const reconcile = IDBFS.reconcile;
                IDBFS.reconcile = (src, dst, callback) => {
                    let answered = false;
                    const answer = err => { answered = true; callback(err); };
                    // exception of callback itself is no error of storage: passed on
                    try {
                        reconcile.call(IDBFS, src, dst, answer);
                    } catch (err) {
                        if (answered)
                            throw err;
                        callback(err);
                    }
                };
                IDBFS.siReconcileGuarded = true;
            }
            if (persists.has(path)) {
                persists.get(path).again = true;
                return;
            }
            const run = () => {
                // mark of this very write: answer of another one, late, must not take it for its own
                const mark = { again: false };
                persists.set(path, mark);
                let mount;
                try {
                    mount = FS.lookupPath(path).node.mount;
                } catch (err) {
                    persists.delete(path);
                    return;
                }
                if (mount.mountpoint !== path) {
                    persists.delete(path);
                    return;
                }
                IDBFS.syncfs(mount, false, err => {
                    // folder went meanwhile, mounted and written anew or not: answer is of write that is no more
                    if (persists.get(path) !== mark) {
                        // database of unmounted folder stays, and write that got through is its last one
                        if (mark.unmounted && !err)
                            noteWritten(path);
                        return;
                    }
                    if (err)
                        console.error("[Folder] Persist error:", path, err);
                    else
                        noteWritten(path);
                    if (mark.again)
                        run();
                    else
                        persists.delete(path);
                });
            };
            run();
        }, path.c_str() );
        // clang-format on
    }
}

} // namespace

extern "C"
{
EMSCRIPTEN_KEEPALIVE int emsPersistentFolderMountCallback( const char* token )
{
    std::function<void()> onDone;
    {
        std::lock_guard lock( sMutex );
        const auto it = sMountCallbacks.find( token );
        if ( it == sMountCallbacks.end() )
            return 0;
        onDone = std::move( it->second );
        sMountCallbacks.erase( it );
    }
    if ( onDone )
        onDone();
    return 0;
}

// one folder per line, "<time ms> <path>"
EMSCRIPTEN_KEEPALIVE int emsPersistentFolderListCallback( const char* lines, const char* token )
{
    std::function<void( const std::vector<std::pair<std::filesystem::path, int64_t>>& )> onDone;
    {
        std::lock_guard lock( sMutex );
        const auto it = sListCallbacks.find( token );
        if ( it == sListCallbacks.end() )
            return 0;
        onDone = std::move( it->second );
        sListCallbacks.erase( it );
    }
    std::vector<std::pair<std::filesystem::path, int64_t>> folders;
    std::istringstream stream( lines );
    for ( std::string line; std::getline( stream, line ); )
    {
        const auto space = line.find( ' ' );
        if ( space == std::string::npos )
            continue;
        folders.emplace_back(
            PathUtils::stringToPath( line.substr( space + 1 ) ),
            std::strtoll( line.substr( 0, space ).c_str(), nullptr, 10 ) );
    }
    if ( onDone )
        onDone( folders );
    return 0;
}

} // extern "C"

#endif

namespace Utils::PersistentFolder
{

void mount( const std::filesystem::path& folder, const bool load, std::function<void()> onDone )
{
#ifdef __EMSCRIPTEN__
    const auto path = PathUtils::pathToString( folder );
    std::string token;
    {
        std::lock_guard lock( sMutex );
        sMounted.insert( path );
        token = sNextToken();
        sMountCallbacks[token] = std::move( onDone );
    }
    // clang-format off
    MAIN_THREAD_EM_ASM({
        const path = UTF8ToString($0);
        const load = $1;
        const token = UTF8ToString($2);
        const done = () => ccall("emsPersistentFolderMountCallback", "number", ["string"], [token]);
        try {
            FS.mkdirTree(path);
            FS.mount(IDBFS, {autoPersist: false}, path);
        } catch (err) {
            console.error("[Folder] Mount error:", path, err);
            done();
            return;
        }
        if (!load) {
            done();
            return;
        }
        IDBFS.syncfs(FS.lookupPath(path).node.mount, true, err => {
            if (err)
                console.error("[Folder] Load error:", path, err);
            done();
        });
    }, path.c_str(), load ? 1 : 0, token.c_str() );
    // clang-format on
#else
    (void)folder;
    (void)load;
    if ( onDone )
        onDone();
#endif
}

bool isMounted( const std::filesystem::path& folder )
{
#ifdef __EMSCRIPTEN__
    std::lock_guard lock( sMutex );
    return sMounted.contains( PathUtils::pathToString( folder ) );
#else
    (void)folder;
    return false;
#endif
}

void persist( const std::filesystem::path& folder )
{
#ifdef __EMSCRIPTEN__
    {
        std::lock_guard lock( sMutex );
        sToPersist.push_back( PathUtils::pathToString( folder ) );
    }
    // not waited for: the autosave that asks holds a mutex the main thread may be waiting on
#ifdef __EMSCRIPTEN_PTHREADS__
    if ( !emscripten_is_main_runtime_thread() )
    {
        emscripten_async_run_in_main_runtime_thread( EM_FUNC_SIG_V, sPersistOnMainThread );
        return;
    }
#endif
    sPersistOnMainThread();
#else
    (void)folder;
#endif
}

void unmount( const std::filesystem::path& folder )
{
#ifdef __EMSCRIPTEN__
    const auto path = PathUtils::pathToString( folder );
    {
        std::lock_guard lock( sMutex );
        if ( !sMounted.erase( path ) )
            return;
    }
    // clang-format off
    MAIN_THREAD_EM_ASM({
        const path = UTF8ToString($0);
        // a mount that failed leaves nothing to unmount
        try { FS.unmount(path); } catch (err) {}
        // write under way may never answer once its connection is closed: its mark goes now, told what became of
        // folder in case it answers
        const mark = globalThis.siFolderPersists && globalThis.siFolderPersists.get(path);
        if (mark) {
            mark.unmounted = true;
            globalThis.siFolderPersists.delete(path);
        }
        // the connection IDBFS keeps would hold up a deletion of the database by another tab
        if (IDBFS.dbs && IDBFS.dbs[path]) {
            IDBFS.dbs[path].close();
            delete IDBFS.dbs[path];
        }
    }, path.c_str() );
    // clang-format on
#else
    (void)folder;
#endif
}

void drop( const std::filesystem::path& folder )
{
#ifdef __EMSCRIPTEN__
    const auto path = PathUtils::pathToString( folder );
    {
        std::lock_guard lock( sMutex );
        sMounted.erase( path );
    }
    // clang-format off
    MAIN_THREAD_EM_ASM({
        const path = UTF8ToString($0);
        try { FS.unmount(path); } catch (err) {}
        // write under way may never answer once its connection is closed: its mark goes now
        if (globalThis.siFolderPersists)
            globalThis.siFolderPersists.delete(path);
        // IDBFS keeps its connection open, and a deletion waits for every connection to close
        if (IDBFS.dbs && IDBFS.dbs[path]) {
            IDBFS.dbs[path].close();
            delete IDBFS.dbs[path];
        }
        // listed no more while its deletion runs: indexedDB.databases() may still give it
        globalThis.siFolderDropping = globalThis.siFolderDropping || new Set();
        const dropping = globalThis.siFolderDropping;
        dropping.add(path);
        const deletion = indexedDB.deleteDatabase(path);
        deletion.onsuccess = deletion.onerror = () => dropping.delete(path);
        try { localStorage.removeItem("siFolder:" + path); } catch (err) {}
    }, path.c_str() );
    // clang-format on
#else
    (void)folder;
#endif
}

void list(
    const std::filesystem::path& parent,
    std::function<void( const std::vector<std::pair<std::filesystem::path, int64_t>>& folders )> onDone )
{
#ifdef __EMSCRIPTEN__
    std::string token;
    {
        std::lock_guard lock( sMutex );
        token = sNextToken();
        sListCallbacks[token] = std::move( onDone );
    }
    // clang-format off
    MAIN_THREAD_EM_ASM({
        const prefix = UTF8ToString($0) + "/";
        const token = UTF8ToString($1);
        (async () => {
            // the note of the last write gives the time, and lists the folders where indexedDB.databases() is missing
            const times = new Map();
            try {
                for (let i = 0; i < localStorage.length; ++i) {
                    const key = localStorage.key(i);
                    if (key && key.startsWith("siFolder:" + prefix))
                        times.set(key.slice("siFolder:".length), Number(localStorage.getItem(key)) || 0);
                }
            } catch (err) {}
            try {
                if (indexedDB.databases)
                    (await indexedDB.databases()).forEach(db => {
                        if (db.name && db.name.startsWith(prefix) && !times.has(db.name))
                            times.set(db.name, 0);
                    });
            } catch (err) {
                console.error("[Folder] List error:", err);
            }
            const dropping = globalThis.siFolderDropping || new Set();
            const lines = [...times].filter(([name]) => !name.slice(prefix.length).includes("/") && !dropping.has(name))
                                    .map(([name, time]) => time + " " + name).join("\n");
            ccall("emsPersistentFolderListCallback", "number", ["string","string"], [lines, token]);
        })();
    }, PathUtils::pathToString( parent ).c_str(), token.c_str() );
    // clang-format on
#else
    (void)parent;
    if ( onDone )
        onDone( {} );
#endif
}

} // namespace Utils::PersistentFolder

#ifdef __EMSCRIPTEN__
#pragma clang diagnostic pop
#endif
