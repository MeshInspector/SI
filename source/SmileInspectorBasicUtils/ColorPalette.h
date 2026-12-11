#pragma once
#include "exports.h"

#include "MRMesh/MRColor.h"

#include <json/forwards.h>

#include <optional>
#include <set>
#include <string>

// The few colours an account is branded by, named once in a "Palette" section of the theme. Everything
// else - the rest of the theme, every style - names them instead of spelling a colour out again.
namespace ColorPalette
{

// How a colour is written wherever the palette reaches:
//
//   [ 28, 156, 1 ]                                     the colour itself
//   "Accent"                                           a name, of the palette or of the theme
//   [ "Accent", 204 ]                                  the same colour at another opacity
//   { "ref": "Accent", "a": 77 }                       an entry of components, which keeps its comment
//   { "ref": "Accent", "a": 77, "over": "FrameBackground" }  the tint worked out against it, opaque
struct Spelling
{
    MR::Color color; // what it says when there is no name
    std::string name; // a palette entry, or a colour of the theme
    std::optional<uint8_t> opacity;
    std::string over; // when set, the tint is worked out against this colour and comes out opaque
};

// Reads one of the spellings above; nullopt when the value is no colour at all.
BASICUTILS_API std::optional<Spelling> spelling( const Json::Value& value );

// What a spelling stands for, looked up at the moment of the call, since the theme is read after the
// styles and can change while the app runs.
BASICUTILS_API MR::Color colorOf( const Spelling& spelling );

// The same by a bare name, for a caller that draws outside ImGui and needs a colour rather than an
// optional: a name nothing carries is logged and comes back black.
BASICUTILS_API MR::Color colorOf( const std::string& name );

// A colour by name: an entry of the palette, or a colour of the current theme - "SelectedObjectFrame",
// "TabHovered" and the rest of what MR::ColorTheme names. Nullopt when nothing carries that name.
BASICUTILS_API std::optional<MR::Color> colorByName( const std::string& name );

// Puts the colour in place of every name a theme refers to it by, keeping whatever else an entry holds -
// its comment above all. Call it before handing a theme to MR::ColorTheme, which knows nothing of the
// palette and must see plain colours. A theme refers to its own palette only: a name of the theme would
// be looked up in the theme still loaded, which is not the one being read.
//
// `branded` is what the account itself named, when the theme is ours with an account's laid over it.
// What follows from the accent is then worked out for every name the account left alone, ours included:
// a brand that says "Accent" and no more must not keep the green of our main button underneath.
BASICUTILS_API void resolveReferences( Json::Value& theme, const std::set<std::string>& branded = {} );

} // namespace ColorPalette
