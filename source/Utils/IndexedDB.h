#pragma once

#include "exports.h"

#include <functional>
#include <optional>
#include <string>

namespace IndexedDB
{

// starts the error of a write that does not fit the storage quota of the origin
inline constexpr const char* QUOTA_EXCEEDED_ERROR = "QuotaExceededError";

UTILS_API void ensurePersistentStorage(
    const std::function<void( bool granted, const std::optional<std::string>& error )>& callback );
UTILS_API void deleteDatabase(
    const std::string& name, const std::function<void( const std::optional<std::string>& error )>& callback );
// Marks @p name as used by this tab while it lives and deletes the databases of @p namePrefix no live tab uses, and
// those of @p unclaimedPrefix (named <prefix><creation time, ms>-<id>) older than any export
UTILS_API void claimDatabase(
    const std::string& name, const std::string& namePrefix, const std::string& unclaimedPrefix,
    const std::function<void( const std::optional<std::string>& error )>& callback );
// Empties every store of @p name without waiting for other connections, as a deletion would; a missing one stays
// missing
UTILS_API void clearDatabase(
    const std::string& name, const std::function<void( const std::optional<std::string>& error )>& callback );
UTILS_API void createStore(
    const std::string& dbName, const std::string& storeName,
    const std::function<void( const std::optional<std::string>& error )>& callback );
UTILS_API void deleteStore(
    const std::string& dbName, const std::string& storeName,
    const std::function<void( const std::optional<std::string>& error )>& callback );
UTILS_API void saveFile(
    const std::string& dbName, const std::string& storeName, const std::string& key, const std::string& filePath,
    const std::function<void( const std::optional<std::string>& error )>& callback );
UTILS_API void readFile(
    const std::string& dbName, const std::string& storeName, const std::string& key, const std::string& destPath,
    const std::function<void( const std::optional<std::string>& error )>& callback );
UTILS_API void deleteFile(
    const std::string& dbName, const std::string& storeName, const std::string& key,
    const std::function<void( const std::optional<std::string>& error )>& callback );

class Database
{};

} // namespace IndexedDB
