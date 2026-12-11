#include "AttachmentPresetsText.h"

#include "i18n.h"

#include <algorithm>
#include <cstring>
#include <regex>
#include <sstream>

namespace
{

using namespace AttachmentPresets;

// The axes read under this context, so that these six take the wording of the teeth movement table
// ("Ротация", "Торк") without touching what the same words mean elsewhere in the application.
constexpr char cAxisContext[] = "Teeth movement";

// The pattern a cell was written with, as a regex: every placeholder - "{}" or "{:g}" - becomes a number
// to capture and the rest is matched literally, so the two stay in step through a change of translation.
std::regex sPatternRegex( const std::string& pattern )
{
    static const std::string cNumber = R"(([-+]?[0-9]+(?:[.,][0-9]+)?))";
    std::string regex;
    for ( size_t i = 0; i < pattern.size(); ++i )
    {
        if ( pattern[i] == '{' )
        {
            if ( const auto end = pattern.find( '}', i ); end != std::string::npos )
            {
                regex += cNumber;
                i = end;
                continue;
            }
        }
        if ( std::strchr( R"(\^$.|?*+()[]{})", pattern[i] ) )
            regex += '\\';
        regex += pattern[i];
    }
    return std::regex( regex );
}

// A spreadsheet in a comma-decimal locale writes 0,5 where we wrote 0.5.
float sNumber( std::string text )
{
    std::replace( text.begin(), text.end(), ',', '.' );
    return std::stof( text );
}

// What the bounds ask of the axis, in the comparison signs the customer table is written in. The sign
// carries what words could not: an end belongs to "outside" and not to "inside", and "<=" says so.
std::string sBoundsText( const Bounds& bounds )
{
    return boundsText(
        bounds,
        BoundsWords{
            .between = s_tr( "> {:g} and < {:g}" ),
            .above = s_tr( "> {:g}" ),
            .below = s_tr( "< {:g}" ),
            .beyond = s_tr( "<= {:g} or >= {:g}" ),
            .atMost = s_tr( "<= {:g}" ),
            .atLeast = s_tr( ">= {:g}" ),
            .anyValue = s_tr( "any value" ),
            .noValue = s_tr( "no value" ),
            .both = s_tr( "({}) and ({})" ) } );
}

// The bounds a cell of the table asks for, or nothing when it says "ignored"; std::nullopt of the outer
// optional means the cell was not understood at all.
std::optional<std::optional<Bounds>> sBoundsFromText( const std::string& text )
{
    if ( text == _tr( "ignored" ) )
        return std::optional<Bounds>{};

    std::smatch match;
    if ( std::regex_match( text, match, sPatternRegex( s_tr( "> {:g} and < {:g}" ) ) ) )
        return Bounds{ .inside = Interval{ sNumber( match[1] ), sNumber( match[2] ) } };
    if ( std::regex_match( text, match, sPatternRegex( s_tr( "<= {:g} or >= {:g}" ) ) ) )
        return Bounds{ .outside = Interval{ sNumber( match[1] ), sNumber( match[2] ) } };
    if ( std::regex_match( text, match, sPatternRegex( s_tr( "> {:g}" ) ) ) )
        return Bounds{ .inside = Interval{ sNumber( match[1] ), std::nullopt } };
    if ( std::regex_match( text, match, sPatternRegex( s_tr( "< {:g}" ) ) ) )
        return Bounds{ .inside = Interval{ std::nullopt, sNumber( match[1] ) } };
    if ( std::regex_match( text, match, sPatternRegex( s_tr( "<= {:g}" ) ) ) )
        return Bounds{ .outside = Interval{ sNumber( match[1] ), std::nullopt } };
    if ( std::regex_match( text, match, sPatternRegex( s_tr( ">= {:g}" ) ) ) )
        return Bounds{ .outside = Interval{ std::nullopt, sNumber( match[1] ) } };
    return std::nullopt;
}

// One line of the table, split on semicolons, with the quoting a spreadsheet writes around a cell that
// holds one.
std::vector<std::string> sCells( const std::string& line )
{
    std::vector<std::string> cells{ std::string{} };
    bool quoted = false;
    for ( size_t i = 0; i < line.size(); ++i )
    {
        const char c = line[i];
        if ( quoted && c == '"' && i + 1 < line.size() && line[i + 1] == '"' )
        {
            cells.back() += '"';
            ++i;
        }
        else if ( c == '"' )
            quoted = !quoted;
        else if ( c == ';' && !quoted )
            cells.emplace_back();
        else
            cells.back() += c;
    }
    for ( std::string& cell : cells )
    {
        const auto first = cell.find_first_not_of( " \t\r" );
        const auto last = cell.find_last_not_of( " \t\r" );
        cell = first == std::string::npos ? std::string{} : cell.substr( first, last - first + 1 );
    }
    return cells;
}

// Both numberings, the way the customer table writes a tooth: "2 (17)". The universal one is what an
// orthodontist counts in, the FDI in parentheses is what the configuration is keyed by.
std::string sToothText( const std::string& fdi )
{
    return fmt::format( "{} ({})", ToothID::fromFdi( std::stoi( fdi ) ).linkedUniversal(), fdi );
}

// The FDI of a tooth cell: the number in parentheses, or the whole cell when it holds one number only.
std::string sToothFromText( const std::string& text )
{
    const auto open = text.find( '(' );
    const auto close = text.find( ')', open + 1 );
    if ( open == std::string::npos || close == std::string::npos )
        return text;
    return text.substr( open + 1, close - open - 1 );
}

} // namespace

namespace AttachmentPresets
{

std::vector<Explanation> explainChoice(
    const Preset& preset, const ToothID tooth, const XfUtils::TransformValues& movement, const std::string& activator )
{
    const auto it = preset.teeth.find( std::to_string( tooth.fdi() ) );
    if ( it == preset.teeth.end() )
        return { Explanation{ .text = s_tr( "The preset says nothing about this tooth." ) } };

    const auto rules = rulesInOrder( it->second );
    for ( size_t i = 0; i < rules.size(); ++i )
    {
        // Named: that rule, holding or not - an attachment is explained by what put it there, and the
        // movement may have been edited since. Unnamed: whichever rule the movement clears now.
        const bool wanted = activator.empty() ? ruleHolds( *rules[i], movement ) : rules[i]->activator == activator;
        if ( !wanted )
            continue;

        // The shape is named above this block in the dialog, so the rule only adds which priority of the
        // preset it is and what that priority asks for.
        const Rule& rule = *rules[i];
        std::vector<Explanation> lines{ Explanation{
            .text = fmt::format(
                rule.match == Match::all ? f_tr( "Placed automatically, priority {}, every condition below" )
                                         : f_tr( "Placed automatically, priority {}, one of the conditions below" ),
                i + 1 ),
            .holds = ruleHolds( rule, movement ) } };

        for ( const Axis& axis : axes() )
        {
            const Bounds* bounds = boundsOn( rule, axis );
            if ( !bounds || bounds->empty() )
                continue;

            const float value = axis.value( movement );
            lines.push_back(
                Explanation{
                    .text = fmt::format(
                        f_tr( "{} {}{}, wanted {}" ), _tr( cAxisContext, axis.label ),
                        valueText( value, axis.decimals, *bounds ), axis.unit, sBoundsText( *bounds ) ),
                    .holds = bounds->holds( value ) } );
        }
        return lines;
    }

    if ( !activator.empty() )
    {
        return { Explanation{
            .text = fmt::format(
                f_tr( "The preset no longer gives this tooth a rule for \"{}\"" ),
                activatorName( preset, activator ) ) } };
    }
    return { Explanation{ .text = s_tr( "No rule of the preset holds for the movement planned now." ) } };
}

std::string presetAsTable( const Preset& preset )
{
    const auto cell = []( std::string text )
    {
        if ( text.find_first_of( ";\"\n" ) == std::string::npos )
            return text;
        std::string quoted = "\"";
        for ( const char c : text )
        {
            if ( c == '"' )
                quoted += '"';
            quoted += c;
        }
        return quoted + '"';
    };

    // The byte order mark a spreadsheet on Windows wants before it reads the file as UTF-8.
    std::string table = "\xEF\xBB\xBF";
    table += fmt::format( "{};{};{};{}", _tr( "Tooth" ), _tr( "Priority" ), _tr( "Activator" ), _tr( "Conditions" ) );
    for ( const Axis& axis : axes() )
        table += fmt::format( ";{}", _tr( cAxisContext, axis.label ) );
    table += '\n';

    for ( const auto& [fdi, tooth] : preset.teeth )
    {
        int priority = 0;
        for ( const Rule* rule : rulesInOrder( tooth ) )
        {
            ++priority;
            table += fmt::format(
                "{};{};{};{}", sToothText( fdi ), fmt::format( f_tr( "Priority {}" ), priority ),
                cell( activatorName( preset, rule->activator ) ),
                rule->match == Match::all ? _tr( "all conditions" ) : _tr( "at least one condition" ) );
            for ( const Axis& axis : axes() )
            {
                const Bounds* bounds = boundsOn( *rule, axis );
                table += ';' + cell( bounds ? sBoundsText( *bounds ) : _tr( "ignored" ) );
            }
            table += '\n';
        }
    }
    return table;
}

TableRead presetFromTable( const std::string& table, const Preset& known )
{
    TableRead read;
    // Save writes the title an activator is shown under; a table written by hand may name its id instead.
    // A title wins where it equals another activator's id, so a table Save wrote reads back as it was
    std::map<std::string, std::string> idByName;
    for ( const auto& [id, activator] : known.activators )
        idByName[id] = id;
    for ( const auto& [id, activator] : known.activators )
        idByName[activatorName( known, id )] = id;

    std::istringstream lines( table );
    std::string line;
    int lineNumber = 0;
    while ( std::getline( lines, line ) )
    {
        ++lineNumber;
        if ( lineNumber == 1 )
            continue; // the header, written by us and of no use when reading back

        const auto cells = sCells( line );
        if ( cells.size() < 4 || cells[0].empty() )
            continue; // a blank line, and the trailing one every text file ends with

        const auto problem = [&]( const std::string& text )
        {
            read.problems.push_back( fmt::format( "line {}: {}", lineNumber, text ) );
        };

        const std::string fdi = sToothFromText( cells[0] );
        if ( !isFdiKey( fdi ) )
        {
            problem( fmt::format( "tooth \"{}\" holds no FDI number", cells[0] ) );
            continue;
        }

        int priority = 0;
        if ( std::smatch match; std::regex_match( cells[1], match, sPatternRegex( s_tr( "Priority {}" ) ) ) )
            priority = std::stoi( match[1] );
        if ( priority < 1 )
        {
            problem( fmt::format( "\"{}\" names no priority", cells[1] ) );
            continue;
        }

        const auto activator = idByName.find( cells[2] );
        if ( activator == idByName.end() )
        {
            problem( fmt::format( "no activator is called \"{}\"", cells[2] ) );
            continue;
        }

        Rule rule{
            .activator = activator->second,
            .match = cells[3] == _tr( "at least one condition" ) ? Match::any : Match::all };
        if ( cells[3] != _tr( "at least one condition" ) && cells[3] != _tr( "all conditions" ) )
        {
            problem( fmt::format( "\"{}\" says neither of the two ways conditions combine", cells[3] ) );
            continue;
        }

        bool axesRead = true;
        for ( size_t column = 0; column < axes().size(); ++column )
        {
            const std::string& text = 4 + column < cells.size() ? cells[4 + column] : std::string{};
            const auto bounds = sBoundsFromText( text );
            if ( !bounds )
            {
                problem( fmt::format( "\"{}\" says nothing a condition can be read from", text ) );
                axesRead = false;
                break;
            }
            rule.*axes()[column].bounds = *bounds;
        }
        if ( !axesRead )
            continue;

        // The table is read into the list, never into the three named ones: a preset saved and loaded
        // back comes out in the form the configuration takes from now on.
        ToothRules& tooth = read.teeth[fdi];
        if ( !tooth.priorities )
            tooth.priorities.emplace();
        auto& priorities = *tooth.priorities;
        if ( size_t( priority ) != priorities.size() + 1 )
        {
            problem(
                fmt::format(
                    "tooth {} names priority {} where {} was expected: they run from one, in order and without "
                    "a gap",
                    fdi, priority, priorities.size() + 1 ) );
            continue;
        }
        priorities.push_back( std::move( rule ) );
    }

    if ( read.teeth.empty() )
        read.problems.push_back( "the table holds no rule at all" );
    if ( !read.problems.empty() )
        read.teeth.clear();
    return read;
}

} // namespace AttachmentPresets
