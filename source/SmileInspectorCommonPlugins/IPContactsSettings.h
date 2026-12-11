#pragma once

#include "exports.h"

#include "MRMesh/MRColor.h"

#include <optional>

namespace IPContacts
{

// Which contacts carry a label
enum class ShownContacts
{
    SevereOnly,
    AllExceptNearZero,
    All
};

// How the IP contacts are shown: what the account config sets, and over it what the user changed in Settings,
// kept in the user's config. The labels plugin starts from these each time it is turned on; what another
// plugin asks of it for a while is its own business and changes nothing here
struct Settings
{
    ShownContacts shown = ShownContacts::AllExceptNearZero;
    // a signed gap within these, mm, is a contact in range: neither a space nor an IPR
    float acceptableFrom = -0.05f;
    float acceptableTo = 0.05f;
    bool transparentBackground = false;
    bool flyout = false;
    float flyoutHeightOffset = 0.f;
    float flyoutArchOffset = 0.f;
    bool showJointLine = true; // drawn only for a label that flies out
    bool outlineLabel = false;
    bool hideBacksideLabels = false;
    bool includePontics = false;
    // the flyout while IPR Values is open, which draws its values by the labels
    bool iprFlyout = true;
    // the label colours the user picked; unset, a label is coloured by its style
    std::optional<MR::Color> positiveColor; // a space
    std::optional<MR::Color> inRangeColor;
    std::optional<MR::Color> negativeColor; // an IPR
};

// Read on the first call
COREPLUGINS_API const Settings& settings();
// Takes @p changed and puts in the user's config what differs from the settings it replaces; the file is
// written by saveSettings
COREPLUGINS_API void setSettings( const Settings& changed );
// Writes the user's config if setSettings changed it since; cheap otherwise
COREPLUGINS_API void saveSettings();

} // namespace IPContacts
