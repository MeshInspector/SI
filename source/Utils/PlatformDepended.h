#pragma once
#include "exports.h"

#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace Utils
{

namespace Platform
{

// Load dynamic libraries from the given lists. Do nothing for web (wasm uses static linkage only)
UTILS_API void loadLibraries( const std::vector<std::string>& libraries );

// Returns path to the resource directory for indirect load
UTILS_API std::filesystem::path resourceDir();

// return writable user resource folder
UTILS_API std::filesystem::path userResourceDir();

// Returns path to the directory of the executable module
UTILS_API std::filesystem::path exeDir();

// Returns path to the directory for fonts module
UTILS_API std::filesystem::path fontsDir();

enum class FontSource
{
    BuiltIn, // ours in resource/fonts, then the application's fonts (fontsDir)
    All, // account's copy in userResourceDir()/fonts first, then the built-in ones
};

// Font by file name; only file name counts, so older "resource/X.ttf" still works
UTILS_API std::filesystem::path findFontFile(
    const std::filesystem::path& fontName, const FontSource source = FontSource::All );

// File names of the fonts findFontFile can find in the same folders, each once, sorted
UTILS_API std::vector<std::string> listFontFiles( const FontSource source = FontSource::All );

// Path to our executable, symlinks resolved; empty when system gives none, "/" in wasm
[[nodiscard]] UTILS_API std::filesystem::path getExecutableFilePath();

UTILS_API void mountFolder(
    const std::filesystem::path& folder, std::function<void()> callbackAfterSyncronized = nullptr );
UTILS_API void syncFolder();
UTILS_API void unmountFolder( const std::filesystem::path& folder );

// Reads window.localStorage[key] on wasm builds; returns an empty string off-web or if the key is
// absent. Must be called on the browser main thread (where localStorage is available).
UTILS_API std::string getLocalStorageItem( const char* key );

// Removes window.localStorage[key] on wasm builds; no-op off-web. Must be called on the browser main
// thread.
UTILS_API void removeLocalStorageItem( const char* key );

// Combines two hash values using the "golden ratio" constant.
// Automatically selects 32-bit or 64-bit version depending on platform / compiler.
UTILS_API size_t combineHash( size_t h1, size_t h2 ) noexcept;

class TaskLoop
{
public:
    UTILS_API TaskLoop();
    UTILS_API ~TaskLoop();
    UTILS_API void start( std::function<bool()> callback, int repeatEveryMs );
    UTILS_API void stop();
    UTILS_API void runLastAndStop();
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace Platform

} // namespace Utils
