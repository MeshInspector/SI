#pragma once
#include "exports.h"

#ifdef _WIN32
#include <windows.h>
using NativePlatformProcessHandle = HANDLE;
#else
#include <sys/types.h>
using NativePlatformProcessHandle = pid_t;
#endif

#include <filesystem>
#include <future>
namespace Platform
{

// Invokes an executable asynchronously. Throws an exception on failure.
// Parameters:
//   - path: The file path to the executable that needs to be invoked.
//   - args: A vector of command-line arguments to be passed to the executable (optional).
//   - background: If true, the application will run in the background, with minimized or no UI interaction.
// Returns:
//   - A NativePlatformProcessHandle representing the running process. The caller is responsible for managing this
//   handle as per platform-specific requirements.
// Exceptions:
//   - Throws std::runtime_error (or a derived exception) if the executable cannot be started.
UTILS_API NativePlatformProcessHandle
runProcess( const std::filesystem::path& path, std::vector<std::string> args = {}, bool background = false );

// Invokes an executable asynchronously, and returns a future that can be used to wait for the executable to close.
// Parameters:
//   - path: The file path to the executable that needs to be invoked.
//   - args: A vector of command-line arguments to be passed to the executable (optional).
//   - background: If true, the application will run in the background, with minimized or no UI interaction.
// Returns:
//   - A std::future<void> that represents the running process. The caller can use this future to wait for the process
//   to exit or handle errors asynchronously.
// Exceptions:
//   - Throws std::runtime_error (or a derived exception) immediately if the executable cannot be started.
// Notes:
//   - The exception is thrown during the function call itself, not through the future.
[[nodiscard]] UTILS_API std::future<void> runProcessAndWait(
    const std::filesystem::path& path, std::vector<std::string> args = {}, bool background = false );

// Opens the user's file explorer at a specified path.
// Parameters:
//   - path: The directory path that will be opened in the file explorer.
//   - background: If true, the file explorer will be opened in the background (minimized or out of focus).
// Throws:
//   - std::runtime_error (or a derived exception) if the file explorer cannot be launched.
// Notes:
//   - Platform-specific behavior may vary. For example, on Windows, this typically invokes File Explorer, and on
//   macOS/Linux, it invokes the default file manager.
UTILS_API void openFolderInFileExplorer( const std::filesystem::path& path, bool background = false );

// Opens a document using the default application associated with the file type on the user's system.
// Parameters:
//   - path: The file path to the document that needs to be opened.
// Throws:
//   - std::runtime_error (or a derived exception) if the document cannot be opened.
// Notes:
//   - This relies on the system's file type associations to determine which application to use.
UTILS_API void openDocument( const std::filesystem::path& path );

UTILS_API void openLink( const std::string& url );

} // namespace Platform
