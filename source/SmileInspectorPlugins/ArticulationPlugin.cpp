#include "ArticulationPlugin.h"

#include "FastForwardPlugin.h"
#include "OcclusalFacialSetupPlugin.h"

#include "SmileInspectorCommonPlugins/AppStatePlugin.h"
#include "SmileInspectorCommonPlugins/DeveloperModePlugin.h"
#include "SmileInspectorCommonPlugins/ExperimentalMRS/ExperimentalCompassPlugin.h"
#include "SmileInspectorCommonPlugins/MechanicalArticulator/VirtualBiteController.h"
#include "SmileInspectorCommonPlugins/MidPlanePlugin.h"
#include "SmileInspectorCommonPlugins/OcclusogramCommonPlugin.h"
#include "SmileInspectorCommonPlugins/OcclusogramJawScansPlugin.h"
#include "SmileInspectorCommonPlugins/OcclusogramTeethPlugin.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/RibbonUtils.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/UIStyleGuards.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "SmileInspectorBasicUtils/CameraUtils.h"
#include "SmileInspectorBasicUtils/PlatformUI.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/WebServices/WebSettings.h"
#include "DataModelUtils/Workflow/WorkflowStepArticulation.h"

#include "Utils/execute.h"

#include "MRCommonPlugins/ViewerButtons/MRSceneControlMenuItems.h"

#include "MRMesh/MRCombinedHistoryAction.h"
#include "MRMesh/MRSerializer.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonSchema.h"

#include <GLFW/glfw3.h>

namespace
{
ArticulationPlugin* sInstance{ nullptr };

// The button and the history entry of the same action say it the same way; _t marks it for extraction
constexpr const char* FLIP_JAW = _t( "Flip Jaw" );

// The grid of the jaw movement and rotation buttons: they stand closer than the rows of the dialog
constexpr char cJawButtonsGridStyle[] = "ArticulationJawButtonsGrid";

// The row of actions below the line: its padding is what stands between the line and the buttons

// The canvas an icon of such a button is drawn on, as the design has it
constexpr float cMovementIconSizeUnscaled = 24.f;

// What the progress bar calls each stage of the AI run. The service counts them, the names are ours
// The step this dialog drives; Workflow::registerDefaultSteps makes it, so it stands there from startup
Workflow::Articulation::Step* sArticulationStep()
{
    return dynamic_cast<Workflow::Articulation::Step*>( Workflow::getStep( WorkflowType::Articulation ) );
}

MR::AffineXf3f sConvertControlValuesToTransform(
    const JawType jawType, const ArticulationPlugin::JawControls& controls )
{
    static const auto& plusZ = DataModel::getGlobalOcclusalDirection();
    static const auto& plusY = -DataModel::getGlobalFacialDirection();
    static const auto plusX = MR::cross( plusY, plusZ );

    const MR::AffineXf3f rotX = MR::AffineXf3f::linear(
        MR::Matrix3f::rotation(
            jawType == JawType::Upper ? plusX : -plusX, controls.rotationAroundX * controls.rotationUiToXf ) );
    const MR::AffineXf3f rotY =
        MR::AffineXf3f::linear( MR::Matrix3f::rotation( plusY, controls.rotationAroundY * controls.rotationUiToXf ) );
    const MR::AffineXf3f rotZ =
        MR::AffineXf3f::linear( MR::Matrix3f::rotation( plusZ, controls.rotationAroundZ * controls.rotationUiToXf ) );

    const MR::AffineXf3f moveX =
        MR::AffineXf3f::translation( plusX * controls.displacementAlongX * controls.translationUiToXf );
    const MR::AffineXf3f moveY =
        MR::AffineXf3f::translation( plusY * controls.displacementAlongY * controls.translationUiToXf );
    const MR::AffineXf3f moveZ =
        MR::AffineXf3f::translation( plusZ * controls.displacementAlongZ * controls.translationUiToXf );
    return moveX * moveY * moveZ * rotX * rotY * rotZ;
}

void sTransformControlValues(
    int transformedJaw, bool& upperXfChanged, bool& lowerXfChanged, float& upperControl, float& lowerControl,
    const float dUpper, const float dLower, const float downshiftCoefficient )
{
    if ( transformedJaw == 0 || transformedJaw == 2 )
    {
        upperXfChanged = true;
        upperControl += dUpper * downshiftCoefficient;
    }
    if ( transformedJaw == 1 || transformedJaw == 2 )
    {
        lowerXfChanged = true;
        lowerControl += dLower * downshiftCoefficient;
    }
}

std::string sMakeButtonHotkeyTooltip( const std::vector<ImGuiKey> mods, const ImGuiKey key )
{
    std::string s = s_tr( "Hotkey: " );
    for ( ImGuiKey m : mods )
    {
        switch ( m )
        {
        case ImGuiKey_LeftSuper: // a macOS "command" button
            [[fallthrough]];
        case ImGuiKey_RightSuper: // a macOS "command" button
            s += "Cmd+";
            break;
        case ImGuiKey_LeftCtrl:
            [[fallthrough]];
        case ImGuiKey_RightCtrl:
            s += "Ctrl+";
            break;
        case ImGuiKey_LeftShift:
            [[fallthrough]];
        case ImGuiKey_RightShift:
            s += "Shift+";
            break;
        case ImGuiKey_LeftAlt:
            [[fallthrough]];
        case ImGuiKey_RightAlt:
            s += PlatformUI::getAltButtonName();
            s += "+";
            break;
        default:
            break;
        }
    }
    s += ImGui::GetKeyName( key );
    return s;
};

} // namespace
// namespace

struct ArticulationDialogStyle : public BaseDialogStyle
{
    float downshiftedMovement = 0.f;
    float downshiftedRotation = 0.f;

    ArticulationDialogStyle()
    {
        downshiftedMovement =
            MLHelpers::getConfig<float, "technical.ArticulationPlugin.DialogStyle.downshiftedMovement">();
        downshiftedRotation =
            MLHelpers::getConfig<float, "technical.ArticulationPlugin.DialogStyle.downshiftedRotation">();

        infoTooltipText_ =
            _t( "<b>What:</b><br><tab>Align upper and lower jaws in occlusion.<br><b>How:</b><br>"
                "<tab>1. Select jaw and Bite Visualization Mode (Smooth or Sharp).<br>"
                "<tab>2. Move or rotate using arrows or Dental Object Control.<br>"
                "<tab>3. To auto-align, click <b>AI Articulation</b>.<br>" );
    }
};

ArticulationPlugin::ArticulationPlugin()
  : PluginParent( "Articulation", WorkflowType::Articulation, MR::StatePluginTabs::Other, "workflow_articulation" )
{
    sInstance = this;
}

ArticulationPlugin::~ArticulationPlugin() noexcept
{
    sInstance = nullptr;

    aiTaskExecutor_.cancel();
    aiTaskExecutor_.wait();
}

ArticulationPlugin* ArticulationPlugin::instance()
{
    return sInstance;
}

std::string ArticulationPlugin::disableReason_() const
{
    if ( const auto checkScansFacialOcclusalAdjusted = DataModel::checkScansFacialOcclusalAdjusted();
         !checkScansFacialOcclusalAdjusted && !isFastForwardInProgress() )
        return checkScansFacialOcclusalAdjusted.error();

    return "";
}

void ArticulationPlugin::connectListenersOnEnable_()
{
    connect( viewer );
}
void ArticulationPlugin::disconnectListenersOnDisable_()
{
    disconnect();
}

void ArticulationPlugin::createDialogStyle_()
{
    style_ = std::make_unique<ArticulationDialogStyle>();
}

void ArticulationPlugin::setTransformedJaw_( const std::optional<JawType> jawType )
{
    transformedJaw_ = jawType;
    pushedJawTypes_.clear();
    if ( !jawType )
        return;
    if ( *jawType == JawType::Unknown )
        pushedJawTypes_ = { JawType::Upper, JawType::Lower };
    else
        pushedJawTypes_.insert( *jawType );
}

void ArticulationPlugin::resetCompassJawPick_()
{
    if ( compassPlugin_ && compassPlugin_->getPicked() )
    {
        const auto& picked = compassPlugin_->getPicked();
        if ( picked.key == registeredCompassObject_ && std::dynamic_pointer_cast<DataModel::Jaw>( picked.obj ) )
            compassPlugin_->reset();
    }
}

void ArticulationPlugin::drawDialogContent_( ImGuiContext* )
{
    if ( !isFullInterface_() )
    {
        drawContent_( false );
        return;
    }

    const std::string simpleTab = s_tr( "Simple" );
    const std::string advancedTab = s_tr( "Advanced" );
    if ( !SI::UI::beginTabBar( "##ArticulationTabs", { simpleTab, advancedTab } ) )
        return;

    if ( SI::UI::beginTabItem( simpleTab.c_str() ) )
    {
        drawContent_( false );
        SI::UI::endTabItem();
    }
    if ( SI::UI::beginTabItem( advancedTab.c_str() ) )
    {
        drawContent_( true );
        SI::UI::endTabItem();
    }

    SI::UI::endTabBar();
}

void ArticulationPlugin::drawContent_( const bool withMovementControls )
{
    // Only the first block drawn goes without a divider, so a block left out leaves no bare line behind
    bool firstBlock = true;
    const auto openBlock = [&firstBlock]( const std::string& title )
    {
        SI::UI::sectionHeader( title, !firstBlock );
        firstBlock = false;
    };

    // The jaw comes first in every dialog of ours, so this is the block that goes without a divider
    drawActiveJawHeader_( s_tr( "Choose which jaw to move or rotate during articulation." ) );
    firstBlock = false;

    // Bite and AI articulation are about two jaws: with one of them, as OraCAD mostly has, nothing to show or align
    const auto bothJaws = DataModel::checkBothJawsExist( activeJawPair_ );
    const std::string oneJawReason = bothJaws ? std::string{} : bothJaws.error();

    if ( const auto plugin = OcclusogramCommonPlugin::instance(); plugin && !withMovementControls )
    {
        openBlock( _tr( "Bite Visualization Mode" ) );
        int modeIdx = ( plugin->getMode() == HeatMap::Mode::Sharp ) ? 1 : 0;
        // unscaled; 0 width fills available
        const MR::Vector2f switcherSize = { 0.f, SI::UI::getSegmentedSwitcherHeightUnscaled() };
        if ( SI::UI::modeSwitcher(
                 // context disambiguates from the "Smooth" sculpting tool, which needs a verb in Russian
                 "##BiteVisualizationMode",
                 { std::string( s_tr( "Bite visualization", "Smooth" ) ),
                   std::string( s_tr( "Bite visualization", "Sharp" ) ) },
                 modeIdx, switcherSize, { oneJawReason, oneJawReason },
                 { std::string( s_tr( "Use a smoothed occlusal surface for bite contact simulation." ) ),
                   std::string( s_tr( "Use a detailed surface with sharper occlusal features." ) ) } ) )
        {
            plugin->setMode( modeIdx == 1 ? HeatMap::Mode::Sharp : HeatMap::Mode::Smooth );
        }
    }

    bool upperXfChanged = false;
    bool lowerXfChanged = false;

    // Worked out under the style of the grid below, which sets the spacing the buttons stand at
    float buttonWidth = 0.f;
    const float buttonHeight = style()->buttonHeight();

    auto drawButton = [&buttonWidth, buttonHeight, &upperXfChanged, &lowerXfChanged, this](
                          const std::string& iconName, float& upperControl, float& lowerControl, const float dUpper,
                          const float dLower, const float downshiftCoefficient, const std::string& tooltip,
                          const ImGuiKey hotkey, const std::vector<ImGuiKey>& modifiers,
                          const char* disableReason ) -> bool
    {
        static constexpr std::pair<ImGuiKey, ImGuiKey> modPairs[] = {
            { ImGuiKey_LeftSuper, ImGuiKey_RightSuper }, // "command" on macOS
            { ImGuiKey_LeftCtrl, ImGuiKey_RightCtrl },
            { ImGuiKey_LeftShift, ImGuiKey_RightShift },
            { ImGuiKey_LeftAlt, ImGuiKey_RightAlt },
        };

        bool modsHeld = true;
        if ( disableReason )
        {
            modsHeld = false;
        }
        else
        {
            for ( const auto& [leftKey, rightKey] : modPairs )
            {
                const bool wantDown = std::find( modifiers.begin(), modifiers.end(), leftKey ) != modifiers.end();
                const bool isDown = ImGui::IsKeyDown( leftKey ) || ImGui::IsKeyDown( rightKey );
                modsHeld &= ( wantDown ? isDown : !isDown );
            }
        }

        const bool isHotkeyPressed = modsHeld && ImGui::IsKeyPressed( hotkey );

        const float iconSide = scaleScreenPoint( cMovementIconSizeUnscaled );
        const bool buttonClicked = SI::UI::buttonIconicSvg(
            SI::UI::ButtonType::Option, iconName + ".svg", { iconSide, iconSide },
            ( "##Articulation" + iconName ).c_str(), { buttonWidth, buttonHeight }, tooltip.c_str(), disableReason );

        const bool fired = transformedJaw_ && ( buttonClicked || isHotkeyPressed );
        if ( fired )
        {
            sTransformControlValues(
                int( *transformedJaw_ ), upperXfChanged, lowerXfChanged, upperControl, lowerControl, dUpper, dLower,
                downshiftCoefficient );
        }
        return fired;
    };

    float downshiftMovementCoefficient = downshiftModeOff_ ? 1.f : downshiftMovementCoefficient_;
    float downshiftRotationCoefficient = downshiftModeOff_ ? 1.f : downshiftRotationCoefficient_;

    auto drawMovementButton = [downshiftMovementCoefficient, &drawButton](
                                  const std::string& iconName, float& upperControl, float& lowerControl,
                                  const float dUpper, const float dLower, const std::string& tooltip, ImGuiKey hotkey,
                                  const std::vector<ImGuiKey>& modifiers, const char* disableReason ) -> bool
    {
        return drawButton(
            iconName, upperControl, lowerControl, dUpper, dLower, downshiftMovementCoefficient, tooltip, hotkey,
            modifiers, disableReason );
    };

    auto drawAngleButton = [downshiftRotationCoefficient, &drawButton](
                               const std::string& iconName, float& upperControl, float& lowerControl,
                               const float dUpper, const float dLower, const std::string& tooltip, ImGuiKey hotkey,
                               const std::vector<ImGuiKey>& modifiers, const char* disableReason ) -> bool
    {
        return drawButton(
            iconName, upperControl, lowerControl, dUpper, dLower, downshiftRotationCoefficient, tooltip, hotkey,
            modifiers, disableReason );
    };

    // The twelve controls of the design live in the Advanced tab; the rest of the dialog is in both
    if ( withMovementControls )
    {
        openBlock( _tr( "Jaw movement" ) );

        SI::UI::checkbox( _tr( "Large step (Press B)" ), &downshiftModeOff_ );
        ImGuiHelpers::setEnabledTooltipIfHovered(
            _tr( "Enable large movement steps for faster adjustments (can also press 'B')." ) );

        // macOS reserves Ctrl+Arrows for switching Spaces/moving windows, so we use Ctrl+Cmd+Arrows instead
        constexpr bool cUseCmd =
#ifdef __APPLE__
            true;
#else
            false;
#endif
        auto makeCtrlOnlyMods = [=]() -> std::vector<ImGuiKey>
        {
            if constexpr ( cUseCmd )
                return { ImGuiKey_LeftSuper, ImGuiKey_LeftCtrl };
            else
                return { ImGuiKey_LeftCtrl };
        };

        struct ButtonBinding
        {
            const char* id;
            const std::vector<ImGuiKey> mods;
            const ImGuiKey key;
            float& upperControl;
            float& lowerControl;
            const float dUpper;
            const float dLower;
            std::string logMsg;
        };

        std::vector<ButtonBinding> movementBindings = {
            { "articulation_front", makeCtrlOnlyMods(), ImGuiKey_UpArrow, upperControls_.displacementAlongY,
              lowerControls_.displacementAlongY, -upperControls_.displacementMagnitude,
              -lowerControls_.displacementMagnitude, _tr( "Move jaw forward." ) },

            { "articulation_up",
              { ImGuiKey_LeftCtrl, ImGuiKey_LeftShift },
              ImGuiKey_UpArrow,
              upperControls_.displacementAlongZ,
              lowerControls_.displacementAlongZ,
              +upperControls_.displacementMagnitude,
              +lowerControls_.displacementMagnitude,
              _tr( "Move jaw vertically up." ) },

            { "articulation_back", makeCtrlOnlyMods(), ImGuiKey_DownArrow, upperControls_.displacementAlongY,
              lowerControls_.displacementAlongY, +upperControls_.displacementMagnitude,
              +lowerControls_.displacementMagnitude, _tr( "Move jaw backward." ) },

            { "articulation_left",
              { ImGuiKey_LeftCtrl, ImGuiKey_LeftShift },
              ImGuiKey_LeftArrow,
              upperControls_.displacementAlongX,
              lowerControls_.displacementAlongX,
              -upperControls_.displacementMagnitude,
              -lowerControls_.displacementMagnitude,
              _tr( "Move jaw sideways left." ) },

            { "articulation_down",
              { ImGuiKey_LeftCtrl, ImGuiKey_LeftShift },
              ImGuiKey_DownArrow,
              upperControls_.displacementAlongZ,
              lowerControls_.displacementAlongZ,
              -upperControls_.displacementMagnitude,
              -lowerControls_.displacementMagnitude,
              _tr( "Move jaw vertically down." ) },

            { "articulation_right",
              { ImGuiKey_LeftCtrl, ImGuiKey_LeftShift },
              ImGuiKey_RightArrow,
              upperControls_.displacementAlongX,
              lowerControls_.displacementAlongX,
              +upperControls_.displacementMagnitude,
              +lowerControls_.displacementMagnitude,
              _tr( "Move jaw sideways right." ) } };

        std::vector<ButtonBinding> rotationBindings = {
            { "articulation_facial_negative",
              { ImGuiKey_LeftCtrl, ImGuiKey_LeftAlt },
              ImGuiKey_LeftArrow,
              upperControls_.rotationAroundY,
              lowerControls_.rotationAroundY,
              -upperControls_.angleMagnitude,
              -lowerControls_.angleMagnitude,
              _tr( "Rotate the jaw along the Y-axis (side turn)." ) },

            { "articulation_mesial_negative",
              { ImGuiKey_LeftCtrl, ImGuiKey_LeftAlt },
              ImGuiKey_UpArrow,
              upperControls_.rotationAroundX,
              lowerControls_.rotationAroundX,
              -upperControls_.angleMagnitude,
              -lowerControls_.angleMagnitude,
              _tr( "Rotate the jaw along the X-axis (tilt)." ) },

            { "articulation_facial_positive",
              { ImGuiKey_LeftCtrl, ImGuiKey_LeftAlt },
              ImGuiKey_RightArrow,
              upperControls_.rotationAroundY,
              lowerControls_.rotationAroundY,
              +upperControls_.angleMagnitude,
              +lowerControls_.angleMagnitude,
              _tr( "Rotate the jaw along the Y-axis (side turn)." ) },

            { "articulation_occlusal_negative",
              { ImGuiKey_LeftCtrl, ImGuiKey_LeftAlt },
              ImGuiKey_LeftBracket,
              upperControls_.rotationAroundZ,
              lowerControls_.rotationAroundZ,
              -upperControls_.angleMagnitude,
              -lowerControls_.angleMagnitude,
              _tr( "Rotate the jaw along the Z-axis (side tilt)." ) },

            { "articulation_mesial_positive",
              { ImGuiKey_LeftCtrl, ImGuiKey_LeftAlt },
              ImGuiKey_DownArrow,
              upperControls_.rotationAroundX,
              lowerControls_.rotationAroundX,
              +upperControls_.angleMagnitude,
              +lowerControls_.angleMagnitude,
              _tr( "Rotate the jaw along the X-axis (tilt)." ) },

            { "articulation_occlusal_positive",
              { ImGuiKey_LeftCtrl, ImGuiKey_LeftAlt },
              ImGuiKey_RightBracket,
              upperControls_.rotationAroundZ,
              lowerControls_.rotationAroundZ,
              +upperControls_.angleMagnitude,
              +lowerControls_.angleMagnitude,
              _tr( "Rotate the jaw along the Z-axis (side tilt)." ) } };

        // A grid of equal cells: the padding of the style is what stands between the buttons
        HelpersUI::WithStyle gridStyle( cJawButtonsGridStyle );

        const std::string disableReasonStr = transformedJaw_.has_value() ? std::string{} : s_tr( "Jaws not selected" );
        const char* disableReason = disableReasonStr.empty() ? nullptr : disableReasonStr.c_str();
        constexpr int cButtonsInRow = 3;

        const auto drawGrid = [&]( const char* tableId, std::vector<ButtonBinding>& bindings, auto&& drawOne )
        {
            if ( !ImGui::BeginTable(
                     tableId, cButtonsInRow, ImGuiTableFlags_SizingStretchSame | ImGuiTableFlags_NoPadOuterX ) )
                return;

            for ( auto& b : bindings )
            {
                ImGui::TableNextColumn();
                buttonWidth = ImGui::GetContentRegionAvail().x;
                const std::string tooltip = std::string{ b.logMsg } + "\n" + sMakeButtonHotkeyTooltip( b.mods, b.key );
                if ( drawOne(
                         b.id, b.upperControl, b.lowerControl, b.dUpper, b.dLower, tooltip, b.key, b.mods,
                         disableReason ) )
                    Logs::info( "Articulation: {}, {}.", b.logMsg, tooltip );
            }
            ImGui::EndTable();
        };

        drawGrid( "##ArticulationJawMovement", movementBindings, drawMovementButton );

        openBlock( _tr( "Jaw rotation" ) );

        drawGrid( "##ArticulationJawRotation", rotationBindings, drawAngleButton );
    }

    std::vector<std::shared_ptr<MR::HistoryAction>> historyActions;
    // Set inside the block below and read after it, so it is declared out here with the history
    bool needFlipJaw = false;

    // What this dialog is besides the twelve controls: the Advanced tab carries those alone
    if ( !withMovementControls )
    {
        // The actions stand apart from the tools above them: a plain line of the design, with no text on it
        SI::UI::separator( /*compact=*/true );

        const std::string aiLabel = _tr( "AI Articulation[permission_allow_ai_articulation]" );
        const auto flipJawLabel = s_tr( FLIP_JAW ) + "##ArticulationPlugin";
        HelpersUI::WithStyle actionsStyle( SI::UI::cDialogActionsRowStyle );
        // The AI button carries the mark of the design beside its caption, and the column has to hold it
        const MR::Vector2f aiIconSize = SI::UI::buttonIconSize();
        const float aiIconRoom = aiIconSize.x + ImGui::GetStyle().ItemInnerSpacing.x;
        const auto columnWidths =
            ImGuiHelpers::calcButtonColumnWidths( { aiLabel, flipJawLabel }, { aiIconRoom, 0.f } );
        const bool actionsTable = ImGui::BeginTable(
            "##ArticulationActions", 2, ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_NoPadOuterX );
        if ( actionsTable )
        {
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, columnWidths[0] );
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, columnWidths[1] );
            ImGui::TableNextColumn();
        }
        {
            // One jaw first: with it the tool cannot apply at all, whatever the permission
            const std::string disableReason = oneJawReason.empty() ? permissionDisabledReason() : oneJawReason;
            const MR::Vector2f aiButtonSize = { ImGui::GetContentRegionAvail().x, style()->buttonHeight() };
            if ( SI::UI::buttonIconicSvg(
                     SI::UI::ButtonType::Main, SI::UI::cAiStarsIcon, aiIconSize, aiLabel.c_str(), aiButtonSize,
                     _tr( "Automatically align the jaws using AI-driven occlusal contact simulation." ),
                     disableReason.c_str() ) )
            {
                Logs::info( "AI Articulation -- pressed" );
                startAiArticulation_();
            }
        }

        if ( actionsTable )
            ImGui::TableNextColumn();
        {
            const char* flipJawButtonTooltip = nullptr; // TODO: to be replaced
            std::string disableReason;
            if ( const auto notSegmented = DataModel::checkScansNotSegmented( activeJawPair_ ); !notSegmented )
                disableReason = notSegmented.error();
            if ( disableReason.empty() )
            {
                if ( transformedJaw_.has_value() )
                {
                    if ( *transformedJaw_ == JawType::Unknown )
                        disableReason = s_tr( "Two jaws selected" );
                }
                else
                    disableReason = s_tr( "Jaws not selected" );
            }

            const MR::Vector2f flipJawButtonSize = { ImGui::GetContentRegionAvail().x, style()->buttonHeight() };
            if ( SI::UI::button(
                     SI::UI::ButtonType::Tertiary, flipJawLabel.c_str(), flipJawButtonSize, flipJawButtonTooltip,
                     disableReason.c_str() ) )
            {
                // angle == 180.f
                float downshiftCoefficient =
                    1.0f / ( upperControls_.angleMagnitude * upperControls_.rotationUiToXf / MR::PI_F );

                sTransformControlValues(
                    int( *transformedJaw_ ), upperXfChanged, lowerXfChanged, upperControls_.rotationAroundY,
                    lowerControls_.rotationAroundY, -upperControls_.angleMagnitude, -lowerControls_.angleMagnitude,
                    downshiftCoefficient );

                needFlipJaw = true;
            }
        }
        if ( actionsTable )
            ImGui::EndTable();
    }

    // TODO: to postDraw
    if ( upperXfChanged )
    {
        updateJawArticulation_(
            JawType::Upper, sConvertControlValuesToTransform( JawType::Upper, upperControls_ ), &historyActions );
        upperControls_.reset();
    }

    if ( lowerXfChanged )
    {
        updateJawArticulation_(
            JawType::Lower, sConvertControlValuesToTransform( JawType::Lower, lowerControls_ ), &historyActions );
        lowerControls_.reset();
    }
    if ( needFlipJaw )
    {
        Workflow::Articulation::bakeArticulationIntoScan( activeJawPair_, *transformedJaw_, &historyActions );
        if ( !historyActions.empty() )
            MR::AppendHistory<MR::CombinedHistoryAction>( FLIP_JAW, historyActions );
    }
    else if ( !historyActions.empty() )
        MR::AppendHistory<MR::CombinedHistoryAction>( _t( "Jaw xf" ), historyActions );

    // Last control, as in Segmentation; the short form goes without hints of keys
    if ( isFullInterface_() )
        drawInfoPanel_( ImGui::GetCurrentContext() );

    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
        drawAiServiceDevUi_();
}

void ArticulationPlugin::drawInfoPanelContent_( ImGuiContext* ) const
{
    // Compass on jaws has no dialog of its own here
    ExperimentalCompassPlugin::drawJawHints();
}

void ArticulationPlugin::startAiArticulation_()
{
    static auto onError = []( const std::string& msg )
    {
        HelpersUI::ImGuiShowModalDialog( {
            .dialogType = HelpersUI::ModalDialogType::Error,
            .name = s_tr( "AI Articulation" ),
            .texts = { msg },
        } );
    };

    auto progressHolder = startProgressHolding_();
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Articulation" ),
        [this, progressHolder, webJobsParams = makeWebJobsParams_(),
         workflowParams = makeWorkflowArticulationParams_()]()
        {
            MR::ProgressBar::nextTask( _tr( "Articulation" ) );

            // the dev menu may pick another service or model, so the parameters are this dialog's; the rest of
            // the request is what any caller on this case would ask for
            auto request = Workflow::Articulation::makeRequest( DataModel::Case::instance(), true );
            request.webJobsParams = webJobsParams;
            request.workflowParams = workflowParams;
            // An unattended run reads the axes of the pair off one jaw and deduces the other, so it has
            // nothing to vouch for; the legacy service cannot go without them and is left as it was
            const bool legacyService =
                request.webJobsParams.articulationApi != WebServices::ArticulationApiType::workflowJobs;
            request.useGlobalOcclusalDirection = legacyService || !isFastForwardInProgress();
            Logs::info(
                "AI Articulation: occlusal axes of the pair are {} the service",
                request.useGlobalOcclusalDirection ? "passed to" : "withheld from" );

            const auto result = Workflow::Articulation::runAiArticulation(
                activeJawPair_, request, []( const std::string& stage )
                { MR::ProgressBar::forceSetTaskName( s_tr( stage ) ); }, MR::ProgressBar::callBackSetProgress );

            if ( !result.error.empty() )
                Logs::error( "AI Articulation error: {}", result.error );
            MR::ProgressBar::finish();

            return [result, progressHolder, this]()
            {
                aiServiceDev_.lastDebugArtifactsFolder = result.debugArtifactsFolder;

                if ( result.canceled )
                {
                    cancelProgress_();
                    onError( s_tr( MR::stringOperationCanceled() ) );
                    return;
                }

                if ( !result.error.empty() )
                {
                    failProgress_( result.error );
                    onError( s_tr( result.error ) );
                    return;
                }

                if ( !result.upperJawWorldMotion )
                    return;

                std::vector<std::shared_ptr<MR::HistoryAction>> historyActions;
                Workflow::Articulation::applyAiArticulation(
                    activeJawPair_, *result.upperJawWorldMotion, &historyActions );
                if ( !historyActions.empty() )
                    MR::AppendHistory<MR::CombinedHistoryAction>( _t( "AI Articulation" ), historyActions );
            };
        },
        1 );
}

WebServices::WebJobsParams ArticulationPlugin::makeWebJobsParams_() const
{
    auto params = WebServices::getWebJobsParams();
    if ( !aiServiceDev_.initialized )
        return params;
    params.articulationApi = aiServiceDev_.serviceIdx == 1 ? WebServices::ArticulationApiType::workflowJobs
                                                           : WebServices::ArticulationApiType::jobs;
    return params;
}

WebServices::WorkflowArticulationParams ArticulationPlugin::makeWorkflowArticulationParams_() const
{
    auto params = WebServices::getWorkflowArticulationParams();
    if ( !aiServiceDev_.initialized )
        return params;
    params.articulationModelId = aiServiceDev_.articulationModelId;
    params.occlusalModelId = aiServiceDev_.occlusalModelId;
    params.postprocess = aiServiceDev_.postprocess;
    params.downloadDebugArtifacts = aiServiceDev_.downloadDebugArtifacts;
    return params;
}

void ArticulationPlugin::loadWorkflowModels_()
{
    aiServiceDev_.modelsLoading = true;
    aiServiceDev_.modelsStatus.clear();
    aiTaskExecutor_.run(
        [this]()
        {
            auto res = WebServices::ArticulationApiWorkflow::listModels();
            MR::CommandLoop::appendCommand(
                [this, res]()
                {
                    auto& dev = aiServiceDev_;
                    if ( res )
                    {
                        dev.models = res.value();
                        dev.modelsStatus = fmt::format( "{} models available", dev.models.size() );

                        auto validateModel = [&dev]( const std::string& id, const std::string& type )
                        {
                            if ( id.empty() )
                                return;
                            const bool found = std::any_of(
                                dev.models.begin(), dev.models.end(),
                                [&]( const WebServices::ArticulationApiWorkflow::ModelInfo& m )
                                { return m.id == id && m.type == type; } );
                            if ( !found )
                                Logs::error(
                                    "Articulation model '{}' (type '{}') is not available in the workflow service", id,
                                    type );
                        };
                        validateModel( dev.articulationModelId, "articulation" );
                        validateModel( dev.occlusalModelId, "occlusal" );
                    }
                    else
                    {
                        dev.modelsStatus = res.error();
                        Logs::error( "Failed to list articulation models: {}", res.error() );
                    }
                    dev.modelsLoading = false;
                } );
        } );
}

void ArticulationPlugin::drawAiServiceDevUi_()
{
    auto& dev = aiServiceDev_;

    MR::UI::separator();
    static const std::vector<std::string> serviceNames = { "jobs (legacy)", "workflowJobs (new)" };
    SI::UI::combo( _tr( "AI articulation service" ), &dev.serviceIdx, serviceNames );
    if ( dev.serviceIdx != 1 )
        return;

    if ( dev.models.empty() && !dev.modelsLoading && dev.modelsStatus.empty() )
        loadWorkflowModels_();

    SI::UI::checkbox( _tr( "Post-process (settle the teeth after the network)" ), &dev.postprocess );

    SI::UI::checkbox( _tr( "Download debug artifacts (report, pair.png)" ), &dev.downloadDebugArtifacts );

    if ( dev.downloadDebugArtifacts && !dev.lastDebugArtifactsFolder.empty() )
    {
        std::error_code ec;
        if ( std::filesystem::exists( dev.lastDebugArtifactsFolder, ec ) )
        {
            const std::string openLabel = s_tr( "Open debug artifacts folder" ) + "##ArticulationPlugin";
            const std::string openTooltip = PathUtils::pathToString( dev.lastDebugArtifactsFolder );
            if ( SI::UI::button( SI::UI::ButtonType::Standard, openLabel.c_str(), {}, openTooltip.c_str() ) )
                Platform::openFolderInFileExplorer( dev.lastDebugArtifactsFolder );
        }
    }

    {
        const std::string loadLabel = s_tr( "Reload models" ) + "##ArticulationPlugin";
        const std::string loadTooltip = s_tr( "Fetch the available model list from the articulation service." );
        const std::string loadDisableReason = s_tr( "Loading models..." );
        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, loadLabel.c_str(), {}, loadTooltip.c_str(),
                 dev.modelsLoading ? loadDisableReason.c_str() : nullptr ) )
        {
            loadWorkflowModels_();
        }
        if ( !dev.modelsStatus.empty() )
            MR::UI::transparentTextWrapped( "%s", dev.modelsStatus.c_str() );
    }

    auto drawModelCombo = [&dev]( const char* label, const std::string& modelType, std::string& selectedId )
    {
        std::vector<std::string> names = { "<service default>" };
        std::vector<std::string> ids = { std::string{} };
        int idx = 0;
        for ( const auto& model : dev.models )
        {
            if ( model.type != modelType )
                continue;
            names.push_back(
                fmt::format(
                    "{}{}{}", model.id, model.isDefault ? " (default)" : "",
                    model.deprecated ? " (deprecated)" : "" ) );
            ids.push_back( model.id );
            if ( model.id == selectedId )
                idx = int( ids.size() ) - 1;
        }
        if ( !selectedId.empty() && idx == 0 )
        {
            names.push_back( fmt::format( "{} (not in the list)", selectedId ) );
            ids.push_back( selectedId );
            idx = int( ids.size() ) - 1;
        }
        if ( SI::UI::combo( label, &idx, names ) )
            selectedId = ids[idx];
    };
    drawModelCombo( _tr( "Articulation model" ), "articulation", dev.articulationModelId );
    drawModelCombo( _tr( "Occlusal model" ), "occlusal", dev.occlusalModelId );
}

void ArticulationPlugin::updateJawArticulation_(
    const JawType jawType, const MR::AffineXf3f& appliedXf,
    std::vector<std::shared_ptr<MR::HistoryAction>>* historyActions )
{
    if ( const auto jaw = DataModel::getJaw( activeJawPair_, jawType ) )
    {
        const MR::AffineXf3f articulationModified = appliedXf * jaw->worldXf();

        if ( historyActions )
            Workflow::Articulation::pushJawXfActions( *historyActions, jaw );

        jaw->setWorldXf( articulationModified );
        DataModel::setArticulation( activeJawPair_, jawType );
    }
}

void ArticulationPlugin::initializeDownshiftedValues_()
{
    const float oneStepAngle = 180.f * upperControls_.angleMagnitude * upperControls_.rotationUiToXf / MR::PI_F;
    downshiftRotationCoefficient_ = style()->downshiftedRotation / oneStepAngle;

    const float oneStepMovement = upperControls_.displacementMagnitude * upperControls_.translationUiToXf;
    downshiftMovementCoefficient_ = style()->downshiftedMovement / oneStepMovement;
}

void ArticulationPlugin::viewportOnEnable_()
{
    if ( activeJawPair_->getCaseType() == Utils::CaseType::Veneer )
        return;

    const auto plugin4view = std::dynamic_pointer_cast<MR::SetViewportConfigPresetMenuItem>(
        MR::RibbonSchemaHolder::schema().items["Quad Viewports"].item );
    plugin4view->action();
}

void ArticulationPlugin::setupMRS_()
{
    compassPlugin_ = ExperimentalCompassPlugin::instance();
    if ( !compassPlugin_ )
        return;

    static const auto getOppositeJaw = []( std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
    {
        return DataModel::getJaw( jawPair, jawType == JawType::Upper ? JawType::Lower : JawType::Upper );
    };

    ExperimentalCompassPlugin::SetupObject object;
    // we want to transform all jaw-related objects
    object.pick = [this]( const std::shared_ptr<MR::Object>& obj )
    {
        if ( !transformedJaw_ )
            return false;

        if ( std::dynamic_pointer_cast<DataModel::DentalMeshObject>( obj ) ||
             std::dynamic_pointer_cast<DataModel::Jaw>( obj ) )
        {
            return true;
        }
        return false;
    };
    object.getRealPickedObject = [this]( const std::shared_ptr<MR::VisualObject>& obj ) -> std::shared_ptr<MR::Object>
    {
        if ( !transformedJaw_ )
            return std::shared_ptr<MR::Object>{};

        return DataModel::getJawFromChild( obj );
    };
    object.setupCompassCallback = [this]( std::shared_ptr<MR::Object> obj, MR::Box3f& box, MR::AffineXf3f& controlsXf )
    {
        if ( !transformedJaw_ )
            return;

        if ( const auto jaw = std::dynamic_pointer_cast<DataModel::Jaw>( obj ) )
        {
            const bool bothJaws = *transformedJaw_ == JawType::Unknown;
            std::shared_ptr<DataModel::JawScan> jawScan;
            if ( bothJaws )
            {
                // always the same scan
                jawScan = DataModel::getJawScan( activeJawPair_, JawType::Lower );
                if ( !jawScan )
                    jawScan = DataModel::getJawScan( activeJawPair_, JawType::Upper );
                if ( jawScan )
                {
                    box = jawScan->getBoundingBox();
                }
            }
            else
            {
                jawScan = jaw->find<DataModel::JawScan>();
                if ( jawScan )
                {
                    box = jawScan->getWorldBox();
                }
                // the picked jaw becomes the active one, for the whole application
                if ( *transformedJaw_ != jaw->getJawType() )
                {
                    setTransformedJaw_( jaw->getJawType() );
                    ActiveJaw::set( jaw->getJawType() );
                }
            }
            if ( jawScan )
            {
                mrsControlsCenter_ = jaw->worldXf().inverse()( box.center() );

                // compass controls always equal to global directions
                controlsXf = XfUtils::worldToBasis(
                    -DataModel::getGlobalFacialDirection(), DataModel::getGlobalOcclusalDirection(),
                    bothJaws ? MR::Vector3f{} : jaw->worldXf()( mrsControlsCenter_ ) );

                MR::Vector3f size = box.size() * 0.75f;
                box.min = MR::Vector3f{} - size / 2.f;
                box.max = box.min + size;
            }
        }
    };
    object.setupCompassScalingAllowedCallback = []( std::shared_ptr<MR::Object> obj )
    {
        const auto dental = std::dynamic_pointer_cast<DataModel::DentalMeshObject>( obj );
        return dental && dental->allowsScalingXf();
    };
    object.historyEnabled = false;
    registeredCompassObject_ = compassPlugin_->registerObject( object );

    compassConnection_ = compassPlugin_->signal.connect(
        [this]( const CompassEvent& event )
        {
            if ( !transformedJaw_ )
                return;

            const auto data = (const CompassEventData*)event.data();
            if ( !data || !data->picked || data->picked.key != registeredCompassObject_ )
                return;

            const auto jaw = std::dynamic_pointer_cast<DataModel::Jaw>( data->picked.obj );
            if ( !jaw )
                return;

            if ( event.type() == CompassEvent::Type::StartModify )
            {
                moveObjectAction_.reset();

                std::vector<std::shared_ptr<MR::HistoryAction>> historyActions;
                Workflow::Articulation::pushJawXfActions( historyActions, jaw );

                std::shared_ptr<DataModel::Jaw> oppositeJaw;
                if ( *transformedJaw_ == JawType::Unknown )
                    oppositeJaw = getOppositeJaw( activeJawPair_, jaw->getJawType() );
                if ( oppositeJaw )
                    Workflow::Articulation::pushJawXfActions( historyActions, oppositeJaw );

                moveObjectAction_ =
                    std::make_shared<MR::CombinedHistoryAction>( oppositeJaw ? "Jaws xf" : "Jaw xf", historyActions );
            }
            else if ( event.type() == CompassEvent::Type::ProcessModify )
            {
                if ( moveObjectAction_ )
                {
                    MR::AppendHistory( moveObjectAction_ );
                    moveObjectAction_.reset();
                }
                DataModel::setArticulation( activeJawPair_, jaw->getJawType() );

                const bool bothJaws = *transformedJaw_ == JawType::Unknown;
                if ( bothJaws )
                {
                    if ( const auto oppositeJaw = getOppositeJaw( activeJawPair_, jaw->getJawType() ) )
                    {
                        const auto dataProcess = (const CompassEventProcessModifyData*)event.data();
                        oppositeJaw->setWorldXf( dataProcess->addXf * oppositeJaw->worldXf() );
                        DataModel::setArticulation( activeJawPair_, oppositeJaw->getJawType() );
                    }
                }
            }
            else if ( event.type() == CompassEvent::Type::EndModify )
            {
                const bool bothJaws = *transformedJaw_ == JawType::Unknown;

                // recalibrate the compass by setting the compass controls to match global directions
                const auto controlsXf = XfUtils::worldToBasis(
                    -DataModel::getGlobalFacialDirection(), DataModel::getGlobalOcclusalDirection(),
                    bothJaws ? MR::Vector3f{} : jaw->worldXf()( mrsControlsCenter_ ) );

                compassPlugin_->setControlsXf( controlsXf );
            }
        } );

    PluginsManager::activatePlugin( compassPlugin_ );
}

void ArticulationPlugin::resetMRS_()
{
    if ( !compassPlugin_ )
        return;

    compassConnection_.disconnect();
    compassPlugin_->unregisterObject( registeredCompassObject_ );
    if ( !compassPlugin_->isAvailable() )
        compassPlugin_->enable( false );
}

bool ArticulationPlugin::onSmilePluginEnable_()
{
    // Virtual bite makes no sense if articulation is supposed to be changed
    VirtualBiteController::instance().clearVirtualBite();

    if ( const auto appStatePlugin = AppStatePlugin::instance() )
    {
        // stopMonitoringChangesTeethXf monitors any changes in WORLD xf. So we react on both teeth (parents of jaw) and
        // jaw itself change XF changes signals. In articulation we need jaw xf changes only.
        appStatePlugin->stopMonitoringChangesTeethXf();
    }

    initializeDownshiftedValues_();

    const auto& webJobsParams = WebServices::getWebJobsParams();
    const auto& workflowParams = WebServices::getWorkflowArticulationParams();
    aiServiceDev_.serviceIdx = webJobsParams.articulationApi == WebServices::ArticulationApiType::workflowJobs ? 1 : 0;
    aiServiceDev_.postprocess = workflowParams.postprocess;
    aiServiceDev_.downloadDebugArtifacts = workflowParams.downloadDebugArtifacts;
    aiServiceDev_.lastDebugArtifactsFolder.clear();
    aiServiceDev_.articulationModelId = workflowParams.articulationModelId;
    aiServiceDev_.occlusalModelId = workflowParams.occlusalModelId;
    aiServiceDev_.initialized = true;

    if ( webJobsParams.articulationApi == WebServices::ArticulationApiType::workflowJobs &&
         aiServiceDev_.models.empty() && !aiServiceDev_.modelsLoading )
    {
        loadWorkflowModels_();
    }

    assert( DataModel::hasJawPairs() );
    activeJawPair_ = DataModel::getActiveJawPair();
    assert( activeJawPair_.operator bool() );
    std::shared_ptr<DataModel::Jaw> upperJaw = DataModel::getJaw( activeJawPair_, JawType::Upper );
    std::shared_ptr<DataModel::Jaw> lowerJaw = DataModel::getJaw( activeJawPair_, JawType::Lower );
    assert( upperJaw.operator bool() );
    assert( lowerJaw.operator bool() );

    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        // set transform without jaw transform from stage (if it exists)
        if ( const auto jaw = DataModel::getJaw( activeJawPair_, jawType ) )
        {
            jaw->setXf( jaw->getArticulation() );
        }
    }
    // Starts on one jaw even when both are chosen, the lower one moving against the upper; both stay a click away
    if ( ActiveJaw::get() == ActiveJaw::Choice::Both )
        ActiveJaw::set( DataModel::getJaw( activeJawPair_, JawType::Lower ) ? JawType::Lower : JawType::Upper );
    setTransformedJaw_( ActiveJaw::jaw() );

    PluginsManager::activatePlugin( OcclusogramCommonPlugin::instance() );
    PluginsManager::activatePlugin( MidPlanePlugin::instance() );

    setupMRS_();

    // While dialog is open Fast Forward (and Next, if allowed) runs AI through it: progress bar, error on screen
    if ( const auto step = sArticulationStep() )
        step->setStartWork( [this]() { startAiArticulation_(); } );

    return true;
}

void ArticulationPlugin::connectDataOnEnable_()
{
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::JawXfChanged )
            {
                if ( const auto eventDataJawXf = reinterpret_cast<EventDataJawXfChanged*>( event.data() ) )
                {
                    if ( auto jaw = DataModel::getJaw( activeJawPair_, eventDataJawXf->jawType ) )
                    {
                        DataModel::setArticulation( activeJawPair_, jaw->getJawType() );
                    }
                }
            }

            // A choice made elsewhere - the button, a tool - and not the one it has just made itself
            if ( event.type() == Event::Type::JawTypeSelected )
            {
                const auto eventData = reinterpret_cast<EventDataJawTypeSelected*>( event.data() );
                if ( transformedJaw_ != eventData->jawType )
                {
                    setTransformedJaw_( eventData->jawType );
                    resetCompassJawPick_();
                }
            }
        },
        boost::signals2::at_front ); // datamodel update signal must processed first, due to occlusions distance
                                     // calculation based on Articulation measurements, nor xf.
}

void ArticulationPlugin::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
}

bool ArticulationPlugin::shouldRunModalDialog_()
{
    // what the checkers of the plugin have to say comes first, and it asks the same way
    if ( PluginParent::shouldRunModalDialog_() )
        return true;

    // a run has nobody to ask, and nothing to ask about once the jaws have been articulated
    if ( isFastForwardInProgress() || DataModel::isArticulated( activeJawPair_ ) )
        return false;

    modalDialogData_ = {
        .dialogType = HelpersUI::ModalDialogType::YesNo,
        .name = HelpersUI::getPluginRibbonName( this ) + s_tr( " Warning!" ),
        .texts =
            { s_tr( "The jaws have not been articulated." ),
              s_tr( "Leave them where they stand and count the step as done, or stay and set them?" ) },
        .okYesCallback = [this]() { DataModel::setArticulation( activeJawPair_, JawType::Upper ); },
        .yesButtonName = s_tr( "Leave anyway" ),
        .noButtonName = s_tr( "Stay" ),
    };
    return true;
}

void ArticulationPlugin::visibilityOnEnable_()
{
    SmileBasePlugin::visibilityOnEnable_();
    // Bite is found on scans, so until there are teeth it shows scans alone, not crowns cut out of them
    if ( !DataModel::checkTeethExists( activeJawPair_ ) )
    {
        Visibility::setCrownsTreesVisible( false, activeJawPair_ );
        Visibility::setJawScansVisible( true, activeJawPair_ );
    }
}

bool ArticulationPlugin::onSmilePluginDisable_()
{
    if ( const auto step = sArticulationStep() )
        step->setStartWork( {} );

    moveObjectAction_.reset();
    upperControls_.reset();
    lowerControls_.reset();

    // save articulation transform to mesh if case is not segmented
    bool writeTransformIntoMesh = DataModel::checkScansNotSegmented( activeJawPair_ ).has_value();

    // P.S. do we really need to save transform to scan when case already segmented ???
    if ( !writeTransformIntoMesh &&
         ( activeJawPair_->getCaseType() == Utils::CaseType::Veneer &&
           MLHelpers::getConfig<
               bool, "technical.ArticulationPlugin.DialogStyle.writeTransformIntoMeshForVeneerCase">() ) )
        writeTransformIntoMesh = true;

    // save articulation transform to mesh
    if ( writeTransformIntoMesh )
    {
        Workflow::Articulation::bakeArticulationIntoScan( activeJawPair_, JawType::Unknown );
    }

    if ( const auto plugin = OcclusogramCommonPlugin::instance() )
        plugin->enable( false );

    // hide mid plane
    if ( const auto midPlanePlugin = MidPlanePlugin::instance() )
        midPlanePlugin->enable( false );

    resetMRS_();

    if ( const auto appStatePlugin = AppStatePlugin::instance() )
    {
        // stopMonitoringChangesTeethXf monitors any changes in WORLD xf. So we react on both teeth (parents of jaw) and
        // jaw itself change XF changes signals. In articulation we need jaw xf changes only.
        appStatePlugin->startMonitoringChangesTeethXf();
    }

    // Last of all: everything above still works on the case this dialog was opened for
    activeJawPair_ = nullptr;

    return true;
}

Workflow::IWorkflowState::Work ArticulationPlugin::hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    // Open dialog leaves AI to its button and Fast Forward; Next runs it only when config allows and right is granted,
    // otherwise moves on, asking first
    if ( isActive() && !isFastForwardInProgress() &&
         ( !MLHelpers::getConfig<bool, "technical.ArticulationPlugin.runAiArticulationByNext">() ||
           !permissionDisabledReason().empty() ) )
        return {};

    // The questions belong to the step; the dialog only passes them on, and so does the plugin layer that
    // still asks a plugin about work
    const auto step = sArticulationStep();
    return step && isAvailable() ? step->hasWork( jawPair ) : Workflow::IWorkflowState::Work{};
}

bool ArticulationPlugin::onKeyDown_( int key, int )
{
    if ( key == GLFW_KEY_B )
    {
        downshiftModeOff_ = !downshiftModeOff_;
        return true;
    }
    return false;
}

void ArticulationPlugin::preSetupView_()
{
    if ( viewer->viewport_list.size() != 4 )
        return;

    auto setViewportCameraDirection = []( MR::Viewport& vp, const auto& viewDir )
    {
        vp.cameraLookAlong( viewDir.dir, viewDir.up );
    };

    setViewportCameraDirection( viewer->viewport_list[0], CameraUtils::CameraDirection::getRightView() );
    setViewportCameraDirection( viewer->viewport_list[2], CameraUtils::CameraDirection::getTopView() );
    setViewportCameraDirection( viewer->viewport_list[3], CameraUtils::CameraDirection::getBottomView() );
}

std::shared_ptr<ArticulationDialogStyle> ArticulationPlugin::style() const
{
    return std::dynamic_pointer_cast<ArticulationDialogStyle>( style_ );
}

MR_REGISTER_RIBBON_ITEM( ArticulationPlugin )
