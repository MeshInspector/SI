#pragma once
#include "exports.h"

#include <ctime>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

namespace Utils
{
namespace Strings
{
// Converts single-byte string using current locale. Unicode (multibyte utf8 encoding) isn't supported.
UTILS_API std::string toLowerAnsi( const std::string& source );

// In-place ASCII-only lowercasing (A-Z -> a-z). Faster than `toLowerAnsi` when the caller already owns the string.
UTILS_API void toLowerAsciiInPlace( std::string& s );

// Strips ASCII whitespace (chars with code <= 32) from both ends. Locale-agnostic; use for parsing ASCII keys.
UTILS_API std::string trimAscii( std::string s );

// Converts single-char wstring using UTF-8 locale. It's a bit safer than Ansi version, but full UTF coverage
// requires more complex solution.
UTILS_API std::wstring toLower( const std::wstring& source );

// Appends string to an existing string on new line
UTILS_API std::string appendNewLine( const std::string& base, const std::string& appended );

// The number of characters of UTF-8 @p text, and its first / last @p count characters, never a character cut in half
UTILS_API size_t utf8Length( const std::string_view text );
UTILS_API std::string utf8Head( const std::string_view text, const size_t count );
UTILS_API std::string utf8Tail( const std::string_view text, const size_t count );

// Placeholders ${Key} or ${Key:modifier:…}, modifiers left to right (digits, nospaces, +N, -N, 0N; characters counted
// in UTF-8) - ${Stage:02}, ${PatientLastName:nospaces:+3}; an unknown key stays as written. @p finishValue, if any,
// gets each value after its modifiers: a file name cuts its fields there, once the format took what it needs
using PlaceholderValueFinish = std::function<std::string( const std::string& key, std::string value )>;
UTILS_API std::string replacePlaceholders(
    const std::string& input, const std::unordered_map<std::string, std::string>& placeholdersMap,
    const PlaceholderValueFinish& finishValue = {} );
UTILS_API std::vector<std::string> splitAndReplacePlaceholders(
    const std::string& text, const char delim, const std::unordered_map<std::string, std::string>& placeholdersMap );
UTILS_API std::vector<std::string> splitText( const std::string& text, const char delim );

// Like splitText, but strips ASCII whitespace ( ' ', '\t', '\r', '\n' ) around each token.
UTILS_API std::vector<std::string> splitAndTrim( const std::string& text, const char delim );

// Percent-escapes everything a URL does not leave alone (RFC 3986 unreserved stays as it is).
UTILS_API std::string percentEncode( std::string_view text );

// Reads percent-escapes of a URL back ("%20", "%2F"). An escape that is not two hex digits is left as it
// stands, and '+' is a plus: a query of ours carries a space as "%20", the way decodeURIComponent writes it
UTILS_API std::string percentDecode( std::string_view text );

// Splits a URL query ("a=1&b=2", with or without the leading '?') into decoded key-value pairs, in the order
// they came. A key without '=' comes back with an empty value; an empty pair is dropped.
UTILS_API std::vector<std::pair<std::string, std::string>> parseUrlQuery( std::string_view query );

// Parses an ISO-8601 timestamp (Z, +HH:MM/-HH:MM offset, or bare local) and returns a std::tm in local time.
UTILS_API std::optional<std::tm> parseIso8601ToLocalTm( const std::string& s );

// Now, as ISO-8601 in UTC with microseconds: "YYYY-MM-DDTHH:MM:SS.ffffffZ" - same form as server's times
UTILS_API std::string nowIso8601Utc();

// "YYYY-MM-DD HH:MM:SS" (a 'T' in place of the space is read too) as ISO-8601 in UTC, ".000000Z" form. The time carries
// no zone of its own, so the zone of this machine is what it is read in - right for a time written here, off by the
// difference for one written elsewhere. Empty when it does not parse
UTILS_API std::string localTimeToIso8601Utc( const std::string& localTime );

// The same, for a time that may already be in UTC: one that ends in 'Z' is handed back, given ".000000" when it
// has no fraction. A time of a case saved before times became UTC is a local one, and is converted
UTILS_API std::string toIso8601Utc( const std::string& time );

// The way round for a screen: "YYYY-MM-DDTHH:MM:SSZ" as "YYYY-MM-DD HH:MM:SS" of this machine's zone. A
// time that is not in UTC - the local one an older case carries - is handed back as it stands
UTILS_API std::string iso8601UtcToLocalTime( const std::string& time );

// Parses given time in JS format and make new accordingly to requiredTimeFormat
UTILS_API std::string formatTimeFromJSTime( const std::string& givenTime, const std::string& requiredTimeFormat );

// A number with a fixed count of decimals and a unit postfix, for display; "-0.0" comes out as "0.0".
UTILS_API std::string roundToString( const float value, const std::string& postfix, int precision );

} // namespace Strings
} // namespace Utils
