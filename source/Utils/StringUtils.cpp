#include "StringUtils.h"

#include "Logs.h"

#include "MRMesh/MRStringConvert.h"

#include <algorithm>
#include <cassert>
#include <cctype>
#include <chrono>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cwctype>
#include <iomanip>
#include <sstream>
#include <string_view>

namespace
{

struct SuffixResult
{
    bool hasZone;
    int offsetSec;
};

// a byte that begins a character: anything but a continuation byte 10xxxxxx
bool sStartsUtf8Character( const char c )
{
    return ( static_cast<unsigned char>( c ) & 0xC0 ) != 0x80;
}

// The count of a modifier, written in @p text whole, one or two digits; none for anything else: a mistyped
// ${Stage:0999} would put a thousand characters into an engraving
std::optional<size_t> sParseCount( const std::string_view text )
{
    if ( text.empty() || text.size() > 2 )
        return {};
    size_t count = 0;
    for ( const char c : text )
    {
        if ( c < '0' || c > '9' )
            return {};
        count = count * 10 + size_t( c - '0' );
    }
    return count;
}

// what broken UTF-8 decodes to: no space, so nospaces keeps it as it is
constexpr char32_t cReplacementCharacter = 0xFFFD;

// What nospaces drops: the spaces of ASCII and of Unicode, and the invisible characters a name copied from Word or a
// web page brings
struct CodePointRange
{
    char32_t first;
    char32_t last;
};
constexpr CodePointRange cSpacesAndInvisible[] = {
    { 0x00, 0x20 }, // the controls and the space of ASCII
    { 0x7F, 0xA0 }, // DEL, the C1 controls (U+0085 among them), the no-break space
    { 0xAD, 0xAD }, // soft hyphen
    { 0x034F, 0x034F }, // combining grapheme joiner
    { 0x061C, 0x061C }, // Arabic letter mark
    { 0x1680, 0x1680 }, // Ogham space mark
    { 0x180E, 0x180E }, // Mongolian vowel separator
    // not U+200C and U+200D: the joiners spell a Persian or an Indic name
    { 0x2000, 0x200B }, // the typographic spaces, the zero-width one
    { 0x200E, 0x200F }, // the marks of left to right and right to left
    { 0x2028, 0x2029 }, // the separators of lines and paragraphs
    { 0x202F, 0x202F }, // narrow no-break space: French typography, Word
    { 0x205F, 0x2064 }, // medium mathematical space, word joiner, the invisible operators
    { 0x3000, 0x3000 }, // ideographic space of a Chinese name
    { 0xFEFF, 0xFEFF }, // zero-width no-break space, a byte order mark
};

// The code point of one character - its lead byte and the continuation bytes after it, as utf8Length counts them.
// MeshLib's decoder makes broken UTF-8 - an overlong form, a surrogate, a bad tail - U+FFFD; so is a character it would
// read otherwise than these bytes, a lead byte that announces another length or none
char32_t sCodePoint( const std::string_view character )
{
    const auto [codePoint, read] = MR::utf8ToCodepoint( character.data(), character.size() );
    return read == character.size() ? codePoint : cReplacementCharacter;
}

// A space or an invisible character, whatever the locale
bool sIsSpace( const char32_t c )
{
    return std::ranges::any_of(
        cSpacesAndInvisible, [c]( const CodePointRange& range ) { return c >= range.first && c <= range.last; } );
}

// The value without its spaces, each dropped whole: a letter keeps all its bytes
std::string sRemoveSpaces( const std::string& value )
{
    std::string result;
    result.reserve( value.size() );
    for ( size_t i = 0; i < value.size(); )
    {
        size_t end = i + 1;
        while ( end < value.size() && !sStartsUtf8Character( value[end] ) )
            ++end;
        const std::string_view character( value.data() + i, end - i );
        if ( !sIsSpace( sCodePoint( character ) ) )
            result.append( character );
        i = end;
    }
    return result;
}

// One modifier of a placeholder ${Key:modifier}: "digits" keeps the digits only, "nospaces" drops the spaces, "+N" the
// first N characters, "-N" the last N, "0N" pads with zeros on the left to N characters. An unknown one leaves the
// value as it is, and says so
std::string sApplyPlaceholderModifier( std::string value, const std::string_view modifier )
{
    if ( modifier == "digits" )
    {
        std::erase_if( value, []( const char c ) { return c < '0' || c > '9'; } );
        return value;
    }
    // the spaces of a name of several words, before its first characters are taken: De la Cruz +3 is "De ", not "Del"
    if ( modifier == "nospaces" )
        return sRemoveSpaces( value );
    // +N, -N and 0N count characters, not bytes: a Cyrillic or a Chinese name is not cut in the middle of a letter
    if ( modifier.size() > 1 && modifier.front() == '+' )
    {
        if ( const auto count = sParseCount( modifier.substr( 1 ) ) )
            return Utils::Strings::utf8Head( value, *count );
    }
    if ( modifier.size() > 1 && modifier.front() == '-' )
    {
        if ( const auto count = sParseCount( modifier.substr( 1 ) ) )
            return Utils::Strings::utf8Tail( value, *count );
    }
    if ( modifier.size() > 1 && modifier.front() == '0' )
    {
        if ( const auto width = sParseCount( modifier.substr( 1 ) ) )
        {
            const auto length = Utils::Strings::utf8Length( value );
            return length < *width ? std::string( *width - length, '0' ) + value : value;
        }
    }
    Logs::warn( "Placeholder modifier '{}' is unknown, the value is left as it is", modifier );
    return value;
}

// Value of one hex digit, -1 when it is not one
int sHexDigit( const char c )
{
    if ( c >= '0' && c <= '9' )
        return c - '0';
    if ( c >= 'a' && c <= 'f' )
        return c - 'a' + 10;
    if ( c >= 'A' && c <= 'F' )
        return c - 'A' + 10;
    return -1;
}

std::optional<SuffixResult> parseSuffix( std::string_view s )
{
    while ( !s.empty() && ( s.back() == ' ' || s.back() == '\t' ) )
        s.remove_suffix( 1 );

    if ( !s.empty() && s.front() == '.' )
    {
        s.remove_prefix( 1 );
        if ( s.empty() || !std::isdigit( static_cast<unsigned char>( s.front() ) ) )
            return {};
        while ( !s.empty() && std::isdigit( static_cast<unsigned char>( s.front() ) ) )
            s.remove_prefix( 1 );
    }

    if ( s.empty() )
        return SuffixResult{ false, 0 };

    if ( s == "Z" || s == "z" )
        return SuffixResult{ true, 0 };

    if ( s.front() == '+' || s.front() == '-' )
    {
        const int sign = ( s.front() == '+' ) ? 1 : -1;
        s.remove_prefix( 1 );

        int hh = 0, mm = 0;
        if ( s.size() == 5 && s[2] == ':' )
        {
            if ( !std::isdigit( static_cast<unsigned char>( s[0] ) ) ||
                 !std::isdigit( static_cast<unsigned char>( s[1] ) ) ||
                 !std::isdigit( static_cast<unsigned char>( s[3] ) ) ||
                 !std::isdigit( static_cast<unsigned char>( s[4] ) ) )
                return {};
            hh = ( s[0] - '0' ) * 10 + ( s[1] - '0' );
            mm = ( s[3] - '0' ) * 10 + ( s[4] - '0' );
        }
        else if ( s.size() == 4 )
        {
            if ( !std::isdigit( static_cast<unsigned char>( s[0] ) ) ||
                 !std::isdigit( static_cast<unsigned char>( s[1] ) ) ||
                 !std::isdigit( static_cast<unsigned char>( s[2] ) ) ||
                 !std::isdigit( static_cast<unsigned char>( s[3] ) ) )
                return {};
            hh = ( s[0] - '0' ) * 10 + ( s[1] - '0' );
            mm = ( s[2] - '0' ) * 10 + ( s[3] - '0' );
        }
        else if ( s.size() == 2 )
        {
            if ( !std::isdigit( static_cast<unsigned char>( s[0] ) ) ||
                 !std::isdigit( static_cast<unsigned char>( s[1] ) ) )
                return {};
            hh = ( s[0] - '0' ) * 10 + ( s[1] - '0' );
        }
        else
        {
            return {};
        }

        if ( hh > 23 || mm > 59 )
            return {};

        return SuffixResult{ true, sign * ( hh * 3600 + mm * 60 ) };
    }

    return {};
}

} // namespace

namespace Utils
{
namespace Strings
{
std::string toLowerAnsi( const std::string& source )
{
    std::string dest = source;
    for ( auto& c : dest )
        c = (char)std::tolower( c );

    return dest;
}

void toLowerAsciiInPlace( std::string& s )
{
    for ( char& c : s )
    {
        if ( c >= 'A' && c <= 'Z' )
            c = static_cast<char>( c - 'A' + 'a' );
    }
}

std::string trimAscii( std::string s )
{
    while ( !s.empty() && static_cast<unsigned char>( s.back() ) <= 32 )
        s.pop_back();
    size_t i = 0;
    while ( i < s.size() && static_cast<unsigned char>( s[i] ) <= 32 )
        ++i;
    return s.substr( i );
}

std::wstring toLower( const std::wstring& source )
{
    std::optional<std::string> currentLocal;
    if ( auto locale = std::setlocale( LC_ALL, nullptr ) )
        currentLocal = std::string( locale );

    std::setlocale( LC_ALL, "en_US.utf8" );

    std::wstring dest = source;
    for ( auto& c : dest )
        c = (wchar_t)std::towlower( c );

    if ( currentLocal )
        std::setlocale( LC_ALL, currentLocal->c_str() );

    return dest;
}

std::string appendNewLine( const std::string& base, const std::string& appended )
{
    if ( base.empty() )
        return appended;
    return base + '\n' + appended;
}

size_t utf8Length( const std::string_view text )
{
    return size_t( std::ranges::count_if( text, sStartsUtf8Character ) );
}

// Not MR::utf8substr: it steps by the length a lead byte announces, utf8Length counts lead bytes, and on broken UTF-8
// the two would disagree; these walk the bytes the way utf8Length counts them, and copy nothing but the result
std::string utf8Head( const std::string_view text, const size_t count )
{
    size_t characters = 0;
    for ( size_t i = 0; i < text.size(); ++i )
        if ( sStartsUtf8Character( text[i] ) && characters++ == count )
            return std::string( text.substr( 0, i ) );
    return std::string( text );
}

std::string utf8Tail( const std::string_view text, const size_t count )
{
    if ( count == 0 )
        return {};
    size_t characters = 0;
    for ( size_t i = text.size(); i-- > 0; )
        if ( sStartsUtf8Character( text[i] ) && ++characters == count )
            return std::string( text.substr( i ) );
    return std::string( text );
}

std::string replacePlaceholders(
    const std::string& input, const std::unordered_map<std::string, std::string>& placeholdersMap,
    const PlaceholderValueFinish& finishValue )
{
    std::string result;
    for ( size_t i = 0; i < input.size(); )
    {
        if ( input[i] == '$' && i + 1 < input.size() && input[i + 1] == '{' )
        {
            size_t end = input.find( '}', i + 2 );
            if ( end != std::string::npos )
            {
                // ${Key} or ${Key:modifier:modifier}, the modifiers applied left to right
                const std::string_view placeholder( input.data() + i + 2, end - ( i + 2 ) );
                const auto keyEnd = placeholder.find( ':' );
                const std::string key( placeholder.substr( 0, keyEnd ) );
                auto it = placeholdersMap.find( key );
                if ( it != placeholdersMap.end() )
                {
                    std::string value = it->second;
                    for ( auto rest = keyEnd == std::string_view::npos ? std::string_view{}
                                                                       : placeholder.substr( keyEnd + 1 );
                          !rest.empty(); )
                    {
                        const auto modifierEnd = rest.find( ':' );
                        value = sApplyPlaceholderModifier( std::move( value ), rest.substr( 0, modifierEnd ) );
                        rest =
                            modifierEnd == std::string_view::npos ? std::string_view{} : rest.substr( modifierEnd + 1 );
                    }
                    if ( finishValue )
                        value = finishValue( key, std::move( value ) );
                    result += value;
                }
                else
                {
                    result += input.substr( i, end - i + 1 );
                }
                i = end + 1;
                continue;
            }
        }
        result.push_back( input[i] );
        i++;
    }
    return result;
}

std::vector<std::string> splitAndReplacePlaceholders(
    const std::string& text, const char delim, const std::unordered_map<std::string, std::string>& placeholdersMap )
{
    std::vector<std::string> lines;
    size_t start = 0;
    while ( true )
    {
        size_t pos = text.find( delim, start );
        std::string line = ( pos == std::string::npos ) ? text.substr( start ) : text.substr( start, pos - start );

        if ( !line.empty() )
        {
            lines.push_back( replacePlaceholders( line, placeholdersMap ) );
        }

        if ( pos == std::string::npos )
            break;
        start = pos + 1;
    }
    return lines;
}

std::vector<std::string> splitText( const std::string& text, const char delim )
{
    std::vector<std::string> lines;
    size_t start = 0;

    while ( true )
    {
        size_t pos = text.find( delim, start );
        std::string line = ( pos == std::string::npos ) ? text.substr( start ) : text.substr( start, pos - start );

        if ( !line.empty() )
        {
            lines.push_back( line );
        }

        if ( pos == std::string::npos )
            break;
        start = pos + 1;
    }

    return lines;
}

std::vector<std::string> splitAndTrim( const std::string& text, const char delim )
{
    constexpr std::string_view kWhitespace = " \t\r\n";
    std::vector<std::string> tokens;
    for ( std::string_view rest{ text }; !rest.empty(); )
    {
        const auto sep = rest.find( delim );
        const auto token = rest.substr( 0, sep );
        const auto start = token.find_first_not_of( kWhitespace );
        if ( start != std::string_view::npos )
            tokens.emplace_back( token.substr( start, token.find_last_not_of( kWhitespace ) - start + 1 ) );
        if ( sep == std::string_view::npos )
            break;
        rest.remove_prefix( sep + 1 );
    }
    return tokens;
}

std::string percentEncode( const std::string_view text )
{
    static constexpr char hex[] = "0123456789ABCDEF";
    const auto isUnreserved = []( const unsigned char c )
    {
        return ( c >= 'A' && c <= 'Z' ) || ( c >= 'a' && c <= 'z' ) || ( c >= '0' && c <= '9' ) || c == '-' ||
            c == '_' || c == '.' || c == '~';
    };

    std::string encoded;
    encoded.reserve( text.size() );
    for ( const unsigned char c : text )
    {
        if ( isUnreserved( c ) )
        {
            encoded += char( c );
            continue;
        }
        encoded += '%';
        encoded += hex[c >> 4];
        encoded += hex[c & 0x0F];
    }
    return encoded;
}

std::string percentDecode( const std::string_view text )
{
    std::string decoded;
    decoded.reserve( text.size() );
    for ( size_t i = 0; i < text.size(); ++i )
    {
        int high = -1;
        int low = -1;
        if ( text[i] == '%' && i + 2 < text.size() )
        {
            high = sHexDigit( text[i + 1] );
            low = sHexDigit( text[i + 2] );
        }
        if ( high < 0 || low < 0 )
        {
            decoded += text[i];
            continue;
        }
        decoded += char( high * 16 + low );
        i += 2;
    }
    return decoded;
}

std::vector<std::pair<std::string, std::string>> parseUrlQuery( std::string_view query )
{
    if ( !query.empty() && query.front() == '?' )
        query.remove_prefix( 1 );

    std::vector<std::pair<std::string, std::string>> params;
    while ( !query.empty() )
    {
        const auto pairEnd = query.find( '&' );
        const auto pair = query.substr( 0, pairEnd );
        if ( !pair.empty() )
        {
            const auto eq = pair.find( '=' );
            params.emplace_back(
                percentDecode( pair.substr( 0, eq ) ),
                eq == std::string_view::npos ? std::string{} : percentDecode( pair.substr( eq + 1 ) ) );
        }
        if ( pairEnd == std::string_view::npos )
            break;
        query.remove_prefix( pairEnd + 1 );
    }
    return params;
}

std::optional<std::tm> parseIso8601ToLocalTm( const std::string& s )
{
    if ( s.empty() )
        return {};

    std::tm tmRec{};
    std::istringstream iss( s );
    iss.imbue( std::locale::classic() );
    iss >> std::get_time( &tmRec, "%Y-%m-%dT%H:%M:%S" );
    if ( iss.fail() )
        return {};

    std::string tail;
    std::getline( iss, tail );

    const auto suffix = parseSuffix( tail );
    if ( !suffix )
        return {};

    std::time_t epoch;
    if ( suffix->hasZone )
    {
        tmRec.tm_isdst = 0;
#ifdef _WIN32
        const std::time_t utc = _mkgmtime( &tmRec );
#else
        const std::time_t utc = timegm( &tmRec );
#endif
        if ( utc == static_cast<std::time_t>( -1 ) )
            return {};
        epoch = utc - static_cast<std::time_t>( suffix->offsetSec );
    }
    else
    {
        tmRec.tm_isdst = -1;
        epoch = std::mktime( &tmRec );
        if ( epoch == static_cast<std::time_t>( -1 ) )
            return {};
    }

    std::tm out{};
#ifdef _WIN32
    if ( localtime_s( &out, &epoch ) != 0 )
        return {};
#else
    if ( localtime_r( &epoch, &out ) == nullptr )
        return {};
#endif
    return out;
}

std::string nowIso8601Utc()
{
    const auto now = std::chrono::system_clock::now();
    const auto timestamp = std::chrono::system_clock::to_time_t( now );
    const auto micros =
        std::chrono::duration_cast<std::chrono::microseconds>( now.time_since_epoch() ).count() % 1000000;
    std::tm utc{};
#ifdef _WIN32
    if ( gmtime_s( &utc, &timestamp ) != 0 )
        return {};
#else
    if ( gmtime_r( &timestamp, &utc ) == nullptr )
        return {};
#endif

    std::ostringstream out;
    out.imbue( std::locale::classic() );
    out << std::put_time( &utc, "%Y-%m-%dT%H:%M:%S" ) << '.' << std::setw( 6 ) << std::setfill( '0' ) << micros << 'Z';
    return out.str();
}

std::string localTimeToIso8601Utc( const std::string& localTime )
{
    if ( localTime.empty() )
        return {};

    // sscanf, not std::get_time: MSVC get_time stops at end of input without failing and lets bare date through
    int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
    char separator = 0, tail = 0;
    if ( std::sscanf(
             localTime.c_str(), "%d-%d-%d%c%d:%d:%d%c", &year, &month, &day, &separator, &hour, &minute, &second,
             &tail ) != 7 ||
         ( separator != ' ' && separator != 'T' ) || month < 1 || month > 12 || day < 1 || day > 31 || hour < 0 ||
         hour > 23 || minute < 0 || minute > 59 || second < 0 || second > 60 )
        return {};

    std::tm tmRec{};
    tmRec.tm_year = year - 1900;
    tmRec.tm_mon = month - 1;
    tmRec.tm_mday = day;
    tmRec.tm_hour = hour;
    tmRec.tm_min = minute;
    tmRec.tm_sec = second;
    tmRec.tm_isdst = -1; // let the library say whether the summer time was on back then
    const std::time_t epoch = std::mktime( &tmRec );
    if ( epoch == static_cast<std::time_t>( -1 ) )
        return {};

    std::tm utc{};
#ifdef _WIN32
    if ( gmtime_s( &utc, &epoch ) != 0 )
        return {};
#else
    if ( gmtime_r( &epoch, &utc ) == nullptr )
        return {};
#endif

    std::ostringstream out;
    out.imbue( std::locale::classic() );
    out << std::put_time( &utc, "%Y-%m-%dT%H:%M:%S" ) << ".000000Z"; // same form as nowIso8601Utc
    return out.str();
}

std::string toIso8601Utc( const std::string& time )
{
    if ( time.empty() )
        return time;
    if ( time.back() == 'Z' )
        // UTC written before times got microseconds: same form as the rest
        return time.find( '.' ) == std::string::npos ? time.substr( 0, time.size() - 1 ) + ".000000Z" : time;
    return localTimeToIso8601Utc( time );
}

std::string iso8601UtcToLocalTime( const std::string& time )
{
    if ( time.empty() || time.back() != 'Z' )
        return time;

    const auto local = parseIso8601ToLocalTm( time );
    if ( !local )
    {
        // drawn every frame, so it whispers: whoever wrote such a time is the one to shout about it
        Logs::trace( "Cannot read the UTC time \"{}\"", time );
        return time;
    }

    std::ostringstream out;
    out.imbue( std::locale::classic() );
    out << std::put_time( &( *local ), "%Y-%m-%d %H:%M:%S" );
    return out.str();
}

std::string formatTimeFromJSTime( const std::string& givenTime, const std::string& requiredTimeFormat )
{
    const std::string badTimeRecord = "-";
    const auto tm = parseIso8601ToLocalTm( givenTime );
    if ( !tm )
    {
        if ( !givenTime.empty() )
            Logs::error( "Cannot parse JS time \"{}\"", givenTime );
        return badTimeRecord;
    }
    std::ostringstream oss;
    oss << std::put_time( &( *tm ), requiredTimeFormat.c_str() );
    return oss.str();
}

std::string roundToString( const float value, const std::string& postfix, const int precision )
{
    if ( fabs( value ) > 999999 )
    {
        assert( false );
        return "inf";
    }

    std::string nils( (size_t)precision, '0' );

    std::ostringstream osstr;
    osstr << std::fixed;
    osstr.precision( precision );
    osstr << value;

    std::string res = osstr.str();
    if ( res.compare( "-0." + nils ) == 0 )
        return "0." + nils + postfix;

    return res + postfix;
}

} // namespace Strings
} // namespace Utils
