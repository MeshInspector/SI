#include "UpdateRibbonMenu.h"

#include "RibbonExpander.h"

#include "DataModelUtils/i18n.h"

#include "Settings/AppConfig.h"
#include "Utils/Reflection.h"

#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRSystemPath.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRLocale.h"
#include "MRViewer/MRViewer.h"
#include "MRViewer/MRViewerSettingsManager.h"

namespace
{

// Config pair the ribbon is built from right now, before the preset suffix is applied; empty until the
// first load. Kept raw so that switching the preset re-derives the file instead of stacking suffixes.
std::pair<std::filesystem::path, std::filesystem::path> sCurrentConfigs;

// Where the chosen preset is kept between runs
constexpr char cRibbonPresetSetting[] = "SmileInspectorRibbonPreset";

// Empty until the first read: the value comes from the viewer settings, the config only names the presets
std::optional<std::string> sPreset;

// Where user's choice of panel tabs is kept between runs: 1 shown, 0 hidden, none - the config decides
constexpr char cPanelToggleTabsSetting[] = "SmileInspectorPanelToggleTabs";
constexpr int cPanelToggleTabsUnchosen = -1;
// that choice once read; the config is not cached, an account's one arrives after sign-in
std::optional<int> sPanelToggleTabsChoice;

// The preset the lite interface goes by, until a preset says what it is rather than what it is called
constexpr char cLitePreset[] = "Lite";

using PerCaseTypeConfigName = std::map<Utils::CaseType, std::pair<std::filesystem::path, std::filesystem::path>>;

// A layout variant of the ribbon: the suffix is appended to the stem of the UI json.
struct RibbonPresetConfig
{
    std::string name;
    std::string suffix; // empty for the layout the files are named after
    MLHELPERS_REFLECTED( (name) (suffix) )
};

struct RibbonConfigs
{
    PerCaseTypeConfigName perCaseType;
    std::filesystem::path defaultConfig;
    std::filesystem::path defaultItems;
    std::vector<RibbonPresetConfig> presets;
    // a config may name none: no tabs then
    std::optional<bool> panelToggleTabs;
    MLHELPERS_REFLECTED( (perCaseType) (defaultItems) (defaultConfig) (presets) (panelToggleTabs) )
};

RibbonConfigs sRibbonConfigs()
{
    return MLHelpers::getConfig<RibbonConfigs, "technical.RibbonConfigs">();
}

// The preset in use: what the settings remember, or the first one the config lists.
std::string sCurrentPreset()
{
    if ( sPreset )
        return *sPreset;

    const auto configs = sRibbonConfigs();
    const std::string fallback = configs.presets.empty() ? std::string{} : configs.presets.front().name;

    std::string saved;
    if ( const auto& settings = MR::getViewerInstance().getViewerSettingsManager() )
        saved = settings->loadString( cRibbonPresetSetting, fallback );

    const auto known = std::find_if(
        configs.presets.begin(), configs.presets.end(), [&saved]( const auto& p ) { return p.name == saved; } );
    sPreset = known != configs.presets.end() ? saved : fallback;
    return *sPreset;
}

// The UI json of the preset, or the given one when the preset has no file of its own.
std::filesystem::path sApplyPreset( const std::filesystem::path& uiConfig )
{
    const auto configs = sRibbonConfigs();
    const auto preset = std::find_if(
        configs.presets.begin(), configs.presets.end(),
        [name = sCurrentPreset()]( const auto& p ) { return p.name == name; } );
    if ( preset == configs.presets.end() || preset->suffix.empty() )
        return uiConfig;

    auto withSuffix = uiConfig;
    withSuffix.replace_filename(
        uiConfig.stem().u8string() + MR::asU8String( preset->suffix ) + uiConfig.extension().u8string() );
    if ( std::filesystem::exists( withSuffix ) )
        return withSuffix;

    Logs::info(
        "Ribbon preset {} has no layout of its own, falling back to {}", preset->name,
        PathUtils::pathToString( uiConfig ) );
    return uiConfig;
}

// Drops the items of collapsed expanders. Runs on every schema load, so the expanded state survives
// a case type switch and any other reload.
void sApplyRibbonExpanders()
{
    auto& schema = MR::RibbonSchemaHolder::schema();

    HelpersUI::hideItemsOfCollapsedExpanders();

    // Order matters: eliminate first, while a collapsed group still holds its toggle, otherwise the group
    // would be dropped as empty and the button with it - leaving no way to expand back.
    schema.eliminateEmptyGroups();
    HelpersUI::locateRibbonExpandersInGroups();
    MR::RibbonSchemaLoader::recalcItemSizes();
}

} // namespace

namespace HelpersUI
{

void RibbonSchemaLoader::loadSchema() const
{
    auto exePath = MR::SystemPath::getResourcesDirectory();
    reloadSchema( exePath / AppConfig::Files::items(), exePath / AppConfig::Files::appUI() );
}

void RibbonSchemaLoader::loadSchema( const std::filesystem::path& uIItems, const std::filesystem::path& path ) const
{
    // Before reading the jsons, not after: readMenuItemsList drops every name missing from schema.items,
    // so a toggle registered later would be silently thrown out of its group on the very first load.
    initRibbonExpanders();

    // The layout depends on the preset, the item list does not
    const auto uiConfig = sApplyPreset( path );

    auto itemsStructRes = MR::deserializeJsonValue( uIItems );
    if ( !itemsStructRes )
    {
        spdlog::warn( "Cannot parse Json file: {}", MR::utf8string( path ) );
        assert( false );
        return;
    }
    readItemsJson_( *itemsStructRes, SMILEINSPECTOR_I18N_ITEMS_JSON_NAME );

    Logs::info( "Reload ribbon UI config: {}", MR::utf8string( uiConfig ) );
    const auto domainId = MR::Locale::findDomain( SMILEINSPECTOR_I18N_ITEMS_JSON_NAME );
    auto uiStructRes = MR::deserializeJsonValue( uiConfig );
    if ( !uiStructRes )
    {
        spdlog::warn( "Cannot parse Json file: {}", MR::utf8string( uiConfig ) );
        assert( false );
        return;
    }
    readUIJson_( *uiStructRes, domainId );

    // Raw, without the suffix: the preset is applied again on every load, so it may change in between
    sCurrentConfigs = { uIItems, path };
    sApplyRibbonExpanders();
}

void RibbonSchemaLoader::reloadSchema( const std::filesystem::path& uIItems, const std::filesystem::path& path ) const
{
    auto& schema = MR::RibbonSchemaHolder::schema();

    schema.tabsOrder.clear();
    schema.tabsMap.clear();
    schema.groupsMap.clear();
    // Note: don't clear schema.items !!
    schema.defaultQuickAccessList.clear();
    schema.headerQuickAccessList.clear();
    schema.sceneButtonsList.clear();

    loadSchema( uIItems, path );
}

bool updateRibbonMenuForCaseType( const Utils::CaseType type )
{
    const auto ribbonConfigs = sRibbonConfigs();
    const std::pair<std::filesystem::path, std::filesystem::path> defaultItemsConfig = {
        ribbonConfigs.defaultItems, ribbonConfigs.defaultConfig };
    auto ribbonConfigNames =
        ribbonConfigs.perCaseType.contains( type ) ? ribbonConfigs.perCaseType.at( type ) : defaultItemsConfig;

    auto ribbonItemsFileName = MR::SystemPath::getResourcesDirectory() / ribbonConfigNames.first;
    auto ribbonConfigFileName = MR::SystemPath::getResourcesDirectory() / ribbonConfigNames.second;

    if ( !std::filesystem::exists( ribbonItemsFileName ) )
    {
        Logs::error( "Unable to open file::{}", PathUtils::pathToString( ribbonItemsFileName ) );
        return false;
    }
    if ( !std::filesystem::exists( ribbonConfigFileName ) )
    {
        Logs::error( "Unable to open file::{}", PathUtils::pathToString( ribbonConfigFileName ) );
        return false;
    }

    Logs::info( "Try to apply new ribbon config: {}", PathUtils::pathToString( ribbonConfigFileName ) );
    RibbonSchemaLoader reloader;
    reloader.reloadSchema( ribbonItemsFileName, ribbonConfigFileName );

    return true;
}

void reloadCurrentRibbonSchema()
{
    RibbonSchemaLoader loader;
    if ( sCurrentConfigs.first.empty() || sCurrentConfigs.second.empty() )
    {
        loader.loadSchema();
        return;
    }
    loader.reloadSchema( sCurrentConfigs.first, sCurrentConfigs.second );
}

bool isLiteInterface()
{
    return sCurrentPreset() == cLitePreset;
}

std::vector<std::string> ribbonPresets()
{
    const auto configs = sRibbonConfigs();
    std::vector<std::string> names;
    names.reserve( configs.presets.size() );
    for ( const auto& preset : configs.presets )
        names.push_back( preset.name );
    return names;
}

std::string currentRibbonPreset()
{
    return sCurrentPreset();
}

bool panelToggleTabsShown()
{
    if ( !sPanelToggleTabsChoice )
    {
        const auto& settings = MR::getViewerInstance().getViewerSettingsManager();
        sPanelToggleTabsChoice = settings ? settings->loadInt( cPanelToggleTabsSetting, cPanelToggleTabsUnchosen )
                                          : cPanelToggleTabsUnchosen;
    }
    if ( *sPanelToggleTabsChoice != cPanelToggleTabsUnchosen )
        return *sPanelToggleTabsChoice != 0;
    // asked every frame, so read in place rather than copied as sRibbonConfigs does
    return MLHelpers::getConfig<RibbonConfigs, "technical.RibbonConfigs">().panelToggleTabs.value_or( false );
}

void setPanelToggleTabsShown( const bool shown )
{
    sPanelToggleTabsChoice = shown ? 1 : 0;
    if ( const auto& settings = MR::getViewerInstance().getViewerSettingsManager() )
        settings->saveInt( cPanelToggleTabsSetting, *sPanelToggleTabsChoice );
    Logs::info( "Panel tabs are now {}", shown ? "shown" : "hidden" );
}

bool InterfaceDefaultChoice::isOpen()
{
    if ( const auto preset = sCurrentPreset(); lastSeenInterface_ != preset )
    {
        lastSeenInterface_ = preset;
        choice_.reset();
    }
    return choice_ ? *choice_ : !isLiteInterface();
}

void InterfaceDefaultChoice::setOpen( const bool open )
{
    choice_ = open;
}

void setRibbonPreset( const std::string& preset )
{
    if ( preset == sCurrentPreset() )
        return;

    const auto configs = sRibbonConfigs();
    const auto known = std::find_if(
        configs.presets.begin(), configs.presets.end(), [&preset]( const auto& p ) { return p.name == preset; } );
    if ( known == configs.presets.end() )
    {
        Logs::warn( "Ribbon preset {} is not listed in the config, the current one is kept", preset );
        return;
    }

    sPreset = preset;
    if ( const auto& settings = MR::getViewerInstance().getViewerSettingsManager() )
        settings->saveString( cRibbonPresetSetting, preset );
    Logs::info( "Ribbon preset is now {}", preset );

    // Same reason as in RibbonExpander::action: a reload clears the containers the ribbon draw is walking
    MR::CommandLoop::appendCommand( []() { reloadCurrentRibbonSchema(); } );
}

} // namespace HelpersUI
