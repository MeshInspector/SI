#pragma once

#include "exports.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <utility>
#include <vector>

// A folder kept in wasm by a database of its own. IDBFS writes a mount point back whole and deletes from its database
// whatever the tab does not hold, so a folder that tabs fill each their own - a copy of a case - is a mount point of
// its own: its database is named after its path, it is written back only when asked, in one transaction, and no other
// mount sees it. On the desktop the folder is a plain one: mounting and persisting do nothing.
namespace Utils::PersistentFolder
{

// Mounts @p folder, made if missing, over its database; with @p load reads what the database holds into it first.
// @p onDone is called once it is there - at once on the desktop, later on the main thread in wasm
UTILS_API void mount( const std::filesystem::path& folder, const bool load, std::function<void()> onDone );
UTILS_API bool isMounted( const std::filesystem::path& folder );
// Writes @p folder back to its database in one transaction and notes the time; one asked for while another runs is
// done after it. Callable from any thread
UTILS_API void persist( const std::filesystem::path& folder );
// Unmounts @p folder and deletes its database and its note; what the folder held in memory stays
UTILS_API void drop( const std::filesystem::path& folder );
// Unmounts @p folder and lets go what it held in memory; its database and its note stay, to be mounted again
UTILS_API void unmount( const std::filesystem::path& folder );

// wasm: the folders directly under @p parent kept in databases, with the time they were written back last, ms since
// the epoch, 0 when unknown; on the main thread. The desktop keeps none and answers with nothing at once
UTILS_API void list(
    const std::filesystem::path& parent,
    std::function<void( const std::vector<std::pair<std::filesystem::path, int64_t>>& folders )> onDone );

} // namespace Utils::PersistentFolder
