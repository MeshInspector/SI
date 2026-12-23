#include "SensitiveLogger.h"

#include "MRMesh/MRLog.h"

#ifdef _MSC_VER
#pragma warning( push )
#pragma warning( disable : 4251 4275 ) // spdlog exports classes built on ones it does not, as in MRSpdlog.h
#endif
#include <spdlog/pattern_formatter.h>
#ifdef _MSC_VER
#pragma warning( pop )
#endif

#include <algorithm>
#include <array>
#include <regex>
#include <string>
#include <vector>

namespace
{

constexpr std::string_view cMasked = "_MASKED_";
constexpr std::string_view cJsonSpaces = " \t\r\n";
// No key of ours is longer; a quote that opens no key is given up on after that much
constexpr size_t cMaxKeyLength = 64;

// Who patient and doctor are: values of these keys never reach log (SI-4564). Name and code of case stay.
// Lower case, no separators: as sNormalizedKey gives them
// createdByName is who wrote a comment to case - a doctor, as a rule; patientName and doctorName are both
// names in one value, as case summary has them
constexpr std::array<std::string_view, 8> cPersonalKeys = { "patientfirstname", "patientlastname", "externalid",
                                                            "doctorfirstname",  "doctorlastname",  "createdbyname",
                                                            "patientname",      "doctorname" };
// Masked wherever they stand in a key: "jira_api_key", "dentalmesh_api_key", "clientSecret"
constexpr std::array<std::string_view, 5> cSecretKeyParts = { "apikey", "password", "secret", "token", "zip" };
// The login of the Jira account: half of a credential, as the configuration service gives it
constexpr std::array<std::string_view, 2> cSecretKeys = { "authorization", "jiraapiuser" };
// Id of patient in system of clinic may well be a number
constexpr std::string_view cKeyMaskedAsNumberToo = "externalid";

// "patient_first_name", "Patient First Name" and "patientFirstName" are one key
std::string sNormalizedKey( const std::string_view key )
{
    std::string normalized;
    normalized.reserve( key.size() );
    for ( const char c : key )
    {
        if ( c == '_' || c == '-' || c == ' ' )
            continue;
        normalized.push_back( c >= 'A' && c <= 'Z' ? char( c - 'A' + 'a' ) : c );
    }
    return normalized;
}

// "zip" is among the parts for archives sent as base64
bool sIsMaskedKey( const std::string& normalizedKey )
{
    const auto isPartOfKey = [&normalizedKey]( const std::string_view part )
    {
        return normalizedKey.find( part ) != std::string::npos;
    };
    return std::find( cPersonalKeys.begin(), cPersonalKeys.end(), normalizedKey ) != cPersonalKeys.end() ||
        std::find( cSecretKeys.begin(), cSecretKeys.end(), normalizedKey ) != cSecretKeys.end() ||
        std::any_of( cSecretKeyParts.begin(), cSecretKeyParts.end(), isPartOfKey );
}

// Position of the quote that closes the string starting at `from`, npos when it is not closed within
// `maxLength`. In plain json a quote closes it unless a backslash stands before it. In json written as a
// string of another json - body of response in its wrapper - every quote and backslash got a backslash of
// its own, and the string ends at `\"`
size_t sJsonStringEnd(
    const std::string_view text, size_t from, const bool escaped, const size_t maxLength = std::string::npos )
{
    const size_t limit = maxLength < text.size() - from ? from + maxLength : text.size();
    while ( from < limit )
    {
        const char c = text[from];
        if ( !escaped )
        {
            if ( c == '"' )
                return from;
            from += c == '\\' ? 2 : 1;
            continue;
        }
        if ( c != '\\' )
        {
            ++from;
            continue;
        }
        if ( from + 1 >= text.size() )
            break;
        if ( text[from + 1] == '"' )
            return from;
        if ( text[from + 1] != '\\' )
        {
            // \uXXXX and alike, written by the wrapper itself
            from += 2;
            continue;
        }
        // two backslashes are the backslash of the inner json: what it escapes there follows, one character
        // or a pair escaped in its turn
        from += 2;
        if ( from < text.size() )
            from += text[from] == '\\' ? 2 : 1;
    }
    return std::string::npos;
}

// Text with the value of every masked key replaced by the mask, in plain json and in json escaped once. One
// pass: a dump of response is megabytes. A string value is masked whole, and to the end of text when it is
// cut short; null, an empty string and a number - but for the id of patient - are left, they tell nothing
std::string sMaskJsonValues( const std::string_view text )
{
    std::string masked;
    masked.reserve( text.size() );
    size_t copied = 0; // text before it is in `masked` already
    size_t pos = 0;
    while ( ( pos = text.find( '"', pos ) ) != std::string_view::npos )
    {
        size_t backslashes = 0;
        while ( backslashes < pos && text[pos - 1 - backslashes] == '\\' )
            ++backslashes;
        // a quote inside a string of its level, or json escaped twice and more: not looked into
        if ( backslashes > 1 )
        {
            ++pos;
            continue;
        }
        const bool escaped = backslashes == 1;
        const size_t quoteLength = escaped ? 2 : 1;
        const size_t keyBegin = pos + 1;
        // on to the next quote whatever this one opens: a string that is no key may hold escaped json
        pos = keyBegin;

        const size_t keyEnd = sJsonStringEnd( text, keyBegin, escaped, cMaxKeyLength );
        if ( keyEnd == std::string_view::npos )
            continue;
        size_t cur = text.find_first_not_of( cJsonSpaces, keyEnd + quoteLength );
        if ( cur == std::string_view::npos || text[cur] != ':' )
            continue;
        cur = text.find_first_not_of( cJsonSpaces, cur + 1 );
        if ( cur == std::string_view::npos )
            continue;
        const std::string key = sNormalizedKey( text.substr( keyBegin, keyEnd - keyBegin ) );
        if ( !sIsMaskedKey( key ) )
            continue;

        size_t valueBegin = cur;
        size_t valueEnd = cur;
        if ( text.compare( cur, quoteLength, escaped ? std::string_view( "\\\"" ) : std::string_view( "\"" ) ) == 0 )
        {
            valueBegin = cur + quoteLength;
            valueEnd = sJsonStringEnd( text, valueBegin, escaped );
            if ( valueEnd == std::string_view::npos )
                valueEnd = text.size();
        }
        else if ( key == cKeyMaskedAsNumberToo )
        {
            valueEnd = text.find_first_not_of( "0123456789+-.eE", cur );
            if ( valueEnd == std::string_view::npos )
                valueEnd = text.size();
        }
        if ( valueEnd == valueBegin )
            continue;

        masked.append( text.substr( copied, valueBegin - copied ) );
        masked.append( cMasked );
        copied = valueEnd;
        pos = valueEnd;
    }
    masked.append( text.substr( copied ) );
    return masked;
}

struct Replacement
{
    std::regex pattern;
    const char* replacement;
};

// Parameters of url: secrets, id of patient and text typed into search of cases - a name, as a rule. Url
// stands in dump of response too, so a value ends at quote and backslash as well. Compiled once: a regex costs
// more to build than to run
const std::regex& sUrlSecrets()
{
    static const std::regex pattern(
        R"(([?&](?:X-Amz-Security-Token|X-Amz-Signature|X-Amz-Credential|token|access_token|refresh_token|id_token|api_key|apikey|signature|externalId|q)=)([^&\s"\\]+))",
        std::regex::icase );
    return pattern;
}

const std::vector<Replacement>& sReplacements()
{
    static const std::vector<Replacement> replacements = {
        // Headers
        { std::regex( R"((Authorization\s*:\s*Bearer\s+)([^\r\n]+))", std::regex::icase ), "$1_MASKED_" },
        { std::regex( R"((Authorization\s*:\s*Basic\s+)([^\r\n]+))", std::regex::icase ), "$1_MASKED_" },
        { std::regex( R"((x-api-key\s*:\s*)([^\r\n]+))", std::regex::icase ), "$1_MASKED_" },
        // Collapse multi-line indented JSON (Json::Value::toStyledString) to one line so callers
        // don't have to plumb a StreamWriterBuilder with indentation="" just to keep the log compact.
        // String values with literal newlines are unaffected: JSON escapes them as `\n`, so the only
        // real newlines are the layout ones between tokens.
        { std::regex( R"(\s*\r?\n\s*)" ), " " },
    };
    return replacements;
}

class UrlSecretsFormatter : public spdlog::formatter
{
public:
    void format( const spdlog::details::log_msg& msg, spdlog::memory_buf_t& dest ) override
    {
        const std::string_view payload( msg.payload.data(), msg.payload.size() );
        if ( payload.find( '?' ) == std::string_view::npos )
        {
            pattern_.format( msg, dest );
            return;
        }
        const std::string masked = Logs::Sensitive::maskUrlSecrets( payload );
        auto maskedMsg = msg;
        maskedMsg.payload = masked;
        pattern_.format( maskedMsg, dest );
        // the color sink reads where the level stands from the message it passed
        msg.color_range_start = maskedMsg.color_range_start;
        msg.color_range_end = maskedMsg.color_range_end;
    }

    std::unique_ptr<spdlog::formatter> clone() const override { return std::make_unique<UrlSecretsFormatter>(); }
private:
    spdlog::pattern_formatter pattern_{ MR::Logger::instance().getDefaultPattern() };
};

} // namespace

namespace Logs::Sensitive
{

std::string sanitize( std::string_view textView )
{
    // values of json first: a parameter of url masked before it would take the key after it along
    std::string text = maskUrlSecrets( sMaskJsonValues( textView ) );
    for ( const auto& [pattern, replacement] : sReplacements() )
        text = std::regex_replace( text, pattern, replacement );
    return text;
}

std::string maskUrlSecrets( std::string_view text )
{
    return std::regex_replace( std::string( text ), sUrlSecrets(), "$1_MASKED_" );
}

std::unique_ptr<spdlog::formatter> makeUrlSecretsFormatter()
{
    return std::make_unique<UrlSecretsFormatter>();
}

} // namespace Logs::Sensitive
