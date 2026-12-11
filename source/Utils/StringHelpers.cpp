#include "StringHelpers.h"

#include "GeneralMacros.h"

#include <algorithm>
#include <string_view>

namespace MLHelpers::Strings
{
std::string replace( std::string_view string, std::string_view from, std::string_view to )
{
    std::string ret;

    std::size_t curPos;
    std::size_t lastPos = 0;

    while ( ( curPos = string.find( from, lastPos ) ) != std::string::npos )
    {
        ret.append( string, lastPos, curPos - lastPos );
        ret += to;
        lastPos = curPos + from.length();
    }

    ret += string.substr( lastPos );
    return ret;
}

std::string addLinePrefix( std::string_view string, std::string_view prefix )
{
    return std::string( prefix ) + replace( string, "\n", MLHELPERS_FMT( "\n{}", prefix ) );
}

std::string removeAllPadding( std::string_view string )
{
    int numLines = 0;
    std::string_view commonIndentation;

    bool seenOnlyEmptyLines = true;
    int leadingEmptyLines = 0;
    int trailingEmptyLines = 0;

    auto isSpace = []( unsigned char ch )
    {
        return std::isspace( ch );
    };

    split(
        string, '\n',
        [&]( std::string_view line )
        {
            numLines++;
            bool empty = std::all_of( line.begin(), line.end(), isSpace );
            if ( empty )
            {
                trailingEmptyLines++;
            }
            else
            {
                if ( seenOnlyEmptyLines )
                {
                    seenOnlyEmptyLines = false;
                    leadingEmptyLines = trailingEmptyLines;
                    commonIndentation =
                        std::string_view( line.begin(), std::find_if_not( line.begin(), line.end(), isSpace ) );
                }
                else
                {
                    commonIndentation = std::string_view(
                        commonIndentation.begin(),
                        std::mismatch( commonIndentation.begin(), commonIndentation.end(), line.begin(), line.end() )
                            .first );
                }

                trailingEmptyLines = 0;
            }

            return false;
        } );

    std::string ret;
    ret.reserve( string.size() );

    split(
        string, '\n',
        [&, i = 0]( std::string_view line ) mutable
        {
            MLHELPERS_FINALLY_ON_SUCCESS( i++; );

            if ( i >= numLines - trailingEmptyLines )
                return true;
            if ( i < leadingEmptyLines )
                return false;
            if ( i > leadingEmptyLines )
                ret += '\n';
            line = std::string_view( line.begin(), std::find_if_not( line.rbegin(), line.rend(), isSpace ).base() );
            if ( line.empty() )
                return false; // We have to check this before doing `substr()`, to make sure we don't go out of bounds
            // on empty strings.
            line = line.substr( commonIndentation.size() );
            ret += line;
            return false;
        } );

    return ret;
}

} // namespace MLHelpers::Strings
