#include "IndexedDB.h"

#ifdef EMSCRIPTEN

#include <emscripten.h>

// clang-format off

EM_JS(void, ensure_persistent_storage, (), {
    if (!navigator.storage || !navigator.storage.persisted || !navigator.storage.persist) {
        console.warn("[IDB] Persistent storage API not supported");
        ccall("emsStoragePersistCallback", "number", ["number","string"], [0, "API not supported"]);
        return;
    }

    (async () => {
        try {
            // the quota is shared by every tab of the origin, so a failed write is easier to read with these numbers
            if (navigator.storage.estimate) {
                const { usage, quota } = await navigator.storage.estimate();
                console.log("[IDB] Storage used:", Math.round(usage / 1048576), "MB of", Math.round(quota / 1048576), "MB");
            }
            const alreadyPersisted = await navigator.storage.persisted();
            if (alreadyPersisted) {
                console.log("[IDB] Already persistent");
                ccall("emsStoragePersistCallback", "number", ["number","string"], [1, ""]);
                return;
            }

            const granted = await navigator.storage.persist();
            if (granted) {
                console.log("[IDB] Persistent storage granted");
                ccall("emsStoragePersistCallback", "number", ["number","string"], [1, ""]);
            } else {
                console.log("[IDB] Persistent storage denied by user/UA");
                ccall("emsStoragePersistCallback", "number", ["number","string"], [0, ""]);
            }
        } catch (err) {
            console.error("[IDB] Error requesting persistent storage:", err);
            ccall("emsStoragePersistCallback", "number", ["number","string"], [0, err?.message || "Persistent storage error"]);
        }
    })();
});

EM_JS(void, delete_database, (const char* dbName, const char* token), {
    const dbNameStr = UTF8ToString(Number(dbName));
    const tokenStr  = UTF8ToString(Number(token));
    console.log("[IDB] Database deleting:", dbNameStr);
    const req = indexedDB.deleteDatabase(dbNameStr);
    req.onsuccess = () => {
        console.log("[IDB] Database deleted:", dbNameStr);
        try { localStorage.removeItem("siIndexedDB:" + dbNameStr); } catch (err) {}
        ccall("emsDatabaseCallback", "number", ["string","string"], ["", tokenStr]);
    };
    req.onerror = () => {
        console.error("[IDB] Error deleting DB:", req.error);
        ccall("emsDatabaseCallback", "number", ["string","string"], [req.error?.message || "Delete DB error", tokenStr]);
    };
    // the deletion stays queued and completes once the connection holding the database closes, so it is not an error
    req.onblocked = () => console.warn("[IDB] Delete waits for an open connection to DB:", dbNameStr);
});

// Holds a lock named after the database for as long as the tab lives, and deletes the databases of @namePrefix whose
// lock nobody holds: they belong to tabs that were closed or crashed before deleting their own. A database of
// @unclaimedPrefix, named <prefix><creation time, ms>-<id> by a tab that could not claim one, is deleted once it is
// older than any export runs. Without Web Locks the claim fails, and only the old unclaimed databases are swept.
EM_JS(void, claim_database, (const char* dbName, const char* namePrefix, const char* unclaimedPrefix, const char* token), {
    const dbNameStr        = UTF8ToString(Number(dbName));
    const prefixStr        = UTF8ToString(Number(namePrefix));
    const unclaimedStr     = UTF8ToString(Number(unclaimedPrefix));
    const tokenStr         = UTF8ToString(Number(token));
    const maxUnclaimedAgeMs = 48 * 3600 * 1000;
    (async () => {
        try {
            let claimError = "";
            if (navigator.locks) {
                // a second claim of the name waits for the first instead of queueing for a lock the tab already holds
                globalThis.siDatabaseClaims = globalThis.siDatabaseClaims || new Map();
                let claim = globalThis.siDatabaseClaims.get(dbNameStr);
                if (!claim) {
                    claim = new Promise((granted, failed) =>
                        navigator.locks.request(dbNameStr, () => { granted(); return new Promise(() => {}); }).catch(failed));
                    globalThis.siDatabaseClaims.set(dbNameStr, claim);
                    claim.catch(() => globalThis.siDatabaseClaims.delete(dbNameStr));
                }
                try {
                    await claim;
                } catch (err) {
                    claimError = err?.message || "Claim database error";
                }
            } else {
                claimError = "Web Locks not supported";
            }
            // listed before the locks are queried: a database that exists by then belongs to a tab that already holds
            // its lock, so one created in between by a starting tab is never taken for a leftover. The registry kept
            // by create_store lists them where indexedDB.databases() is missing.
            const names = new Set();
            if (indexedDB.databases)
                (await indexedDB.databases()).forEach(db => db.name && names.add(db.name));
            try {
                for (let i = 0; i < localStorage.length; ++i) {
                    const key = localStorage.key(i);
                    if (key && key.startsWith("siIndexedDB:"))
                        names.add(key.slice("siIndexedDB:".length));
                }
            } catch (err) {}
            const held = claimError ? null : new Set(((await navigator.locks.query()).held || []).map(l => l.name));
            for (const name of names) {
                const createdMs = name.startsWith(unclaimedStr) ? Number(name.slice(unclaimedStr.length).split("-")[0]) : NaN;
                const leftover = (held && name.startsWith(prefixStr) && !held.has(name)) ||
                                 (createdMs > 0 && Date.now() - createdMs > maxUnclaimedAgeMs);
                if (leftover) {
                    console.log("[IDB] Deleting the database of a closed tab:", name);
                    indexedDB.deleteDatabase(name);
                    try { localStorage.removeItem("siIndexedDB:" + name); } catch (err) {}
                }
            }
            ccall("emsDatabaseCallback", "number", ["string","string"], [claimError, tokenStr]);
        } catch (err) {
            console.error("[IDB] Claim database error:", err);
            ccall("emsDatabaseCallback", "number", ["string","string"], [err?.message || "Claim database error", tokenStr]);
        }
    })();
});

// Empties every store of the database. Unlike a deletion it changes no version, so it waits for no other connection;
// a database that does not exist is not created.
EM_JS(void, clear_database, (const char* dbName, const char* token), {
    const dbNameStr = UTF8ToString(Number(dbName));
    const tokenStr  = UTF8ToString(Number(token));
    const req = indexedDB.open(dbNameStr);
    let missing = false;
    req.onupgradeneeded = e => {
        missing = true;
        e.target.transaction.abort();
    };
    req.onsuccess = e => {
        const db = e.target.result;
        const stores = Array.from(db.objectStoreNames);
        if (stores.length === 0) {
            db.close();
            ccall("emsDatabaseCallback", "number", ["string","string"], ["", tokenStr]);
            return;
        }
        let tx;
        try {
            tx = db.transaction(stores, "readwrite");
            stores.forEach(s => tx.objectStore(s).clear());
        } catch (err) {
            db.close();
            console.error("[IDB] Clear database error:", err);
            ccall("emsDatabaseCallback", "number", ["string","string"], [err?.message || "Clear database error", tokenStr]);
            return;
        }
        db.close();
        tx.oncomplete = () => {
            console.log("[IDB] Database cleared:", dbNameStr);
            ccall("emsDatabaseCallback", "number", ["string","string"], ["", tokenStr]);
        };
        // a failed request aborts the transaction too, and an abort can come with no request failed
        tx.onabort = () => {
            console.error("[IDB] Clear database aborted:", tx.error);
            ccall("emsDatabaseCallback", "number", ["string","string"], [tx.error?.message || "Clear database aborted", tokenStr]);
        };
    };
    req.onerror = () => {
        if (missing) {
            ccall("emsDatabaseCallback", "number", ["string","string"], ["", tokenStr]);
            return;
        }
        console.error("[IDB] DB open error while clearing:", req.error);
        ccall("emsDatabaseCallback", "number", ["string","string"], [req.error?.message || "DB open error", tokenStr]);
    };
});

EM_JS(void, create_store, (const char* dbName, const char* storeName, const char* token), {
    const dbNameStr = UTF8ToString(Number(dbName));
    const storeStr  = UTF8ToString(Number(storeName));
    const tokenStr  = UTF8ToString(Number(token));
    console.log("[IDB] Store creating; db: ", dbNameStr, ", store: ", storeStr );
    const req1 = indexedDB.open(dbNameStr);
    req1.onsuccess = e => {
        const db = e.target.result;
        const nextVersion = Number(db.version) + 1;
        db.close();
        const req2 = indexedDB.open(dbNameStr, nextVersion);
        // An upgrade waits for every other connection to close; failing beats hanging until the caller times out. The
        // request stays queued, so once unblocked it is aborted and reports nothing: the token may belong to a newer call.
        let blocked = false;
        req2.onblocked = () => {
            blocked = true;
            console.error("[IDB] Store creation blocked by an open connection to DB:", dbNameStr);
            ccall("emsStoreCallback", "number", ["string","string"], ["Store creation blocked by an open connection", tokenStr]);
        };
        req2.onupgradeneeded = e2 => {
            if (blocked) {
                e2.target.transaction.abort();
                return;
            }
            const db2 = e2.target.result;
            if (db2.objectStoreNames.contains(storeStr)) {
                db2.deleteObjectStore(storeStr);
                console.log("[IDB] Store already existed, clearing:", storeStr);
            }
            db2.createObjectStore(storeStr);
            console.log("[IDB] Store created fresh:", storeStr);
        };
        req2.onsuccess = () => {
            req2.result.close();
            if (blocked)
                return;
            console.log("[IDB] DB opened for store creation:", dbNameStr);
            // claim_database sweeps by this registry where indexedDB.databases() is missing
            try { localStorage.setItem("siIndexedDB:" + dbNameStr, String(Date.now())); } catch (err) {}
            ccall("emsStoreCallback", "number", ["string","string"], ["", tokenStr]);
        };
        req2.onerror = () => {
            if (blocked)
                return;
            const msg = req2.error?.message || "Store create error";
            console.error("[IDB] Store creation error:", msg);
            ccall("emsStoreCallback", "number", ["string","string"], [msg, tokenStr]);
        };
    };
    req1.onerror = () => {
        const msg = req1.error?.message || "DB open error";
        console.error("[IDB] Cannot open DB to create store:", msg);
        ccall("emsStoreCallback", "number", ["string","string"], [msg, tokenStr]);
    };
});

EM_JS(void, delete_store, (const char* dbName, const char* storeName, const char* token), {
    const dbNameStr = UTF8ToString(Number(dbName));
    const storeStr  = UTF8ToString(Number(storeName));
    const tokenStr  = UTF8ToString(Number(token));
    console.log("[IDB] Store deleting; db: ", dbNameStr, ", store: ", storeStr );
    const req1 = indexedDB.open(dbNameStr);
    req1.onsuccess = e => {
        const db = e.target.result;
        const nextVersion = Number(db.version) + 1;
        db.close();
        const req2 = indexedDB.open(dbNameStr, nextVersion);
        req2.onupgradeneeded = e2 => {
            const db2 = e2.target.result;
            if (db2.objectStoreNames.contains(storeStr)) {
                db2.deleteObjectStore(storeStr);
                console.log("[IDB] Store deleted:", storeStr);
            } else {
                console.warn("[IDB] Store not found to delete:", storeStr);
            }
        };
        req2.onsuccess = () => {
            ccall("emsStoreCallback", "number", ["string","string"], ["", tokenStr]);
            req2.result.close();
        };
        req2.onerror = () => {
            const msg = req2.error?.message || "Store delete error";
            console.error("[IDB] Store deletion error:", msg);
            ccall("emsStoreCallback", "number", ["string","string"], [msg, tokenStr]);
        };
    };
    req1.onerror = () => {
        const msg = req1.error?.message || "DB open error";
        console.error("[IDB] Cannot open DB to delete store:", msg);
        ccall("emsStoreCallback", "number", ["string","string"], [msg, tokenStr]);
    };
});

EM_JS(void, save_file_to_idb, (const char* dbName, const char* storeName, const char* filePath, const char* key, const char* token), {
    const dbNameStr = UTF8ToString(Number(dbName));
    const storeStr  = UTF8ToString(Number(storeName));
    const pathStr   = UTF8ToString(Number(filePath));
    const keyStr    = UTF8ToString(Number(key));
    const tokenStr  = UTF8ToString(Number(token));
    console.log("[IDB] File saving; db: ", dbNameStr, ", store: ", storeStr, ", file: ", pathStr, ", key: ", keyStr );
    try {
        const data = FS.readFile(pathStr);
        const req = indexedDB.open(dbNameStr);
        req.onsuccess = e => {
            const db = e.target.result;
            let tx;
            try {
                tx = db.transaction(storeStr, "readwrite");
                tx.objectStore(storeStr).put(data, keyStr);
            } catch (err) {
                db.close();
                console.error("[IDB] Save error:", err);
                ccall("emsSaveIndexedDBFileCallback", "number", ["string","string"], [err.name + ": " + err.message, tokenStr]);
                return;
            }
            // the connection closes once the transaction is done; one left open blocks every other tab's upgrade
            db.close();
            tx.oncomplete = () => {
                console.log("[IDB] Saved:", keyStr);
                ccall("emsSaveIndexedDBFileCallback", "number", ["string","string"], ["", tokenStr]);
            };
            // a quota exceeded on commit aborts the transaction with no request failed, so onerror would never come
            tx.onabort = () => {
                console.error("[IDB] Save aborted:", tx.error);
                const msg = tx.error ? tx.error.name + ": " + tx.error.message : "Save aborted";
                ccall("emsSaveIndexedDBFileCallback", "number", ["string","string"], [msg, tokenStr]);
            };
        };
        req.onerror = () => {
            console.error("[IDB] DB open error while saving:", req.error);
            ccall("emsSaveIndexedDBFileCallback", "number", ["string","string"], [req.error?.message || "DB open error", tokenStr]);
        };
    } catch (err) {
        console.error("[IDB] Error reading MEMFS file:", err);
        ccall("emsSaveIndexedDBFileCallback", "number", ["string","string"], [err.message || "FS read error", tokenStr]);
    }
});

EM_JS(void, load_file_from_idb, (const char* dbName, const char* storeName, const char* key, const char* destPath, const char* token), {
    const dbNameStr = UTF8ToString(Number(dbName));
    const storeStr  = UTF8ToString(Number(storeName));
    const keyStr    = UTF8ToString(Number(key));
    const destStr   = UTF8ToString(Number(destPath));
    const tokenStr  = UTF8ToString(Number(token));
    console.log("[IDB] File loading; db: ", dbNameStr, ", store: ", storeStr, ", fileDest: ", destStr, ", key: ", keyStr );
    const req = indexedDB.open(dbNameStr);
    req.onsuccess = e => {
        const db = e.target.result;
        let tx;
        let getReq;
        try {
            tx = db.transaction(storeStr, "readonly");
            getReq = tx.objectStore(storeStr).get(keyStr);
        } catch (err) {
            db.close();
            console.error("[IDB] Load error:", err);
            ccall("emsReadIndexedDBFileCallback", "number", ["string","string"], [err.message || "Load error", tokenStr]);
            return;
        }
        db.close();
        getReq.onsuccess = () => {
            if (!getReq.result) {
                console.warn("[IDB] File not found:", keyStr);
                ccall("emsReadIndexedDBFileCallback", "number", ["string","string"], ["File not found", tokenStr]);
                return;
            }
            FS.writeFile(destStr, new Uint8Array(getReq.result));
            console.log("[IDB] Loaded:", keyStr, "->", destStr);
            ccall("emsReadIndexedDBFileCallback", "number", ["string","string"], ["", tokenStr]);
        };
        // a failed request aborts the transaction too; reported here once, not twice under a token a newer read may reuse
        tx.onabort = () => {
            console.error("[IDB] Load aborted:", tx.error);
            ccall("emsReadIndexedDBFileCallback", "number", ["string","string"], [tx.error?.message || "Load aborted", tokenStr]);
        };
    };
    req.onerror = () => {
        console.error("[IDB] DB open error while loading:", req.error);
        ccall("emsReadIndexedDBFileCallback", "number", ["string","string"], [req.error?.message || "DB open error", tokenStr]);
    };
});

EM_JS(void, delete_file_in_idb, (const char* dbName, const char* storeName, const char* key, const char* token), {
    const dbNameStr = UTF8ToString(Number(dbName));
    const storeStr  = UTF8ToString(Number(storeName));
    const keyStr    = UTF8ToString(Number(key));
    const tokenStr  = UTF8ToString(Number(token));
    console.log("[IDB] File deleting; db: ", dbNameStr, ", store: ", storeStr, ", key: ", keyStr );
    const req = indexedDB.open(dbNameStr);
    req.onsuccess = e => {
        const db = e.target.result;
        let tx;
        try {
            tx = db.transaction(storeStr, "readwrite");
            tx.objectStore(storeStr).delete(keyStr);
        } catch (err) {
            db.close();
            console.error("[IDB] Delete error:", err);
            ccall("emsDeleteIndexedDBFileCallback", "number", ["string","string"], [err.message || "Delete error", tokenStr]);
            return;
        }
        db.close();
        tx.oncomplete = () => {
            console.log("[IDB] Deleted:", keyStr);
            ccall("emsDeleteIndexedDBFileCallback", "number", ["string","string"], ["", tokenStr]);
        };
        tx.onabort = () => {
            console.error("[IDB] Delete aborted:", tx.error);
            ccall("emsDeleteIndexedDBFileCallback", "number", ["string","string"], [tx.error?.message || "Delete aborted", tokenStr]);
        };
    };
    req.onerror = () => {
        console.error("[IDB] DB open error while deleting:", req.error);
        ccall("emsDeleteIndexedDBFileCallback", "number", ["string","string"], [req.error?.message || "DB open error", tokenStr]);
    };
});

// clang-format on

class IndexedDBManager
{
public:
    static IndexedDBManager& instance()
    {
        static IndexedDBManager manager;
        return manager;
    }

    void ensurePersistentStorage(
        const std::function<void( bool granted, const std::optional<std::string>& error )>& callback )
    {
        if ( callback )
        {
            std::lock_guard<std::mutex> lock( mutex_ );
            persistCb_ = callback;
        }
        ensure_persistent_storage();
    }

    void deleteDatabase(
        const std::string& dbName, const std::function<void( const std::optional<std::string>& error )>& callback )
    {
        if ( callback )
        {
            std::lock_guard<std::mutex> lock( mutex_ );
            dbCb_[dbName] = callback;
        }
        delete_database( dbName.c_str(), dbName.c_str() );
    }

    void claimDatabase(
        const std::string& dbName, const std::string& namePrefix, const std::string& unclaimedPrefix,
        const std::function<void( const std::optional<std::string>& error )>& callback )
    {
        // the startup claim may still be running when the export claims again
        std::string token;
        {
            std::lock_guard<std::mutex> lock( mutex_ );
            token = dbName + ":claim" + std::to_string( ++claimCount_ );
            if ( callback )
                dbCb_[token] = callback;
        }
        claim_database( dbName.c_str(), namePrefix.c_str(), unclaimedPrefix.c_str(), token.c_str() );
    }

    void clearDatabase(
        const std::string& dbName, const std::function<void( const std::optional<std::string>& error )>& callback )
    {
        const std::string token = dbName + ":clear";
        if ( callback )
        {
            std::lock_guard<std::mutex> lock( mutex_ );
            dbCb_[token] = callback;
        }
        clear_database( dbName.c_str(), token.c_str() );
    }

    void createStore(
        const std::string& dbName, const std::string& storeName,
        const std::function<void( const std::optional<std::string>& error )>& callback )
    {
        const std::string token = dbName + "/" + storeName + ":create";
        if ( callback )
        {
            std::lock_guard<std::mutex> lock( mutex_ );
            storeCb_[token] = callback;
        }
        create_store( dbName.c_str(), storeName.c_str(), token.c_str() );
    }

    void deleteStore(
        const std::string& dbName, const std::string& storeName,
        const std::function<void( const std::optional<std::string>& error )>& callback )
    {
        const std::string token = dbName + "/" + storeName + ":delete";
        if ( callback )
        {
            std::lock_guard<std::mutex> lock( mutex_ );
            storeCb_[token] = callback;
        }
        delete_store( dbName.c_str(), storeName.c_str(), token.c_str() );
    }

    void saveFile(
        const std::string& dbName, const std::string& storeName, const std::string& key, const std::string& filePath,
        const std::function<void( const std::optional<std::string>& error )>& callback )
    {
        const std::string token = makeToken_( dbName, storeName, key );
        if ( callback )
        {
            std::lock_guard<std::mutex> lock( mutex_ );
            saveCb_[token] = callback;
        }
        save_file_to_idb( dbName.c_str(), storeName.c_str(), filePath.c_str(), key.c_str(), token.c_str() );
    }

    void readFile(
        const std::string& dbName, const std::string& storeName, const std::string& key, const std::string& destPath,
        const std::function<void( const std::optional<std::string>& error )>& callback )
    {
        const std::string token = makeToken_( dbName, storeName, key );
        if ( callback )
        {
            std::lock_guard<std::mutex> lock( mutex_ );
            readCb_[token] = callback;
        }
        load_file_from_idb( dbName.c_str(), storeName.c_str(), key.c_str(), destPath.c_str(), token.c_str() );
    }

    void deleteFile(
        const std::string& dbName, const std::string& storeName, const std::string& key,
        const std::function<void( const std::optional<std::string>& error )>& callback )
    {
        const std::string token = makeToken_( dbName, storeName, key );
        if ( callback )
        {
            std::lock_guard<std::mutex> lock( mutex_ );
            deleteCb_[token] = callback;
        }
        delete_file_in_idb( dbName.c_str(), storeName.c_str(), key.c_str(), token.c_str() );
    }

    void onPersistCompleted( bool granted, const char* error )
    {
        std::function<void( bool granted, const std::optional<std::string>& )> callback;
        {
            std::lock_guard<std::mutex> lock( mutex_ );
            callback = std::move( persistCb_ );
            persistCb_ = nullptr;
        }
        if ( callback )
        {
            callback(
                granted,
                error && strlen( error ) > 0 ? std::optional<std::string>( std::string( error ) ) : std::nullopt );
        }
    }
    void onDatabaseCompleted( const char* error, const char* dbName ) { invokeCallback_( dbCb_, error, dbName ); }
    void onStoreCompleted( const char* error, const char* token ) { invokeCallback_( storeCb_, error, token ); }
    void onSaveFileCompleted( const char* error, const char* token ) { invokeCallback_( saveCb_, error, token ); }
    void onReadFileCompleted( const char* error, const char* token ) { invokeCallback_( readCb_, error, token ); }
    void onDeleteFileCompleted( const char* error, const char* token ) { invokeCallback_( deleteCb_, error, token ); }
private:
    IndexedDBManager() = default;
    ~IndexedDBManager() = default;

    std::string makeToken_( const std::string& db, const std::string& store, const std::string& key )
    {
        return db + "/" + store + "/" + key;
    }

    void invokeCallback_(
        std::unordered_map<std::string, std::function<void( const std::optional<std::string>& )>>& map,
        const char* error, const char* token )
    {
        std::function<void( const std::optional<std::string>& )> callback;
        const std::string tokenStr = token;
        {
            std::lock_guard<std::mutex> lock( mutex_ );
            auto it = map.find( tokenStr );
            if ( it == map.end() )
                return;
            callback = std::move( it->second );
            map.erase( it );
        }
        if ( error && strlen( error ) > 0 )
        {
            callback( std::string( error ) );
        }
        else
        {
            callback( std::nullopt );
        }
    }

    std::function<void( bool granted, const std::optional<std::string>& )> persistCb_;
    std::unordered_map<std::string, std::function<void( const std::optional<std::string>& )>> dbCb_;
    std::unordered_map<std::string, std::function<void( const std::optional<std::string>& )>> storeCb_;
    std::unordered_map<std::string, std::function<void( const std::optional<std::string>& )>> saveCb_;
    std::unordered_map<std::string, std::function<void( const std::optional<std::string>& )>> readCb_;
    std::unordered_map<std::string, std::function<void( const std::optional<std::string>& )>> deleteCb_;
    size_t claimCount_ = 0;
    std::mutex mutex_;
};

extern "C"
{
EMSCRIPTEN_KEEPALIVE int emsStoragePersistCallback( int granted, const char* error )
{
    IndexedDBManager::instance().onPersistCompleted( granted != 0, error );
    return 0;
}

EMSCRIPTEN_KEEPALIVE int emsDatabaseCallback( const char* error, const char* token )
{
    IndexedDBManager::instance().onDatabaseCompleted( error, token );
    return 0;
}

EMSCRIPTEN_KEEPALIVE int emsStoreCallback( const char* error, const char* token )
{
    IndexedDBManager::instance().onStoreCompleted( error, token );
    return 0;
}

EMSCRIPTEN_KEEPALIVE int emsSaveIndexedDBFileCallback( const char* error, const char* token )
{
    IndexedDBManager::instance().onSaveFileCompleted( error, token );
    return 0;
}

EMSCRIPTEN_KEEPALIVE int emsReadIndexedDBFileCallback( const char* error, const char* token )
{
    IndexedDBManager::instance().onReadFileCompleted( error, token );
    return 0;
}

EMSCRIPTEN_KEEPALIVE int emsDeleteIndexedDBFileCallback( const char* error, const char* token )
{
    IndexedDBManager::instance().onDeleteFileCompleted( error, token );
    return 0;
}
}

namespace IndexedDB
{

void ensurePersistentStorage(
    const std::function<void( bool granted, const std::optional<std::string>& error )>& callback )
{
    IndexedDBManager::instance().ensurePersistentStorage( callback );
}

void deleteDatabase(
    const std::string& name, const std::function<void( const std::optional<std::string>& error )>& callback )
{
    IndexedDBManager::instance().deleteDatabase( name, callback );
}

void claimDatabase(
    const std::string& name, const std::string& namePrefix, const std::string& unclaimedPrefix,
    const std::function<void( const std::optional<std::string>& error )>& callback )
{
    IndexedDBManager::instance().claimDatabase( name, namePrefix, unclaimedPrefix, callback );
}

void clearDatabase(
    const std::string& name, const std::function<void( const std::optional<std::string>& error )>& callback )
{
    IndexedDBManager::instance().clearDatabase( name, callback );
}

void createStore(
    const std::string& dbName, const std::string& storeName,
    const std::function<void( const std::optional<std::string>& error )>& callback )
{
    IndexedDBManager::instance().createStore( dbName, storeName, callback );
}

void deleteStore(
    const std::string& dbName, const std::string& storeName,
    const std::function<void( const std::optional<std::string>& error )>& callback )
{
    IndexedDBManager::instance().deleteStore( dbName, storeName, callback );
}

void saveFile(
    const std::string& dbName, const std::string& storeName, const std::string& key, const std::string& filePath,
    const std::function<void( const std::optional<std::string>& error )>& callback )
{
    IndexedDBManager::instance().saveFile( dbName, storeName, key, filePath, callback );
}

void readFile(
    const std::string& dbName, const std::string& storeName, const std::string& key, const std::string& destPath,
    const std::function<void( const std::optional<std::string>& error )>& callback )
{
    IndexedDBManager::instance().readFile( dbName, storeName, key, destPath, callback );
}

void deleteFile(
    const std::string& dbName, const std::string& storeName, const std::string& key,
    const std::function<void( const std::optional<std::string>& error )>& callback )
{
    IndexedDBManager::instance().deleteFile( dbName, storeName, key, callback );
}

} // namespace IndexedDB

#else

namespace IndexedDB
{

void ensurePersistentStorage(
    const std::function<void( bool granted, const std::optional<std::string>& error )>& callback )
{
    if ( callback )
    {
        callback( false, std::nullopt );
    }
}

void deleteDatabase(
    const std::string&, const std::function<void( const std::optional<std::string>& error )>& callback )
{
    if ( callback )
    {
        callback( std::nullopt );
    }
}

void claimDatabase(
    const std::string&, const std::string&, const std::string&,
    const std::function<void( const std::optional<std::string>& error )>& callback )
{
    if ( callback )
    {
        callback( std::nullopt );
    }
}

void clearDatabase( const std::string&, const std::function<void( const std::optional<std::string>& error )>& callback )
{
    if ( callback )
    {
        callback( std::nullopt );
    }
}

void createStore(
    const std::string&, const std::string&,
    const std::function<void( const std::optional<std::string>& error )>& callback )
{
    if ( callback )
    {
        callback( std::nullopt );
    }
}

void deleteStore(
    const std::string&, const std::string&,
    const std::function<void( const std::optional<std::string>& error )>& callback )
{
    if ( callback )
    {
        callback( std::nullopt );
    }
}

void saveFile(
    const std::string&, const std::string&, const std::string&, const std::string&,
    const std::function<void( const std::optional<std::string>& error )>& callback )
{
    if ( callback )
    {
        callback( std::nullopt );
    }
}

void readFile(
    const std::string&, const std::string&, const std::string&, const std::string&,
    const std::function<void( const std::optional<std::string>& error )>& callback )
{
    if ( callback )
    {
        callback( std::nullopt );
    }
}

void deleteFile(
    const std::string&, const std::string&, const std::string&,
    const std::function<void( const std::optional<std::string>& error )>& callback )
{
    if ( callback )
    {
        callback( std::nullopt );
    }
}

} // namespace IndexedDB

#endif // EMSCRIPTEN
