#include "ColorPalette.h"

#include "MRViewer/MRColorTheme.h"

#include <json/value.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <set>
#include <utility>

namespace
{

// A colour as every configuration file of ours spells one: three or four whole components.
std::optional<MR::Color> sColorFromJson( const Json::Value& value )
{
    if ( !value.isArray() || ( value.size() != 3 && value.size() != 4 ) )
        return {};
    for ( Json::ArrayIndex i = 0; i < value.size(); ++i )
        if ( !value[i].isIntegral() )
            return {};
    return MR::Color(
        value[0].asInt(), value[1].asInt(), value[2].asInt(), value.size() == 4 ? value[3].asInt() : 255 );
}

// The spelling a theme uses for a colour of its own, which is not the one a palette entry is written in.
Json::Value sColorAsJson( const MR::Color& color )
{
    Json::Value value;
    value["r"] = int( color.r );
    value["g"] = int( color.g );
    value["b"] = int( color.b );
    value["a"] = int( color.a );
    return value;
}

// Every colour MR::ColorTheme names, by that name. Built once: the names are compiled in, only the
// colours behind them change with the theme.
std::optional<MR::ColorTheme::RibbonColorsType> sRibbonColorType( const std::string& name )
{
    static const std::map<std::string, MR::ColorTheme::RibbonColorsType> byName = []
    {
        std::map<std::string, MR::ColorTheme::RibbonColorsType> map;
        for ( int i = 0; i < int( MR::ColorTheme::RibbonColorsType::Count ); ++i )
        {
            const auto type = MR::ColorTheme::RibbonColorsType( i );
            map[MR::ColorTheme::getRibbonColorTypeName( type )] = type;
        }
        return map;
    }();

    const auto it = byName.find( name );
    return it == byName.end() ? std::optional<MR::ColorTheme::RibbonColorsType>{} : it->second;
}

// A tint drawn opaque: the colour at its own opacity as it comes out over another one. An element on a
// dark strip needs this - a translucent accent goes dark there - and still follows the brand.
MR::Color sBlended( const MR::Color& color, const MR::Color& over )
{
    const auto mix = [&]( const uint8_t c, const uint8_t o )
    {
        return uint8_t( std::lround( ( c * color.a + o * ( 255 - color.a ) ) / 255.f ) );
    };
    return MR::Color( mix( color.r, over.r ), mix( color.g, over.g ), mix( color.b, over.b ), 255 );
}

// What the names stand for when nothing says otherwise: our own two colour sets, Basic and Button. A
// theme names what it brands, and a theme that names nothing - an account's own, written before any of
// this - paints what it always painted.
const std::map<std::string, MR::Color> sDefaults = {
    { "Accent", { 28, 156, 1 } },
    { "AccentBlue", { 40, 119, 215 } },
    { "Hover", { 187, 225, 179 } },
    { "Surface", { 241, 243, 247 } },
    { "Tertiary", { 219, 221, 229 } },
    { "SecondaryGray", { 214, 216, 224 } },
    { "BasicBlack", { 24, 26, 29 } },
    { "Text", { 24, 26, 29 } },
    { "ButtonMuted", { 152, 162, 179 } },
    { "White", { 255, 255, 255 } },
    { "FrameBackground", { 255, 255, 255 } },
    { "Background", { 238, 240, 245 } },
    { "ButtonMain", { 70, 173, 50 } },
    { "ButtonMainHovered", { 56, 142, 60 } },
    { "ButtonMainPressed", { 46, 125, 50 } },
    { "ButtonSecondary", { 41, 121, 255 } },
    { "ButtonSecondaryHovered", { 41, 98, 255 } },
    { "ButtonSecondaryPressed", { 28, 84, 178 } },
    { "ButtonDestructive", { 211, 47, 47 } },
    { "ButtonDestructiveHovered", { 183, 28, 28 } },
    { "ButtonDestructiveText", { 176, 0, 0 } },
    { "ButtonDestructivePressed", { 255, 235, 238 } },
    { "ButtonDestructiveDisabled", { 229, 115, 115 } },
    { "ButtonOptionHovered", { 243, 246, 249 } },
    { "ButtonTertiaryTextActive", { 52, 64, 84 } },
    { "ButtonDisabled", { 241, 244, 248 } },
    { "Gray", { 121, 121, 121 } } };

// The names are answered from the moment the program starts: a style is read before any theme is, and a
// splash window is drawn before one is loaded at all.
std::map<std::string, MR::Color> sPalette = sDefaults;

// Beside the accent itself a theme names the pale tint an element is washed with and the shades a button
// answers the mouse with. Our design takes them from ramps of its own, which the accent is not part of;
// an account that brands itself with an accent and says no more gets them off that accent instead, at
// the opacities the styles already used, rather than keeping our green next to its own colour.
void sFillInWhatFollowsTheAccent( const std::set<std::string>& named )
{
    if ( !named.contains( "Accent" ) )
        return;

    const auto fillIn = [&]( const std::string& name, const uint8_t opacity, const bool opaque = false )
    {
        if ( named.contains( name ) )
            return;
        MR::Color color = sPalette["Accent"];
        color.a = opacity;
        sPalette[name] = opaque ? sBlended( color, sPalette["FrameBackground"] ) : color;
    };
    // All washed opaque: an entry of the theme keeps an opacity of its own - the gradient button says
    // a: 255 - and would flatten the three states of the button into the one accent underneath.
    fillIn( "Hover", 77, true );
    fillIn( "ButtonMain", 255, true );
    fillIn( "ButtonMainHovered", 204, true );
    fillIn( "ButtonMainPressed", 233, true );
}

} // namespace

namespace ColorPalette
{

std::optional<Spelling> spelling( const Json::Value& value )
{
    if ( const auto color = sColorFromJson( value ) )
        return Spelling{ .color = *color };

    if ( value.isString() )
        return Spelling{ .name = value.asString() };

    if ( value.isArray() && value.size() == 2 && value[0].isString() && value[1].isIntegral() )
        return Spelling{ .name = value[0].asString(), .opacity = uint8_t( std::clamp( value[1].asInt(), 0, 255 ) ) };

    if ( value.isObject() && value["ref"].isString() )
    {
        Spelling spelled{ .name = value["ref"].asString() };
        if ( value["a"].isIntegral() )
            spelled.opacity = uint8_t( std::clamp( value["a"].asInt(), 0, 255 ) );
        if ( value["over"].isString() )
            spelled.over = value["over"].asString();
        return spelled;
    }

    return {};
}

MR::Color colorOf( const Spelling& spelled )
{
    if ( spelled.name.empty() )
        return spelled.color;

    auto color = colorByName( spelled.name );
    if ( !color )
    {
        Logs::error( "Palette: no colour is named {}", spelled.name );
        return spelled.color;
    }

    if ( spelled.opacity )
        color->a = *spelled.opacity;

    if ( !spelled.over.empty() )
    {
        if ( const auto over = colorByName( spelled.over ) )
            color = sBlended( *color, *over );
        else
            Logs::error( "Palette: no colour is named {}", spelled.over );
    }
    return *color;
}

MR::Color colorOf( const std::string& name )
{
    return colorOf( Spelling{ .name = name } );
}

std::optional<MR::Color> colorByName( const std::string& name )
{
    if ( const auto it = sPalette.find( name ); it != sPalette.end() )
        return it->second;

    if ( const auto type = sRibbonColorType( name ) )
        return MR::ColorTheme::getRibbonColor( *type );

    return {};
}

void resolveReferences( Json::Value& theme, const std::set<std::string>& branded )
{
    sPalette = sDefaults;

    std::set<std::string> named; // what this theme brands itself with, as opposed to what it inherits
    // as_const, or the lookup would put an empty Palette into a theme that carries none
    const Json::Value& palette = std::as_const( theme )["Palette"];
    std::map<std::string, Spelling> byName; // an entry naming another one: "Text" over "BasicBlack"
    for ( const std::string& name : palette.getMemberNames() )
    {
        if ( const auto color = sColorFromJson( palette[name] ) )
        {
            sPalette[name] = *color;
            named.insert( name );
        }
        else if ( const auto spelled = spelling( palette[name] ); spelled && !spelled->name.empty() )
            byName[name] = *spelled;
        else
            Logs::error( "Palette: {} is no colour, three or four components were expected", name );
    }

    // A name of the palette stands for a colour of the palette: the design names a swatch and a role
    // apart, and the role points at the swatch. Which of the two the file declares first is its own
    // business, so they are resolved until nothing moves - a circle then simply resolves nothing.
    for ( bool moved = true; moved && !byName.empty(); )
    {
        moved = false;
        for ( auto it = byName.begin(); it != byName.end(); )
        {
            const bool ready =
                colorByName( it->second.name ) && ( it->second.over.empty() || colorByName( it->second.over ) );
            if ( !ready )
            {
                ++it;
                continue;
            }
            sPalette[it->first] = colorOf( it->second );
            named.insert( it->first );
            it = byName.erase( it );
            moved = true;
        }
    }
    for ( const auto& [name, spelled] : byName )
        Logs::error( "Palette: {} stands for {}, which the palette does not carry", name, spelled.name );

    // What an account branded itself with, when there is one: our own entries do not count as named,
    // or the green of our main button would stay under a brand that named nothing but its accent.
    sFillInWhatFollowsTheAccent( branded.empty() ? named : branded );

    // An entry of components keeps everything else it holds and takes the four numbers; a name written
    // as the whole value has nothing else to keep and gives way to the colour.
    const auto resolve = [&]( auto&& resolve, Json::Value& node ) -> void
    {
        // A name the palette does not hold is no reference: a theme carries strings of its own - the
        // ImGuiPreset above all - and turning one into a colour makes the whole theme unreadable.
        const auto spelled = spelling( node );
        if ( spelled && !spelled->name.empty() && ( node.isObject() || colorByName( spelled->name ) ) )
        {
            const MR::Color color = colorOf( *spelled );
            if ( node.isObject() )
            {
                node["r"] = int( color.r );
                node["g"] = int( color.g );
                node["b"] = int( color.b );
                node["a"] = int( color.a );
            }
            else
                node = sColorAsJson( color );
            return;
        }

        if ( node.isObject() )
        {
            for ( const std::string& member : node.getMemberNames() )
                resolve( resolve, node[member] );
        }
        else if ( node.isArray() )
        {
            for ( Json::ArrayIndex i = 0; i < node.size(); ++i )
                resolve( resolve, node[i] );
        }
    };

    for ( const std::string& member : theme.getMemberNames() )
        if ( member != "Palette" )
            resolve( resolve, theme[member] );
}

} // namespace ColorPalette
