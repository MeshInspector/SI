#pragma once
#include "exports.h"

#include "Utils/CaseType.h"

#include "MRViewer/MRRibbonSchema.h"

#include <optional>
#include <string>

namespace HelpersUI
{

class RibbonSchemaLoader : virtual public MR::RibbonSchemaLoader
{
public:
    COREPLUGINS_API virtual void loadSchema() const override;

    // Clear previous settings and load a new UI config
    COREPLUGINS_API void reloadSchema( const std::filesystem::path& uIItems, const std::filesystem::path& path ) const;
private:
    void loadSchema( const std::filesystem::path& uIItems, const std::filesystem::path& path ) const;
};

// Following config settings get json and load it as Ribbon Menu schema.
COREPLUGINS_API bool updateRibbonMenuForCaseType( const Utils::CaseType type );

// Rebuilds the ribbon from the config pair that is applied right now, so a case-type specific layout is
// not silently replaced by the default one. Used to re-apply the ribbon expanders state.
COREPLUGINS_API void reloadCurrentRibbonSchema();

// A preset is the same items in another layout: its suffix goes to the stem of the UI json and a preset
// with no file of its own falls back to that json. Listed in technical.RibbonConfigs.presets, the choice
// is kept in the viewer settings.
COREPLUGINS_API std::vector<std::string> ribbonPresets();
COREPLUGINS_API std::string currentRibbonPreset();

// Whether the application stands in its lite interface, the one a dialog with a simple shape opens in.
// Told by the name of the preset for the time being: a word of the preset's own would say it better, and
// this is the one place to change when it gets one.
COREPLUGINS_API bool isLiteInterface();

// Applies the preset and rebuilds the ribbon. A name the config does not list is ignored.
COREPLUGINS_API void setRibbonPreset( const std::string& preset );

// Whether panels get tabs that hide them: user's choice of settings, else technical.RibbonConfigs.panelToggleTabs.
// Without tabs every panel stays open
COREPLUGINS_API bool panelToggleTabsShown();
// Remembers user's choice in viewer settings, as the preset is
COREPLUGINS_API void setPanelToggleTabsShown( const bool shown );

// Whether a panel stands open: as interface wants until user chooses - classic open, lite closed. Choice
// is dropped when interface changes and is kept nowhere, as simple shape of a dialog
class InterfaceDefaultChoice
{
public:
    COREPLUGINS_API bool isOpen();
    COREPLUGINS_API void setOpen( const bool open );
private:
    std::optional<bool> choice_;
    std::string lastSeenInterface_;
};

} // namespace HelpersUI
