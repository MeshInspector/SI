#pragma once
#include "exports.h"

#include <filesystem>
#include <string>

namespace PathUtils
{

// Extensions of files the code looks for; one more is a line here and a line in hasExtension
enum class FileExtension
{
    Zip,
    Json,
    Png,
    Jpg, // ".jpeg" as well
    Ctm,
};

UTILS_API std::string pathToString( const std::filesystem::path& path, const bool forwarSlashes = true );
UTILS_API std::filesystem::path stringToPath( const std::string& pathStr );

// Whether @p path ends with @p extension, letter case ignored: "a.ZIP" is a zip
UTILS_API bool hasExtension( const std::filesystem::path& path, const FileExtension extension );

// Cuts `s` to at most `maxBytes` without splitting a UTF-8 sequence
UTILS_API void truncateUtf8( std::string& s, size_t maxBytes );

// Returns a copy of `s` that is safe to use as a filename component on every supported
// platform (Windows / macOS / iOS / Linux / Emscripten WASM). The output never contains
// a path separator, never crashes Win32 file APIs, and never silently changes when written
// to a Windows volume. Specifically the function:
//
//   - replaces any byte < 0x20 or == 0x7F (DEL) with '_'
//   - replaces the Windows-forbidden punctuation set <>:"/\|?* with '_'
//     (macOS APIs map ':' to '/' for display, and POSIX forbids '/'; so this set is the
//      union of what's unsafe on the three platforms, applied uniformly)
//   - strips leading whitespace (space / tab) and trailing dots and spaces -- Windows
//     silently drops trailing '.' and ' ', which causes subtle file-not-found bugs
//   - prepends '_' if the stem (text before the first '.') matches a Windows reserved DOS
//     device name (CON, PRN, AUX, NUL, COM0-9, LPT0-9), case-insensitive
//   - replaces the POSIX-special names "." and ".." with "_"
//   - truncates to `maxBytes` without splitting a UTF-8 sequence (default 255 matches the
//     POSIX NAME_MAX on Linux/macOS, and is below the 255-code-unit Windows name limit)
//   - returns "_" if the input sanitizes down to empty
//
// What it does NOT do (out of scope, document for the caller if needed):
//   - Unicode normalization (HFS+/APFS handle it internally, NTFS doesn't care)
//   - validating multi-component paths (this is for one filename component only)
//   - stripping a leading dot (the macOS / Linux "hidden file" convention is intentional)
UTILS_API std::string sanitizeFilename( std::string s, size_t maxBytes = 255 );

} // namespace PathUtils
