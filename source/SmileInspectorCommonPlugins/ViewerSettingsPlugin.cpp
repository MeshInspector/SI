#include "ViewerSettingsPlugin.h"

#include "DeveloperModePlugin.h"
#include "ExperimentalMRS/ExperimentalCompassPlugin.h"
#include "FakeGingivaDeformPlugin.h"
#include "GingivaModelSwitch.h"
#include "RealGingivaDeformPlugin.h"
#include "SIUIElements.h"
#include "SmileBasePlugin.h"
#include "TeethMovementTableWidget.h"
#include "ToothAxes.h"
#include "ToothChartPlugin.h"
#include "UIShowModal.h"
#include "UIStyleGuards.h"
#include "UIUtils.h"
#include "UpdateRibbonMenu.h"

#include "SmileInspectorBasicUtils/PlatformUI.h"

#include "DentalGeometry/StagingCollisionResolve.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/L10nDictionary.h"
#include "DataModelUtils/WebServices/LCSCommunication.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/GingivaType.h"
#include "DataModel/TeethTransforms.h"
#include "DataModel/TreatmentPlanStrategy.h"

#include "Utils/FileIO.h"
#include "Utils/GeneralMacros.h"

// Zag Taishev: Copy from MRViewer/MRViewerSettingsPlugin.cpp

#include "MRMesh/MRConfig.h"
#include "MRMesh/MRDirectory.h"
#include "MRMesh/MRLog.h"
#include "MRMesh/MRObjectMesh.h"
#include "MRMesh/MRObjectPointsHolder.h"
#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRSceneSettings.h"
#include "MRMesh/MRSystem.h"
#include "MRPch/MRSpdlog.h"
#include "MRViewer/MRColorTheme.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRFileDialog.h"
#include "MRViewer/MRGladGlfw.h"
#include "MRViewer/MRGLMacro.h"
#include "MRViewer/MRImGuiMultiViewport.h"
#include "MRViewer/MRImGuiVectorOperators.h"
#include "MRViewer/MRI18n.h"
#include "MRViewer/MRLocale.h"
#include "MRViewer/MRModalDialog.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonSceneObjectsListDrawer.h"
#include "MRViewer/MRRibbonSchema.h"
#include "MRViewer/MRShowModal.h"
#include "MRViewer/MRSpaceMouseController.h"
#include "MRViewer/MRSpaceMouseHandlerHidapi.h"
#include "MRViewer/MRSpaceMouseHandlerWinEvents.h"
#include "MRViewer/MRTouchpadController.h"
#include "MRViewer/MRUnitSettings.h"
#include "MRViewer/MRViewerSettingsManager.h"
#include "MRViewer/MRViewportGlobalBasis.h"
#ifndef VIEWER_ONLY
#include "MRVoxels/MRObjectVoxels.h"
#endif

#include <charconv>

namespace
{

auto cStageRestrictionsValuesJsonKey = "StageRestrictions";
auto cDefaultStageRestrictionsTypeJsonKey = "StageRestrictions.DefaultPreset";
auto cEMRSControlsVisibility = "Personal.EMRSControlsVisibility";

auto cTreatmentRestrictionsValuesJsonKey = "TreatmentRestrictions";
auto cDefaultTreatmentRestrictionsTypeJsonKey = "TreatmentRestrictions.DefaultPreset";

auto cToothIdFormatJsonKey = "Personal.ToothIdFormat";

auto cToothAxesBasisJsonKey = "Personal.ToothAxesBasis";
auto cToothAxesOriginJsonKey = "Personal.ToothAxesOrigin";

#ifndef __EMSCRIPTEN__
// Combo of LCS presets and fields of its address, unscaled px
constexpr float cLCSPresetComboWidth = 120.0f;
constexpr float cLCSHostFieldWidth = 160.0f;
constexpr float cLCSPortFieldWidth = 50.0f;
// Codes of cases syncing named when LCS change is refused; more are only counted
constexpr size_t cLCSSyncingCasesShown = 3;
#endif

// the user config stores a choice by name, so reordering the enum cannot change what is stored
template <typename E>
const MR::Config::Enum& sEnumNames()
{
    static const MR::Config::Enum names = []
    {
        MR::Config::Enum result;
        for ( const std::string_view name : magic_enum::enum_names<E>() )
            result.push_back( name.data() );
        return result;
    }();
    return names;
}

template <typename E>
std::optional<E> sStoredEnum( const char* key )
{
    const auto& config = MR::Config::instance();
    if ( !config.hasEnum( sEnumNames<E>(), key ) )
        return {};
    return E( config.getEnum( sEnumNames<E>(), key ) );
}

template <typename E>
void sStoreEnum( const char* key, const E value )
{
    auto& config = MR::Config::instance();
    config.setEnum( sEnumNames<E>(), key, int( value ) );
    config.writeToFile();
}

// Drops what the user chose: a null value is not a name of the enum, so hasEnum() reads it as no choice at all
void sClearStored( const std::initializer_list<const char*> keys )
{
    auto& config = MR::Config::instance();
    for ( const auto key : keys )
        config.setJsonValue( key, Json::Value() );
    config.writeToFile();
}

const char* getViewerSettingTabName( ViewerSettingsPlugin::TabType tab )
{
    constexpr std::array<const char*, size_t( ViewerSettingsPlugin::TabType::Count )> tabNames{
        _t( "Quick" ),    _t( "Application" ), _t( "Control" ), _t( "3D View" ),   _t( "Units" ),
        _t( "Features" ), _t( "Clinical" ),    _t( "Gingiva" ), _t( "IP Contact" ) };
    return tabNames[int( tab )];
}

std::optional<bool> _EMRSControlsVisible;

#ifndef __EMSCRIPTEN__
std::shared_ptr<MR::RibbonMenuItem> sLCSPanelItem()
{
    const auto& items = MR::RibbonSchemaHolder::schema().items;
    const auto it = items.find( "Open LCS Panel" );
    return it != items.end() ? it->second.item : nullptr;
}
#endif

bool sHasLCSSettings()
{
#ifndef __EMSCRIPTEN__
    // LCS is a service of this computer: not in the browser
    return sLCSPanelItem() || !WebServices::LCS::presets().empty();
#else
    return false;
#endif
}

// a jaw with the real gingiva, or set to it, keeps its switch however the real gingiva came to be built
bool sHasRealGingiva( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    for ( const JawType jawType : DataModel::getActiveJawTypes() )
        if ( DataModel::hasZeroStageGingiva( jawPair, jawType ) ||
             DataModel::getJaw( jawPair, jawType )->getGingivaType() == DataModel::GingivaType::RealGingiva )
            return true;
    return false;
}

void sKeepDefaultPreset(
    const std::map<std::string, std::vector<DataModel::TeethStageRestriction>>& presets, std::string& defaultPreset )
{
    if ( !presets.contains( defaultPreset ) )
    {
        defaultPreset = presets.begin()->first;
    }
}

bool sIsFreePresetName( const std::string& presetName, const std::vector<std::string>& existingPresetNames )
{
    return !presetName.empty() &&
        std::find( existingPresetNames.begin(), existingPresetNames.end(), presetName ) == existingPresetNames.end();
}

void sShowRestrictionPresetsLoadError( const std::string& error )
{
    Logs::error( "Restriction presets are not loaded: {}", error );
    HelpersUI::ImGuiShowModalDialog(
        { .dialogType = HelpersUI::ModalDialogType::Error,
          .name = s_tr( "Load Presets" ),
          .texts = { s_tr( "The file does not hold valid restriction presets." ), error } } );
}

std::optional<std::map<std::string, std::vector<DataModel::TeethStageRestriction>>>
sReadRestrictionPresetsFromUserFile()
{
    MR::FileParameters openFileParameters;
    openFileParameters.filters.push_back( { s_tr( "JSON File" ), "*.json" } );
    const auto openFilePath = MR::openFileDialog( openFileParameters );
    if ( openFilePath.empty() )
    {
        return std::nullopt;
    }

    const auto presetsJson = Utils::FileIO::loadJsonFromFile( openFilePath );
    if ( !presetsJson )
    {
        sShowRestrictionPresetsLoadError( presetsJson.error() );
        return std::nullopt;
    }
    auto presets = DataModel::parseRestrictionPresets( *presetsJson );
    if ( !presets )
    {
        sShowRestrictionPresetsLoadError( presets.error() );
        return std::nullopt;
    }
    return std::move( *presets );
}

void sDrawPreviewGingivaCombo(
    const char* label, const char* configKey, const DataModel::PreviewGingiva prioryGingiva,
    const std::string& hoverTooltip )
{
    static_assert( magic_enum::enum_count<DataModel::PreviewGingiva>() == 3, "name every model, in enum order" );
    int modelIndex = int( prioryGingiva );
    const std::vector<std::string> modelNames{
        s_tr( "Both, as the jaw is set" ), s_tr( "Prefer fake gingiva" ), s_tr( "Prefer real gingiva" ) };
    const std::vector<std::string> modelTooltips{
        s_tr( "Both gingiva models go into the file, and each jaw shows the one it is set to." ),
        s_tr(
            "The fake gingiva goes into the file. A jaw keeps its real gingiva instead if it has no fake one, or if stage gingivas are baked and only the real one can be." ),
        s_tr(
            "The real gingiva goes into the file. A jaw keeps its fake gingiva instead if it has no real one, or if stage gingivas are baked and only the fake one can be." ) };
    if ( SI::UI::combo( label, &modelIndex, modelNames, true, modelTooltips ) )
        MLHelpers::GlobalConfig::modifyValue<DataModel::PreviewGingiva>(
            configKey, DataModel::PreviewGingiva( modelIndex ) );
    ImGuiHelpers::setEnabledTooltipIfHovered( hoverTooltip.c_str() );
}

} // namespace

namespace ViewerSettings
{

bool isEMRSControlsVisible()
{
    // save value in cache to protect from searching every frame in json
    if ( !_EMRSControlsVisible.has_value() )
        _EMRSControlsVisible = MR::Config::instance().getBool( cEMRSControlsVisibility, true );
    return _EMRSControlsVisible.value();
}

void setEMRSControlsVisible( const bool on )
{
    _EMRSControlsVisible = on;
    MR::Config::instance().setBool( cEMRSControlsVisibility, *_EMRSControlsVisible );
}

void applyStoredToothIdFormat()
{
    if ( const auto stored = sStoredEnum<ToothIdFormat>( cToothIdFormatJsonKey ) )
        setToothIdFormat( *stored );
}

void applyStoredToothAxes()
{
    ToothAxes::set(
        sStoredEnum<TeethTransforms::ToothMovementBasis>( cToothAxesBasisJsonKey ),
        sStoredEnum<TeethTransforms::ToothMovementBasisOrigin>( cToothAxesOriginJsonKey ) );
}

void resetStoredToothAxes()
{
    ToothAxes::set( {}, {} );
    sClearStored( { cToothAxesBasisJsonKey, cToothAxesOriginJsonKey } );
}

void setToothAxesOrigin( const TeethTransforms::ToothMovementBasisOrigin origin )
{
    Logs::info( "Tooth axes origin: {}", magic_enum::enum_name( origin ) );
    ToothAxes::set( ToothAxes::get().basis, origin );
    sStoreEnum( cToothAxesOriginJsonKey, origin );
    if ( auto compass = ExperimentalCompassPlugin::instance() )
        compass->setupCompass();
    if ( auto table = TeethMovementTableWidget::instance() )
        table->refresh();
}

void resetStoredToothIdFormat()
{
    setToothIdFormat( std::nullopt );
    sClearStored( { cToothIdFormatJsonKey } );
}

} // namespace ViewerSettings

ViewerSettingsPlugin::ViewerSettingsPlugin() : MR::StatePlugin( "SmileInspector Viewer settings" )
{
    shadowGl_ = std::make_unique<MR::ShadowsGL>();
    MR::CommandLoop::appendCommand(
        [&]()
        {
            auto& viewer = MR::getViewerInstance();

            if ( viewer.isGLInitialized() && MR::loadGL() )
            {
                GL_EXEC( glGetIntegerv( GL_MAX_SAMPLES, &maxSamples_ ) );
                storedSamples_ = viewer.getMSAA();
                maxSamples_ =
                    std::max( std::min( maxSamples_, 16 ), storedSamples_ ); // there are some known issues with 32 MSAA
                gpuOverridesMSAA_ = storedSamples_ !=
                    viewer.getRequestedMSAA(); // if it fails on application start - gpu overrides settings
#ifdef __EMSCRIPTEN__
                if ( !viewer.isSceneTextureEnabled() )
                    maxSamples_ =
                        std::min( maxSamples_, 4 ); // web does not allow more then x4 msaa for main framebuffer
#endif
            }
        },
        MR::CommandLoop::StartPosition::AfterWindowAppear );
}

void ViewerSettingsPlugin::drawDialog( ImGuiContext* )
{
    gingivaBaseEditor_.commitReleasedEdits();
    const float menuScaling = MR::UI::scale();
    // the width of the design
    const float menuWidth = 640.0f * menuScaling;

    // The shift of the main viewport is added by hand: LoadSavedWindowPos applies it only when the plugin
    // leaves the position to it, and without it the window opens on whichever monitor holds the origin.
    const auto viewportShift = MR::ImGuiMV::GetMainViewportShift();
    ImVec2 position{
        ( viewer->framebufferSize.x - menuWidth ) / 2 + viewportShift.x,
        viewer->framebufferSize.y / 6.0f + viewportShift.y };

    // Our own helper and not ImGuiBeginWindow_ of MeshLib: the title bar is then as in every plugin
    // dialog, DialogHeaderBaseStyle and all
    const bool windowOpened = beginCustomStatePlugin(
        uiName().c_str(), &dialogIsOpen_,
        { .collapsed = &dialogIsCollapsed_, .width = menuWidth, .position = &position } );
    if ( !windowOpened )
        return;

    // the tabs of the design, told their captions so that a locale with longer words still fits the bar
    std::vector<TabType> tabs;
    std::vector<std::string> tabCaptions;
    for ( int i = 0; i < int( TabType::Count ); ++i )
    {
        // Veneer keeps only LCS settings of Features tab
        if ( i == int( TabType::Features ) && Application::type() == Utils::CaseType::Veneer && !sHasLCSSettings() )
            continue;
        tabs.push_back( TabType( i ) );
        tabCaptions.push_back( s_tr( getViewerSettingTabName( TabType( i ) ) ) );
    }
    if ( SI::UI::beginTabBar( "##MainTabs", tabCaptions ) )
    {
        for ( size_t i = 0; i < tabs.size(); ++i )
        {
            const auto tab = tabs[i];
            bool needToSelect = orderedTab_ == tab;
            if ( SI::UI::beginTabItem(
                     tabCaptions[i].c_str(), nullptr, needToSelect ? ImGuiTabItemFlags_SetSelected : 0 ) )
            {
                if ( needToSelect )
                    orderedTab_ = TabType::Count;
                activeTab_ = tab;
                drawTab_( menuWidth, menuScaling );
                drawCustomSettings_( "Tools", true );
                SI::UI::endTabItem();
            }
        }
        SI::UI::endTabBar();
    }

    ImGui::EndCustomStatePlugin();
}

void ViewerSettingsPlugin::updateThemes()
{
    selectedUserPreset_ = -1;
    userThemesPresets_.clear();
    userThemesPresets_.push_back( "Dark" );
    userThemesPresets_.push_back( "Light" );
    auto colorThemeType = MR::ColorTheme::getThemeType();
    auto colorThemeName = MR::ColorTheme::getThemeName();
    if ( colorThemeType == MR::ColorTheme::Type::Default )
    {
        if ( colorThemeName == MR::ColorTheme::getPresetName( MR::ColorTheme::Preset::Light ) )
            selectedUserPreset_ = 1;
        else
            selectedUserPreset_ = 0;
    }

    auto userThemesDir = MR::ColorTheme::getUserThemesDirectory();
    int i = int( userThemesPresets_.size() );
    std::error_code ec;
    if ( std::filesystem::is_directory( userThemesDir, ec ) )
    {
        for ( auto entry : MR::Directory{ userThemesDir, ec } )
        {
            if ( entry.is_regular_file( ec ) )
            {
                auto ext = entry.path().extension().u8string();
                for ( auto& c : ext )
                    c = (char)tolower( c );

                if ( ext != u8".json" )
                    break;
                std::string themeName = MR::utf8string( entry.path().stem() );
                userThemesPresets_.push_back( themeName );
                if ( selectedUserPreset_ == -1 && themeName == MR::ColorTheme::getThemeName() )
                    selectedUserPreset_ = i;
                ++i;
            }
        }
    }
}

void ViewerSettingsPlugin::addComboSettings( const TabType tab, std::shared_ptr<ExternalSettings> settings )
{
    comboSettings_[size_t( tab )].push_back( settings );
}

void ViewerSettingsPlugin::addClinicalTab( const std::shared_ptr<ExternalSettings>& settings )
{
    clinicalTabs_.push_back( settings );
}

void ViewerSettingsPlugin::delComboSettings( const TabType tab, const ExternalSettings* settings )
{
    [[maybe_unused]] auto c =
        std::erase_if( comboSettings_[size_t( tab )], [settings]( const auto& v ) { return v.get() == settings; } );
    assert( c == 1 );
}

ViewerSettingsPlugin* ViewerSettingsPlugin::instance()
{
    static ViewerSettingsPlugin* self = [&]() -> ViewerSettingsPlugin*
    {
        auto viewerSettingsIt = MR::RibbonSchemaHolder::schema().items.find( "SmileInspector Viewer settings" );
        if ( viewerSettingsIt == MR::RibbonSchemaHolder::schema().items.end() )
            return nullptr;
        return dynamic_cast<ViewerSettingsPlugin*>( viewerSettingsIt->second.item.get() );
    }();
    return self;
}

void ViewerSettingsPlugin::setActiveTab( TabType tab )
{
    orderedTab_ = tab;
}

bool ViewerSettingsPlugin::onEnable_()
{
    backgroundColor_.w = -1.0f;

    allowChangeToolbar_ = MLHelpers::getConfig<bool, "technical.QuickAccessWidget.allowChangeToolbar">();

    updateDialog_();

    return true;
}

bool ViewerSettingsPlugin::onDisable_()
{
    gingivaBaseEditor_.commitPendingEdits();
    userThemesPresets_.clear();
    return true;
}

void ViewerSettingsPlugin::drawTab_( float menuWidth, float menuScaling )
{
    switch ( activeTab_ )
    {
    case ViewerSettingsPlugin::TabType::Quick:
        drawQuickTab_( menuWidth, menuScaling );
        break;
    case ViewerSettingsPlugin::TabType::Application:
        drawApplicationTab_( menuWidth, menuScaling );
        break;
    case ViewerSettingsPlugin::TabType::Control:
        drawControlTab_( menuWidth, menuScaling );
        break;
    case ViewerSettingsPlugin::TabType::Viewport:
        drawViewportTab_( menuWidth, menuScaling );
        break;
    case ViewerSettingsPlugin::TabType::MeasurementUnits:
        drawMeasurementUnitsTab_( menuScaling );
        break;
    case ViewerSettingsPlugin::TabType::Features:
        drawFeaturesTab_();
        break;
    case ViewerSettingsPlugin::TabType::ClinicalParameters:
        drawClinicalParametersTab_( menuWidth, menuScaling );
        break;
    case ViewerSettingsPlugin::TabType::FakeGingivaParameters:
        drawGingivaSettingsTab_( menuWidth, menuScaling );
        break;
    case ViewerSettingsPlugin::TabType::IPContacts:
        drawIPContactsTab_( menuScaling );
        break;
    case ViewerSettingsPlugin::TabType::Count:
    default:
        break;
    }
}

void ViewerSettingsPlugin::drawQuickTab_( float menuWidth, float menuScaling )
{
    auto ribbonMenu = MR::getViewerInstance().getMenuPluginAs<MR::RibbonMenu>();
    if ( !ribbonMenu )
        return;

    drawSeparator_( _t( "General" ) );

    // edit: move Theme selector under developer options
    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        drawThemeSelector_( menuScaling );
    }
    drawProjectionModeSelector_( menuScaling, 200.0f * menuScaling );

    const auto& style = ImGui::GetStyle();
    ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { style.ItemSpacing.x, style.ItemSpacing.y * 2 } );

    drawShadingModeCombo_( false, menuScaling, 200.0f * menuScaling );
    drawBackgroundButton_( true );

    ImGui::PopStyleVar();

    const float btnHalfSizeX = ( menuWidth - style.WindowPadding.x * 2 - style.ItemSpacing.x ) / 2.f;

    {
        const bool disableChangeToolbar = !allowChangeToolbar_;
        if ( disableChangeToolbar )
            ImGui::BeginDisabled();
        if ( MR::UI::button( _tr( "Toolbar Customize" ), { btnHalfSizeX, 0 } ) && ribbonMenu )
            ribbonMenu->openToolbarCustomize();
        if ( disableChangeToolbar )
        {
            ImGui::EndDisabled();
            ImGuiHelpers::setDisabledTooltipIfHovered(
                _tr( "It's not allowed to change quick-access toolbar items for now." ) );
        }
    }

    ImGui::SameLine();
    if ( MR::UI::button( _tr( "Show Hotkeys" ), { btnHalfSizeX, 0 } ) && ribbonMenu )
        ribbonMenu->setShowShortcuts( true );

    drawMouseSceneControlsSettings_( menuWidth, menuScaling );
}

void ViewerSettingsPlugin::drawGlobalSettings_( float buttonWidth, float menuScaling )
{
    drawSeparator_( _t( "Global" ) );

    bool value = ViewerSettings::isEMRSControlsVisible();
    if ( SI::UI::checkbox( _tr( "Dental Object Control controls visibility" ), &value ) )
    {
        ViewerSettings::setEMRSControlsVisible( value );
    }

    ImGui::Text( "" );

    bool resetClicked = MR::UI::button( _tr( "Reset Settings" ), MR::Vector2f( buttonWidth, 0 ) );
    drawResetDialog_( resetClicked, menuScaling );
}

void ViewerSettingsPlugin::drawApplicationTab_( float /*menuWidth*/, float menuScaling )
{
    auto ribbonMenu = MR::getViewerInstance().getMenuPluginAs<MR::RibbonMenu>();
    if ( !ribbonMenu )
        return;
    const float btnHalfSizeX = 168.0f * menuScaling;

    drawSeparator_( _t( "Interface" ) );

    const auto& style = ImGui::GetStyle();
    ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { style.ItemSpacing.x, style.ItemSpacing.y * 1.5f } );
    // edit: remove Theme selector drawThemeSelector_( menuScaling );

    ImGui::SetNextItemWidth( 200.0f * menuScaling );
    // shown in percent, as scale of interface is told everywhere; applied once slider is let go, not while dragged
    int scalePercent = int( std::lround( tempUserScaling_ * 100.f ) );
    if ( SI::UI::slider( _tr( "UI Scale" ), scalePercent, 50, 400, "%d%%" ) )
        tempUserScaling_ = float( scalePercent ) / 100.f;
    if ( ImGui::IsItemDeactivatedAfterEdit() )
    {
        viewer->getMenuPlugin()->setUserScaling( tempUserScaling_ );
        tempUserScaling_ = viewer->getMenuPlugin()->getUserScaling();
    }

    // Ribbon layout presets come from technical.RibbonConfigs; with a single one there is nothing to pick
    if ( const auto presets = HelpersUI::ribbonPresets(); presets.size() > 1 )
    {
        std::vector<std::string> captions;
        captions.reserve( presets.size() );
        for ( const auto& preset : presets )
            captions.push_back( s_tr( preset.c_str() ) );

        const auto current = HelpersUI::currentRibbonPreset();
        const auto it = std::find( presets.begin(), presets.end(), current );
        int index = it != presets.end() ? int( it - presets.begin() ) : 0;

        ImGui::SetNextItemWidth( 200.0f * menuScaling );
        if ( SI::UI::combo( _tr( "Interface Mode" ), &index, captions ) )
            HelpersUI::setRibbonPreset( presets[index] );
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "How the tools of the application are laid out" ) );
    }

    // until chosen here, technical.RibbonConfigs.panelToggleTabs decides
    bool panelTabs = HelpersUI::panelToggleTabsShown();
    if ( SI::UI::checkbox( _tr( "Panel Tabs" ), &panelTabs ) )
        HelpersUI::setPanelToggleTabsShown( panelTabs );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "Show tabs that hide the toolbar and the panels beside the scene" ) );

    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        drawLanguageSelector_( menuScaling );
    }

    bool savedDialogsBackUp = viewer->getMenuPlugin()->isSavedDialogPositionsEnabled();
    bool savedDialogsVal = savedDialogsBackUp;
    SI::UI::checkbox( _tr( "Save Tool Window Positions" ), &savedDialogsVal );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "If checked then enables using of saved positions of tool windows in the config file" ) );

    SI::UI::checkbox( _tr( "Show Experimental Features" ), &viewer->experimentalFeatures );
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Show experimental or diagnostic tools and controls" ) );

    ImGui::PopStyleVar();

    if ( savedDialogsVal != savedDialogsBackUp )
        viewer->getMenuPlugin()->enableSavedDialogPositions( savedDialogsVal );

    {
        const bool disableChangeToolbar = !allowChangeToolbar_;
        if ( disableChangeToolbar )
            ImGui::BeginDisabled();
        if ( MR::UI::button( _tr( "Toolbar Customize" ), { btnHalfSizeX, 0 } ) && ribbonMenu )
            ribbonMenu->openToolbarCustomize();
        if ( disableChangeToolbar )
        {
            ImGui::EndDisabled();
            ImGuiHelpers::setDisabledTooltipIfHovered(
                _tr( "It's not allowed to change quick-access toolbar items for now." ) );
        }
    }

    // edit: remove Behavior section

    drawGlobalSettings_( btnHalfSizeX, menuScaling );

    if ( ribbonMenu )
    {
        drawSeparator_( _t( "Notifications" ) );

        SI::UI::checkbox(
            _tr( "Time Reports" ),
            [&]() { return bool( ribbonMenu->getRibbonNotifier().allowedTagMask & MR::NotificationTags::Report ); },
            [&]( bool on )
            {
                if ( on )
                    ribbonMenu->getRibbonNotifier().allowedTagMask |= MR::NotificationTags::Report;
                else
                    ribbonMenu->getRibbonNotifier().allowedTagMask &= ~MR::NotificationTags::Report;
            } );
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Show duration of last operation of the application." ) );

        SI::UI::checkbox(
            _tr( "Recommendations" ), [&]()
            { return bool( ribbonMenu->getRibbonNotifier().allowedTagMask & MR::NotificationTags::Recommendation ); },
            [&]( bool on )
            {
                if ( on )
                    ribbonMenu->getRibbonNotifier().allowedTagMask |= MR::NotificationTags::Recommendation;
                else
                    ribbonMenu->getRibbonNotifier().allowedTagMask &= ~MR::NotificationTags::Recommendation;
            } );
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Show notifications with recommended actions." ) );

        SI::UI::checkbox(
            _tr( "Implicit Changes" ), [&]()
            { return bool( ribbonMenu->getRibbonNotifier().allowedTagMask & MR::NotificationTags::ImplicitChanges ); },
            [&]( bool on )
            {
                if ( on )
                    ribbonMenu->getRibbonNotifier().allowedTagMask |= MR::NotificationTags::ImplicitChanges;
                else
                    ribbonMenu->getRibbonNotifier().allowedTagMask &= ~MR::NotificationTags::ImplicitChanges;
            } );
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr(
            "Notify when some changes were made implicitly by the application. (mostly appear on import of non-manifold models)" ) );

        SI::UI::checkbox(
            _tr( "Important" ),
            [&]() { return bool( ribbonMenu->getRibbonNotifier().allowedTagMask & MR::NotificationTags::Important ); },
            [&]( bool on )
            {
                if ( on )
                    ribbonMenu->getRibbonNotifier().allowedTagMask |= MR::NotificationTags::Important;
                else
                    ribbonMenu->getRibbonNotifier().allowedTagMask &= ~MR::NotificationTags::Important;
            } );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "Show important messages about errors or warnings that could happen." ) );
    }

    // edit: remove mru inner formats section drawMruInnerFormats_( menuWidth );

#if 0 // Hide unimplemented settings
#ifndef __EMSCRIPTEN__
    drawSeparator_( "Files and Folders" );
    // TODO
    const float menuScaling = MR::UI::scale();
    static std::string logFolderPath = MR::utf8string( MR::Logger::instance().getLogFileName().parent_path() );
    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { 1.5f * MR::cButtonPadding * menuScaling, MR::cButtonPadding * menuScaling } );
    MR::UI::inputText( "##LogFolderPath", logFolderPath );
    ImGui::SameLine( 0, 1.5f * style.ItemInnerSpacing.x );
    if ( ImGui::Link( "Logs folder") )
        MR::OpenDocument( MR::asU8String( logFolderPath ) );
    ImGui::PopStyleVar();
    ImGui::SameLine( 0.0f, 0.0f );
    ImGui::SameLine( 0.0f, -30.0f * menuScaling );
    if ( MR::UI::button( "...", ImVec2( 24.0f * menuScaling, 24.0f * menuScaling ) ) )
    {
        std::filesystem::path newPath = MR::openFolderDialog( MR::asU8String( logFolderPath ) );
        if ( !newPath.empty() )
            logFolderPath = MR::utf8string( newPath );
    }
#endif
#endif
}

void ViewerSettingsPlugin::drawControlTab_( float menuWidth, float menuScaling )
{
    auto ribbonMenu = MR::getViewerInstance().getMenuPluginAs<MR::RibbonMenu>();
    if ( !ribbonMenu )
        return;
    drawSeparator_( _t( "Keyboard" ) );

    auto& style = ImGui::GetStyle();
    const float btnHalfSizeX = ( menuWidth - style.WindowPadding.x * 2 - style.ItemSpacing.x ) / 2.f;
    if ( MR::UI::button( _tr( "Show Hotkeys" ), MR::Vector2f( btnHalfSizeX, 0 ) ) && ribbonMenu )
        ribbonMenu->setShowShortcuts( true );

    drawMouseSceneControlsSettings_( menuWidth, menuScaling );
#ifndef __EMSCRIPTEN__
    drawTouchpadSettings_(); // touchpad is not supported in the WASM build (MeshLib limitation)
#endif
    drawSpaceMouseSettings_( menuWidth );
}

void ViewerSettingsPlugin::drawViewportTab_( float menuWidth, float menuScaling )
{
    auto& viewport = viewer->viewport();
    const auto& viewportParameters = viewport.getParameters();
    const auto& style = ImGui::GetStyle();

    drawSeparator_( _t( "Viewport" ) );

    if ( viewer->viewport_list.size() > 1 )
        ImGui::Text( "%s: %d", _tr( "Current viewport" ), viewport.id.value() );

    ImGui::SetNextItemWidth( 170.0f * menuScaling );
    auto rotMode = viewportParameters.rotationMode;

    ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { style.ItemSpacing.x, style.ItemSpacing.y * 1.5f } );

    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { style.FramePadding.x, MR::cButtonPadding * menuScaling } );
    SI::UI::combo(
        _tr( "Rotation Mode" ), (int*)&rotMode,
        MR::Locale::translateAll(
            std::vector<std::string>{ _t( "Scene Center" ), _t( "Pick / Scene Center" ), _t( "Pick" ) } ) );
    viewport.rotationCenterMode( rotMode );
    ImGui::PopStyleVar();

    ImGui::PushItemWidth( 80 * menuScaling );

    bool showAxes = viewer->basisAxes->isVisible( viewport.id );
    SI::UI::checkbox( _tr( "Show Axes" ), &showAxes );
    viewport.showAxes( showAxes );
    ImGui::SameLine();

    ImGui::SetCursorPosX( 155.0f * menuScaling );
    bool showGlobalBasis = viewer->globalBasis->isVisible( viewport.id );
    SI::UI::checkbox( _tr( "Show Global Basis" ), &showGlobalBasis );
    viewport.showGlobalBasis( showGlobalBasis );

    ImGui::PushItemWidth( 170 * menuScaling );
    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { style.FramePadding.x, MR::cButtonPadding * menuScaling } );
    bool isAutoGlobalBasisSize =
        viewportParameters.globalBasisScaleMode == MR::Viewport::Parameters::GlobalBasisScaleMode::Auto;
    if ( isAutoGlobalBasisSize )
    {
        MR::UI::readOnlyValue<MR::LengthUnit>( _tr( "Global Basis Scale" ), viewportParameters.objectScale * 0.5f );
    }
    else
    {
        auto size = viewer->globalBasis->getAxesLength( viewport.id );
        MR::UI::drag<MR::LengthUnit>(
            _tr( "Global Basis Scale" ), size, viewportParameters.objectScale * 0.01f, 1e-9f );
        viewer->globalBasis->setAxesProps( size, viewer->globalBasis->getAxesWidth( viewport.id ), viewport.id );
    }
    ImGui::PopStyleVar();
    ImGui::SameLine();
    ImGui::SetCursorPosY( ImGui::GetCursorPosY() + ( MR::cButtonPadding - MR::cCheckboxPadding ) * menuScaling );
    if ( SI::UI::checkbox( _tr( "Auto" ), &isAutoGlobalBasisSize ) )
    {
        auto paramsCpy = viewportParameters;
        paramsCpy.globalBasisScaleMode = isAutoGlobalBasisSize ? MR::Viewport::Parameters::GlobalBasisScaleMode::Auto
                                                               : MR::Viewport::Parameters::GlobalBasisScaleMode::Fixed;
        viewport.setParameters( paramsCpy );
    }

    bool showRotCenter = viewer->rotationSphere->isVisible( viewport.id );
    SI::UI::checkbox( _tr( "Show Rotation Center" ), &showRotCenter );
    viewport.showRotationCenter( showRotCenter );

    ImGui::PopItemWidth();
    ImGui::PopStyleVar();
    ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { style.ItemSpacing.x, style.ItemSpacing.y * 2 } );

    drawProjectionModeSelector_( menuScaling, 170.0f * menuScaling );
    drawBackgroundButton_( false );

    ImGui::PopStyleVar();

    auto coef = MR::SceneSettings::get( MR::SceneSettings::FloatType::AmbientCoefSelectedObj );
    ImGui::SetNextItemWidth( 170.0f * menuScaling );
    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { style.FramePadding.x, MR::cButtonPadding * menuScaling } );
    if ( MR::UI::drag<MR::NoUnit>( _tr( "Selected Highlight Modifier" ), coef, 0.01f, 1.0f, 10.0f ) )
    {
        MR::SceneSettings::set( MR::SceneSettings::FloatType::AmbientCoefSelectedObj, coef );
    }

    MR::UI::setTooltipIfHovered( _tr( "Ambient light brightness multiplication factor for selected objects" ) );
    ImGui::PopStyleVar();

    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { style.FramePadding.x, MR::cButtonPadding * menuScaling } );
    const bool showClippingPlane =
        viewer->experimentalFeatures && MR::RibbonButtonDrawer::CustomCollapsingHeader( _tr( "Clipping Plane" ) );
    ImGui::PopStyleVar();

    if ( showClippingPlane )
    {
        auto plane = viewportParameters.clippingPlane;
        auto showPlane = viewer->clippingPlaneObject->isVisible( viewport.id );
        plane.n = plane.n.normalized();
        auto w = ImGui::GetContentRegionAvail().x;
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { style.FramePadding.x, MR::cButtonPadding * menuScaling } );
        ImGui::SetNextItemWidth( w );
        MR::UI::drag<MR::NoUnit>( "##ClippingPlaneNormal", plane.n, 1e-3f );
        ImGui::SetNextItemWidth( w / 2.0f );
        MR::UI::drag<MR::NoUnit>( "##ClippingPlaneD", plane.d, 1e-3f );
        ImGui::SameLine();
        ImGui::PopStyleVar();
        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + ( MR::cButtonPadding - MR::cCheckboxPadding ) * menuScaling );
        const auto showClippingLabel = s_tr( "Show" ) + "##ClippingPlane";
        SI::UI::checkbox( showClippingLabel.c_str(), &showPlane );
        viewport.setClippingPlane( plane );
        viewport.showClippingPlane( showPlane );
    }

    // edit: remove Options section

    drawSeparator_( _t( "Defaults" ) );

    drawShadingModeCombo_( true, menuScaling, 170.0f * menuScaling );
    drawUpDirectionSelector_();

    drawSeparator_( _t( "Render" ) );

    drawRenderOptions_( menuScaling );
    drawShadowsOptions_( menuWidth, menuScaling );

    drawGlobalSettings_( 168.0f * menuScaling, menuScaling );
}

void ViewerSettingsPlugin::drawMeasurementUnitsTab_( float menuScaling )
{
    (void)menuScaling;

    static constexpr int cMaxPrecision = 9;

    { // Common.
        drawSeparator_( _t( "Common" ) );

        // --- Leading zero
        const auto& style = ImGui::GetStyle();
        ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { style.ItemSpacing.x, style.ItemSpacing.y * 1.5f } );
        bool value = MR::UnitSettings::getShowLeadingZero();
        if ( SI::UI::checkbox( _tr( "Leading zero" ), &value ) )
            MR::UnitSettings::setShowLeadingZero( value );
        ImGui::SetItemTooltip( "%s", _tr( "If disabled, remove the lone zeroes before the decimal point." ) );
        ImGui::PopStyleVar();

        // --- Thousands separator

        ImGui::PushItemWidth( 170.0f * menuScaling );
        MR_FINALLY
        {
            ImGui::PopItemWidth();
        };

        char thouSep[2] = { MR::UnitSettings::getThousandsSeparator(), '\0' };
        ImGui::PushStyleVar(
            ImGuiStyleVar_FramePadding,
            ImVec2(
                std::floor( ( ImGui::CalcItemWidth() - ImGui::CalcTextSize( thouSep ).x ) / 2 ),
                MR::cButtonPadding * menuScaling ) );
        MR_FINALLY
        {
            ImGui::PopStyleVar();
        };

        if ( MR::UI::inputTextIntoArray(
                 _tr( "Thousands Separator" ), thouSep, sizeof thouSep, ImGuiInputTextFlags_AutoSelectAll ) )
            MR::UnitSettings::setThousandsSeparator( thouSep[0] );

        // If the separator is empty or a space, display a string explaining that on top of the textbox.
        if ( !ImGui::IsItemActive() )
        {
            std::string label;
            if ( thouSep[0] == 0 )
                label = _tr( "None" );
            else if ( thouSep[0] == ' ' )
                label = _tr( "Space" );

            if ( !label.empty() )
            {
                ImVec2 textSize = ImGui::CalcTextSize( label.c_str() );
                ImGui::GetWindowDrawList()->AddText(
                    ImGui::GetItemRectMin() +
                        ( ImVec2( ImGui::CalcItemWidth(), ImGui::GetItemRectSize().y ) - textSize ) / 2,
                    ImGui::GetColorU32( ImGuiCol_TextDisabled ), label.c_str() );
            }
        }
    }

    { // Length.
        ImGui::PushItemWidth( 170.0f * menuScaling );
        drawSeparator_( _t( "Linear" ) );

        ImGui::PushID( "length" );
        MR_FINALLY
        {
            ImGui::PopID();
        };

        // --- Units

        static const std::vector<std::string> optionNames = []
        {
            std::vector<std::string> ret;
            ret.reserve( std::size_t( MR::LengthUnit::_count ) + 1 );
            for ( std::size_t i = 0; i < std::size_t( MR::LengthUnit::_count ); i++ )
                ret.emplace_back( getUnitInfo( MR::LengthUnit( i ) ).prettyName );
            ret.emplace_back( _t( "No units" ) );
            return ret;
        }();

        int option = int( MR::UnitSettings::getUiLengthUnit().value_or( MR::LengthUnit::_count ) );
        const auto& style = ImGui::GetStyle();
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { style.FramePadding.x, MR::cButtonPadding * menuScaling } );
        const auto unitLengthLabel = s_tr( "Unit" ) + "##length";
        if ( SI::UI::combo( unitLengthLabel.c_str(), &option, MR::Locale::translateAll( optionNames ) ) )
        {
            if ( option == int( MR::LengthUnit::_count ) )
                MR::UnitSettings::setUiLengthUnit( {}, true );
            else
                MR::UnitSettings::setUiLengthUnit( MR::LengthUnit( option ), true );
        }

        // --- Precision
        int precision = MR::UnitSettings::getUiLengthPrecision();
        const auto precisionLengthLabel = s_tr( "Precision" ) + "##length";
        if ( MR::UI::drag<MR::NoUnit>( precisionLengthLabel.c_str(), precision, 1, 0, cMaxPrecision ) )
            MR::UnitSettings::setUiLengthPrecision( precision );

        ImGui::PopStyleVar();
        ImGui::PopItemWidth();
    }

    { // Angle.
        ImGui::PushItemWidth( 170.0f * menuScaling );
        drawSeparator_( _t( "Angular" ) );

        static const std::vector<std::string> flavorOptions = []
        {
            std::vector<std::string> ret;
            ret.reserve( std::size_t( MR::DegreesMode::_count ) );
            for ( std::size_t i = 0; i < std::size_t( MR::DegreesMode::_count ); i++ )
                ret.emplace_back( toString( MR::DegreesMode( i ) ) );
            return ret;
        }();

        int flavorOption = int( MR::UnitSettings::getDegreesMode() );

        // Degree mode.
        const auto& style = ImGui::GetStyle();
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { style.FramePadding.x, MR::cButtonPadding * menuScaling } );
        const auto unitAngleLabel = s_tr( "Unit" ) + "##angle";
        if ( SI::UI::combo( unitAngleLabel.c_str(), &flavorOption, MR::Locale::translateAll( flavorOptions ) ) )
            MR::UnitSettings::setDegreesMode( MR::DegreesMode( flavorOption ), true );

        // Degree-mode-specific options.

        if ( MR::getDefaultUnitParams<MR::AngleUnit>().degreesMode == MR::DegreesMode::degrees )
        {
            // --- Precision

            int precision = MR::UnitSettings::getUiAnglePrecision();
            const auto precisionAngleLabel = s_tr( "Precision" ) + "##angle";
            if ( MR::UI::drag<MR::NoUnit>( precisionAngleLabel.c_str(), precision, 1, 0, cMaxPrecision ) )
                MR::UnitSettings::setUiAnglePrecision( precision );
        }

        ImGui::PopStyleVar();
        ImGui::PopItemWidth();
    }

    { // Ratio.
        ImGui::PushItemWidth( 170.0f * menuScaling );
        drawSeparator_( _t( "Scale and Ratios" ) );

        ImGui::PushStyleVar(
            ImGuiStyleVar_FramePadding, { ImGui::GetStyle().FramePadding.x, MR::cButtonPadding * menuScaling } );

        // --- Precision

        int precision = MR::UnitSettings::getUiRatioPrecision();
        const auto precisionRatioLabel = s_tr( "Precision" ) + "##ratio";
        if ( MR::UI::drag<MR::NoUnit>( precisionRatioLabel.c_str(), precision, 1, 0, cMaxPrecision ) )
            MR::UnitSettings::setUiRatioPrecision( precision );

        ImGui::PopStyleVar();
        ImGui::PopItemWidth();
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    if ( MR::UI::button( _tr( "Reset Unit Settings" ) ) )
        MR::UnitSettings::resetToDefaults();
}

void ViewerSettingsPlugin::drawFeaturesTab_()
{
    if ( Application::type() != Utils::CaseType::Veneer )
    {
        drawSeparator_( _t( "Doctor Viewer" ) );

        bool saveViewerPreviewFileEveryCaseSaving =
            MLHelpers::getConfig<bool, "technical.Plugins.Save.SaveViewerPreviewFileEveryCaseSaving">();

        if ( SI::UI::checkbox( _tr( REVISION_EXPORT_EVERY_SAVING ), &saveViewerPreviewFileEveryCaseSaving ) )
        {
            MLHelpers::GlobalConfig::modifyValue<bool>(
                "technical.Plugins.Save.SaveViewerPreviewFileEveryCaseSaving", saveViewerPreviewFileEveryCaseSaving );
        }
    }

#ifndef __EMSCRIPTEN__
    if ( sHasLCSSettings() )
    {
        drawSeparator_( _t( "LCS settings" ) );
        drawLCSSource_( sLCSPanelItem().get() );
    }
#endif
}

#ifndef __EMSCRIPTEN__
void ViewerSettingsPlugin::drawLCSSource_( MR::RibbonMenuItem* const panelItem )
{
    namespace LCS = WebServices::LCS;
    const float scaling = MR::UI::scale();
    const float rowHeight = SI::UI::cComboHeight * scaling;
    // button of item that opens panel of LCS in browser, as tall as row above
    const auto drawPanelButton = [&]
    {
        if ( !panelItem )
            return;
        const std::string unavailableReason = panelItem->isAvailable( {} );
        if ( SI::UI::button(
                 SI::UI::ButtonType::Secondary, _tr( "Open LCS Panel" ),
                 { SI::UI::buttonWidth( SI::UI::ButtonType::Secondary, _tr( "Open LCS Panel" ) ), rowHeight }, nullptr,
                 unavailableReason.empty() ? nullptr : unavailableReason.c_str() ) )
            panelItem->action();
    };
    const auto source = LCS::currentSource();
    if ( !source )
    {
        // environment has no LCS: panel only, which says so itself
        drawPanelButton();
        return;
    }
    const auto& presets = LCS::presets();
    const bool custom = source->presetName.empty();
    // typed address is kept until Reconnect takes it - and it is taken once source holds it
    if ( !custom ||
         ( lcsDraft_ && lcsHost_ == source->host && source->port > 0 && lcsPort_ == std::to_string( source->port ) ) )
        lcsDraft_ = false;
    if ( !lcsDraft_ )
    {
        lcsHost_ = source->host;
        lcsPort_ = source->port > 0 ? std::to_string( source->port ) : std::string{};
    }

    std::vector<std::string> options;
    int index = int( presets.size() ); // Custom
    for ( const auto& preset : presets )
    {
        if ( !custom && preset.name == source->presetName )
            index = int( options.size() );
        options.push_back( preset.name );
    }
    options.push_back( s_tr( "Custom" ) );

    // LCS keeps files of open case: it is not changed under it; nor while CMS is asked whether it may be
    const bool caseOpen = DataModel::isCaseOpened();
    const auto check = LCS::changeCheck();
    const bool checking = check.state == LCS::ChangeCheck::State::Checking;
    const bool locked = caseOpen || checking;
    if ( locked )
        ImGui::BeginDisabled();
    ImGui::BeginGroup();
    bool enabled = LCS::isEnabled();
    if ( SI::UI::checkbox( _tr( "Use Local Cache Server" ), &enabled ) )
    {
        // turned on, LCS changes nothing synced; turned off, it would leave cases syncing through it
        if ( enabled )
            LCS::setEnabled( true );
        else
            LCS::changeWhenNotSyncing( [] { LCS::setEnabled( false ); } );
    }
    if ( !enabled )
        ImGui::BeginDisabled();
    ImGui::BeginGroup();
    // preset, host and port in one row: the combo says what it is by its items, with no caption
    const int before = index;
    ImGui::SetNextItemWidth( cLCSPresetComboWidth * scaling );
    if ( SI::UI::combo( "##LCSPreset", &index, options ) && index != before )
    {
        lcsDraft_ = false;
        LCS::Source chosen = LCS::savedCustomSource();
        if ( index < int( presets.size() ) )
        {
            const auto& preset = presets[index];
            chosen = { .presetName = preset.name, .host = preset.host, .port = preset.port };
        }
        LCS::changeWhenNotSyncing( [chosen] { LCS::selectSource( chosen ); } );
    }

    // fields as tall as combo beside them: padded out from font of their own style, as combo does from its own
    float fieldFontSize = 0.f;
    {
        HelpersUI::WithStyle style( SI::UI::cInputTextStyle );
        fieldFontSize = ImGui::GetFontSize();
    }
    ImGui::PushStyleVar(
        ImGuiStyleVar_FramePadding,
        { ImGui::GetStyle().FramePadding.x,
          std::max( 0.f, ( SI::UI::cComboHeight * scaling - fieldFontSize ) * 0.5f ) } );
    ImGui::SameLine();
    const auto hostLabel = s_tr( "Host" ) + "##LCS";
    const auto portLabel = s_tr( "Port" ) + "##LCS";
    // address of preset is shown, of Custom typed
    ImGui::SetNextItemWidth( cLCSHostFieldWidth * scaling );
    if ( !custom )
        SI::UI::inputTextReadOnly( hostLabel.c_str(), lcsHost_ );
    else if ( SI::UI::inputText( hostLabel.c_str(), lcsHost_ ) )
        lcsDraft_ = true;
    ImGui::SameLine();
    ImGui::SetNextItemWidth( cLCSPortFieldWidth * scaling );
    if ( !custom )
        SI::UI::inputTextReadOnly( portLabel.c_str(), lcsPort_ );
    else if ( SI::UI::inputText( portLabel.c_str(), lcsPort_, ImGuiInputTextFlags_CharsDecimal ) )
        lcsDraft_ = true;
    ImGui::PopStyleVar();
    // Reconnect ends the same row; drawn below, out of the disabled scopes, with reasons of its own
    const ImVec2 rowEnd{ ImGui::GetItemRectMax().x + ImGui::GetStyle().ItemSpacing.x, ImGui::GetItemRectMin().y };
    ImGui::EndGroup();
    if ( !enabled )
    {
        ImGui::EndDisabled();
        if ( !locked )
            ImGuiHelpers::setDisabledTooltipIfHovered( _tr( "Local Cache Server is turned off." ) );
    }
    ImGui::EndGroup();
    if ( locked )
    {
        ImGui::EndDisabled();
        ImGuiHelpers::setDisabledTooltipIfHovered(
            caseOpen ? _tr( "Close the case to change the Local Cache Server." )
                     : _tr( "Checking cases being synchronized..." ) );
    }

    int port = 0;
    const auto [portEnd, portError] = std::from_chars( lcsPort_.data(), lcsPort_.data() + lcsPort_.size(), port );
    const bool validAddress = portError == std::errc{} && portEnd == lcsPort_.data() + lcsPort_.size() &&
        LCS::isValidAddress( lcsHost_, port );

    // section shown again: LCS started meanwhile is found without asking
    const int frame = ImGui::GetFrameCount();
    if ( frame != lcsLastFrame_ + 1 && !caseOpen && LCS::connection() == LCS::Connection::NotConnected )
        LCS::reconnect();
    lcsLastFrame_ = frame;

    const auto connection = LCS::connection();
    std::string reconnectDisabled;
    if ( caseOpen )
        reconnectDisabled = s_tr( "Close the case to change the Local Cache Server." );
    else if ( checking )
        reconnectDisabled = s_tr( "Checking cases being synchronized..." );
    else if ( connection == LCS::Connection::Off )
        reconnectDisabled = s_tr( "Local Cache Server is turned off." );
    else if ( connection == LCS::Connection::Connecting )
        reconnectDisabled = s_tr( "Connecting to Local Cache Server..." );
    else if ( !validAddress )
        reconnectDisabled = s_tr( "Enter a host and a port from 1 to 65535." );
    const ImVec2 belowRow = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos( rowEnd );
    if ( SI::UI::button(
             SI::UI::ButtonType::Secondary, _tr( "Reconnect" ),
             { SI::UI::buttonWidth( SI::UI::ButtonType::Secondary, _tr( "Reconnect" ) ), rowHeight }, nullptr,
             reconnectDisabled.empty() ? nullptr : reconnectDisabled.c_str() ) )
    {
        // typed address is a change of LCS, and stays in fields if refused; same one is only connected to again
        if ( lcsDraft_ && ( lcsHost_ != source->host || port != source->port ) )
            LCS::changeWhenNotSyncing( [typed = LCS::Source{ .host = lcsHost_, .port = port }]
                                       { LCS::selectSource( typed ); } );
        else
        {
            lcsDraft_ = false;
            LCS::reconnect();
        }
    }
    // state below the row, as it would go with nothing drawn into the row from here
    ImGui::SetCursorScreenPos( belowRow );
    switch ( connection )
    {
    case LCS::Connection::Off:
    case LCS::Connection::NotTried:
        ImGui::TextUnformatted( _tr( "Disconnected" ) );
        break;
    case LCS::Connection::Connecting:
        ImGui::TextUnformatted( _tr( "Connecting to Local Cache Server..." ) );
        break;
    case LCS::Connection::Connected:
        {
            HelpersUI::WithStyle style( "LCSStatusOk" );
            ImGui::TextUnformatted( _tr( "Connected" ) );
            break;
        }
    case LCS::Connection::NotConnected:
        {
            HelpersUI::WithStyle style( "LCSStatusError" );
            ImGui::TextUnformatted( _tr( "Not connected" ) );
            break;
        }
    }
    // last change refused: kept until next one is tried
    if ( check.state == LCS::ChangeCheck::State::Refused || check.state == LCS::ChangeCheck::State::Failed )
    {
        HelpersUI::WithStyle style( "LCSStatusError" );
        if ( check.state == LCS::ChangeCheck::State::Failed )
            ImGui::TextWrapped( "%s", _tr( "Could not check cases being synchronized." ) );
        else
        {
            // a few codes, the rest counted: list of cases syncing may be long
            const auto& cases = check.syncingCases;
            const size_t shown = std::min( cases.size(), cLCSSyncingCasesShown );
            std::string codes;
            for ( size_t i = 0; i < shown; ++i )
                codes += ( codes.empty() ? "" : ", " ) + cases[i];
            if ( cases.size() > shown )
                codes = fmt::format( f_tr( "{} and {} more" ), codes, cases.size() - shown );
            ImGui::TextWrapped(
                "%s",
                fmt::format(
                    f_tr( "Cases are being synchronized: {}. Change the Local Cache Server once they finish." ), codes )
                    .c_str() );
        }
    }
    drawPanelButton();
}
#endif

void ViewerSettingsPlugin::saveStageRestrictionsToUserConfig_()
{
    auto treatmentPlanStrategy =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();

    MR::Config::instance().setJsonValue(
        cDefaultStageRestrictionsTypeJsonKey,
        MLHelpers::JsonReflection::serializeObject( treatmentPlanStrategy.defaultStageRestrictionsPreset ) );
    MR::Config::instance().setJsonValue(
        cStageRestrictionsValuesJsonKey,
        MLHelpers::JsonReflection::serializeObject( treatmentPlanStrategy.stageRestrictions ) );
    MR::Config::instance().writeToFile();
}

void ViewerSettingsPlugin::saveTreatmentRestrictionsToUserConfig_()
{
    auto treatmentPlanStrategy =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();

    MR::Config::instance().setJsonValue(
        cDefaultTreatmentRestrictionsTypeJsonKey,
        MLHelpers::JsonReflection::serializeObject( treatmentPlanStrategy.defaultTreatmentRestrictionsPreset ) );
    MR::Config::instance().setJsonValue(
        cTreatmentRestrictionsValuesJsonKey,
        MLHelpers::JsonReflection::serializeObject( treatmentPlanStrategy.treatmentRestrictions ) );
    MR::Config::instance().writeToFile();
}

void ViewerSettingsPlugin::drawGingivaModelControls_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return;
    if ( !MLHelpers::getConfig<bool, "technical.Gingiva.AllowRealGingiva">() &&
         !DeveloperModePlugin::isDeveloperModeEnabled() && !sHasRealGingiva( jawPair ) )
        return;
    GingivaModelSwitch::draw( jawPair, "##ViewerSettings" );
}

void ViewerSettingsPlugin::drawGingivaMainTab_()
{
    drawGingivaModelControls_();
    gingivaBaseEditor_.draw( DataModel::getActiveJawPair() );
}

void ViewerSettingsPlugin::drawGingivaDeformationTab_()
{
    if ( const auto fakeGingivaDeformPlugin = FakeGingivaDeformPlugin::instance();
         fakeGingivaDeformPlugin && fakeGingivaDeformPlugin->isActive() )
        fakeGingivaDeformPlugin->drawDeformationParams();
    if ( const auto realGingivaDeformPlugin = RealGingivaDeformPlugin::instance();
         realGingivaDeformPlugin && realGingivaDeformPlugin->isActive() )
        realGingivaDeformPlugin->drawDeformationParams();
}

void ViewerSettingsPlugin::drawGingivaPostProcessingTab_()
{
    if ( const auto fakeGingivaDeformPlugin = FakeGingivaDeformPlugin::instance();
         fakeGingivaDeformPlugin && fakeGingivaDeformPlugin->isActive() )
        fakeGingivaDeformPlugin->drawPostProcessingParams();
    if ( const auto realGingivaDeformPlugin = RealGingivaDeformPlugin::instance();
         realGingivaDeformPlugin && realGingivaDeformPlugin->isActive() )
        realGingivaDeformPlugin->drawPostProcessingParams();
}

void ViewerSettingsPlugin::drawGingivaViewersTab_()
{
    sDrawPreviewGingivaCombo(
        _tr( "Patient Viewer" ), "technical.Plugins.Save.PatientViewer.PrioryGingiva",
        MLHelpers::getConfig<DataModel::PreviewGingiva, "technical.Plugins.Save.PatientViewer.PrioryGingiva">(),
        s_tr( "The gingiva the patient viewer shows, written at the next save." ) );
    sDrawPreviewGingivaCombo(
        _tr( "Doctor Viewer" ), "technical.Plugins.Save.DoctorViewer.PrioryGingiva",
        MLHelpers::getConfig<DataModel::PreviewGingiva, "technical.Plugins.Save.DoctorViewer.PrioryGingiva">(),
        s_tr( "The gingiva the doctor viewer shows, written at the next save. The doctor cannot switch it there." ) );
}

void ViewerSettingsPlugin::drawGingivaSettingsTab_( float /*menuWidth*/, float /*menuScaling*/ )
{
    const std::string mainTab = s_tr( "Main" );
    const std::string deformationTab = s_tr( "Deformation" );
    const std::string postProcessingTab = s_tr( "Post-processing" );
    const std::string viewersTab = s_tr( "Viewers" );
    const std::string cleanupTab = s_tr( "Cleanup" );
    const auto realGingivaDeformPlugin = RealGingivaDeformPlugin::instance();
    const bool showsCleanupTab = realGingivaDeformPlugin && realGingivaDeformPlugin->isActive();
    // the doctor viewer writes no preview of its own, so the choice is not its to make
    const bool showsViewersTab = !Application::isDoctorViewer();
    std::vector<std::string> tabCaptions{ mainTab, deformationTab, postProcessingTab };
    if ( showsViewersTab )
        tabCaptions.push_back( viewersTab );
    if ( showsCleanupTab )
        tabCaptions.push_back( cleanupTab );
    if ( SI::UI::beginTabBar( "##GingivaSettingsTabs", tabCaptions ) )
    {
        if ( SI::UI::beginTabItem( mainTab.c_str() ) )
        {
            drawGingivaMainTab_();
            SI::UI::endTabItem();
        }
        if ( SI::UI::beginTabItem( deformationTab.c_str() ) )
        {
            drawGingivaDeformationTab_();
            SI::UI::endTabItem();
        }
        if ( SI::UI::beginTabItem( postProcessingTab.c_str() ) )
        {
            drawGingivaPostProcessingTab_();
            SI::UI::endTabItem();
        }
        if ( showsViewersTab && SI::UI::beginTabItem( viewersTab.c_str() ) )
        {
            drawGingivaViewersTab_();
            SI::UI::endTabItem();
        }
        if ( showsCleanupTab && SI::UI::beginTabItem( cleanupTab.c_str() ) )
        {
            realGingivaDeformPlugin->drawCleanupParams();
            SI::UI::endTabItem();
        }
        SI::UI::endTabBar();
    }
}

void ViewerSettingsPlugin::drawToothNumberingCombo_( float menuScaling )
{
    // spelled out rather than taken from the enumerator names, which are not translatable
    static_assert( magic_enum::enum_count<ToothIdFormat>() == 3, "name the notation added to ToothIdFormat" );
    ImGui::SetNextItemWidth( 200.0f * menuScaling );
    int toothNumbering = int( toothIdFormat() );
    if ( SI::UI::combo(
             _tr( "Tooth Numbering" ), &toothNumbering, { _tr( "FDI" ), _tr( "Universal (ADA)" ), _tr( "Palmer" ) } ) )
    {
        setToothIdFormat( ToothIdFormat( toothNumbering ) );
        sStoreEnum( cToothIdFormatJsonKey, ToothIdFormat( toothNumbering ) );
    }
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "Notation used for the tooth numbers shown in the tooth chart, the movements table, the viewer and the "
             "reports.\nFDI: 11-18, 21-28, 31-38, 41-48.\nUniversal (ADA): 1-16 upper jaw, 17-32 lower jaw.\n"
             "Palmer: 1-8 within each quadrant, inside the corner of the quadrant grid." ) );
}

void ViewerSettingsPlugin::drawToothAxesCombos_( float menuScaling )
{
    // spelled out rather than taken from the enumerator names, which are not translatable
    static_assert(
        magic_enum::enum_count<TeethTransforms::ToothMovementBasis>() == 3,
        "name the axes added to TeethTransforms::ToothMovementBasis" );
    static_assert(
        magic_enum::enum_count<TeethTransforms::ToothMovementBasisOrigin>() == 5,
        "name the origin added to TeethTransforms::ToothMovementBasisOrigin" );

    const auto axes = ToothAxes::get();
    bool changed = false;

    ImGui::SetNextItemWidth( 200.0f * menuScaling );
    int basis = int( axes.basis );
    if ( SI::UI::combo(
             _tr( "Dental Object Control axes" ), &basis,
             { _tr( "Current tooth axes" ), _tr( "Initial tooth axes" ), _tr( "Absolute axes" ) } ) )
    {
        Logs::info( "Tooth axes: {}", magic_enum::enum_name( TeethTransforms::ToothMovementBasis( basis ) ) );
        ToothAxes::set( TeethTransforms::ToothMovementBasis( basis ), axes.origin );
        sStoreEnum( cToothAxesBasisJsonKey, TeethTransforms::ToothMovementBasis( basis ) );
        changed = true;
    }
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "Axes the Dental Object Control stands along on a tooth.\n"
             "Initial tooth axes: the dental axes of the tooth at the initial stage.\n"
             "Current tooth axes: those of the tooth as it stands now, turning with it.\n"
             "Absolute axes: the dental axes of the tooth turned so their occlusal axis is that of the whole jaw." ) );

    ImGui::SetNextItemWidth( 200.0f * menuScaling );
    int origin = int( axes.origin );
    if ( SI::UI::combo(
             _tr( "Dental Object Control origin" ), &origin,
             { _tr( "Tooth center" ), _tr( "Root bottom" ), _tr( "Crown top" ), _tr( "Mesial edge" ),
               _tr( "Distal edge" ) } ) )
        ViewerSettings::setToothAxesOrigin( TeethTransforms::ToothMovementBasisOrigin( origin ) );
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Where the Dental Object Control stands on a tooth" ) );

    // only current axes turn with tooth, so only they have axes the tooth has turned to
    const bool turnWithTooth = TeethTransforms::axesTurnWithTooth( axes );
    if ( !turnWithTooth )
        ImGui::BeginDisabled();
    bool inTargetBasis = ToothAxes::translationInTargetBasis();
    if ( SI::UI::checkbox( _tr( "Movement table: translation along the axes of the moved tooth" ), &inTargetBasis ) )
    {
        Logs::info( "Movement table: translation in target basis {}", inTargetBasis );
        ToothAxes::setTranslationInTargetBasis( inTargetBasis );
        changed = true;
    }
    if ( !turnWithTooth )
        ImGui::EndDisabled();
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "Off, the translation is written along the axes of the tooth basis, as the table always did. On, it "
             "is written along the axes the tooth has turned to, so that dragging it along one of them moves one "
             "value and leaves the other two alone. Angles read the same either way." ) );
    ImGuiHelpers::setDisabledTooltipIfHovered( _tr( "Only current tooth axes turn with the tooth" ) );

    if ( !changed )
        return;
    if ( auto compass = ExperimentalCompassPlugin::instance() )
        compass->setupCompass();
    if ( auto table = TeethMovementTableWidget::instance() )
        table->refresh();
}

void ViewerSettingsPlugin::drawClinicalParametersTab_( const float menuWidth, const float menuScaling )
{
    drawToothNumberingCombo_( menuScaling );
    drawToothAxesCombos_( menuScaling );
    ImGui::Text( "" );

    const auto stageTab = s_tr( "Stage Restrictions" );
    const auto treatmentTab = s_tr( "Treatment Plan Restrictions" );
    const auto collisionTab = s_tr( "Collision Resolve" );
    std::vector<std::string> captions{ stageTab, treatmentTab, collisionTab };
    for ( const auto& tab : clinicalTabs_ )
        captions.push_back( s_tr( tab->getName().c_str() ) );
    if ( !SI::UI::beginTabBar( "##ClinicalParametersTabs", captions ) )
        return;

    if ( SI::UI::beginTabItem( stageTab.c_str() ) )
    {
        drawStageRestrictionsControls_( menuWidth, menuScaling );
        SI::UI::endTabItem();
    }

    if ( SI::UI::beginTabItem( treatmentTab.c_str() ) )
    {
        drawTreatmentRestrictionsControls_( menuWidth, menuScaling );
        SI::UI::endTabItem();
    }

    if ( SI::UI::beginTabItem( collisionTab.c_str() ) )
    {
        drawCollisionResolveControls_( menuScaling );
        SI::UI::endTabItem();
    }

    for ( const auto& tab : clinicalTabs_ )
    {
        if ( SI::UI::beginTabItem( _tr( tab->getName().c_str() ) ) )
        {
            tab->draw();
            SI::UI::endTabItem();
        }
    }

    SI::UI::endTabBar();
}

void ViewerSettingsPlugin::drawCollisionResolveControls_( const float menuScaling )
{
    StagingCollisionResolve::ResolveParams& params = StagingCollisionResolve::sessionResolveParams();

    const float itemWidth = 140.f * menuScaling;

    ImGui::SetNextItemWidth( itemWidth );
    const auto maxExtraStagesLabel = s_tr( "Max Extra Stages" ) + "##CollisionResolve";
    MR::UI::drag<MR::NoUnit>( maxExtraStagesLabel.c_str(), params.maxExtraStages, 1, 0, 15 );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "How many stages the resolver may add to the treatment plan to clear collisions" ) );

    ImGui::SetNextItemWidth( itemWidth );
    const auto plannerShareLabel = s_tr( "Planner Stage Share" ) + "##CollisionResolve";
    MR::UI::drag<MR::NoUnit>( plannerShareLabel.c_str(), params.plannerStageShare, 1, 0, 60 );
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr(
        "How many of the extra stages the stage-by-stage planner may spend before the resolver finishes its plan" ) );

    ImGui::SetNextItemWidth( itemWidth );
    const auto holdStepsLabel = s_tr( "Hold Strength Steps" ) + "##CollisionResolve";
    MR::UI::drag<MR::NoUnit>( holdStepsLabel.c_str(), params.holdStrengthSteps, 1, 1, 16 );
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "How many hold strengths are tried on a collision, from the mildest down to a full stop" ) );

    ImGui::SetNextItemWidth( itemWidth );
    const auto maxIterationsLabel = s_tr( "Max Iterations" ) + "##CollisionResolve";
    MR::UI::drag<MR::NoUnit>( maxIterationsLabel.c_str(), params.maxIterations, 10, 1, 2000 );
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Hard stop for the resolve loop" ) );

    const auto stopAtFirstCleanLabel = s_tr( "Stop at First Clean Candidate" ) + "##CollisionResolve";
    SI::UI::checkbox( stopAtFirstCleanLabel.c_str(), &params.stopAtFirstCleanCandidate );
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr(
        "A candidate that leaves no tooth colliding ends the run; off, all three are tried and the shortest clean plan wins" ) );

    const auto resetLabel = s_tr( "Reset to Config" ) + "##CollisionResolve";
    if ( SI::UI::button(
             SI::UI::ButtonType::Secondary, resetLabel.c_str(), MR::Vector2f{ itemWidth, 32 * menuScaling },
             _tr( "Put the values back to what the configuration says" ) ) )
    {
        params = StagingCollisionResolve::configuredResolveParams();
    }
}

void ViewerSettingsPlugin::drawStageRestrictionsControls_( const float menuWidth, const float menuScaling )
{
    const auto& style = ImGui::GetStyle();
    ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { style.ItemSpacing.x, style.ItemSpacing.y * 1.5f } );
    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { style.FramePadding.x, MR::cButtonPadding * menuScaling } );

    const std::string postFix = "Stage";
    const MR::Vector2f presetButtonSize{ 0.0f, 32.0f * menuScaling };

    const auto& defaultTreatmentRestrictionsPreset = DataModel::readDefaultStageRestrictionsPreset();
    const auto presetNames = DataModel::readStageRestrictionPresetNames();
    int defaultStageRestrictionPresetNumber = static_cast<int>( std::distance(
        presetNames.begin(),
        std::find( presetNames.begin(), presetNames.end(), defaultTreatmentRestrictionsPreset ) ) );

    const float comboSelectionWidth = [presetNames, menuScaling]()
    {
        float maxWidth = 100.f;
        for ( const auto& name : presetNames )
        {
            float nameWidth = ImGui::CalcTextSize( name.c_str() ).x;
            if ( maxWidth < nameWidth )
            {
                maxWidth = nameWidth;
            }
        }
        return maxWidth * menuScaling;
    }();

    ImGui::SetNextItemWidth( comboSelectionWidth );
    const auto defaultStageRestrictionLabel = s_tr( "Default Stage Restriction" ) + "##SettingsPlugin";
    if ( SI::UI::combo( defaultStageRestrictionLabel.c_str(), &defaultStageRestrictionPresetNumber, presetNames ) )
    {
        if ( defaultStageRestrictionPresetNumber > presetNames.size() - 1 )
        {
            return;
        }
        const std::string selectedPresetName = presetNames[defaultStageRestrictionPresetNumber];
        setStageRestrictionsDefaultPreset_( selectedPresetName );
    }

    for ( const auto& presetName : presetNames )
    {
        if ( SI::UI::collapsingHeader(
                 ( presetName + "##SettingsStageRestrictionBlock" ).c_str(), ImGuiTreeNodeFlags_None ) )
        {
            ImGui::PushItemWidth( 200.0f * menuScaling );

            std::string presetNameEdited = presetName;
            if ( SI::UI::inputText(
                     ( "##" + presetName + "StageRestrictionsPresetName" ).c_str(), presetNameEdited,
                     ImGuiInputTextFlags_EnterReturnsTrue ) )
            {
                if ( sIsFreePresetName( presetNameEdited, presetNames ) )
                {
                    auto treatmentPlanStrategy =
                        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();
                    auto teethStageRestrictionsBuffer =
                        std::move( treatmentPlanStrategy.stageRestrictions.at( presetName ) );
                    treatmentPlanStrategy.stageRestrictions.erase( presetName );
                    treatmentPlanStrategy.stageRestrictions[presetNameEdited] =
                        std::move( teethStageRestrictionsBuffer );
                    if ( presetName == treatmentPlanStrategy.defaultStageRestrictionsPreset )
                    {
                        treatmentPlanStrategy.defaultStageRestrictionsPreset = presetNameEdited;
                    }

                    MLHelpers::GlobalConfig::modifyValue<DataModel::TreatmentPlanStrategy>(
                        "clinical.TreatmentPlanStrategy", treatmentPlanStrategy );
                    saveStageRestrictionsToUserConfig_();

                    continue;
                }
            }

            ImGui::SameLine();

            const MR::Vector2f removeButtonSize{ 100.0f * menuScaling, 32 * menuScaling };
            if ( SI::UI::button(
                     SI::UI::ButtonType::Destructive, ( s_tr( "Remove" ) + "##Stage" + presetName ).c_str(),
                     removeButtonSize, _tr( "Remove this preset." ),
                     presetNames.size() < 2 ? _tr( "At least one preset must exist" ) : nullptr ) )
            {
                auto treatmentPlanStrategy =
                    MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();
                treatmentPlanStrategy.stageRestrictions.erase( presetName );
                sKeepDefaultPreset(
                    treatmentPlanStrategy.stageRestrictions, treatmentPlanStrategy.defaultStageRestrictionsPreset );
                MLHelpers::GlobalConfig::modifyValue<DataModel::TreatmentPlanStrategy>(
                    "clinical.TreatmentPlanStrategy", treatmentPlanStrategy );
                saveStageRestrictionsToUserConfig_();

                continue;
            }
            {
                auto treatmentPlanStrategy =
                    MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();
                auto& teethStageRestrictions = treatmentPlanStrategy.stageRestrictions.at( presetName );
                const auto& onClicked = [this, &treatmentPlanStrategy]()
                {
                    MLHelpers::GlobalConfig::modifyValue<DataModel::TreatmentPlanStrategy>(
                        "clinical.TreatmentPlanStrategy", treatmentPlanStrategy );
                    saveStageRestrictionsToUserConfig_();
                };

                drawToothChartWithUnassignedTeeth_(
                    teethStageRestrictions, presetName, onClicked, menuWidth, menuScaling, postFix );

                int teethGroupsCounter = -1;
                for ( auto& teethStageRestriction : teethStageRestrictions )
                {
                    teethGroupsCounter++;

                    drawToothChart_(
                        teethStageRestriction, teethStageRestrictions, treatmentPlanStrategy, presetName,
                        teethGroupsCounter, onClicked, menuWidth, menuScaling, postFix );
                    if ( SI::UI::collapsingHeader(
                             ( "##" + presetName + std::to_string( teethGroupsCounter ) + "ParametersBlock" ).c_str(),
                             ImGuiTreeNodeFlags_DefaultOpen ) )
                    {
                        DataModel::ClinicalRestriction& toothRestrictions =
                            treatmentPlanStrategy.stageRestrictions.at( presetName )
                                .at( teethGroupsCounter )
                                .restriction;
                        drawParameterControls_(
                            toothRestrictions, presetName, teethGroupsCounter, onClicked, menuScaling, postFix, true );
                    }
                }
            }
            if ( SI::UI::button(
                     SI::UI::ButtonType::Secondary, ( s_tr( "Add Teeth Group" ) + "##" + presetName + postFix ).c_str(),
                     presetButtonSize ) )
            {
                addNewTeethGroupToStageRestrictions_( presetName );
            }
        }
    }

    drawSeparator_( "" );

    if ( SI::UI::button(
             SI::UI::ButtonType::Secondary, ( s_tr( "Save Presets" ) + "##" + postFix ).c_str(), presetButtonSize ) )
    {
        saveStageRestrictionsPresets_();
    }

    ImGui::SameLine();

    if ( SI::UI::button(
             SI::UI::ButtonType::Secondary, ( s_tr( "Load Presets" ) + "##" + postFix ).c_str(), presetButtonSize ) )
    {
        loadStageRestrictionsPresets_();
    }

    if ( SI::UI::button( SI::UI::ButtonType::Secondary, ( s_tr( "Add" ) + "##" + postFix ).c_str(), presetButtonSize ) )
    {
        addNewStageRestrictionsPreset_();
    }

    ImGui::SameLine();

    SI::UI::inputText( "##NewStageRestrictionPresetName", newStageRestrictionPresetName_ );

    ImGui::SameLine();

    const MR::Vector2f resetAllButtonSize{ 75.0f * menuScaling, 32 * menuScaling };
    const auto resetStageLabel = s_tr( "Reset" ) + "##StageRestrictions";
    if ( SI::UI::button(
             SI::UI::ButtonType::Destructive, resetStageLabel.c_str(), resetAllButtonSize,
             _tr( "Reset stage restrictions to default." ) ) )
    {
        resetStageRestrictionsToDefault_();
    }

    ImGui::PopStyleVar();
    ImGui::PopStyleVar();
}

void ViewerSettingsPlugin::drawTreatmentRestrictionsControls_( const float menuWidth, const float menuScaling )
{
    const auto& style = ImGui::GetStyle();
    ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { style.ItemSpacing.x, style.ItemSpacing.y * 1.5f } );
    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { style.FramePadding.x, MR::cButtonPadding * menuScaling } );

    const std::string postFix = "Treatment";
    const MR::Vector2f presetButtonSize{ 0.0f, 32.0f * menuScaling };

    const auto& defaultTreatmentRestrictionsPreset = DataModel::readDefaultTreatmentRestrictionsPreset();
    const auto presetNames = DataModel::readTreatmentRestrictionPresetNames();
    int defaultTreatmentRestrictionPresetNumber = static_cast<int>( std::distance(
        presetNames.begin(),
        std::find( presetNames.begin(), presetNames.end(), defaultTreatmentRestrictionsPreset ) ) );

    const float comboSelectionWidth = [presetNames, menuScaling]()
    {
        float maxWidth = 100.f;
        for ( const auto& name : presetNames )
        {
            float nameWidth = ImGui::CalcTextSize( name.c_str() ).x;
            if ( maxWidth < nameWidth )
            {
                maxWidth = nameWidth;
            }
        }
        return maxWidth * menuScaling;
    }();

    ImGui::SetNextItemWidth( comboSelectionWidth );
    const auto defaultTreatmentRestrictionLabel = s_tr( "Default Treatment Restriction" ) + "##SettingsPlugin";
    if ( SI::UI::combo(
             defaultTreatmentRestrictionLabel.c_str(), &defaultTreatmentRestrictionPresetNumber, presetNames ) )
    {
        if ( defaultTreatmentRestrictionPresetNumber > presetNames.size() - 1 )
        {
            return;
        }
        const std::string selectedPresetName = presetNames[defaultTreatmentRestrictionPresetNumber];
        setTreatmentRestrictionsDefaultPreset_( selectedPresetName );
    }

    for ( const auto& presetName : presetNames )
    {
        if ( SI::UI::collapsingHeader(
                 ( presetName + "##SettingsTreatmentRestrictionBlock" ).c_str(), ImGuiTreeNodeFlags_None ) )
        {
            ImGui::SetNextItemWidth( 200.0f * menuScaling );

            std::string presetNameEdited = presetName;
            if ( SI::UI::inputText(
                     ( "##" + presetName + "TreatmentRestrictionsPresetName" ).c_str(), presetNameEdited,
                     ImGuiInputTextFlags_EnterReturnsTrue ) )
            {
                if ( sIsFreePresetName( presetNameEdited, presetNames ) )
                {
                    auto treatmentPlanStrategy =
                        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();
                    auto teethTreatmentRestrictionsBuffer =
                        std::move( treatmentPlanStrategy.treatmentRestrictions.at( presetName ) );
                    treatmentPlanStrategy.treatmentRestrictions.erase( presetName );
                    treatmentPlanStrategy.treatmentRestrictions[presetNameEdited] =
                        std::move( teethTreatmentRestrictionsBuffer );
                    if ( presetName == treatmentPlanStrategy.defaultTreatmentRestrictionsPreset )
                    {
                        treatmentPlanStrategy.defaultTreatmentRestrictionsPreset = presetNameEdited;
                    }
                    MLHelpers::GlobalConfig::modifyValue<DataModel::TreatmentPlanStrategy>(
                        "clinical.TreatmentPlanStrategy", treatmentPlanStrategy );
                    saveTreatmentRestrictionsToUserConfig_();
                    continue;
                }
            }

            ImGui::SameLine();

            const MR::Vector2f removeButtonSize{ 100.0f * menuScaling, 32 * menuScaling };
            if ( SI::UI::button(
                     SI::UI::ButtonType::Destructive, ( s_tr( "Remove" ) + "##Treatment" + presetName ).c_str(),
                     removeButtonSize, _tr( "Remove this preset." ),
                     presetNames.size() < 2 ? _tr( "At least one preset must exist" ) : nullptr ) )
            {
                auto treatmentPlanStrategy =
                    MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();
                treatmentPlanStrategy.treatmentRestrictions.erase( presetName );
                sKeepDefaultPreset(
                    treatmentPlanStrategy.treatmentRestrictions,
                    treatmentPlanStrategy.defaultTreatmentRestrictionsPreset );
                MLHelpers::GlobalConfig::modifyValue<DataModel::TreatmentPlanStrategy>(
                    "clinical.TreatmentPlanStrategy", treatmentPlanStrategy );
                saveTreatmentRestrictionsToUserConfig_();

                continue;
            }

            {
                auto treatmentPlanStrategy =
                    MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();
                auto& teethTreatmentRestrictions = treatmentPlanStrategy.treatmentRestrictions.at( presetName );
                const auto& onClicked = [this, &treatmentPlanStrategy]()
                {
                    MLHelpers::GlobalConfig::modifyValue<DataModel::TreatmentPlanStrategy>(
                        "clinical.TreatmentPlanStrategy", treatmentPlanStrategy );
                    saveTreatmentRestrictionsToUserConfig_();
                };

                drawToothChartWithUnassignedTeeth_(
                    teethTreatmentRestrictions, presetName, onClicked, menuWidth, menuScaling, postFix );

                int teethGroupsCounter = -1;
                for ( auto& teethTreatmentRestriction : teethTreatmentRestrictions )
                {
                    teethGroupsCounter++;

                    drawToothChart_(
                        teethTreatmentRestriction, teethTreatmentRestrictions, treatmentPlanStrategy, presetName,
                        teethGroupsCounter, onClicked, menuWidth, menuScaling, postFix );
                    if ( SI::UI::collapsingHeader(
                             ( "##" + presetName + std::to_string( teethGroupsCounter ) + "ParametersBlock" ).c_str(),
                             ImGuiTreeNodeFlags_DefaultOpen ) )
                    {
                        DataModel::ClinicalRestriction& toothRestrictions =
                            treatmentPlanStrategy.treatmentRestrictions.at( presetName )
                                .at( teethGroupsCounter )
                                .restriction;
                        drawParameterControls_(
                            toothRestrictions, presetName, teethGroupsCounter, onClicked, menuScaling, postFix, false );
                    }
                }
            }
            if ( SI::UI::button(
                     SI::UI::ButtonType::Secondary, ( s_tr( "Add Teeth Group" ) + "##" + presetName + postFix ).c_str(),
                     presetButtonSize ) )
            {
                addNewTeethGroupToTreatmentRestrictions_( presetName );
            }
        }
    }

    drawSeparator_( "" );

    if ( SI::UI::button(
             SI::UI::ButtonType::Secondary, ( s_tr( "Save Presets" ) + "##" + postFix ).c_str(), presetButtonSize ) )
    {
        saveTreatmentRestrictionsPresets_();
    }

    ImGui::SameLine();

    if ( SI::UI::button(
             SI::UI::ButtonType::Secondary, ( s_tr( "Load Presets" ) + "##" + postFix ).c_str(), presetButtonSize ) )
    {
        loadTreatmentRestrictionsPresets_();
    }

    if ( SI::UI::button( SI::UI::ButtonType::Secondary, ( s_tr( "Add" ) + "##" + postFix ).c_str(), presetButtonSize ) )
    {
        addNewTreatmentRestrictionsPreset_();
    }

    ImGui::SameLine();

    SI::UI::inputText( "##NewStageRestrictionPresetName", newTreatmentRestrictionPresetName_ );

    ImGui::SameLine();

    const MR::Vector2f resetAllButtonSize{ 75.0f * menuScaling, 32 * menuScaling };
    const auto resetTreatmentLabel = s_tr( "Reset" ) + "##StageRestrictions" + postFix;
    if ( SI::UI::button(
             SI::UI::ButtonType::Destructive, resetTreatmentLabel.c_str(), resetAllButtonSize,
             _tr( "Reset stage restrictions to default." ) ) )
    {
        resetTreatmentRestrictionsToDefault_();
    }

    ImGui::PopStyleVar();
    ImGui::PopStyleVar();
}

void ViewerSettingsPlugin::drawToothChartWithUnassignedTeeth_(
    std::vector<DataModel::TeethStageRestriction>& teethStageRestrictions, const std::string& presetName,
    const std::function<void()>& onClicked, const float menuWidth, const float menuScaling, const std::string& postfix )
{
    ImGui::TextColored( MR::Color::red(), "%s", _tr( "Unassigned Teeth:" ) );

    DentalBitset unassignedTeeth = DentalBitset::Presets::allTeeth();
    for ( const auto& group : teethStageRestrictions )
    {
        for ( const auto tid : group.tids )
        {
            unassignedTeeth.set( tid, false );
        }
    }

    ImGui::PushItemWidth( 100.0f * menuScaling );
    if ( auto toothChartPlugin = ToothChartPlugin::instance() )
    {
        ToothChartBehavior behavior;

        behavior.highlightRange = unassignedTeeth;
        behavior.pressed = [&teethStageRestrictions, presetName, onClicked, unassignedTeeth]( const ToothID toothID )
        {
            // select toothID;
            // unselect toothID from other teethGroup
            if ( !unassignedTeeth[toothID] )
            {
                // find one containing it and remove
                for ( auto& group : teethStageRestrictions )
                {
                    int j = 0;
                    for ( const auto tid : group.tids )
                    {
                        if ( tid == toothID )
                        {
                            group.tids.erase( group.tids.begin() + j );
                            onClicked();
                            return;
                        }
                        j++;
                    }
                }
            }
        };

        float chartWidth = menuWidth - 20.f * menuScaling;

        const std::string groupId = presetName + "_unassigned" + postfix;
        toothChartPlugin->drawTeethRow( JawType::Upper, chartWidth, ImGui::GetCursorPos(), behavior, groupId );
        toothChartPlugin->drawTeethRow( JawType::Lower, chartWidth, ImGui::GetCursorPos(), behavior, groupId );
    }

    drawSeparator_( "" );
}

void ViewerSettingsPlugin::drawToothChart_(
    DataModel::TeethStageRestriction& teethStageRestriction,
    std::vector<DataModel::TeethStageRestriction>& teethStageRestrictions,
    [[maybe_unused]] DataModel::TreatmentPlanStrategy& treatmentPlanStrategy, const std::string& presetName,
    const int teethGroupsCounter, const std::function<void()>& onClicked, const float menuWidth,
    const float menuScaling, const std::string& postfix )
{
    DentalBitset selectedTeeth;
    for ( const auto& tid : teethStageRestriction.tids )
    {
        selectedTeeth.insert( tid );
    }

    ImGui::PushItemWidth( 100.0f * menuScaling );
    if ( auto toothChartPlugin = ToothChartPlugin::instance() )
    {
        ToothChartBehavior behavior;

        behavior.highlightRange = selectedTeeth;
        behavior.pressed = [&teethStageRestriction, &teethStageRestrictions, presetName, selectedTeeth,
                            onClicked]( const ToothID toothID )
        {
            if ( selectedTeeth[toothID] ) // if tooth is selected, remove it from selection
            {
                int i = 0;
                for ( const auto tid : teethStageRestriction.tids )
                {
                    if ( tid == toothID )
                    {
                        teethStageRestriction.tids.erase( teethStageRestriction.tids.begin() + i );
                        break;
                    }
                    i++;
                }
            }
            else // if tooth is not selected, add it to selection
            {
                // find one containing it and remove
                for ( auto& group : teethStageRestrictions )
                {
                    int j = 0;
                    for ( const auto tid : group.tids )
                    {
                        if ( tid == toothID )
                        {
                            group.tids.erase( group.tids.begin() + j );
                            break;
                        }
                        j++;
                    }
                }

                teethStageRestriction.tids.push_back( toothID ); // TODO: make it DentalBitSet?
            }

            onClicked();
        };

        float chartWidth = menuWidth - 20.f * menuScaling;

        const std::string groupId = presetName + "_" + std::to_string( teethGroupsCounter ) + postfix;
        toothChartPlugin->drawTeethRow( JawType::Upper, chartWidth, ImGui::GetCursorPos(), behavior, groupId );
        toothChartPlugin->drawTeethRow( JawType::Lower, chartWidth, ImGui::GetCursorPos(), behavior, groupId );
    }
}

void ViewerSettingsPlugin::drawParameterControls_(
    DataModel::ClinicalRestriction& toothRestrictions, const std::string& presetName, const int teethGroupsCounter,
    const std::function<void()>& onValueChanged, const float menuScaling, const std::string& postfix,
    const bool isStageRestrictions )
{
    auto uiParamName = [presetName, teethGroupsCounter, postfix]( const char* displayLabel, const char* idSuffix = "" )
    {
        return s_tr( displayLabel ) + idSuffix + "##StagingRestrictions." + presetName +
            std::to_string( teethGroupsCounter ) + postfix;
    };

    float maxAngle = toothRestrictions.maxAngle;
    if ( MR::UI::drag<MR::AngleUnit>(
             uiParamName( _t( "Max Angle" ) ).c_str(), maxAngle, MR::PI_F / 180, -MR::PI_F, MR::PI_F ) )
    {
        toothRestrictions.maxAngle = maxAngle;
        onValueChanged();
    }

    ImGui::SameLine();

    const MR::Vector2f removeTeethGroupButtonSize{ 100.0f * menuScaling, 24 * menuScaling };
    if ( SI::UI::button(
             SI::UI::ButtonType::Destructive, uiParamName( _t( "Remove Range" ) ).c_str(), removeTeethGroupButtonSize,
             _tr( "Remove this teeth range." ) ) )
    {
        auto treatmentPlanStrategy =
            MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();

        if ( isStageRestrictions )
        {
            removeTeethRangeFromPreset_( treatmentPlanStrategy.stageRestrictions, presetName, teethGroupsCounter );
            saveStageRestrictionsToUserConfig_();
        }
        else
        {
            removeTeethRangeFromPreset_( treatmentPlanStrategy.treatmentRestrictions, presetName, teethGroupsCounter );
            saveTreatmentRestrictionsToUserConfig_();
        }

        MLHelpers::GlobalConfig::modifyValue<DataModel::TreatmentPlanStrategy>(
            "clinical.TreatmentPlanStrategy", treatmentPlanStrategy );
    }

    ImGui::Columns( 3, "stageRestrictionsColumns", false );

    ImGui::AlignTextToFramePadding();
    ImGui::Text( "%s", _tr( "Angulation:" ) );
    ImGui::NextColumn();
    float minAngulation = toothRestrictions.negativeLimits.angulation;
    if ( MR::UI::drag<MR::AngleUnit>(
             uiParamName( _t( "Min" ), "##Angulation" ).c_str(), minAngulation, MR::PI_F / 180, -MR::PI_F, MR::PI_F ) )
    {
        toothRestrictions.negativeLimits.angulation = minAngulation;
        onValueChanged();
    }
    ImGui::NextColumn();
    float maxAngulation = toothRestrictions.positiveLimits.angulation;
    if ( MR::UI::drag<MR::AngleUnit>(
             uiParamName( _t( "Max" ), "##Angulation" ).c_str(), maxAngulation, MR::PI_F / 180, -MR::PI_F, MR::PI_F ) )
    {
        toothRestrictions.positiveLimits.angulation = maxAngulation;
        onValueChanged();
    }
    ImGui::NextColumn();

    ImGui::AlignTextToFramePadding();
    ImGui::Text( "%s", _tr( "Rotation:" ) );
    ImGui::NextColumn();
    float minRotation = toothRestrictions.negativeLimits.rotation;
    if ( MR::UI::drag<MR::AngleUnit>(
             uiParamName( _t( "Min" ), "##Rotation" ).c_str(), minRotation, MR::PI_F / 180, -MR::PI_F, MR::PI_F ) )
    {
        toothRestrictions.negativeLimits.rotation = minRotation;
        onValueChanged();
    }
    ImGui::NextColumn();
    float maxRotation = toothRestrictions.positiveLimits.rotation;
    if ( MR::UI::drag<MR::AngleUnit>(
             uiParamName( _t( "Max" ), "##Rotation" ).c_str(), maxRotation, MR::PI_F / 180, -MR::PI_F, MR::PI_F ) )
    {
        toothRestrictions.positiveLimits.rotation = maxRotation;
        onValueChanged();
    }
    ImGui::NextColumn();

    ImGui::AlignTextToFramePadding();
    ImGui::Text( "%s", _tr( "Inclination:" ) );
    ImGui::NextColumn();
    float minInclination = toothRestrictions.negativeLimits.inclination;
    if ( MR::UI::drag<MR::AngleUnit>(
             uiParamName( _t( "Min" ), "##Inclination" ).c_str(), minInclination, MR::PI_F / 180, -MR::PI_F,
             MR::PI_F ) )
    {
        toothRestrictions.negativeLimits.inclination = minInclination;
        onValueChanged();
    }
    ImGui::NextColumn();
    float maxInclination = toothRestrictions.positiveLimits.inclination;
    if ( MR::UI::drag<MR::AngleUnit>(
             uiParamName( _t( "Max" ), "##Inclination" ).c_str(), maxInclination, MR::PI_F / 180, -MR::PI_F,
             MR::PI_F ) )
    {
        toothRestrictions.positiveLimits.inclination = maxInclination;
        onValueChanged();
    }
    ImGui::NextColumn();

    ImGui::AlignTextToFramePadding();
    ImGui::Text( "%s", _tr( "Mesial:" ) );
    ImGui::NextColumn();
    float minMesial = toothRestrictions.negativeLimits.mesial;
    if ( MR::UI::drag<MR::LengthUnit>(
             uiParamName( _t( "Min" ), "##Mesial" ).c_str(), minMesial, 0.1f, -100.f, 100.f ) )
    {
        toothRestrictions.negativeLimits.mesial = minMesial;
        onValueChanged();
    }
    ImGui::NextColumn();
    float maxMesial = toothRestrictions.positiveLimits.mesial;
    if ( MR::UI::drag<MR::LengthUnit>(
             uiParamName( _t( "Max" ), "##Mesial" ).c_str(), maxMesial, 0.1f, -100.f, 100.f ) )
    {
        toothRestrictions.positiveLimits.mesial = maxMesial;
        onValueChanged();
    }
    ImGui::NextColumn();

    ImGui::AlignTextToFramePadding();
    ImGui::Text( "%s", _tr( "Buccal:" ) );
    ImGui::NextColumn();
    float minBuccal = toothRestrictions.negativeLimits.buccal;
    if ( MR::UI::drag<MR::LengthUnit>(
             uiParamName( _t( "Min" ), "##Buccal" ).c_str(), minBuccal, 0.1f, -100.f, 100.f ) )
    {
        toothRestrictions.negativeLimits.buccal = minBuccal;
        onValueChanged();
    }
    ImGui::NextColumn();
    float maxBuccal = toothRestrictions.positiveLimits.buccal;
    if ( MR::UI::drag<MR::LengthUnit>(
             uiParamName( _t( "Max" ), "##Buccal" ).c_str(), maxBuccal, 0.1f, -100.f, 100.f ) )
    {
        toothRestrictions.positiveLimits.buccal = maxBuccal;
        onValueChanged();
    }
    ImGui::NextColumn();

    ImGui::AlignTextToFramePadding();
    ImGui::Text( "%s", _tr( "Occlusal:" ) );
    ImGui::NextColumn();
    float minOcclusal = toothRestrictions.negativeLimits.occlusal;
    if ( MR::UI::drag<MR::LengthUnit>(
             uiParamName( _t( "Min" ), "##Occlusal" ).c_str(), minOcclusal, 0.1f, -100.f, 100.f ) )
    {
        toothRestrictions.negativeLimits.occlusal = minOcclusal;
        onValueChanged();
    }
    ImGui::NextColumn();
    float maxOcclusal = toothRestrictions.positiveLimits.occlusal;
    if ( MR::UI::drag<MR::LengthUnit>(
             uiParamName( _t( "Max" ), "##Occlusal" ).c_str(), maxOcclusal, 0.1f, -100.f, 100.f ) )
    {
        toothRestrictions.positiveLimits.occlusal = maxOcclusal;
        onValueChanged();
    }
    ImGui::NextColumn();

    ImGui::Columns( 1 );
}

void ViewerSettingsPlugin::setStageRestrictionsDefaultPreset_( const std::string& presetName )
{
    auto treatmentPlanStrategy =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();

    assert( treatmentPlanStrategy.stageRestrictions.contains( presetName ) );
    if ( treatmentPlanStrategy.defaultStageRestrictionsPreset == presetName )
    {
        return;
    }

    treatmentPlanStrategy.defaultStageRestrictionsPreset = presetName;
    MLHelpers::GlobalConfig::modifyValue<DataModel::TreatmentPlanStrategy>(
        "clinical.TreatmentPlanStrategy", treatmentPlanStrategy );
    saveStageRestrictionsToUserConfig_();
}

std::string ViewerSettingsPlugin::readStageRestrictionsDefaultPreset()
{
    auto treatmentPlanStrategy =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();
    return treatmentPlanStrategy.defaultStageRestrictionsPreset;
}

void ViewerSettingsPlugin::setTreatmentRestrictionsDefaultPreset_( const std::string& presetName )
{
    auto treatmentPlanStrategy =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();

    assert( treatmentPlanStrategy.treatmentRestrictions.contains( presetName ) );
    if ( treatmentPlanStrategy.defaultTreatmentRestrictionsPreset == presetName )
    {
        return;
    }

    treatmentPlanStrategy.defaultTreatmentRestrictionsPreset = presetName;
    MLHelpers::GlobalConfig::modifyValue<DataModel::TreatmentPlanStrategy>(
        "clinical.TreatmentPlanStrategy", treatmentPlanStrategy );
    saveTreatmentRestrictionsToUserConfig_();
}

std::string ViewerSettingsPlugin::readTreatmentRestrictionsDefaultPreset()
{
    auto treatmentPlanStrategy =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();
    return treatmentPlanStrategy.defaultTreatmentRestrictionsPreset;
}

void ViewerSettingsPlugin::loadStageRestrictionsPresets_()
{
    auto loadedPresets = sReadRestrictionPresetsFromUserFile();
    if ( !loadedPresets )
    {
        return;
    }

    auto treatmentPlanStrategy =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();
    treatmentPlanStrategy.stageRestrictions = std::move( *loadedPresets );
    sKeepDefaultPreset( treatmentPlanStrategy.stageRestrictions, treatmentPlanStrategy.defaultStageRestrictionsPreset );
    MLHelpers::GlobalConfig::modifyValue<DataModel::TreatmentPlanStrategy>(
        "clinical.TreatmentPlanStrategy", treatmentPlanStrategy );

    saveStageRestrictionsToUserConfig_();
}

void ViewerSettingsPlugin::loadTreatmentRestrictionsPresets_()
{
    auto loadedPresets = sReadRestrictionPresetsFromUserFile();
    if ( !loadedPresets )
    {
        return;
    }

    auto treatmentPlanStrategy =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();
    treatmentPlanStrategy.treatmentRestrictions = std::move( *loadedPresets );
    sKeepDefaultPreset(
        treatmentPlanStrategy.treatmentRestrictions, treatmentPlanStrategy.defaultTreatmentRestrictionsPreset );
    MLHelpers::GlobalConfig::modifyValue<DataModel::TreatmentPlanStrategy>(
        "clinical.TreatmentPlanStrategy", treatmentPlanStrategy );

    saveTreatmentRestrictionsToUserConfig_();
}

void ViewerSettingsPlugin::saveStageRestrictionsPresets_()
{
    auto treatmentPlanStrategy =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();
    Json::Value json = MLHelpers::JsonReflection::serializeObject( treatmentPlanStrategy.stageRestrictions );

    MR::FileParameters params;
    params.filters.push_back( { s_tr( "JSON File" ), "*.json" } );
    auto saveFilePath = MR::saveFileDialog( params );
    if ( saveFilePath.empty() )
    {
        return;
    }

    Utils::FileIO::saveJsonToFile( json, saveFilePath );
}

void ViewerSettingsPlugin::saveTreatmentRestrictionsPresets_()
{
    auto treatmentPlanStrategy =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();
    Json::Value json = MLHelpers::JsonReflection::serializeObject( treatmentPlanStrategy.treatmentRestrictions );

    MR::FileParameters params;
    params.filters.push_back( { s_tr( "JSON File" ), "*.json" } );
    auto saveFilePath = MR::saveFileDialog( params );
    if ( saveFilePath.empty() )
    {
        return;
    }

    Utils::FileIO::saveJsonToFile( json, saveFilePath );
}

void ViewerSettingsPlugin::removeTeethRangeFromPreset_(
    std::map<std::string, std::vector<DataModel::TeethStageRestriction>>& restrictions, const std::string& presetName,
    const int teethGroupsCounter )
{
    if ( !restrictions.contains( presetName ) || restrictions.at( presetName ).size() < teethGroupsCounter + 1 )
    {
        return;
    }

    restrictions.at( presetName ).erase( restrictions.at( presetName ).begin() + teethGroupsCounter );
}

void ViewerSettingsPlugin::addNewTeethGroupToStageRestrictions_( const std::string presetName )
{
    auto treatmentPlanStrategy =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();

    if ( !treatmentPlanStrategy.stageRestrictions.contains( presetName ) )
    {
        return;
    }

    DataModel::TeethStageRestriction stageRestriction;
    if ( !teethStageRestrictionsBackup_.empty() ) // use default values from general config for new group
    {
        auto stageRestrictions = teethStageRestrictionsBackup_.begin()->second;
        if ( !stageRestrictions.empty() )
        {
            stageRestriction = stageRestrictions.front();
            stageRestriction.tids.clear();
        }
    }

    treatmentPlanStrategy.stageRestrictions.at( presetName ).push_back( stageRestriction );

    MLHelpers::GlobalConfig::modifyValue<DataModel::TreatmentPlanStrategy>(
        "clinical.TreatmentPlanStrategy", treatmentPlanStrategy );
    saveStageRestrictionsToUserConfig_();
}

void ViewerSettingsPlugin::addNewStageRestrictionsPreset_()
{
    if ( newStageRestrictionPresetName_.empty() )
    {
        return;
    }
    auto treatmentPlanStrategy =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();

    std::string newName = newStageRestrictionPresetName_;
    if ( treatmentPlanStrategy.stageRestrictions.contains( newName ) )
    {
        int i = 2;
        do
        {
            newName = newStageRestrictionPresetName_ + "_" + std::to_string( i );
            i++;
        }
        while ( treatmentPlanStrategy.stageRestrictions.contains( newName ) );
    }

    treatmentPlanStrategy.stageRestrictions[newName] = treatmentPlanStrategy.stageRestrictions.begin()->second;
    treatmentPlanStrategy.stageRestrictions[newName].clear();
    MLHelpers::GlobalConfig::modifyValue<DataModel::TreatmentPlanStrategy>(
        "clinical.TreatmentPlanStrategy", treatmentPlanStrategy );
    saveStageRestrictionsToUserConfig_();
}

void ViewerSettingsPlugin::resetStageRestrictionsToDefault_()
{
    auto treatmentPlanStrategy =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();

    treatmentPlanStrategy.stageRestrictions = teethStageRestrictionsBackup_;
    treatmentPlanStrategy.defaultStageRestrictionsPreset = defaultStageRestrictionsPresetBackup_;
    MLHelpers::GlobalConfig::modifyValue<DataModel::TreatmentPlanStrategy>(
        "clinical.TreatmentPlanStrategy", treatmentPlanStrategy );

    MR::Config::instance().setJsonValue( cStageRestrictionsValuesJsonKey, {} );
    MR::Config::instance().writeToFile();
}

void ViewerSettingsPlugin::addNewTeethGroupToTreatmentRestrictions_( const std::string presetName )
{
    auto treatmentPlanStrategy =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();

    if ( !treatmentPlanStrategy.treatmentRestrictions.contains( presetName ) )
    {
        return;
    }

    DataModel::TeethStageRestriction treatmentRestriction;
    if ( !teethTreatmentRestrictionsBackup_.empty() ) // use default values from general config for new group
    {
        auto treatmentRestrictions = teethTreatmentRestrictionsBackup_.begin()->second;
        if ( !treatmentRestrictions.empty() )
        {
            treatmentRestriction = treatmentRestrictions.front();
            treatmentRestriction.tids.clear();
        }
    }

    treatmentPlanStrategy.treatmentRestrictions.at( presetName ).push_back( treatmentRestriction );

    MLHelpers::GlobalConfig::modifyValue<DataModel::TreatmentPlanStrategy>(
        "clinical.TreatmentPlanStrategy", treatmentPlanStrategy );
    saveTreatmentRestrictionsToUserConfig_();
}

void ViewerSettingsPlugin::addNewTreatmentRestrictionsPreset_()
{
    if ( newTreatmentRestrictionPresetName_.empty() )
    {
        return;
    }
    auto treatmentPlanStrategy =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();

    std::string newName = newTreatmentRestrictionPresetName_;
    if ( treatmentPlanStrategy.treatmentRestrictions.contains( newName ) )
    {
        int i = 2;
        do
        {
            newName = newTreatmentRestrictionPresetName_ + "_" + std::to_string( i );
            i++;
        }
        while ( treatmentPlanStrategy.treatmentRestrictions.contains( newName ) );
    }

    treatmentPlanStrategy.treatmentRestrictions[newName] = treatmentPlanStrategy.treatmentRestrictions.begin()->second;
    treatmentPlanStrategy.treatmentRestrictions[newName].clear();
    MLHelpers::GlobalConfig::modifyValue<DataModel::TreatmentPlanStrategy>(
        "clinical.TreatmentPlanStrategy", treatmentPlanStrategy );
    saveTreatmentRestrictionsToUserConfig_();
}

void ViewerSettingsPlugin::resetTreatmentRestrictionsToDefault_()
{
    auto treatmentPlanStrategy =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();

    treatmentPlanStrategy.treatmentRestrictions = teethTreatmentRestrictionsBackup_;
    treatmentPlanStrategy.defaultTreatmentRestrictionsPreset = defaultTreatmentRestrictionsPresetBackup_;
    MLHelpers::GlobalConfig::modifyValue<DataModel::TreatmentPlanStrategy>(
        "clinical.TreatmentPlanStrategy", treatmentPlanStrategy );

    MR::Config::instance().setJsonValue( cTreatmentRestrictionsValuesJsonKey, {} );
    MR::Config::instance().writeToFile();
}

void ViewerSettingsPlugin::drawRenderOptions_( float menuScaling )
{
    auto& style = ImGui::GetStyle();
    ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { style.ItemSpacing.x, style.ItemSpacing.y * 1.5f } );

    if ( viewer->isAlphaSortAvailable() )
    {
        bool alphaSortBackUp = viewer->isAlphaSortEnabled();
        bool alphaBoxVal = alphaSortBackUp;
        SI::UI::checkbox( _tr( "Alpha Sort" ), &alphaBoxVal );
        if ( alphaBoxVal != alphaSortBackUp )
            viewer->enableAlphaSort( alphaBoxVal );
    }

    if ( viewer->isGLInitialized() )
    {
        if ( maxSamples_ > 1 )
        {
            auto backUpSamples = viewer->getRequestedMSAA();
            auto newSamples = backUpSamples;
            ImGui::Text( "%s", _tr( "Multisample anti-aliasing (MSAA):" ) );
            MR::UI::setTooltipIfHovered(
                _tr( "The number of samples per pixel: more samples - better render quality but worse performance." ) );
            int counter = 0;
            for ( int i = 0; i <= maxSamples_; i <<= 1 )
            {
#ifdef __EMSCRIPTEN__
                if ( !viewer->isSceneTextureEnabled() && i == 2 )
                    continue; // only OFF and x4 are available for main framebuffer in web
#endif
                if ( i == 0 )
                {
                    SI::UI::radioButton( _tr( "Off" ), &newSamples, i );
                    ++i;
                }
                else
                {
                    std::string label = 'x' + std::to_string( i );
                    SI::UI::radioButton( label.c_str(), &newSamples, i );
                }
                if ( i << 1 <= maxSamples_ )
                    ImGui::SameLine( ( ( ++counter ) * 70.f + style.WindowPadding.x ) * menuScaling );
            }
            if ( newSamples != backUpSamples )
                viewer->requestChangeMSAA( newSamples );
            int initMSAA = storedSamples_;
            int actualMSAA = viewer->getMSAA();
            int requestedMSAA = viewer->getRequestedMSAA();
            if ( actualMSAA != requestedMSAA )
            {
                if ( gpuOverridesMSAA_ )
                    MR::UI::transparentTextWrapped(
                        "%s", _tr( "GPU multisampling settings override application value." ) );
                if ( requestedMSAA != initMSAA && !viewer->isSceneTextureEnabled() )
                    MR::UI::transparentTextWrapped( "%s", _tr( "Application requires restart to apply this change" ) );
            }
        }
    }

    ImGui::PopStyleVar();
}

void ViewerSettingsPlugin::drawShadowsOptions_( float, float menuScaling )
{
    const auto& style = ImGui::GetStyle();
    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { style.FramePadding.x, MR::cButtonPadding * menuScaling } );
    const bool showShadows = shadowGl_ && MR::RibbonButtonDrawer::CustomCollapsingHeader( "Shadows" );
    ImGui::PopStyleVar();

    if ( showShadows )
    {
        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + MR::cDefaultItemSpacing * menuScaling * 0.5f );
        ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { style.ItemSpacing.x, style.ItemSpacing.y * 1.5f } );
        bool isEnableShadows = shadowGl_->isEnabled();
        SI::UI::checkbox( "Enabled", &isEnableShadows );
        if ( isEnableShadows != shadowGl_->isEnabled() )
        {
            MR::CommandLoop::appendCommand( [shadowGl = shadowGl_.get(), isEnableShadows]()
                                            { shadowGl->enable( isEnableShadows ); } );
        }
        ImGui::SameLine( 116.0f * menuScaling );
        auto color = shadowGl_->getShadowColor();
        MR::UI::colorEdit4( "Shadow Color", color, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel );
        shadowGl_->setShadowColor( color );
        ImGui::PopStyleVar();

        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { style.FramePadding.x, MR::cButtonPadding * 1.5f } );
        ImGui::PushItemWidth( 208.0f * menuScaling );
        auto shift = shadowGl_->getShadowShift();
        auto radius = shadowGl_->getBlurRadius();
        auto quality = shadowGl_->getQuality();
        MR::UI::drag<MR::PixelSizeUnit>( "Shift", shift, 0.4f, -200.0f, 200.0f );
        ImGui::SetItemTooltip( "X = shift to the left, Y = shift upwards" );
        MR::UI::drag<MR::PixelSizeUnit>( "Blur Radius", radius, 0.2f, 0.f, 200.f );
        MR::UI::drag<MR::NoUnit>( "Quality", quality, 0.001f, 0.0625f, 1.0f );
        ImGui::PopItemWidth();
        ImGui::PopStyleVar();
        MR::UI::setTooltipIfHovered( "Blur texture downscaling coefficient" );
        shadowGl_->setShadowShift( shift );
        shadowGl_->setBlurRadius( radius );
        shadowGl_->setQuality( quality );
    }
}

// The language for this run only, nothing written down: the one of the account arrives from the
// configuration service, and a copy of ours in the config would race it on the next start.
void ViewerSettingsPlugin::drawLanguageSelector_( float menuScaling )
{
    static const std::vector<std::string> languages = { "en", "ru" };
    const std::vector<std::string> captions = { s_tr( "English" ), s_tr( "Russian" ) };

    const auto current = std::find( languages.begin(), languages.end(), MR::Locale::getName() );
    int index = current != languages.end() ? int( current - languages.begin() ) : 0;

    ImGui::SetNextItemWidth( 200.0f * menuScaling );
    if ( SI::UI::combo( _tr( "Language" ), &index, captions ) )
    {
        const std::string& lang = languages[index];
        MR::Locale::set( lang );
        // The other dictionary, the one of dictionary.json, keeps a language of its own
        i18n::setDefaultLang( lang.c_str() );
        MR::RibbonSchemaLoader::recalcItemSizes();
        MR::RibbonSchemaHolder::schema().updateCaptions();
    }
    MR::UI::setTooltipIfHovered( _tr( "The language of the application until it is restarted" ) );
}

void ViewerSettingsPlugin::drawThemeSelector_( float menuScaling )
{
    const auto& style = ImGui::GetStyle();

    ImGui::SetNextItemWidth( 200.0f * menuScaling );
    int selectedUserIdxBackup = selectedUserPreset_;
    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { style.FramePadding.x, MR::cButtonPadding * menuScaling } );
    SI::UI::combo( "Color Theme", &selectedUserPreset_, userThemesPresets_ );
    ImGui::PopStyleVar();
    if ( selectedUserPreset_ != selectedUserIdxBackup )
    {
        if ( selectedUserPreset_ == 0 )
            MR::ColorTheme::setupDefaultDark();
        else if ( selectedUserPreset_ == 1 )
            MR::ColorTheme::setupDefaultLight();
        else
            MR::ColorTheme::setupUserTheme( userThemesPresets_[selectedUserPreset_] );
        if ( !MR::ColorTheme::isInitialized() )
        {
            if ( selectedUserIdxBackup == 0 )
                MR::ColorTheme::setupDefaultDark();
            else if ( selectedUserIdxBackup == 1 )
                MR::ColorTheme::setupDefaultLight();
            else
                MR::ColorTheme::setupUserTheme( userThemesPresets_[selectedUserIdxBackup] );
            selectedUserPreset_ = selectedUserIdxBackup;

            MR::showError( "This theme is not valid." );
        }
        backgroundColor_ =
            MR::Vector4f( MR::ColorTheme::getViewportColor( MR::ColorTheme::ViewportColorsType::Background ) );
    }
    auto item = MR::RibbonSchemaHolder::schema().items.find( "Add user theme" );
    if ( item != MR::RibbonSchemaHolder::schema().items.end() )
    {
        ImGui::SameLine( 300.0f * menuScaling );
        if ( MR::UI::button(
                 "Add",
                 item->second.item
                     ->isAvailable(
                         MR::getAllObjectsInTree<const MR::Object>(
                             &MR::SceneRoot::get(), MR::ObjectSelectivityType::Selected ) )
                     .empty(),
                 MR::Vector2f( 50.0f * menuScaling, 0 ) ) )
        {
            item->second.item->action();
        }
        MR::UI::setTooltipIfHovered( item->second.tooltip );
    }
}

void ViewerSettingsPlugin::drawResetDialog_( bool activated, float menuScaling )
{
    if ( activated )
        ImGui::OpenPopup( "Settings reset" );
    MR::ModalDialog dialog(
        "Settings reset",
        {
            .text = "Reset all application settings?",
        } );
    if ( dialog.beginPopup() )
    {
        const auto& style = ImGui::GetStyle();
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { style.FramePadding.x, MR::cButtonPadding * menuScaling } );

        const float p = style.ItemSpacing.x;
        const MR::Vector2f btnSize{ ( ImGui::GetContentRegionAvail().x - p ) / 2.f, 0 };

        if ( MR::UI::buttonCommonSize( "Reset", btnSize, ImGuiKey_Enter ) )
        {
            resetSettings_();
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine( 0, p );
        if ( MR::UI::buttonCommonSize( "Cancel", btnSize, ImGuiKey_Escape ) )
            ImGui::CloseCurrentPopup();

        ImGui::PopStyleVar(); // ImGuiStyleVar_FramePadding
        dialog.endPopup();
    }
}

void ViewerSettingsPlugin::drawShadingModeCombo_( bool inGroup, float menuScaling, float toolWidth )
{
    const auto& style = ImGui::GetStyle();

    static std::vector<std::string> shadingModes = { "Auto Detect", "Smooth", "Flat" };
    MR::SceneSettings::ShadingMode shadingMode = MR::SceneSettings::getDefaultShadingMode();
    ImGui::SetNextItemWidth( toolWidth );
    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { style.FramePadding.x, MR::cButtonPadding * menuScaling } );
    SI::UI::combo( inGroup ? "Shading Mode" : "Default Shading Mode", (int*)&shadingMode, shadingModes );
    ImGui::PopStyleVar();
    MR::UI::setTooltipIfHovered(
        "Shading mode for mesh objects imported from files\n"
        "Detection depends on source format and mesh shape\n"
        "This setting also affects some tools" );
    if ( shadingMode != MR::SceneSettings::getDefaultShadingMode() )
        MR::SceneSettings::setDefaultShadingMode( shadingMode );
}

void ViewerSettingsPlugin::drawProjectionModeSelector_( float menuScaling, float toolWidth )
{
    const auto& style = ImGui::GetStyle();

    ImGui::SetNextItemWidth( toolWidth );
    static std::vector<std::string> projectionModes = { "Orthographic", "Perspective" };
    int projectionMode = viewer->viewport().getParameters().orthographic ? 0 : 1;
    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { style.FramePadding.x, MR::cButtonPadding * menuScaling } );
    if ( SI::UI::combo( "Projection Mode", &projectionMode, projectionModes ) )
        viewer->viewport().setOrthographic( projectionMode == 0 );
    ImGui::PopStyleVar();
}

void ViewerSettingsPlugin::drawUpDirectionSelector_()
{
#if 0 // Hide unimplemented settings
    // TODO
    if ( !viewer->experimentalFeatures )
        return;
    ImGui::Text( "Up Direction" );
    static int axis = 2; // Z
    ImGui::SameLine();
    SI::UI::radioButton( "Y", &axis, 1 );
    ImGui::SameLine();
    SI::UI::radioButton( "Z", &axis, 2 );
#endif
}

void ViewerSettingsPlugin::drawBackgroundButton_( bool allViewports )
{
    bool needUpdateBackup = backgroundColor_.w == -1.0f;
    if ( needUpdateBackup )
        backgroundColor_ = MR::Vector4f( viewer->viewport().getParameters().backgroundColor );

    auto backgroundColor = backgroundColor_;

    if ( MR::UI::colorEdit4(
             "Background Color", backgroundColor, ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel ) )
        backgroundColor_ = backgroundColor;
    else if ( ImGui::IsWindowFocused() || !ImGui::IsWindowFocused( ImGuiFocusedFlags_ChildWindows ) )
        backgroundColor_.w = -1.0f;
    if ( allViewports )
        for ( MR::ViewportId vid : viewer->getPresentViewports() )
            viewer->viewport( vid ).setBackgroundColor( MR::Color( backgroundColor ) );
    else
        viewer->viewport().setBackgroundColor( MR::Color( backgroundColor ) );
}

void ViewerSettingsPlugin::drawMouseSceneControlsSettings_( float menuWidth, float menuScaling )
{
    const auto& style = ImGui::GetStyle();

    drawSeparator_( "Mouse" );

    ImGui::SetNextItemWidth( 100 * menuScaling );
    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { style.FramePadding.x, MR::cButtonPadding * menuScaling } );
    MR::UI::drag<MR::NoUnit>( "Zoom Gain", viewer->scrollForce, 0.01f, 0.2f, 3.0f );
    ImGui::PopStyleVar();
    MR::UI::setTooltipIfHovered( "Sensitivity for mouse wheel rotation affecting the speed of zooming." );

    MR::UI::separator();

    for ( int i = 0; i < int( MR::MouseMode::Count ); ++i )
    {
        MR::MouseMode mode = MR::MouseMode( i );
        if ( mode == MR::MouseMode::None )
            continue;
        std::string modeName = getMouseModeString( mode );
        std::string ctrlStr = "None";
        auto ctrl = viewer->mouseController().findControlByMode( mode );
        if ( ctrl )
            ctrlStr = MR::MouseController::getControlString( *ctrl );

        const float posY = ImGui::GetCursorPosY();
        ImGui::SetCursorPosY( posY + MR::cRibbonButtonWindowPaddingY * menuScaling / 2.f );
        ImGui::Text( "%s", modeName.c_str() );

        ImGui::SetCursorPosX( 110.0f * menuScaling );
        ImGui::SetCursorPosY( posY - MR::cRibbonButtonWindowPaddingY * menuScaling / 2.f );

        auto plusPos = ctrlStr.rfind( '+' );
        std::string uniqueKeyStr = "##key" + std::to_string( i );
        if ( plusPos == std::string::npos )
        {
            // Draw button name in a frame
            ImGui::PushStyleVar(
                ImGuiStyleVar_FramePadding,
                { style.FramePadding.x, ( MR::cRibbonButtonWindowPaddingY + 1 ) * menuScaling } );
            MR::UI::inputTextCenteredReadOnly( uniqueKeyStr.c_str(), ctrlStr, 54 * menuScaling );
            ImGui::PopStyleVar();
            ImGui::SameLine();
        }
        else
        {
            // Draw modifier and key in separate frames
            ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { style.ItemSpacing.x * 0.25f, style.ItemSpacing.y } );

            ImGui::PushStyleVar(
                ImGuiStyleVar_FramePadding,
                { style.FramePadding.x, ( MR::cRibbonButtonWindowPaddingY + 1 ) * menuScaling } );

            auto modKeyUniqueStr = "##modifierKey" + std::to_string( i );
            MR::UI::inputTextCenteredReadOnly(
                modKeyUniqueStr.c_str(), ctrlStr.substr( 0, plusPos ),
                // Expand the area in case of multiple modifiers (assume that is rarely used)
                std::max( 54.0f, 7 * float( plusPos ) ) * menuScaling );
            ImGui::PopStyleVar();

            ImGui::SameLine();
            ImGui::SetCursorPosY( posY - MR::cRibbonButtonWindowPaddingY * menuScaling / 2.f );
            ImGui::Text( "+" );
            ImGui::SameLine();
            ImGui::SetCursorPosY( posY - MR::cRibbonButtonWindowPaddingY * menuScaling / 2.f );

            ImGui::PushStyleVar(
                ImGuiStyleVar_FramePadding,
                { style.FramePadding.x, ( MR::cRibbonButtonWindowPaddingY + 1 ) * menuScaling } );
            MR::UI::inputTextCenteredReadOnly( uniqueKeyStr.c_str(), ctrlStr.substr( plusPos + 1 ), 54 * menuScaling );
            ImGui::PopStyleVar();

            ImGui::PopStyleVar();
        }

        ImGui::SetCursorPosX( menuWidth - 120.0f * menuScaling );
        ImGui::SetCursorPosY( posY - MR::cRibbonButtonWindowPaddingY * menuScaling / 2.f );
        MR::UI::buttonCommonSize( fmt::format( "Set other##{}", i ).c_str(), MR::Vector2f( 80 * menuScaling, 0 ) );
        if ( ImGui::IsItemHovered() )
        {
            ImGui::BeginTooltip();
            ImGui::Text( "Click here with preferred mouse button \nwith/without modifier (alt/ctrl/shift)" );
            ImGui::EndTooltip();

            if ( ImGui::GetIO().MouseClicked[0] || ImGui::GetIO().MouseClicked[1] || ImGui::GetIO().MouseClicked[2] )
            {
                MR::MouseButton clikedBtn = MR::MouseButton::Left;
                if ( ImGui::GetIO().MouseClicked[1] )
                    clikedBtn = MR::MouseButton::Right;
                else if ( ImGui::GetIO().MouseClicked[2] )
                    clikedBtn = MR::MouseButton::Middle;

                int modifier = 0;
                if ( ImGui::GetIO().KeyCtrl )
                    modifier |= GLFW_MOD_CONTROL;
                if ( ImGui::GetIO().KeyAlt )
                    modifier |= GLFW_MOD_ALT;
                if ( ImGui::GetIO().KeyShift )
                    modifier |= GLFW_MOD_SHIFT;

                viewer->mouseController().setMouseControl( { clikedBtn, modifier }, mode );
            }
        }
    }

    std::string keysListWithAlt;
    for ( int i = 0; i < int( MR::MouseMode::Count ); ++i )
    {
        MR::MouseMode mode = MR::MouseMode( i );
        auto ctrl = viewer->mouseController().findControlByMode( mode );
        if ( !ctrl || ( ctrl->mod & GLFW_MOD_ALT ) != 0 )
            continue;
        MR::MouseController::MouseControlKey ctrlAlt = *ctrl;
        ctrlAlt.mod |= GLFW_MOD_ALT;
        if ( !keysListWithAlt.empty() )
            keysListWithAlt += ", ";
        keysListWithAlt += MR::MouseController::getControlString( ctrlAlt );
    }

    const std::string cameraText = "Camera controls can also be used with " + PlatformUI::getAltButtonName();
    MR::UI::transparentTextWrapped( "%s", cameraText.c_str() );
    if ( !keysListWithAlt.empty() )
        MR::UI::setTooltipIfHovered( keysListWithAlt );
}

bool canDriverSendScroll()
{
#ifndef _WIN32
    return false;
#else
    auto handler = MR::getViewerInstance().getSpaceMouseHandler();
    if ( !handler )
        return false;
    if ( auto wHandler = std::dynamic_pointer_cast<MR::SpaceMouse::HandlerWinEvents>( handler ) )
        return wHandler->hasValidDeviceConnected();
    else if ( auto hHandler = std::dynamic_pointer_cast<MR::SpaceMouse::HandlerHidapi>( handler ) )
        return hHandler->hasValidDeviceConnected();
    return false;
#endif
}

void ViewerSettingsPlugin::drawSpaceMouseSettings_( float menuWidth )
{
    drawSeparator_( "Spacemouse" );

    bool anyChanged = false;
    auto drawSlider = [&anyChanged, menuWidth]( const char* label, float& value )
    {
        int valueAbs = int( std::fabs( value ) );
        bool inverse = value < 0.f;
        ImGui::SetNextItemWidth( menuWidth * 0.6f );
        bool changed = SI::UI::slider( label, valueAbs, 10, 100 );
        ImGui::SameLine( menuWidth * 0.78f );
        const float cursorPosY = ImGui::GetCursorPosY();
        ImGui::SetCursorPosY( cursorPosY + ( MR::cInputPadding - MR::cCheckboxPadding ) * MR::UI::scale() );
        changed = SI::UI::checkbox( ( std::string( "Inverse##" ) + label ).c_str(), &inverse ) || changed;
        if ( changed )
            value = valueAbs * ( inverse ? -1.f : 1.f );
        anyChanged = anyChanged || changed;
    };

    const auto& style = ImGui::GetStyle();
    ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { style.ItemSpacing.x, style.ItemSpacing.y * 1.5f } );
    ImGui::Text( "%s", "Translation Sensitivity" );
    ImGui::PopStyleVar();

    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { style.FramePadding.x, MR::cButtonPadding * MR::UI::scale() } );

    drawSlider( "X##translate", spaceMouseParams_.translateScale[0] );
    drawSlider( "Y##translate", spaceMouseParams_.translateScale[2] );
    ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { style.ItemSpacing.x, style.ItemSpacing.y * 2.0f } );
    drawSlider( "Zoom##translate", spaceMouseParams_.translateScale[1] );
    ImGui::PopStyleVar();

    ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { style.ItemSpacing.x, style.ItemSpacing.y * 1.5f } );
    ImGui::Text( "%s", "Rotation Sensitivity" );
    ImGui::PopStyleVar();

    drawSlider( "Ox##rotate", spaceMouseParams_.rotateScale[0] );
    drawSlider( "Oy##rotate", spaceMouseParams_.rotateScale[1] );
    ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { style.ItemSpacing.x, style.ItemSpacing.y * 2.0f } );
    drawSlider( "Oz##rotate", spaceMouseParams_.rotateScale[2] );
    ImGui::PopStyleVar( 2 );

    anyChanged = MR::UI::checkboxValid(
                     "Suppress Zoom by Mouse Scroll", &spaceMouseParams_.suppressMouseScrollZoom,
                     canDriverSendScroll() /*viewer->spaceMouseController().canDriverSendScroll()*/ ) ||
        anyChanged;
    MR::UI::setTooltipIfHovered(
        "This mode is recommended if you have 3Dconnexion driver installed, which sends fake mouse scroll events resulting in double reaction on SpaceMouse movement and camera tremble." );

    if ( anyChanged )
        MR::getViewerInstance().spaceMouseController().setParameters( spaceMouseParams_ );
}

void ViewerSettingsPlugin::drawTouchpadSettings_()
{
    const auto& style = ImGui::GetStyle();

    drawSeparator_( "Touchpad" );

    const std::vector<std::string> swipeModeList = { "Swipe Rotates Camera", "Swipe Moves Camera" };
    assert( swipeModeList.size() == (size_t)MR::TouchpadParameters::SwipeMode::Count );

    ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, { style.ItemSpacing.x, style.ItemSpacing.y * 1.5f } );
    bool updateSettings = false;
    if ( SI::UI::checkbox( "Ignore Kinetic Movements", &touchpadParameters_.ignoreKineticMoves ) )
        updateSettings = true;
    if ( SI::UI::checkbox( "Allow System to Interrupt Gestures", &touchpadParameters_.cancellable ) )
        updateSettings = true;
    ImGui::PopStyleVar();

    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { style.FramePadding.x, MR::cButtonPadding * MR::UI::scale() } );
    if ( SI::UI::combo( "Swipe Mode", (int*)&touchpadParameters_.swipeMode, swipeModeList ) )
        updateSettings = true;
    ImGui::PopStyleVar();
    if ( updateSettings )
        viewer->touchpadController().setParameters( touchpadParameters_ );
}

void ViewerSettingsPlugin::drawMruInnerFormats_( float menuWidth )
{
    drawSeparator_( "MRU Inner Formats" );

    const std::vector<std::string> meshFormatNames = { "CTM", "PLY", "MRMESH" };
    const std::vector<std::string> pointsFormatNames = { meshFormatNames[0], meshFormatNames[1] };

    const std::vector<std::string> meshFormatTooltips = {
        "Slowest, high memory consumption, but best compression (typically) format",
        "Fast and still relatively small format",
        "Largest by size, but fastest to load / save and without any losses" };
    const std::vector<std::string> pointsFormatTooltips = { meshFormatTooltips[0], meshFormatTooltips[1] };

#ifndef VIEWER_ONLY
    const std::vector<std::string> voxelsFormatNames = { "VDB", "RAW" };
    const std::vector<std::string> voxelsFormatTooltips = {
        "Fast and efficient format for sparse data", "Simplest but high disk space consumption format" };
#endif

    std::string format = MR::SceneSettings::get( MR::SceneSettings::StringType::MeshSerializeFormat );
    if ( format == ".ctm" )
        mruFormatParameters_.meshFormat = MR::MruFormatParameters::MeshFormat::Ctm;
    else if ( format == ".mrmesh" )
        mruFormatParameters_.meshFormat = MR::MruFormatParameters::MeshFormat::Mrmesh;
    else // format == ".ply"
        mruFormatParameters_.meshFormat = MR::MruFormatParameters::MeshFormat::Ply;

    format = MR::SceneSettings::get( MR::SceneSettings::StringType::PointsSerializeFormat );
    if ( format == ".ctm" )
        mruFormatParameters_.pointsFormat = MR::MruFormatParameters::PointsFormat::Ctm;
    else // format == ".ply"
        mruFormatParameters_.pointsFormat = MR::MruFormatParameters::PointsFormat::Ply;

#ifndef VIEWER_ONLY
    format = MR::SceneSettings::get( MR::SceneSettings::StringType::VoxelsSerializeFormat );
    if ( format == ".raw" )
        mruFormatParameters_.voxelsFormat = MR::MruFormatParameters::VoxelsFormat::Raw;
    else // format == ".vdb"
        mruFormatParameters_.voxelsFormat = MR::MruFormatParameters::VoxelsFormat::Vdb;
#endif
    ImGui::PushItemWidth( menuWidth * 0.5f );
    if ( SI::UI::combo(
             "Mesh Format", (int*)&mruFormatParameters_.meshFormat, meshFormatNames, true, meshFormatTooltips ) )
    {
        switch ( mruFormatParameters_.meshFormat )
        {
        case MR::MruFormatParameters::MeshFormat::Ctm:
            format = ".ctm";
            break;
        case MR::MruFormatParameters::MeshFormat::Mrmesh:
            format = ".mrmesh";
            break;
        case MR::MruFormatParameters::MeshFormat::Ply:
        default:
            format = ".ply";
            break;
        }
        MR::SceneSettings::set( MR::SceneSettings::StringType::MeshSerializeFormat, format );
    }

    if ( SI::UI::combo(
             "Points Format", (int*)&mruFormatParameters_.pointsFormat, pointsFormatNames, true,
             pointsFormatTooltips ) )
    {
        switch ( mruFormatParameters_.pointsFormat )
        {
        case MR::MruFormatParameters::PointsFormat::Ctm:
            format = ".ctm";
            break;
        case MR::MruFormatParameters::PointsFormat::Ply:
        default:
            format = ".ply";
            break;
        }
        MR::SceneSettings::set( MR::SceneSettings::StringType::PointsSerializeFormat, format );
    }
#ifndef VIEWER_ONLY
    if ( SI::UI::combo(
             "Voxels Format", (int*)&mruFormatParameters_.voxelsFormat, voxelsFormatNames, true,
             voxelsFormatTooltips ) )
    {
        switch ( mruFormatParameters_.voxelsFormat )
        {
        case MR::MruFormatParameters::VoxelsFormat::Raw:
            format = ".raw";
            break;
        case MR::MruFormatParameters::VoxelsFormat::Vdb:
        default:
            format = ".vdb";
            break;
        }
        MR::SceneSettings::set( MR::SceneSettings::StringType::VoxelsSerializeFormat, format );
    }
#endif
    ImGui::PopItemWidth();
}

void ViewerSettingsPlugin::drawCustomSettings_( const std::string& separatorName, bool needSeparator )
{
    if ( comboSettings_[size_t( activeTab_ )].empty() )
        return;
    int numRequired = 0;
    for ( auto& settings : comboSettings_[size_t( activeTab_ )] )
    {
        if ( settings->separatorName() == separatorName )
            ++numRequired;
    }
    if ( numRequired == 0 )
        return;
    if ( needSeparator )
        MR::UI::separator( _tr( separatorName.c_str() ) );
    for ( auto& settings : comboSettings_[size_t( activeTab_ )] )
    {
        if ( settings->separatorName() == separatorName )
            settings->draw();
    }
}

void ViewerSettingsPlugin::drawSeparator_( const std::string& separatorName )
{
    MR::UI::separator( separatorName.empty() ? separatorName : s_tr( separatorName.c_str() ) );
    drawCustomSettings_( separatorName, false );
}

void ViewerSettingsPlugin::updateDialog_()
{
    orderedTab_ = TabType::Count;
    updateThemes();

    tempUserScaling_ = viewer->getMenuPlugin()->getUserScaling();
    spaceMouseParams_ = viewer->spaceMouseController().getParameters();
    touchpadParameters_ = viewer->touchpadController().getParameters();
}

void ViewerSettingsPlugin::resetSettings_()
{
    viewer->getViewerSettingsManager()->resetSettings( *viewer );

    for ( size_t tabType = size_t( 0 ); tabType < size_t( TabType::Count ); tabType++ )
        for ( auto& settings : comboSettings_[tabType] )
            settings->reset();
    for ( const auto& tab : clinicalTabs_ )
        tab->reset();

    ViewerSettings::resetStoredToothIdFormat();

    MR::CommandLoop::appendCommand( [shadowGl = shadowGl_.get()]() { shadowGl->enable( false ); } );

    if ( auto& settingsManager = viewer->getViewerSettingsManager() )
        settingsManager->saveString(
            "multisampleAntiAliasing", "invalid" ); // invalidate record, so next time - default value will be used

    resetStageRestrictionsToDefault_();
    resetTreatmentRestrictionsToDefault_();

    // reset compass controls visibility to default
    ViewerSettings::setEMRSControlsVisible( true );
    ViewerSettings::resetStoredToothAxes();

    updateDialog_();
}

void ViewerSettingsPlugin::readUserRestrictionsPresets()
{
    auto treatmentPlanStrategy =
        MLHelpers::getConfig<DataModel::TreatmentPlanStrategy, "clinical.TreatmentPlanStrategy">();
    if ( teethStageRestrictionsBackup_.empty() )
    {
        teethStageRestrictionsBackup_ = treatmentPlanStrategy.stageRestrictions;
        defaultStageRestrictionsPresetBackup_ = treatmentPlanStrategy.defaultStageRestrictionsPreset;
    }
    if ( teethTreatmentRestrictionsBackup_.empty() )
    {
        teethTreatmentRestrictionsBackup_ = treatmentPlanStrategy.treatmentRestrictions;
        defaultTreatmentRestrictionsPresetBackup_ = treatmentPlanStrategy.defaultTreatmentRestrictionsPreset;
    }

    if ( auto jsonValue = MR::Config::instance().getJsonValue( cStageRestrictionsValuesJsonKey ) )
    {
        MLHelpers::impl::Config::TypedItem<std::map<std::string, std::vector<DataModel::TeethStageRestriction>>> item;
        item.deserialize( jsonValue );

        treatmentPlanStrategy.stageRestrictions = item.value;
    }

    if ( auto jsonValue = MR::Config::instance().getJsonValue( cDefaultStageRestrictionsTypeJsonKey ) )
    {
        MLHelpers::impl::Config::TypedItem<std::string> item;
        item.deserialize( jsonValue );
        treatmentPlanStrategy.defaultStageRestrictionsPreset = item.value;
    }

    if ( auto jsonValue = MR::Config::instance().getJsonValue( cTreatmentRestrictionsValuesJsonKey ) )
    {
        MLHelpers::impl::Config::TypedItem<std::map<std::string, std::vector<DataModel::TeethStageRestriction>>> item;
        item.deserialize( jsonValue );

        treatmentPlanStrategy.treatmentRestrictions = item.value;
    }

    if ( auto jsonValue = MR::Config::instance().getJsonValue( cDefaultTreatmentRestrictionsTypeJsonKey ) )
    {
        MLHelpers::impl::Config::TypedItem<std::string> item;
        item.deserialize( jsonValue );
        treatmentPlanStrategy.defaultTreatmentRestrictionsPreset = item.value;
    }

    MLHelpers::GlobalConfig::modifyValue<DataModel::TreatmentPlanStrategy>(
        "clinical.TreatmentPlanStrategy", treatmentPlanStrategy );
}

MR_REGISTER_RIBBON_ITEM( ViewerSettingsPlugin )
