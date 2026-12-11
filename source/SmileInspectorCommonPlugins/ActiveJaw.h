#pragma once
#include "exports.h"

#include "DataModel/JawType.h"

#include <optional>
#include <string>

// The jaws the application works on: one choice for all the plugins, switched alike by the Active Jaw
// button of the quick access panel, by the switchers of the plugins and by the plugins themselves.
namespace ActiveJaw
{

enum class Choice
{
    Upper,
    Lower,
    Both
};

// What a plugin works on. While a Single one is active the choice is one jaw, Both leaves the cycle, and
// a Fixed one keeps the jaw it picked itself - the button of the panel then only says which it is.
// FixedBoth works on both jaws whatever is chosen: the choice becomes Both and stays so while it is on.
enum class Usage
{
    None,
    Single,
    Both,
    Fixed,
    FixedBoth
};

// The ribbon item of the button, as the quick access lists name it.
inline constexpr char cMenuItemName[] = "Active Jaw";

// The jaw of a one-jaw choice, Unknown for Both, and back.
[[nodiscard]] COREPLUGINS_API JawType toJawType( const Choice choice );
[[nodiscard]] COREPLUGINS_API Choice toChoice( const JawType jawType );

[[nodiscard]] COREPLUGINS_API Choice get();
// toJawType( get() )
[[nodiscard]] COREPLUGINS_API JawType jaw();
// Whether the choice names this jaw: the one chosen, or either of them with both chosen
[[nodiscard]] COREPLUGINS_API bool isChosen( const JawType jawType );
[[nodiscard]] COREPLUGINS_API bool bothAllowed();
// False while a Fixed plugin is on: the jaw is its to pick, and nothing else may change it
[[nodiscard]] COREPLUGINS_API bool switchingAllowed();
// Why switching is not allowed, for the button of the panel and the switchers; empty while it is
[[nodiscard]] COREPLUGINS_API std::string switchingDisabledReason();
// Why a jaw cannot be chosen when the case itself limits it: the setup has one jaw only; empty with both
[[nodiscard]] COREPLUGINS_API std::string missingJawReason();

// Fits the choice to the jaws of the active pair and to the active plugins, sends JawTypeSelected
// if it changed and shows the chosen jaws. Returns whether the choice changed.
COREPLUGINS_API bool set( const Choice choice );
COREPLUGINS_API bool set( const JawType jawType );
// The next of Upper, Lower, Both that can be chosen now.
COREPLUGINS_API bool next();

// Kept by SmileBasePlugin as its plugins are enabled and disabled: a Single one narrows Both to a jaw,
// and the choice stays so after it is gone. `preferred` is the jaw such a plugin would rather be given;
// without it the narrowing takes the only visible jaw, else the upper one.
COREPLUGINS_API void pluginEnabled( const Usage usage, const std::optional<JawType> preferred = {} );
COREPLUGINS_API void pluginDisabled( const Usage usage );
// Whether an active plugin works with the active jaw (any Usage but None)
[[nodiscard]] COREPLUGINS_API bool usedByPlugins();

// Whether the plugins draw their own jaw switchers: technical.Plugins.ActiveJaw.switchersInPlugins.
[[nodiscard]] COREPLUGINS_API bool switchersInPlugins();
// Whether the quick access toolbar shows the Active Jaw button: technical.Plugins.ActiveJaw.buttonInQuickAccess.
[[nodiscard]] COREPLUGINS_API bool buttonInQuickAccess();

// Svg file name of the button for the choice.
[[nodiscard]] COREPLUGINS_API std::string icon( const Choice choice );

} // namespace ActiveJaw
