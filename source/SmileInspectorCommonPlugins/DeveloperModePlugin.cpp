#include "DeveloperModePlugin.h"

#include "AppStatePlugin.h"
#include "AuthorizationPlugin.h"
#include "ConfigEditorPlugin.h"
#include "PluginsManager.h"
#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIShowModal.h"

#include "SmileInspectorBasicUtils/ColorGingiva.h"
#include "SmileInspectorBasicUtils/ColorTeeth.h"
#include "SmileInspectorBasicUtils/DentalMaterials.h"

#include "DentalGeometry/ColorizeGum.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/PermissionsUtils.h"
#include "DataModelUtils/RevisionsUtils.h"
#include "DataModelUtils/WebServices/CMSCommunication.h"
#include "DataModelUtils/WebServices/WebSettings.h"

#include "MRViewer/MRRibbonSchema.h"

#include "GLFW/glfw3.h"

namespace
{
DeveloperMenuPlugin* sDeveloperMenuPluginInstance{ nullptr };

constexpr int MODIFIER = 0;
constexpr std::array PASS_CODE = { char( GLFW_KEY_SLASH ), char( GLFW_KEY_S ), char( GLFW_KEY_I ) }; // /si;

// The material Final Position draws the colorized gingiva of the inactive jaw with
void sInactiveGingivaMaterial()
{
    ImGui::SeparatorText( _tr( "Inactive jaw in Final Position" ) );
    auto& material = DentalMaterials::getMaterialGingivaColorizedInactive();
    bool changed = SI::UI::slider( ( s_tr( "Ambient" ) + "##gingivaInactive" ).c_str(), material.ambient, 0.f, 2.5f );
    changed |= SI::UI::slider( ( s_tr( "Diffuse" ) + "##gingivaInactive" ).c_str(), material.diffuse, 0.f, 2.5f );
    changed |= SI::UI::slider( ( s_tr( "Specular" ) + "##gingivaInactive" ).c_str(), material.specular, 0.f, 10.f );
    changed |= SI::UI::slider( ( s_tr( "Shininess" ) + "##gingivaInactive" ).c_str(), material.shininess, 0.f, 200.f );
    changed |= SI::UI::slider( ( s_tr( "Gamma" ) + "##gingivaInactive" ).c_str(), material.gamma, 0.f, 1.f );
    if ( MR::UI::button( ( s_tr( "Reset material to default" ) + "##gingivaInactive" ).c_str() ) )
    {
        DentalMaterials::resetMaterialGingivaColorizedInactive();
        changed = true;
    }
    if ( changed )
        DentalMaterials::refreshGlowHighlights();
}

void sSetDeveloperMode( const bool enabled )
{
    Application::setDeveloperMode( enabled );
    if ( !enabled && sDeveloperMenuPluginInstance )
        sDeveloperMenuPluginInstance->enable( false );
}

void sColorizeGingiva()
{
    const auto& jawPair = DataModel::getActiveJawPair();

    bool isColorizeGingiva = Coloring::isColorizeGingiva();
    if ( SI::UI::checkbox( ( s_tr( "Colorize Gingiva" ) + "##gingiva" ).c_str(), &isColorizeGingiva ) )
    {
        Coloring::setColorizeGingiva( jawPair, isColorizeGingiva );
    }

    auto& material =
        isColorizeGingiva ? DentalMaterials::getMaterialGingivaColorized() : DentalMaterials::getMaterialGingiva();

    if ( SI::UI::slider( ( s_tr( "Ambient" ) + "##gingiva" ).c_str(), material.ambient, 0.f, 2.5f ) )
    {
        Coloring::setColorizeGingiva( jawPair, isColorizeGingiva );
    }
    if ( SI::UI::slider( ( s_tr( "Diffuse" ) + "##gingiva" ).c_str(), material.diffuse, 0.f, 2.5f ) )
    {
        Coloring::setColorizeGingiva( jawPair, isColorizeGingiva );
    }
    if ( SI::UI::slider( ( s_tr( "Specular" ) + "##gingiva" ).c_str(), material.specular, 0.f, 10.f ) )
    {
        Coloring::setColorizeGingiva( jawPair, isColorizeGingiva );
    }
    if ( SI::UI::slider( ( s_tr( "Shininess" ) + "##gingiva" ).c_str(), material.shininess, 0.f, 200.f ) )
    {
        Coloring::setColorizeGingiva( jawPair, isColorizeGingiva );
    }
    if ( SI::UI::slider( ( s_tr( "Gamma" ) + "##gingiva" ).c_str(), material.gamma, 0.f, 1.f ) )
    {
        Coloring::setColorizeGingiva( jawPair, isColorizeGingiva );
    }
    if ( SI::UI::slider( ( s_tr( "Environment Coeff" ) + "##gingiva" ).c_str(), material.envCoeff, 0.f, 1.f ) )
    {
        Coloring::setColorizeGingiva( jawPair, isColorizeGingiva );
    }
    if ( SI::UI::checkbox( ( s_tr( "Use Environment Map" ) + "##gingiva" ).c_str(), &material.useEnvironmentMap ) )
    {
        Coloring::setColorizeGingiva( jawPair, isColorizeGingiva );
    }
    if ( MR::UI::button( ( s_tr( "Reset material to default" ) + "##gingiva" ).c_str() ) )
    {
        isColorizeGingiva ? DentalMaterials::resetMaterialGingivaColorized() : DentalMaterials::resetMaterialGingiva();
        Coloring::setColorizeGingiva( jawPair, isColorizeGingiva );
    }
    if ( isColorizeGingiva )
        sInactiveGingivaMaterial();
    auto& colorGumParams = Coloring::getColorGumParamsRef();
    if ( SI::UI::slider(
             ( s_tr( "Distance Limit" ) + "##gingiva" ).c_str(), colorGumParams.distanceLimit, 0.1f, 10.f ) )
    {
        Coloring::setColorizeGingiva( jawPair, isColorizeGingiva );
    }
    if ( SI::UI::slider(
             ( s_tr( "Border Distance Limit" ) + "##gingiva" ).c_str(), colorGumParams.borderLimit, 0.f, 3.f ) )
    {
        Coloring::setColorizeGingiva( jawPair, isColorizeGingiva );
    }
    if ( !colorGumParams.beerLambertJaw )
        ImGui::BeginDisabled();

    if ( SI::UI::slider(
             ( s_tr( "Exponential Diffuse Coeff" ) + "##gingiva" ).c_str(), colorGumParams.diffuseCoef, 0.f, 3.f ) )
    {
        Coloring::setColorizeGingiva( jawPair, isColorizeGingiva );
    }
    if ( !colorGumParams.beerLambertJaw )
        ImGui::EndDisabled();

    if ( SI::UI::checkbox( ( s_tr( "Beer-Lambert Law" ) + "##gingiva" ).c_str(), &colorGumParams.beerLambertJaw ) )
    {
        Coloring::setColorizeGingiva( jawPair, isColorizeGingiva );
    }
    if ( MR::UI::button( ( s_tr( "Reset gum colorize distances params to default" ) + "##gingiva" ).c_str() ) )
    {
        Coloring::resetColorGumParams();
        Coloring::setColorizeGingiva( jawPair, isColorizeGingiva );
    }
}

void sColorizeTeeth()
{
    const auto& jawPair = DataModel::getActiveJawPair();

    auto& material = DentalMaterials::getMaterialTooth();

    if ( SI::UI::slider( ( s_tr( "Ambient" ) + "##tooth" ).c_str(), material.ambient, 0.f, 2.5f ) )
    {
        Coloring::setTeethColorDefault( jawPair );
    }
    if ( SI::UI::slider( ( s_tr( "Diffuse" ) + "##tooth" ).c_str(), material.diffuse, 0.f, 2.5f ) )
    {
        Coloring::setTeethColorDefault( jawPair );
    }
    if ( SI::UI::slider( ( s_tr( "Specular" ) + "##tooth" ).c_str(), material.specular, 0.f, 10.f ) )
    {
        Coloring::setTeethColorDefault( jawPair );
    }
    if ( SI::UI::slider( ( s_tr( "Shininess" ) + "##tooth" ).c_str(), material.shininess, 0.f, 200.f ) )
    {
        Coloring::setTeethColorDefault( jawPair );
    }
    if ( SI::UI::slider( ( s_tr( "Gamma" ) + "##tooth" ).c_str(), material.gamma, 0.f, 1.f ) )
    {
        Coloring::setTeethColorDefault( jawPair );
    }
    if ( SI::UI::slider( ( s_tr( "Environment Coeff" ) + "##tooth" ).c_str(), material.envCoeff, 0.f, 1.f ) )
    {
        Coloring::setTeethColorDefault( jawPair );
    }
    if ( SI::UI::checkbox( ( s_tr( "Use Environment Map" ) + "##tooth" ).c_str(), &material.useEnvironmentMap ) )
    {
        Coloring::setTeethColorDefault( jawPair );
    }
    if ( MR::UI::button( ( s_tr( "Reset material to default" ) + "##tooth" ).c_str() ) )
    {
        DentalMaterials::resetMaterialTooth();
        Coloring::setTeethColorDefault( jawPair );
    }
}

void sGlowParams( const char* title, const char* id, DentalMaterials::GlowParams& glow, void ( *reset )() )
{
    ImGui::SeparatorText( title );
    if ( SI::UI::checkbox( ( s_tr( "Enabled" ) + id ).c_str(), &glow.enabled ) )
    {
        DentalMaterials::refreshGlowHighlights();
    }
    if ( MR::UI::colorEdit4(
             ( s_tr( "Color" ) + id ).c_str(), glow.color,
             ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_PickerHueWheel ) )
    {
        DentalMaterials::refreshGlowHighlights();
    }
    if ( SI::UI::slider( ( s_tr( "Width" ) + id ).c_str(), glow.width, 0.01f, 1.f ) )
    {
        DentalMaterials::refreshGlowHighlights();
    }
    if ( MR::UI::button( ( s_tr( "Reset to default" ) + id ).c_str() ) )
    {
        reset();
        DentalMaterials::refreshGlowHighlights();
    }
}

void sGlowHighlight()
{
    sGlowParams(
        _tr( "Teeth of the tools region" ), "##glowTeeth", DentalMaterials::getGlowTeethRegion(),
        DentalMaterials::resetGlowTeethRegion );
    sGlowParams(
        _tr( "Gingiva of the active jaw" ), "##glowGingiva", DentalMaterials::getGlowActiveGingiva(),
        DentalMaterials::resetGlowActiveGingiva );
    sGlowParams(
        _tr( "Gingiva of the inactive jaw" ), "##glowInactiveGingiva", DentalMaterials::getGlowInactiveGingiva(),
        DentalMaterials::resetGlowInactiveGingiva );

    ImGui::SeparatorText( _tr( "Grey out the gingiva of the inactive jaw" ) );
    auto& greyOut = DentalMaterials::getGreyOutInactiveGingiva();
    if ( SI::UI::checkbox( ( s_tr( "Enabled" ) + "##greyGingiva" ).c_str(), &greyOut.enabled ) )
        DentalMaterials::refreshGlowHighlights();
    if ( SI::UI::slider( ( s_tr( "Amount" ) + "##greyGingiva" ).c_str(), greyOut.amount, 0.f, 1.f ) )
        DentalMaterials::refreshGlowHighlights();
    if ( MR::UI::button( ( s_tr( "Reset to default" ) + "##greyGingiva" ).c_str() ) )
    {
        DentalMaterials::resetGreyOutInactiveGingiva();
        DentalMaterials::refreshGlowHighlights();
    }
}

void sDrawResetExportCounterButton()
{
    const bool hasAdminPermission = Permissions::isPermissionAvailable( "account_admin" );
    const bool caseFromCMS = DataModel::isCaseOpenedFromCMS();
    const bool disabled = !hasAdminPermission || !caseFromCMS;
    if ( disabled )
        ImGui::BeginDisabled();

    if ( MR::UI::button( _tr( "Reset Export Counter" ) ) )
    {
        WebServices::resetCaseExportCounterAsync(
            DataModel::Case::instance().getCloudCMSId(),
            []( MR::Expected<WebServices::CaseExportResetResult> res )
            {
                if ( res )
                {
                    HelpersUI::ImGuiShowModalDialog(
                        HelpersUI::ModalDialogType::Info, s_tr( "Reset Export Counter" ),
                        fmt::format(
                            f_tr( "Export counter has been reset for the current case ({} entries)." ),
                            res.value().resetCount ) );
                }
                else
                {
                    HelpersUI::ImGuiShowModalDialog(
                        HelpersUI::ModalDialogType::Error, s_tr( "Reset Export Counter" ),
                        s_tr( "Failed to reset export counter: " ) + res.error() );
                }
            } );
    }

    if ( disabled )
        ImGui::EndDisabled();

    if ( !hasAdminPermission )
        MR::UI::setTooltipIfHovered( _tr( "Requires the 'account_admin' permission." ) );
    else if ( !caseFromCMS )
        MR::UI::setTooltipIfHovered( _tr( "Open a case from CMS to reset its export counter." ) );
}

} // namespace

void DeveloperModePlugin::init( MR::Viewer* _viewer )
{
    MR::ViewerPlugin::init( _viewer );
    connect( viewer, 0, boost::signals2::connect_position::at_front );
}

void DeveloperModePlugin::shutdown()
{
    disconnect();
    MR::ViewerPlugin::shutdown();
}

bool DeveloperModePlugin::onKeyDown_( int key, int modifier )
{
    // Don't intercept the passcode / dev-menu keys while ImGui is capturing text input (e.g. typing in a field)
    if ( ImGui::GetIO().WantTextInput )
        return false;

    static std::array<char, PASS_CODE.size()> current;
    static int currentLength = 0;
    if ( modifier == MODIFIER && PASS_CODE[currentLength] == char( key ) )
    {
        current[currentLength++] = char( key );
        if ( currentLength == PASS_CODE.size() )
        {
            currentLength = 0;
            sSetDeveloperMode( !Application::isDeveloperMode() );
        }
        return true;
    }
    else
    {
        currentLength = 0;
        // Shift and M: every single letter is taken by a shortcut or by a plugin reading keys of its own,
        // and X, where the menu was, now shows the anatomical basis, which everyone has
        if ( modifier == GLFW_MOD_SHIFT && key == GLFW_KEY_M )
        {
            if ( Application::isDeveloperMode() )
            {
                if ( sDeveloperMenuPluginInstance )
                {
                    sDeveloperMenuPluginInstance->action();
                }
            }
            return true;
        }
    }
    return false;
}

bool DeveloperModePlugin::isDeveloperModeEnabled()
{
    return Application::isDeveloperMode();
}

MRVIEWER_PLUGIN_REGISTRATION( DeveloperModePlugin )

#ifdef EMSCRIPTEN
#include <emscripten.h>
extern "C"
{
// Browser entry ("?devmode=1" or the console): "/" of the passcode is a find hotkey in some browsers and never arrives
EMSCRIPTEN_KEEPALIVE int setDeveloperModeFromWeb( int enabled )
{
    sSetDeveloperMode( enabled != 0 );
    return 0;
}
}
#endif

/////////////////////////////////////////////////////////////////////////////////////////
// DeveloperMenuPlugin

DeveloperMenuPlugin::DeveloperMenuPlugin() : SmileBasePlugin( "Developer Menu" )
{
    sDeveloperMenuPluginInstance = this;
}

DeveloperMenuPlugin::~DeveloperMenuPlugin()
{
    sDeveloperMenuPluginInstance = nullptr;
}

std::string DeveloperMenuPlugin::disableReason_() const
{
    if ( !DeveloperModePlugin::isDeveloperModeEnabled() )
        return s_tr( "Developer mode is not enabled." );
    return {};
}

void DeveloperMenuPlugin::drawDialogContent_( ImGuiContext* )
{
    // environments
#ifndef EMSCRIPTEN
    {
        static std::vector<std::string> environments = { "dev", "qa", "production" };
        auto& env = WebServices::getEnvironment();

        const auto it = std::find( environments.begin(), environments.end(), env.name );
        int envIndex = -1;
        if ( it != environments.end() )
            envIndex = (int)( it - environments.begin() );
        if ( SI::UI::combo( ( s_tr( "Environment" ) + "##environment" ).c_str(), &envIndex, environments ) )
        {
            AuthorizationPlugin::instance()->signOut( [&, name = environments[envIndex]]()
                                                      { WebServices::setEnvironment( name ); } );
        }
    }
#endif

    // log leveling
    {
        static std::vector<std::string> logLevels = { SPDLOG_LEVEL_NAME_TRACE.data(), SPDLOG_LEVEL_NAME_DEBUG.data(),
                                                      SPDLOG_LEVEL_NAME_INFO.data(),  SPDLOG_LEVEL_NAME_WARNING.data(),
                                                      SPDLOG_LEVEL_NAME_ERROR.data(), SPDLOG_LEVEL_NAME_CRITICAL.data(),
                                                      SPDLOG_LEVEL_NAME_OFF.data() };
        int minLogLevel = static_cast<int>( Logs::getConsoleCurrentLevel() );
        if ( SI::UI::combo( ( s_tr( "Log level" ) + "##LogLevel" ).c_str(), &minLogLevel, logLevels ) )
        {
            Logs::setupConsoleLogLevel( static_cast<spdlog::level::level_enum>( minLogLevel ) );
        }
    }

    bool showLabels = isShowViewportLabels();
    if ( SI::UI::checkbox( _tr( "Show Viewport Labels" ), &showLabels ) )
    {
        setShowViewportLabels( showLabels );
    }

    bool showAxis = isShowViewportAxes();
    if ( SI::UI::checkbox( _tr( "Show Viewport Axis" ), &showAxis ) )
    {
        setShowViewportAxes( showAxis );
        for ( size_t idx = 0; idx < MR::Viewer::instanceRef().viewport_list.size(); ++idx )
        {
            MR::Viewer::instanceRef().viewport_list[idx].showAxes( isShowViewportAxes() );
        }
    }

    int locked = DataModel::isCaseLocked();
    if ( locked )
        ImGui::PushStyleColor( ImGuiCol_Button, MR::Color::gray().getUInt32() );

    if ( MR::UI::button( locked ? _tr( "Unlock Case" ) : _tr( "Lock Case" ) ) )
    {
        PluginsManager::lockCase( !locked );
    }
    if ( locked )
        ImGui::PopStyleColor();

    // Summary lives in SmileInspectorPlugins: the viewer has no such item, and so no button
    const auto& items = MR::RibbonSchemaHolder::schema().items;
    if ( const auto summary = items.find( "Summary" ); summary != items.end() && summary->second.item )
    {
        ImGui::SameLine();
        if ( MR::UI::button( _tr( "Summary" ) ) )
            summary->second.item->action();
    }

    if ( MR::UI::button( _tr( "Config Editor" ) ) )
    {
        if ( auto configEditorPlugin = ConfigEditorPlugin::instance() )
            configEditorPlugin->action();
    }

    sDrawResetExportCounterButton();

    // Closed to begin with: a dozen sliders each, and the menu is opened for something else nine times
    // out of ten
    if ( SI::UI::collapsingHeader( _tr( "Colorize Gingiva" ) ) )
    {
        sColorizeGingiva();
    }

    if ( SI::UI::collapsingHeader( _tr( "Colorize Teeth" ) ) )
    {
        sColorizeTeeth();
    }

    if ( SI::UI::collapsingHeader( _tr( "Glow Highlight" ) ) )
    {
        sGlowHighlight();
    }
}

MR_REGISTER_RIBBON_ITEM( DeveloperMenuPlugin )
