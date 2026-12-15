#include "PathUtils.h"

#include "FatalErrors.h"
#include "StringUtils.h"

#include "MRMesh/MRStringConvert.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <string_view>

namespace PathUtils
{

std::string pathToString( const std::filesystem::path& path, const bool forwardSlashes )
{
    if ( forwardSlashes )
        return MR::asString( path.generic_u8string() );
    return MR::utf8string( path );
}

std::filesystem::path stringToPath( const std::string& pathStr )
{
    auto path = MR::pathFromUtf8( pathStr );
    path.make_preferred();
    return path;
}

void truncateUtf8( std::string& s, size_t maxBytes )
{
    if ( s.size() <= maxBytes )
        return;
    size_t cut = maxBytes;
    while ( cut > 0 && ( static_cast<unsigned char>( s[cut] ) & 0xC0 ) == 0x80 )
        --cut;
    s.resize( cut );
}

namespace
{

// Windows-forbidden punctuation set; also the safe union for macOS ('/' interpreted as
// path separator, ':' treated specially) and POSIX. Kept at namespace scope so the
// replace_if lambda below doesn't need to capture it -- Clang requires explicit capture
// of constexpr locals inside no-capture lambdas, MSVC doesn't.
constexpr std::string_view kForbiddenChars = R"(<>:"/\|?*)";

bool isWindowsReservedStem( std::string_view stem )
{
    // DOS device names per https://learn.microsoft.com/windows/win32/fileio/naming-a-file
    // Comparison is case-insensitive; applies to the stem (text before the first '.') AND
    // to a name without a dot, so "CON.txt" and "CON" both trigger.
    static constexpr std::array<std::string_view, 24> reserved = { {
        "CON",  "PRN",  "AUX",  "NUL",  "COM0", "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7",
        "COM8", "COM9", "LPT0", "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9",
    } };
    if ( stem.size() < 3 || stem.size() > 4 )
        return false;
    std::array<char, 4> upper{};
    for ( size_t i = 0; i < stem.size(); ++i )
        upper[i] = static_cast<char>( std::toupper( static_cast<unsigned char>( stem[i] ) ) );
    const std::string_view upperView( upper.data(), stem.size() );
    return std::any_of(
        reserved.begin(), reserved.end(), [upperView]( std::string_view r ) { return r == upperView; } );
}

} // namespace

std::string sanitizeFilename( std::string s, size_t maxBytes )
{
    // 1) Replace control bytes (incl. DEL) and the Windows-forbidden punctuation set with '_'.
    //    `kForbiddenChars` lives at namespace scope so the lambda below has no capture.
    std::ranges::replace_if(
        s, []( unsigned char c )
        { return c < 0x20 || c == 0x7F || kForbiddenChars.find( static_cast<char>( c ) ) != std::string_view::npos; },
        '_' );

    // 2) Strip leading whitespace and trailing dots/spaces.
    //    Trailing '.' / ' ' are silently dropped by NTFS, leading to file-not-found if the
    //    caller writes "foo." and then reads "foo." back. Leading whitespace is technically
    //    legal everywhere but is almost always a copy-paste artifact.
    const auto leading = s.find_first_not_of( " \t" );
    if ( leading == std::string::npos )
        s.clear();
    else if ( leading > 0 )
        s.erase( 0, leading );
    while ( !s.empty() && ( s.back() == '.' || s.back() == ' ' ) )
        s.pop_back();

    // 3) Replace POSIX-special names "." and ".." -- they would be interpreted as the
    //    current / parent directory.
    if ( s == "." || s == ".." )
        s = "_";

    // 4) Prepend '_' if the stem matches a Windows reserved DOS device name.
    const auto dot = s.find( '.' );
    const std::string_view stem =
        dot == std::string::npos ? std::string_view( s ) : std::string_view( s ).substr( 0, dot );
    if ( isWindowsReservedStem( stem ) )
        s.insert( s.begin(), '_' );

    // 5) Truncate without splitting a UTF-8 sequence. After the truncate, re-strip trailing
    //    dot/space in case the cut left one exposed.
    truncateUtf8( s, maxBytes );
    while ( !s.empty() && ( s.back() == '.' || s.back() == ' ' ) )
        s.pop_back();

    // 6) Empty fallback.
    if ( s.empty() )
        s = "_";

    return s;
}

bool hasExtension( const std::filesystem::path& path, const FileExtension extension )
{
    auto ext = pathToString( path.extension() );
    Utils::Strings::toLowerAsciiInPlace( ext );
    switch ( extension )
    {
    case FileExtension::Zip:
        return ext == ".zip";
    case FileExtension::Json:
        return ext == ".json";
    case FileExtension::Png:
        return ext == ".png";
    case FileExtension::Jpg:
        return ext == ".jpg" || ext == ".jpeg";
    case FileExtension::Ctm:
        return ext == ".ctm";
    }
    MLHelpers::fatalError( "hasExtension: unknown FileExtension" );
}

} // namespace PathUtils
