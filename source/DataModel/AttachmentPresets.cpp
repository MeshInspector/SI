#include "AttachmentPresets.h"

#include "Settings/global_config.h"

#include "MRPch/MRFmt.h"

#include <fmt/ranges.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>

namespace
{

using namespace AttachmentPresets;

// Nothing in the format stops a tooth from having more; past this many a table was most likely read with
// a line number where a priority belongs, and validate says so without refusing the preset.
constexpr size_t cPriorityCountToWarnAt = 10;

// An axis a rule says nothing about comes back as a null, which is not the same as bounds that hold
// trivially: it takes no part in the rule at all.
const Bounds* sBounds( const std::optional<Bounds>& bounds )
{
    return bounds ? &*bounds : nullptr;
}

// An open end is an infinity, so that the comparisons below need no special case for it.
std::pair<float, float> sEnds( const Interval& interval )
{
    return {
        interval.first.value_or( -std::numeric_limits<float>::infinity() ),
        interval.second.value_or( std::numeric_limits<float>::infinity() ) };
}

// Whether holding `bounds` already holds `earlier` on the same axis; a mixed pair is left alone. Inside
// implies inside when its interval is the narrower one, outside implies outside when it is the wider.
bool sImplies( const Bounds& bounds, const Bounds& earlier )
{
    if ( bounds.inside && earlier.inside )
    {
        const auto [low, high] = sEnds( *bounds.inside );
        const auto [earlierLow, earlierHigh] = sEnds( *earlier.inside );
        return low >= earlierLow && high <= earlierHigh;
    }
    if ( bounds.outside && earlier.outside )
    {
        const auto [low, high] = sEnds( *bounds.outside );
        const auto [earlierLow, earlierHigh] = sEnds( *earlier.outside );
        return low <= earlierLow && high >= earlierHigh;
    }
    return false;
}

// A passed rule lists the conditions that carried it, a failed one those that broke it.
std::string sCheckedLine(
    const Preset& preset, const ToothID tooth, const size_t index, const Rule& rule,
    const XfUtils::TransformValues& movement, const bool passed )
{
    const std::string name = activatorName( preset, rule.activator );
    const std::string check = fmt::format( "{} -> Check {} \"{}\"", autoPlacementLogPrefix( tooth ), index + 1, name );

    std::vector<std::string> deciding;
    for ( const Axis& axis : axes() )
    {
        const Bounds* bounds = boundsOn( rule, axis );
        if ( !bounds || bounds->empty() )
            continue;
        const float value = axis.value( movement );
        const bool holds = bounds->holds( value );
        if ( holds == passed )
        {
            deciding.push_back(
                fmt::format(
                    "{} {}{} {} ({})", axis.label, valueText( value, axis.decimals, *bounds ), axis.unit,
                    holds ? "match" : "not match", boundsText( *bounds ) ) );
        }
    }

    if ( passed )
        return fmt::format(
            "{} ({}) -> Pass -> {} => Setup attachment \"{}\"", check,
            rule.match == Match::all ? "all conditions" : "at least one condition", fmt::join( deciding, "; " ), name );
    if ( deciding.empty() )
        return fmt::format(
            "{} -> Fail -> Problem: the rule has no conditions => Skip attachment \"{}\"", check, name );
    return fmt::format(
        "{} ({}) -> Fail -> Problem: {} => Skip attachment \"{}\"", check,
        rule.match == Match::all ? "all conditions" : "at least one condition", fmt::join( deciding, "; " ), name );
}

// A rule below the one that passed. It may name the very activator that rule set up, and then it skips nothing.
std::string sNotCheckedLine(
    const Preset& preset, const ToothID tooth, const size_t index, const Rule& rule, const size_t chosenIndex,
    const Rule& chosen )
{
    const std::string name = activatorName( preset, rule.activator );
    const std::string head = fmt::format(
        "{} -> Check {} \"{}\" -> Not checked: check {} already passed", autoPlacementLogPrefix( tooth ), index + 1,
        name, chosenIndex + 1 );
    if ( rule.activator == chosen.activator )
        return fmt::format( "{} => Attachment \"{}\" is set up by check {}", head, name, chosenIndex + 1 );
    return fmt::format( "{} => Skip attachment \"{}\"", head, name );
}

} // namespace

namespace AttachmentPresets
{

const Bounds* boundsOn( const Rule& rule, const Axis& axis )
{
    return sBounds( rule.*axis.bounds );
}

std::vector<const Rule*> rulesInOrder( const ToothRules& tooth )
{
    // The three named ones are what an account wrote before the list existed, so they answer for the
    // tooth whole: a configuration holding both is reported by validate rather than merged here.
    std::vector<const Rule*> rules;
    if ( tooth.first || tooth.second || tooth.third )
    {
        for ( const std::optional<Rule>* rule : { &tooth.first, &tooth.second, &tooth.third } )
        {
            if ( *rule )
                rules.push_back( &**rule );
        }
        return rules;
    }

    if ( tooth.priorities )
    {
        rules.reserve( tooth.priorities->size() );
        for ( const Rule& rule : *tooth.priorities )
            rules.push_back( &rule );
    }
    return rules;
}

bool isFdiKey( const std::string& key )
{
    if ( key.size() != 2 || !std::isdigit( static_cast<unsigned char>( key[0] ) ) ||
         !std::isdigit( static_cast<unsigned char>( key[1] ) ) )
        return false;
    return ToothID::isValidFDI( std::stoi( key ) );
}

const std::array<Axis, 6>& axes()
{
    // Rounded the way the teeth movement table rounds its rows: millimetres to one decimal, degrees to
    // two. The lambdas are there because a length and an angle are not the same type to point at.
    //
    // The keys are also spelled in AXES of scripts/attachments/presets_from_csv.py, which reads a
    // customer's own spreadsheet; an axis added or renamed here has to be added or renamed there, and
    // validate() reports a preset that names one this table does not hold.
    static const std::array<Axis, 6> table{
        { { "occlusal", &Rule::occlusal, []( const XfUtils::TransformValues& m ) { return m.occlusal.mm(); },
            "Occlusal", " mm", 1, XfUtils::TransformType::Occlusal },
          { "mesial", &Rule::mesial, []( const XfUtils::TransformValues& m ) { return m.mesial.mm(); }, "Mesial", " mm",
            1, XfUtils::TransformType::Mesial },
          { "buccal", &Rule::buccal, []( const XfUtils::TransformValues& m ) { return m.buccal.mm(); }, "Buccal", " mm",
            1, XfUtils::TransformType::Buccal },
          { "rotation", &Rule::rotation, []( const XfUtils::TransformValues& m ) { return m.rotation.degrees(); },
            "Rotation", "\xc2\xb0", 2, XfUtils::TransformType::Rotation },
          { "inclination", &Rule::inclination, []( const XfUtils::TransformValues& m )
            { return m.inclination.degrees(); }, "Inclination", "\xc2\xb0", 2, XfUtils::TransformType::Inclination },
          { "angulation", &Rule::angulation, []( const XfUtils::TransformValues& m ) { return m.angulation.degrees(); },
            "Angulation", "\xc2\xb0", 2, XfUtils::TransformType::Angulation } } };
    return table;
}

bool Bounds::holds( const float value ) const
{
    // The ends belong to "outside": a rotation of exactly 6 is the large movement the rule above asks
    // for, and answering it beats leaving the tooth to the rule below - or to no rule at all.
    if ( inside )
    {
        const auto [low, high] = sEnds( *inside );
        if ( value <= low || value >= high )
            return false;
    }
    if ( outside )
    {
        const auto [low, high] = sEnds( *outside );
        if ( value > low && value < high )
            return false;
    }
    return true;
}

bool ruleHolds( const Rule& rule, const XfUtils::TransformValues& movement )
{
    bool anyCondition = false;
    bool allHold = true;
    bool oneHolds = false;
    for ( const Axis& axis : axes() )
    {
        const Bounds* bounds = boundsOn( rule, axis );
        if ( !bounds || bounds->empty() )
            continue;

        anyCondition = true;
        const bool holds = bounds->holds( axis.value( movement ) );
        allHold = allHold && holds;
        oneHolds = oneHolds || holds;
    }

    if ( !anyCondition )
        return false;
    return rule.match == Match::all ? allHold : oneHolds;
}

std::optional<std::string> chooseActivator(
    const Preset& preset, const ToothID tooth, const XfUtils::TransformValues& movement,
    std::vector<std::string>* trace )
{
    const auto it = preset.teeth.find( std::to_string( tooth.fdi() ) );
    const auto rules = it != preset.teeth.end() ? rulesInOrder( it->second ) : std::vector<const Rule*>{};
    if ( trace && rules.empty() )
        trace->push_back(
            fmt::format(
                "{} -> No checks -> Problem: the preset has no rules for this tooth",
                autoPlacementLogPrefix( tooth ) ) );

    // Without a trace the walk stops at the first rule that holds; with one it goes on to list the rest.
    std::optional<size_t> chosen;
    for ( size_t i = 0; i < rules.size() && ( !chosen || trace ); ++i )
    {
        if ( chosen )
        {
            trace->push_back( sNotCheckedLine( preset, tooth, i, *rules[i], *chosen, *rules[*chosen] ) );
            continue;
        }
        if ( ruleHolds( *rules[i], movement ) )
            chosen = i;
        if ( trace )
            trace->push_back( sCheckedLine( preset, tooth, i, *rules[i], movement, chosen.has_value() ) );
    }
    return chosen ? std::optional( rules[*chosen]->activator ) : std::nullopt;
}

std::string valueText( const float value, const int decimals )
{
    // Anything the rounding cannot show is zero, or a movement of 2.7e-06 mm arrives in exponent form.
    const float smallest = 0.5f * std::pow( 10.f, -float( decimals ) );
    return fmt::format( "{:.{}f}", std::abs( value ) < smallest ? 0.f : value, decimals );
}

std::string valueText( const float value, const int decimals, const Bounds& bounds )
{
    std::vector<float> ends;
    for ( const auto& interval : { bounds.inside, bounds.outside } )
    {
        if ( !interval )
            continue;
        for ( const auto& end : { interval->first, interval->second } )
        {
            if ( end && *end != value )
                ends.push_back( *end );
        }
    }

    const auto roundsOntoAnEnd = [&ends, value]( const int shown )
    {
        return std::ranges::any_of(
            ends,
            [&]( const float end ) { return std::abs( value - end ) < 0.5f * std::pow( 10.f, -float( shown ) ); } );
    };
    constexpr int cMaxDecimals = 4;
    int shown = decimals;
    while ( shown < cMaxDecimals && roundsOntoAnEnd( shown ) )
        ++shown;
    // A planned 6 degrees may come back as 5.9999995, which only the shortest exact text tells from the 6.
    return roundsOntoAnEnd( shown ) ? fmt::format( "{}", value ) : valueText( value, shown );
}

std::string boundsText( const Bounds& bounds, const BoundsWords& words )
{
    std::vector<std::string> parts;
    if ( bounds.inside )
    {
        const auto& [low, high] = *bounds.inside;
        if ( low && high )
            parts.push_back( fmt::format( fmt::runtime( words.between ), *low, *high ) );
        else if ( low )
            parts.push_back( fmt::format( fmt::runtime( words.above ), *low ) );
        else if ( high )
            parts.push_back( fmt::format( fmt::runtime( words.below ), *high ) );
        else
            parts.push_back( words.anyValue );
    }
    if ( bounds.outside )
    {
        const auto& [low, high] = *bounds.outside;
        if ( low && high )
            parts.push_back( fmt::format( fmt::runtime( words.beyond ), *low, *high ) );
        else if ( low )
            parts.push_back( fmt::format( fmt::runtime( words.atMost ), *low ) );
        else if ( high )
            parts.push_back( fmt::format( fmt::runtime( words.atLeast ), *high ) );
        else
            parts.push_back( words.noValue );
    }
    if ( parts.empty() )
        return words.anyValue;
    return parts.size() == 1 ? parts.front() : fmt::format( fmt::runtime( words.both ), parts[0], parts[1] );
}

std::string autoPlacementLogPrefix( const ToothID tooth )
{
    return fmt::format( "AutoAttachmentPlacement: Tooth {} (UNS {})", tooth.fdi(), tooth.linkedUniversal() );
}

std::vector<std::string> validate( const Preset& preset )
{
    std::vector<std::string> problems;

    // The axes are named in two languages: this table and AXES in scripts/attachments/presets_from_csv.py.
    // A change to one is a change to the other, and this check is what catches a preset written against
    // the older of the two.
    for ( const auto& [id, activator] : preset.activators )
    {
        if ( !activator.shapeBySign )
            continue;
        const std::string& axis = activator.shapeBySign->axis;
        if ( std::ranges::none_of( axes(), [&axis]( const Axis& known ) { return axis == known.key; } ) )
        {
            problems.push_back(
                fmt::format( "activator \"{}\": there is no axis \"{}\" to pick a shape by", id, axis ) );
        }
    }

    for ( const auto& [key, tooth] : preset.teeth )
    {
        if ( !isFdiKey( key ) )
            problems.push_back( fmt::format( "tooth \"{}\" is not an FDI number", key ) );

        if ( tooth.priorities && ( tooth.first || tooth.second || tooth.third ) )
        {
            problems.push_back(
                fmt::format(
                    "tooth {}: \"priorities\" and the old \"first\"/\"second\"/\"third\" at once, the old "
                    "ones are taken",
                    key ) );
        }

        const auto rules = rulesInOrder( tooth );
        if ( rules.empty() )
            problems.push_back( fmt::format( "tooth {}: no rules at all", key ) );
        // Ten is no limit of the format: a table that names more has a line number where a priority belongs
        else if ( rules.size() > cPriorityCountToWarnAt )
            problems.push_back(
                fmt::format( "tooth {}: {} priorities, which looks like a misread table", key, rules.size() ) );

        for ( size_t i = 0; i < rules.size(); ++i )
        {
            const Rule& rule = *rules[i];
            const std::string priority = fmt::format( "tooth {}, priority {}", key, i + 1 );

            if ( !preset.activators.contains( rule.activator ) )
                problems.push_back( fmt::format( "{}: no activator \"{}\" is defined", priority, rule.activator ) );

            const auto saysNothing = [&rule]( const Axis& axis )
            {
                const Bounds* bounds = boundsOn( rule, axis );
                return !bounds || bounds->empty();
            };
            if ( std::ranges::all_of( axes(), saysNothing ) )
                problems.push_back( fmt::format( "{}: no conditions, so it never fires", priority ) );

            for ( size_t j = 0; j < i; ++j )
            {
                // Negating a rule that combines with "all" leaves a disjunction, which this does not split.
                if ( rules[j]->match != Match::any )
                    continue;
                for ( const Axis& axis : axes() )
                {
                    const Bounds* bounds = boundsOn( rule, axis );
                    const Bounds* earlier = boundsOn( *rules[j], axis );
                    if ( bounds && earlier && !bounds->empty() && !earlier->empty() && sImplies( *bounds, *earlier ) )
                    {
                        problems.push_back(
                            fmt::format(
                                "{}: never fires, priority {} of the same tooth already answers it", priority,
                                j + 1 ) );
                        break;
                    }
                }
            }
        }
    }
    return problems;
}

std::string activatorName( const Preset& preset, const std::string& id )
{
    const auto it = preset.activators.find( id );
    return it != preset.activators.end() && it->second.title ? *it->second.title : id;
}

const Preset& currentPreset()
{
    return MLHelpers::getConfig<Preset, "technical.Attachments.AutoPlacement">();
}

std::string teethAsConfigJson( const std::map<std::string, ToothRules>& teeth, const int indent )
{
    // Written rather than serialized: the reflection is meant for reading a configuration, and a
    // condition of two numbers reads better on one line than as the five a writer would give it.
    const auto pad = [indent]( const int level )
    {
        return std::string( size_t( indent + 2 * level ), ' ' );
    };
    // Whole numbers keep a decimal, the way the converter writes them, so a diff of two presets is small.
    const auto number = []( const std::optional<float>& value ) -> std::string
    {
        if ( !value )
            return "null";
        return *value == std::floor( *value ) ? fmt::format( "{:.1f}", *value ) : fmt::format( "{:g}", *value );
    };
    const auto interval = [&number]( const Interval& ends )
    {
        return fmt::format( "[ {}, {} ]", number( ends.first ), number( ends.second ) );
    };

    std::string json = fmt::format( "{}\"teeth\": {{\n", pad( 0 ) );
    for ( auto tooth = teeth.begin(); tooth != teeth.end(); ++tooth )
    {
        json += fmt::format( "{}\"{}\": {{\n", pad( 1 ), tooth->first );
        json += fmt::format( "{}\"priorities\": [\n", pad( 2 ) );

        const auto rules = rulesInOrder( tooth->second );
        for ( size_t i = 0; i < rules.size(); ++i )
        {
            json += fmt::format( "{}{{\n", pad( 3 ) );
            json += fmt::format( "{}\"activator\": \"{}\",\n", pad( 4 ), rules[i]->activator );
            json += fmt::format( "{}\"match\": \"{}\"", pad( 4 ), rules[i]->match == Match::all ? "all" : "any" );

            for ( const Axis& axis : axes() )
            {
                const Bounds* bounds = boundsOn( *rules[i], axis );
                if ( !bounds )
                    continue;
                json += fmt::format(
                    ",\n{}\"{}\": {{ \"{}\": {} }}", pad( 4 ), axis.key, bounds->inside ? "inside" : "outside",
                    interval( bounds->inside ? *bounds->inside : *bounds->outside ) );
            }
            json += fmt::format( "\n{}}}{}\n", pad( 3 ), i + 1 < rules.size() ? "," : "" );
        }

        json += fmt::format( "{}]\n", pad( 2 ) );
        json += fmt::format( "{}}}{}\n", pad( 1 ), std::next( tooth ) != teeth.end() ? "," : "" );
    }
    json += fmt::format( "{}}}\n", pad( 0 ) );
    return json;
}

std::string presetAsConfigJson( const Preset& preset, const int indent )
{
    // Every field of an activator is written by hand below, so a new one has to be added there. The
    // count is what tells whoever adds it: the writer cannot notice a field it was never taught.
    static_assert(
        MLHelpers::Reflection::Flat::memberCount<Activator> == 6,
        "a field added to Activator needs a line in presetAsConfigJson" );

    const auto pad = [indent]( const int level )
    {
        return std::string( size_t( indent + 2 * level ), ' ' );
    };

    std::string json = fmt::format( "{}\"AutoPlacement\": {{\n", pad( 0 ) );
    json += fmt::format( "{}\"activators\": {{\n", pad( 1 ) );
    for ( auto activator = preset.activators.begin(); activator != preset.activators.end(); ++activator )
    {
        const Activator& what = activator->second;
        json += fmt::format( "{}\"{}\": {{\n", pad( 2 ), activator->first );

        std::vector<std::string> fields;
        if ( what.title )
            fields.push_back( fmt::format( "{}\"title\": \"{}\"", pad( 3 ), *what.title ) );
        fields.push_back( fmt::format( "{}\"library\": \"{}\"", pad( 3 ), what.library ) );
        fields.push_back( fmt::format( "{}\"shape\": \"{}\"", pad( 3 ), what.shape ) );
        if ( what.shapeBySign )
        {
            fields.push_back(
                fmt::format(
                    "{}\"shapeBySign\": {{ \"axis\": \"{}\", \"positive\": \"{}\", \"negative\": \"{}\" }}", pad( 3 ),
                    what.shapeBySign->axis, what.shapeBySign->positive, what.shapeBySign->negative ) );
        }
        if ( what.orientation )
        {
            fields.push_back(
                fmt::format(
                    "{}\"orientation\": \"{}\"", pad( 3 ),
                    *what.orientation == Orientation::horizontal ? "horizontal" : "vertical" ) );
        }
        if ( what.position )
        {
            std::string position;
            if ( what.position->anchor )
            {
                static constexpr std::array<const char*, 3> cAnchors{ "crownCenter", "cervical", "occlusal" };
                position += fmt::format( "\"anchor\": \"{}\"", cAnchors[size_t( *what.position->anchor )] );
            }
            if ( what.position->offset )
                position += fmt::format( "{}\"offset\": {:g}", position.empty() ? "" : ", ", *what.position->offset );
            if ( what.position->mesialOffset )
            {
                position += fmt::format(
                    "{}\"mesialOffset\": {:g}", position.empty() ? "" : ", ", *what.position->mesialOffset );
            }
            fields.push_back( fmt::format( "{}\"position\": {{ {} }}", pad( 3 ), position ) );
        }

        for ( size_t i = 0; i < fields.size(); ++i )
            json += fields[i] + ( i + 1 < fields.size() ? ",\n" : "\n" );
        json += fmt::format( "{}}}{}\n", pad( 2 ), std::next( activator ) != preset.activators.end() ? "," : "" );
    }
    json += fmt::format( "{}}},\n", pad( 1 ) );

    json += teethAsConfigJson( preset.teeth, indent + 2 );
    json += fmt::format( "{}}}\n", pad( 0 ) );
    return json;
}

} // namespace AttachmentPresets
