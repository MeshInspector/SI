#include "MatchTeethPlugin.h"

#include "AnatomicalBasisShowerPlugin.h"
#include "CompassPlugin.h"
#include "CutRootsByGingivaPlugin.h"
#include "DebugImGuiReflection.h"
#include "LibrarySelector.h"
#include "MoveObjectByCursorPlugin.h"
#include "ToothDirectionsGraphics.h"

#include "SmileInspectorCommonPlugins/AppStatePlugin.h"
#include "SmileInspectorCommonPlugins/DeveloperModePlugin.h"
#include "SmileInspectorCommonPlugins/ExperimentalMRS/ExperimentalCompassPlugin.h"
#include "SmileInspectorCommonPlugins/GingivaDeformPlugins.h"
#include "SmileInspectorCommonPlugins/IPLabelsPlugin.h"
#include "SmileInspectorCommonPlugins/OcclusogramCommonPlugin.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/RibbonUtils.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/TeethContactsTacker.h"
#include "SmileInspectorCommonPlugins/ToothAxes.h"
#include "SmileInspectorCommonPlugins/UIShowModal.h"
#include "SmileInspectorCommonPlugins/UIStyleGuards.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"
#include "SmileInspectorCommonPlugins/VisibilityWidget.h"

#include "SmileInspectorBasicUtils/ColorTeeth.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "DataModel/Arch.h"
#include "DataModel/CaseObjects.h"
#include "DataModel/FakeGingiva.h"
#include "DataModel/TeethTransforms.h"

#include "Geometry/FixSelfIntersections.h"
#include "Geometry/MeshGeometryUtils.h"
#include "Geometry/ObjectsNonSolidTransformation.h"

#include "Utils/GeneralMacros.h"

#include "MRMesh/MRChangeMeshAction.h"
#include "MRMesh/MRChangeXfAction.h"
#include "MRMesh/MRDirMax.h"
#include "MRMesh/MREdgePaths.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRFillHoleNicely.h"
#include "MRMesh/MRLaplacian.h"
#include "MRMesh/MRMatrix3Decompose.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRMeshIntersect.h"
#include "MRMesh/MRMeshRelax.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRingIterator.h"
#include "MRViewer/ImGuiMenu.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonButtonDrawer.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonSchema.h"

#include <tbb/blocked_range.h>
#include <tbb/parallel_for.h>
#include <tbb/parallel_for_each.h>

#include <atomic>
#include <filesystem>

// #pragma optimize( "", off )

struct MatchTeethDialogStyle : public BaseDialogStyle
{
    float buttonWidth1InLine() const { return ImGuiHelpers::calcItemWidth( 1 ); } // no need in scale
    float buttonWidth2InLine() const { return ImGuiHelpers::calcItemWidth( 2 ); } // no need in scale
    float buttonHeight() const { return scaleScreenPoint( buttonHeightUnscaled ); }

    MatchTeethDialogStyle()
    {
        buttonHeightUnscaled =
            MLHelpers::getConfig<float, "technical.Plugins.Matching.DialogStyle.buttonHeightUnscaled">();
        infoTooltipText_ = _t(
            "<b>What:</b><br><tab>Match crowns to library teeth.<br><b>How:</b><br>"
            "<tab>1. Select a tooth library.<br>"
            "<tab>2. Click <b>Match Teeth</b> to align segmented crowns with library models.<br>"
            "<tab>3. Use <b>Fix Intersection</b> to automatically correct interproximal (IP) contacts.<br>"
            "<tab>4. Use <b>Fit</b> to fine-tune or <b>Reset</b> to start over.<br>"
            "<tab>5. Use <b>Sculpting Tools</b> to manually adjust contact surfaces if needed.<br>"
            "<tab>6. Edit <b>tooth orientation baselines. </b><br> Facial-lingual and vertical axes can be reviewed "
            "or adjusted with the <b>Dental Object Control</b> tool to ensure accurate <b>Smart Presets</b> in "
            "<b>Final Position.</b><br>" );
    }
protected:
    float buttonHeightUnscaled = 0.f;
};

namespace
{

constexpr char cMatchTeethIcon[] = "match_teeth.svg";
constexpr char cFixIntersectionsIcon[] = "fix_intersections.svg";
constexpr char cFixSelfIntersectionsIcon[] = "fix_self_intersections.svg";
constexpr char cFitIcon[] = "fit.svg";
constexpr char cCreateArchFormIcon[] = "create_arch_form.svg";
constexpr char cPhotoCameraIcon[] = "photo_camera.svg";
// unscaled side of icon on button
constexpr float cButtonIconSizeUnscaled = 16.f;
} // namespace

namespace
{
MatchTeethPlugin* sInstance{ nullptr };

#if 0

MR::AffineXf3f alignmentJawPair( DataModel::JawPair* fromJp, DataModel::JawPair* toJp )
{
    MR::Matrix3f from;
    from.y = *fromJp->getGlobalFacialDirection();
    from.z = *fromJp->getGlobalOcclusalDirection();
    from.x = MR::cross( from.z, from.y );

    MR::Matrix3f to;
    to.y = *toJp->getGlobalFacialDirection();
    to.z = *toJp->getGlobalOcclusalDirection();
    to.x = MR::cross( to.z, to.y );

    MR::AffineXf3f xf;
    xf.A = to * from.inverse();

    return xf;
}

#endif

} // namespace

MatchTeethPlugin::MatchTeethPlugin()
  : PluginParent( "Matching", WorkflowType::MatchTeeth, MR::StatePluginTabs::Other, "workflow_match_teeth" )
{
    sInstance = this;
}

MatchTeethPlugin::~MatchTeethPlugin()
{
    sInstance = nullptr;
}

MatchTeethPlugin* MatchTeethPlugin::instance()
{
    return sInstance;
}

std::string MatchTeethPlugin::disableReason_() const
{
    if ( const auto checkDefaultTeethLibraryAvailable =
             Libraries::checkDefaultTeethLibraryAvailable( DataModel::getActiveCaseType() );
         !checkDefaultTeethLibraryAvailable )
        return checkDefaultTeethLibraryAvailable.error();

    return {};
}

void MatchTeethPlugin::switchToInitialStage_()
{
    auto& stageController = DataModel::StageController::instance();
    if ( !stageController.isInitialActive() )
        (void)stageController.switchTo( stageController.getInitial() );
}

bool MatchTeethPlugin::onSmilePluginEnable_()
{
    availableLibrariesForCurrentCase_ =
        Libraries::LibrariesTeeth::instance().getAvailableLibrariesForCaseType( DataModel::getActiveCaseType() );

    jawPair_ = DataModel::getActiveJawPair();
    matcher_ = Matching::TeethMatcher(
        jawPair_, MLHelpers::getConfig<MatchingToolMethodsParams, "technical.Plugins.Matching.MethodsParams">() );

    // every tooth is shown while the dialog is open; the true statuses come back as it closes
    teethStatusesBackup_ =
        std::make_shared<SI::HistoryActions::TeethStatusChanged>( DataModel::getTeethIds( jawPair_ ) );
    for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jawPair_ ) )
    {
        DataModel::setToothStatus( tooth, ToothChartStatus::Exist );
        Visibility::setToothVisible( true, jawPair_, tooth->getToothID() );
    }

    static std::vector<MR::RibbonMenuItem*> pluginsForDisableInMulithreadsTasks = {
        OcclusogramCommonPlugin::instance(), IPLabelsPlugin::instance(), ExperimentalCompassPlugin::instance() };

    callbackActionBefore_ = [this]()
    {
        // save plugins enabled before actions and disable them
        enabledPlugins_.clear();
        for ( const auto plugin : pluginsForDisableInMulithreadsTasks )
        {
            if ( plugin && plugin->isActive() )
            {
                plugin->action();
                enabledPlugins_.push_back( plugin );
            }
        }

        if ( const auto appStatePlugin = AppStatePlugin::instance() )
        {
            appStatePlugin->stopMonitoringChanges();
        }
        enableGingiva_( false, false );
    };

    // restore plugins enabled before actions and try enable them
    callbackActionAfter_ = [this]()
    {
        for ( const auto plugin : enabledPlugins_ )
        {
            if ( plugin )
            {
                PluginsManager::activatePlugin( plugin );
            }
        }
        enabledPlugins_.clear();
        enableGingiva_( true, false );

        if ( const auto appStatePlugin = AppStatePlugin::instance() )
        {
            appStatePlugin->startMonitoringChanges();
        }
    };

    if ( !jawPair_ )
    {
        Logs::warn( "Unable to find active JawPair" );
        return false;
    }

    std::optional<JawType> jawType;
    if ( !DataModel::hasTeeth( jawPair_ ) )
        jawType = JawType::Unknown;
    else if ( !DataModel::hasTeeth( jawPair_, JawType::Upper ) )
        jawType = JawType::Upper;
    else if ( !DataModel::hasTeeth( jawPair_, JawType::Lower ) )
        jawType = JawType::Lower;

    updateSelectedLibrary_();

    if ( jawType )
    {
        matcher_.loadTeethFromLibrary( *jawType, getStoreLibrary_() );
        constexpr bool drawNotification = false;
        constexpr bool isParallel = true;
        bool needAutorun = true;

        const auto tids = DataModel::getTeethIds( jawPair_, *jawType );
        for ( auto tid : tids )
        {
            auto tooth = DataModel::getTooth( jawPair_, tid );
            if ( tooth && tooth->isMatchedToLibraryTooth() )
            {
                needAutorun = false;
                break;
            }
        }
        if ( needAutorun )
            processAction( Matching::Action::occlusalBoundingBoxFaceMatch, isParallel, drawNotification, *jawType );
    }

    // reset IP contacts fix attempt
    fixIntersectionAttempt_ = false;

    switchToInitialStage_();
    DataModel::StageController::instance().setBlocked( true );

    if ( jawType )
    {
        matchAndFixIntersection_();
    }
    setupMRS_();

    return true;
}

bool MatchTeethPlugin::onSmilePluginDisable_()
{
    resetMRS_();

    // the choice of the checkbox here lasts while this dialog does
    if ( const auto ipPlugin = IPLabelsPlugin::instance() )
        ipPlugin->setShownOverride( std::nullopt );

    if ( !trueStatusesSet_ )
        teethStatusesBackup_->action( MR::HistoryAction::Type::Undo );
    teethStatusesBackup_.reset();
    trueStatusesSet_ = false;

    for ( const std::shared_ptr<DataModel::Crown>& crown : DataModel::getCrowns( jawPair_ ) )
        Visibility::setCrownVisible( true, jawPair_, crown->getToothID() );

    Coloring::setTeethColorDefault( jawPair_ );
    AppState::setupTeethVisibilityDefault( jawPair_ );

    DataModel::StageController::instance().setBlocked( false );
    (void)DataModel::StageController::instance().switchTo( DataModel::StageController::instance().getInitial() );

    // Disable IP contacts
    enableIPContacts_( false );
    enagleTeethBasisEditPlugins_( false );

    // generate gingiva
    enableGingiva_( true );

    // Create Arch Form
    createArchForm();

    jawPair_ = nullptr;
    // it holds the pair and the library: a closed case must not stay in memory
    matcher_ = {};
    selectedTid_ = ToothID();
    shownBeforeIsolation_.reset();

    // Reset library stored in plugin
    library_.reset();

    return true;
}

void MatchTeethPlugin::visibilityOnEnable_()
{
    setupVisibility_();
}

void MatchTeethPlugin::visibilityOnDisable_()
{
    PluginParent::visibilityOnDisable_();
}

void MatchTeethPlugin::selectionOnEnable_()
{
    SmileBasePlugin::selectionOnEnable_();
    colorizeObjectsCrown_( true );
}

void MatchTeethPlugin::drawDialogContent_( ImGuiContext* )
{
    if ( !isFullInterface_() )
    {
        drawSimpleContent_();
        return;
    }

    const std::string simpleTab = s_tr( "Simple" );
    const std::string advancedTab = s_tr( "Advanced" );
    const std::string ipFixTab = s_tr( "IP Fix" ); // short: three captions share width of dialog
    if ( !SI::UI::beginTabBar( "##MatchTeethTabs", { simpleTab, advancedTab, ipFixTab } ) )
        return;

    if ( SI::UI::beginTabItem( simpleTab.c_str() ) )
    {
        drawSimpleContent_();
        SI::UI::endTabItem();
    }
    if ( SI::UI::beginTabItem( advancedTab.c_str() ) )
    {
        drawAdvancedContent_();
        SI::UI::endTabItem();
    }
    if ( SI::UI::beginTabItem( ipFixTab.c_str() ) )
    {
        drawFixIntersectionTable_();
        SI::UI::endTabItem();
    }

    SI::UI::endTabBar();
}

void MatchTeethPlugin::drawSimpleContent_()
{
    drawActiveJawHeader_();

    if ( HelpersUI::drawLibrarySelector( library_.requestedIndex, availableLibrariesForCurrentCase_ ) )
    {
        addHistoryCheckPoint_( _t( "Reload library" ) );
        updateSelectedLibrary_();

        constexpr bool isParallel = false; // reset must only made parallel, due to add objects in scene.
        processAction( Matching::Action::resetTooth, isParallel );
    }

    const float iconSide = scaleScreenPoint( cButtonIconSizeUnscaled );
    const auto matchTeethLabel = s_tr( "Match Teeth" ) + "##MatchTeethPlugin";
    if ( SI::UI::buttonIconicSvg(
             SI::UI::ButtonType::Option, cMatchTeethIcon, { iconSide, iconSide }, matchTeethLabel.c_str(),
             { style()->buttonWidth1InLine(), style()->buttonHeight() },
             _tr( "Align each segmented tooth to its corresponding library crown." ) ) )
    {
        matchTeeth();
    }

    drawResetButton_();
}

void MatchTeethPlugin::drawResetButton_()
{
    // at left, as wide as its caption
    const auto resetLabel = s_tr( "Reset" ) + "##MatchTeethPlugin";
    const float resetWidth =
        ImGuiHelpers::calcButtonWidth( resetLabel, 0.f, SI::UI::getStyleButton( SI::UI::ButtonType::Destructive ) );
    if ( SI::UI::button(
             SI::UI::ButtonType::Destructive, resetLabel.c_str(), { resetWidth, style()->buttonHeight() },
             _tr( "Clear current crown-library matching and transformations." ) ) )
    {
        addHistoryCheckPoint_( _t( "Reset" ) );
        constexpr bool isParallel = false; // reset must only made parallel, due to add objects in scene.
        processAction( Matching::Action::resetTooth, isParallel );
    }
}

void MatchTeethPlugin::drawInfoPanelContent_( ImGuiContext* ) const
{
    // Wrapped: translation is longer than line of design
    ImGui::TextWrapped( "%s", ( s_tr( "For manual setup Tooth Orientation Baselines" ) + ":" ).c_str() );

    if ( !ImGui::BeginTable( "Info table###MatchTeethPlugin", 2 ) )
        return;

    // Icons of panel in its own colour, hints in smaller font
    const auto drawIcon = []( const std::string& iconFile )
    {
        SI::UI::icon(
            iconFile, SI::UI::cHintIconHeightUnscaled,
            SI::UI::styleColor( SI::UI::cInfoFrameStyle, HelpersUI::Style::iconColorKey ) );
    };
    const float innerSpacing = ImGui::GetStyle().ItemInnerSpacing.x;
    const auto drawHint = [&]( const char* text, const std::string& iconFile, const char* hint )
    {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex( 0 );
        ImGui::AlignTextToFramePadding();
        ImGui::Text( "%s", text );

        ImGui::TableSetColumnIndex( 1 );
        HelpersUI::WithStyle hintStyle( SI::UI::cInfoFrameHintStyle );
        drawIcon( iconFile );
        ImGui::SameLine( 0.f, innerSpacing );
        ImGui::AlignTextToFramePadding();
        ImGui::Text( "%s", hint );
    };

    drawHint( _tr( "Review / Adjust Axes" ), SI::UI::cMouseLeftIcon, _tr( "Dental Object Control" ) );
    drawHint( _tr( "Check Alignment" ), cPhotoCameraIcon, _tr( "Ensure Smart Presets accuracy" ) );

    ImGui::TableNextRow();
    ImGui::TableSetColumnIndex( 0 );
    ImGui::AlignTextToFramePadding();
    ImGui::Text( "%s", _tr( "Automatic Baseline Setup" ) );

    ImGui::TableSetColumnIndex( 1 );
    {
        HelpersUI::WithStyle hintStyle( SI::UI::cInfoFrameHintStyle );
        ImGui::AlignTextToFramePadding();
        ImGui::Text( "%s", _tr( "Click" ) );
        ImGui::SameLine( 0.f, innerSpacing );
        // caption longer than key: frame follows text
        SI::UI::hintKey( _tr( "Next" ), {} );
        ImGui::SameLine( 0.f, innerSpacing );
        // svg, not character: web font has no arrow
        drawIcon( SI::UI::cRightArrowIcon );
        ImGui::SameLine( 0.f, innerSpacing );
        ImGui::AlignTextToFramePadding();
        ImGui::Text( "%s", _tr( "Final Position" ) );
    }
    ImGui::EndTable();
}

void MatchTeethPlugin::drawAdvancedContent_()
{
    const float menuScaling = MR::UI::scale();
    constexpr bool mainActionsIsParallel = true; // perform all matching deform actions in parallel.

    drawActiveJawHeader_();

    if ( HelpersUI::drawLibrarySelector( library_.requestedIndex, availableLibrariesForCurrentCase_ ) )
    {
        addHistoryCheckPoint_( _t( "Reload library" ) );
        updateSelectedLibrary_();

        constexpr bool isParallel = false; // reset must only made parallel, due to add objects in scene.
        processAction( Matching::Action::resetTooth, isParallel );
    }

    const MR::Vector2f buttonsSize2inLine = { style()->buttonWidth2InLine(), style()->buttonHeight() };
    const float iconSide = scaleScreenPoint( cButtonIconSizeUnscaled );
    const MR::Vector2f iconSize = { iconSide, iconSide };
    const auto matchTeethLabel = s_tr( "Match Teeth" ) + "##MatchTeethPlugin";
    if ( SI::UI::buttonIconicSvg(
             SI::UI::ButtonType::Option, cMatchTeethIcon, iconSize, matchTeethLabel.c_str(), buttonsSize2inLine,
             _tr( "Align each segmented tooth to its corresponding library crown." ) ) )
    {
        matchTeeth();
    }

    ImGui::SameLine();

    const std::string FixIntersectionsTooltip = s_tr( "Resolve overlaps between adjacent crowns and roots." );
    const auto fixIntersectionsLabel = s_tr( "Fix Intersections" ) + "##MatchTeethPlugin";
    if ( SI::UI::buttonIconicSvg(
             SI::UI::ButtonType::Option, cFixIntersectionsIcon, iconSize, fixIntersectionsLabel.c_str(),
             buttonsSize2inLine, FixIntersectionsTooltip.c_str() ) )
    {
        autoFixIntersection();
    }

    const std::string FixSelfIntersectionsTooltip = s_tr( "Remove mesh intersections within a single crown model." );
    const auto fixSelfIntersectionsLabel = s_tr( "Fix Self-Intersections" ) + "##MatchTeethPlugin";
    if ( SI::UI::buttonIconicSvg(
             SI::UI::ButtonType::Option, cFixSelfIntersectionsIcon, iconSize, fixSelfIntersectionsLabel.c_str(),
             buttonsSize2inLine, FixSelfIntersectionsTooltip.c_str() ) )
    {
        addHistoryCheckPoint_( _t( "Fix Self-Intersections" ) );
        processAction( Matching::Action::fixSelfIntersections, mainActionsIsParallel );
    }
    ImGui::SameLine();

    const std::string FitTooltip = s_tr( "Refine the fit of crowns onto the segmented surface." );
    const auto fitLabel = s_tr( "Fit" ) + "##MatchTeethPlugin";
    if ( SI::UI::buttonIconicSvg(
             SI::UI::ButtonType::Option, cFitIcon, iconSize, fitLabel.c_str(), buttonsSize2inLine,
             FitTooltip.c_str() ) )
    {
        addHistoryCheckPoint_( _t( "Fit" ) );
        processAction( Matching::Action::registration, mainActionsIsParallel );
    }

    drawResetButton_();

    drawInfoPanel_( ImGui::GetCurrentContext() );

    if ( const auto ipPlugin = IPLabelsPlugin::instance() )
    {
        SI::UI::sectionHeaderInline( s_tr( "IP Contacts" ) );
        // Set only on change: setting recounts labels. An override, as it outlives the labels being turned off
        // for the heavy actions and on again; unticked, the user's settings, unless they say the same
        // asked of the settings and the override, not of the labels, which take them only while they are on
        bool severeOnly = ipPlugin->shownContacts() == IPContacts::ShownContacts::SevereOnly;
        const auto severeOnlyLabel = s_tr( "Show severe collisions only" ) + "##MatchTeethPlugin";
        if ( SI::UI::checkbox( severeOnlyLabel.c_str(), &severeOnly ) )
        {
            using IPContacts::ShownContacts;
            if ( severeOnly )
                ipPlugin->setShownOverride( ShownContacts::SevereOnly );
            else if ( IPContacts::settings().shown == ShownContacts::SevereOnly )
                ipPlugin->setShownOverride( ShownContacts::AllExceptNearZero );
            else
                ipPlugin->setShownOverride( std::nullopt );
        }
    }

    SI::UI::sectionHeaderInline( s_tr( "Individual Teeth Visibility" ) );
    if ( drawIndividualVisibilityChart(
             VisibilityType::IndividualTeeth, jawPair_, viewer->viewport().id, ImGui::GetContentRegionAvail().x ) )
    {
        // User took visibility in hand: isolation is over, and click in empty space keeps what was set
        shownBeforeIsolation_.reset();
        if ( selectedTid_.isValid() )
        {
            selectedTid_ = ToothID();
            colorizeObjectsCrown_( true );
        }
    }

    // Rare tools last: manual fix of each contact, then developer tools
    if ( DeveloperModePlugin::isDeveloperModeEnabled() &&
         SI::UI::collapsingHeader( "Developer features##MatchTeethPlugin", ImGuiTreeNodeFlags_DefaultOpen ) )
    {
        const float devButtonHeight = 20.f * menuScaling;
        const MR::Vector2f devButtonSize{ 0.f, devButtonHeight };
        if ( SI::UI::buttonIconicSvg(
                 SI::UI::ButtonType::Option, cCreateArchFormIcon, iconSize, "Create ArchForm##MatchTeethPlugin",
                 buttonsSize2inLine ) )
        {
            createArchForm();
        }
        if ( SI::UI::button( SI::UI::ButtonType::Standard, "1). Load library teeth##MatchTeethPlugin", devButtonSize ) )
        {
            Logs::info( "Load library teeth", selectedTid_.fdi() );
            matcher_.loadTeethFromLibrary( JawType::Unknown, getStoreLibrary_() );
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, "2). occlusal Bounding Box Face Match##MatchTeethPlugin",
                 devButtonSize ) )
        {
            Logs::info( "occlusal Bounding Box Face Match tid: {}", selectedTid_.fdi() );
            processAction( Matching::Action::occlusalBoundingBoxFaceMatch, mainActionsIsParallel );
        }

        if ( SI::UI::button( SI::UI::ButtonType::Standard, "3). Registration##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( Matching::Action::registration, mainActionsIsParallel );
        }

        if ( SI::UI::button( SI::UI::ButtonType::Standard, "3a). Rescale##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( Matching::Action::rescale, mainActionsIsParallel );
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, "3b). Rescale Buccal Distal##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( Matching::Action::rescaleBuccalDistal, mainActionsIsParallel );
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, "3c). Rescale Buccal Lingual##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( Matching::Action::rescaleBuccalLingual, mainActionsIsParallel );
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, "3d). Rescale Mesial Distal##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( Matching::Action::rescaleMesialDistal, mainActionsIsParallel );
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, "4). Laplacian :: Full Crown##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( Matching::Action::laplacianFullCrownDeformation, mainActionsIsParallel );
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, "5). Laplacian :: Boundary##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( Matching::Action::laplacianBoundaryDeformation, mainActionsIsParallel );
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, "6). Laplacian :: Top Point##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( Matching::Action::laplacianTopOcclusalToothPointDeformation, mainActionsIsParallel );
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, "7). Project Point Transformation##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( Matching::Action::projectPointTransformation, mainActionsIsParallel );
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, "8). Intersect Ray Transformation##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( Matching::Action::intersectRayTransformation, mainActionsIsParallel );
        }

        if ( SI::UI::button( SI::UI::ButtonType::Standard, "Relax Soft##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( Matching::Action::relaxToothSoft, mainActionsIsParallel );
        }
        ImGui::SameLine();
        if ( SI::UI::button( SI::UI::ButtonType::Standard, "Relax Strong##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( Matching::Action::relaxToothStrong, mainActionsIsParallel );
        }

        if ( SI::UI::button( SI::UI::ButtonType::Standard, "Relax Boundary Region##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( Matching::Action::relaxBoundaryRegion, mainActionsIsParallel );
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, "Relax Boundary Region KeepVolume##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( Matching::Action::relaxBoundaryRegionRootPart, mainActionsIsParallel );
        }

        if ( SI::UI::button( SI::UI::ButtonType::Standard, "Fix Spikes##MatchTeethPlugin", devButtonSize ) )
        {
            addHistoryCheckPoint_( _t( "Fix Spikes" ) );
            processAction( Matching::Action::fixSpikes, mainActionsIsParallel );
        }

        if ( SI::UI::button( SI::UI::ButtonType::Standard, "Fix Creases##MatchTeethPlugin", devButtonSize ) )
        {
            addHistoryCheckPoint_( _t( "Fix Creases" ) );
            processAction( Matching::Action::fixCreases, mainActionsIsParallel );
        }

        if ( SI::UI::button( SI::UI::ButtonType::Standard, "Relax KV Soft##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( Matching::Action::relaxToothKeepVolumeSoft, mainActionsIsParallel );
        }
        ImGui::SameLine();
        if ( SI::UI::button( SI::UI::ButtonType::Standard, "Relax KV Strong##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( Matching::Action::relaxToothKeepVolumeStrong, mainActionsIsParallel );
        }

        if ( SI::UI::button( SI::UI::ButtonType::Standard, "Calculate crowns##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( Matching::Action::calculateToothCrown, mainActionsIsParallel );
        }

        if ( SI::UI::button( SI::UI::ButtonType::Cancel, "Remove all teeth##MatchTeethPlugin", devButtonSize ) )
        {
            matcher_.removeAllTeethFromCase();
        }

        if ( SI::UI::button( SI::UI::ButtonType::Standard, "Create fake roots##MatchTeethPlugin", devButtonSize ) )
        {
            createRoots_();
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, "Debug: Select teeth crowns##MatchTeethPlugin", devButtonSize ) )
        {
            selectTeethCrownRegion_();
        }
        if ( ImGui::Begin( "Debug params" ) )
        {
            DebugImGuiReflection::DrawObject( "MatchingToolMethodsParams", matcher_.params() );
        }
        ImGui::End();
    }
}

Workflow::IWorkflowState::Work MatchTeethPlugin::hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    Workflow::IWorkflowState::Work work;
    if ( isAvailable() ) // check if plugin is available
    {
        if ( jawPair )
        {
            const bool matched = Matching::isMatched( jawPair );
            if ( !matched )
            {
                work.hasWork = true;
                if ( isActive() )
                {
                    work.callback = [&]()
                    {
                        matchTeeth();
                    };
                }
            }
            else if ( !Matching::hasArchForEachJaw( DataModel::getActiveJawPair() ) )
            {
                work.hasWork = true;
                if ( fixIntersectionAttempt_ == false )
                {
                    if ( isActive() )
                    {
                        work.callback = [this]()
                        {
                            autoFixIntersection();
                        };
                    }
                }
                else
                {
                    if ( isActive() )
                    {
                        work.callback = [this]()
                        {
                            createArchForm();
                        };
                    }
                }
            }
        }
    }
    return work;
}

void MatchTeethPlugin::finishMatchingRun_( const bool fixIntersectionAttempted )
{
    for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jawPair_ ) )
    {
        tooth->setDirtyFlags( MR::DIRTY_ALL );
        tooth->setMatchedToLibraryTooth( true );
    }

    if ( callbackActionAfter_ )
        callbackActionAfter_();

    if ( fixIntersectionAttempted )
        fixIntersectionAttempt_ = true;

    enableIPContacts_( true );
    enagleTeethBasisEditPlugins_( true );
    cutRootsByGingiva_();
}

void MatchTeethPlugin::cutRootsByGingiva_()
{
    if ( !isActive() || !MLHelpers::getConfig<bool, "technical.Plugins.Matching.CutTeethRootsByGingiva">() )
        return;

    // a canceled or failed matching run leaves the roots as they are; checked before the holder resets the flags
    if ( isCanceled() || !failReason().empty() || MR::ProgressBar::isCanceled() )
        return;

    // taken now, so the step never looks idle between matching and the cut
    auto progressHolder = startProgressHolding_();
    // this runs inside the onFinish of the matching progress bar, which clears it right after the call
    MR::CommandLoop::appendCommand(
        [this, progressHolder]()
        {
            // the roots are cut by the gingiva of each stage around the teeth truly there, not those the dialog shows
            setTrueStatuses_( true );
            CutRootsByGingivaPlugin::order(
                [this, progressHolder]( const MR::Expected<void>& result )
                {
                    setTrueStatuses_( false );
                    if ( !result && result.error() == MR::stringOperationCanceled() )
                        cancelProgress_();
                    else if ( !result )
                        Logs::warn(
                            "Matching: cutting roots by gingiva did not succeed, the roots are left as they were" );

                    // the gingiva regeneration is queued till the next frame, a save right after must not miss it
                    GingivaDeformPlugins::flushPendingUpdates();
                } );
        } );
}

void MatchTeethPlugin::setTrueStatuses_( const bool on )
{
    // closed meanwhile: the true statuses are back already
    if ( !teethStatusesBackup_ || trueStatusesSet_ == on )
        return;
    // the backup swaps what it keeps with what is set
    teethStatusesBackup_->action( MR::HistoryAction::Type::Undo );
    trueStatusesSet_ = on;
}

void MatchTeethPlugin::setupMRS_()
{
    // teeth are scaled to fit library shapes while matching is active
    if ( jawPair_ )
        for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jawPair_ ) )
            if ( tooth )
                tooth->setAllowsScalingXf( true );

    compassPlugin_ = ExperimentalCompassPlugin::instance();
    if ( compassPlugin_ )
    {
        ExperimentalCompassPlugin::SetupObject object;
        // we want to transform all jaw-related objects
        object.pick = []( const std::shared_ptr<MR::Object>& obj )
        {
            const bool basisEnabled =
                AnatomicalBasisShowerPlugin::instance() ? AnatomicalBasisShowerPlugin::instance()->isEnabled() : false;

            if ( std::dynamic_pointer_cast<DataModel::Tooth>( obj ) )
            {
                return !basisEnabled;
            }

            if ( std::dynamic_pointer_cast<ToothDirectionsGraphics>( obj ) )
            {
                return basisEnabled;
            }
            return false;
        };
        object.getRealPickedObject = []( const std::shared_ptr<MR::VisualObject>& obj ) -> std::shared_ptr<MR::Object>
        {
            if ( auto tdg = dynamic_cast<ToothDirectionsGraphics*>( obj->parent() ) )
            {
                auto parent = tdg->parent();
                for ( auto child : parent->children() )
                {
                    if ( child.get() == tdg )
                    {
                        return child;
                    }
                }
            }

            return obj;
        };
        object.keepControlsOrientationCallback = []( const std::shared_ptr<MR::Object>& obj )
        {
            return obj->asType<DataModel::Tooth>() && !TeethTransforms::axesTurnWithTooth( ToothAxes::get() );
        };
        object.setupCompassCallback = []( std::shared_ptr<MR::Object> obj, MR::Box3f& box, MR::AffineXf3f& xf )
        {
            if ( auto toothObj = std::dynamic_pointer_cast<DataModel::Tooth>( obj ) )
            {
                xf = TeethTransforms::getToothCompassXf(
                    DataModel::getJawPairFromChild( toothObj ), *toothObj, ToothAxes::get() );
                MR::Vector3f size = box.size();
                box.min = MR::Vector3f{} - size / 2.f;
                box.max = box.min + size;
            }

            if ( std::dynamic_pointer_cast<ToothDirectionsGraphics>( obj ) )
            {
                MR::Box3f boxActual;
                for ( const auto& child : obj->children() )
                {
                    if ( auto meshObj = std::dynamic_pointer_cast<MR::ObjectMesh>( child ) )
                    {
                        boxActual.include( meshObj->getBoundingBox() );
                    }
                }

                // what we actually want in a box with center at zero point.
                MR::Vector3f max = 0.5f * float( std::sqrt( 0.5f ) ) * MR::Vector3f::diagonal( boxActual.diagonal() );
                box.max = max;
                box.min = -max;
            }
        };
        object.setupCompassScalingAllowedCallback = []( std::shared_ptr<MR::Object> obj )
        {
            const auto dental = std::dynamic_pointer_cast<DataModel::DentalMeshObject>( obj );
            return dental && dental->allowsScalingXf();
        };
        object.historyEnabled = true;
        registeredCompassObject_ = compassPlugin_->registerObject( object );

        compassConnection_ = compassPlugin_->signal.connect(
            [this]( const CompassEvent& event )
            {
                const auto data = (const CompassEventData*)event.data();
                if ( !data || !data->picked || data->picked.key != registeredCompassObject_ )
                    return;

                const auto toothObj = std::dynamic_pointer_cast<DataModel::Tooth>( data->picked.obj );
                if ( !toothObj )
                    return;

                if ( event.type() == CompassEvent::Type::EndModify )
                {
                    toothObj->setMatchedToLibraryTooth( false );

                    const auto& alsoModifiedObjects =
                        ( (const CompassEventEndModifyData*)event.data() )->alsoModifiedObjects;
                    for ( auto& alsoModifiedObj : alsoModifiedObjects )
                    {
                        if ( const auto tooth = alsoModifiedObj->asType<DataModel::Tooth>() )
                        {
                            tooth->setMatchedToLibraryTooth( false );
                        }
                    }
                }
            } );
    }

    if ( auto compassPlugin = CompassPlugin::instance() )
    {
        compassPlugin->setSetupCompassCallback(
            []( std::shared_ptr<MR::VisualObject> obj, MR::Box3f& box, MR::AffineXf3f& xf )
            {
                if ( auto toothObj = std::dynamic_pointer_cast<DataModel::Tooth>( obj ) )
                {
                    xf = TeethTransforms::getToothCompassXf(
                        DataModel::getJawPairFromChild( toothObj ), *toothObj, ToothAxes::get() );
                    MR::Vector3f size = box.size();
                    box.min = MR::Vector3f{} - size / 2.f;
                    box.max = box.min + size;
                }
            } );
        compassPlugin->setPickObjectCallback(
            []( std::shared_ptr<MR::VisualObject>& obj ) -> bool
            {
                if ( std::dynamic_pointer_cast<DataModel::Tooth>( obj ) )
                {
                    return true;
                }

                return false;
            } );
        compassPlugin->setCustomStopModifyCallback(
            []( std::shared_ptr<MR::VisualObject>& obj )
            {
                if ( auto toothObj = obj->asType<DataModel::Tooth>() )
                {
                    toothObj->setMatchedToLibraryTooth( false );
                }
            } );
        compassPlugin->setAvailableCallback( []() -> std::string { return std::string{}; } );
    }

    if ( auto movePluginInst = MoveObjectByCursorPlugin::instance() )
    {
        movePluginInst->setCustomStopModifyCallback(
            []( std::shared_ptr<MR::VisualObject>& obj )
            {
                if ( const auto toothObj = std::dynamic_pointer_cast<DataModel::Tooth>( obj ) )
                {
                    toothObj->setMatchedToLibraryTooth( false );
                }
            } );
        movePluginInst->setAvailableCallback( []() -> std::string { return std::string{}; } );
        movePluginInst->setPickObjectCallback(
            []( const std::shared_ptr<MR::VisualObject>& obj ) -> bool
            {
                if ( std::dynamic_pointer_cast<DataModel::Tooth>( obj ) )
                {
                    return true;
                }

                return false;
            } );
        movePluginInst->allowZoom( true );
    }
}

void MatchTeethPlugin::resetMRS_()
{
    if ( jawPair_ )
        for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jawPair_ ) )
            if ( tooth )
                tooth->resetAllowsScalingXf();

    if ( compassPlugin_ )
    {
        compassConnection_.disconnect();
        compassPlugin_->unregisterObject( registeredCompassObject_ );
        if ( !compassPlugin_->isAvailable() )
            compassPlugin_->enable( false );
    }

    if ( auto compassPlugin = CompassPlugin::instance() )
    {
        compassPlugin->setSetupCompassCallback( nullptr );
        compassPlugin->setPickObjectCallback( nullptr );
        compassPlugin->setAvailableCallback( nullptr );
        compassPlugin->setCustomStopModifyCallback( nullptr );
        if ( compassPlugin->isEnabled() )
            compassPlugin->enable( false );
    }

    if ( auto movePluginInst = MoveObjectByCursorPlugin::instance() )
    {
        movePluginInst->setPickObjectCallback( nullptr );
        movePluginInst->setAvailableCallback( nullptr );
        movePluginInst->setCustomStopModifyCallback( nullptr );
        movePluginInst->allowZoom( false );
        if ( movePluginInst->isEnabled() )
            movePluginInst->enable( false );
    }
}

std::function<void()> MatchTeethPlugin::matchAction_( std::function<void()> mainThreadPostProcessing )
{
    currentStep_ = 0;
    const auto progress = MR::ProgressBar::callBackSetProgress;
    auto matchToothActions = MLHelpers::getConfig<Matching::Steps, "technical.Plugins.Matching.MatchToothSteps">();
    stepsCount_ = matchToothActions.size() * DataModel::getTeeth( jawPair_ ).count();

    for ( const auto& step : matchToothActions )
    {
        if ( MR::ProgressBar::isCanceled() )
        {
            cancelProgress_();
            return [this]()
            {
                const std::string pluginName = HelpersUI::getPluginRibbonName( this );
                HelpersUI::ImGuiShowModalDialog( {
                    .dialogType = HelpersUI::ModalDialogType::Error,
                    .name = pluginName + " Error!",
                    .texts = { { "Not all matching action finished." }, { "Better reset teeth." } },
                } );
            };
        }

        Logs::info(
            "Matching action : {} -> {}", currentStep_ / 1,
            MLHelpers::JsonReflection::serializeObject( step.action ).toStyledString() );

        constexpr bool isParallel = true;
        constexpr bool runBeforeAfterCallbacks = false; // this functional will be called in mainThreadPostProcessing
        constexpr bool drawNotificationAfterEachAction = false;

        processAction(
            step.action, isParallel, drawNotificationAfterEachAction, JawType::Unknown, progress,
            runBeforeAfterCallbacks );
    }
    return mainThreadPostProcessing;
}

bool MatchTeethPlugin::matchTeeth()
{
    if ( callbackActionBefore_ )
        callbackActionBefore_();

    auto progressHolder = startProgressHolding_();

    std::function<void()> mainThreadPostProcessing = [this, progressHolder]()
    {
        finishMatchingRun_( false );
    };

    auto matchToothProgressBarFunction = [this, mainThreadPostProcessing]() -> std::function<void()>
    {
        return matchAction_( mainThreadPostProcessing );
    };

    addHistoryCheckPoint_( _t( "Match" ) );
    std::string progressBarMessage = s_tr( "Matching process" );
    MR::ProgressBar::orderWithMainThreadPostProcessing( progressBarMessage.c_str(), matchToothProgressBarFunction );

    return true;
}

bool MatchTeethPlugin::matchAndFixIntersection_()
{
    if ( callbackActionBefore_ )
        callbackActionBefore_();

    auto progressHolder = startProgressHolding_();

    std::function<void()> mainThreadPostProcessing = [this, progressHolder]()
    {
        finishMatchingRun_( true );
    };

    auto matchToothProgressBarFunction = [this, mainThreadPostProcessing]() -> std::function<void()>
    {
        MR::ProgressBar::nextTask();
        auto matchinResult = matchAction_( mainThreadPostProcessing );
        MR::ProgressBar::nextTask();
        autoFixIntersectionAction_( mainThreadPostProcessing );
        return matchinResult;
    };

    addHistoryCheckPoint_( _t( "Match & fixIntersection" ) );
    std::string progressBarMessage = s_tr( "Matching & fix intersection process (Two pass)" );
    MR::ProgressBar::orderWithMainThreadPostProcessing( progressBarMessage.c_str(), matchToothProgressBarFunction, 2 );

    return true;
}

void MatchTeethPlugin::processAction(
    Matching::Action action, bool parallel /*= true*/, bool drawNotification /*= true*/,
    const JawType jawType /*= JawType::Unknown*/, MR::ProgressCallback progressCb /*= {}*/,
    bool runBeforeAfterCallbacks /* = true*/ )
{
    if ( runBeforeAfterCallbacks && callbackActionBefore_ )
        callbackActionBefore_();

    // the library chosen in the dialog is where a reset takes the tooth anew from
    matcher_.setLibrary( getStoreLibrary_() );
    auto doAction = [this, action]( const ToothID& tid )
    {
        if ( tid.isValid() )
        {
            matcher_.run( action, tid );
            // a picked crown may have no tooth
            if ( const auto tooth = DataModel::getTooth( jawPair_, tid ) )
                tooth->setDirtyFlags( MR::DIRTY_ALL );
        }
    };

    if ( selectedTid_.isValid() )
    {
        doAction( selectedTid_ );
    }
    else
    {
        const auto tids = DataModel::getTeethIds( jawPair_, jawType );

        if ( parallel )
        {
            tbb::parallel_for_each(
                tids.begin(), tids.end(),
                [this, &action, &progressCb, &doAction]( const ToothID tid )
                {
                    if ( ( MR::ProgressBar::isOrdered() ) && ( MR::ProgressBar::isCanceled() ) )
                    {
                        cancelProgress_();
                        Logs::warn(
                            "Parallel. Skip matching action: {} for tooth: {} due to ProgressBar Cancelled.",
                            magic_enum::enum_name( action ), tid.fdi() );
                    }
                    else
                    {
                        doAction( tid );

                        if ( progressCb )
                        {
                            std::lock_guard<std::mutex> lock( progressMutex_ );
                            currentStep_.fetch_add( 1 );
                            progressCb( float( currentStep_ ) / stepsCount_ );
                        }
                    }
                } );
        }
        else
        {
            for ( const auto& tid : tids )
            {
                if ( ( MR::ProgressBar::isOrdered() ) && ( MR::ProgressBar::isCanceled() ) )
                {
                    cancelProgress_();
                    Logs::warn(
                        "Non-parallel. Skip matching action: {} for tooth: {} due to ProgressBar Cancelled.",
                        magic_enum::enum_name( action ), tid.fdi() );
                }
                else
                {
                    doAction( tid );

                    if ( progressCb )
                    {
                        currentStep_.fetch_add( 1 );
                        progressCb( float( currentStep_ ) / stepsCount_ );
                    }
                }
            }
        }
    }

    if ( runBeforeAfterCallbacks && callbackActionAfter_ )
        callbackActionAfter_();

    if ( drawNotification )
        MR::pushNotification(
            { .text = fmt::format( f_tr( "Matching action: {} complete" ), magic_enum::enum_name( action ) ),
              .type = MR::NotificationType::Info } );
}

void MatchTeethPlugin::createArchForm()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( jawPair && !Matching::hasArchForEachJaw( jawPair ) )
    {
        Matching::addTeethArches( jawPair );
    }
}

void MatchTeethPlugin::createRoots_()
{
    if ( callbackActionBefore_ )
        callbackActionBefore_();

    matcher_.removeAllTeethFromCase();
    auto teethCount = 0;
    for ( auto type : { JawType::Upper, JawType::Lower } )
    {
        if ( DataModel::getCrownsTree( DataModel::getActiveJawPair(), type ) &&
             !DataModel::getCrownsTree( DataModel::getActiveJawPair(), type )->children().empty() )
        {
            teethCount +=
                static_cast<int>( DataModel::getCrownsTree( DataModel::getActiveJawPair(), type )->children().size() );
        }
    }

    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Create teeth" ),
        [this, teethCount]() -> std::function<void()>
        {
            const auto progress = MR::ProgressBar::callBackSetProgress;

            std::vector<std::shared_ptr<MR::Mesh>> teeth;
            std::shared_ptr<MR::Mesh> lower;
            std::atomic<size_t> currentProgress = 0;

            for ( auto type : { JawType::Upper, JawType::Lower } )
            {
                if ( DataModel::getCrownsTree( DataModel::getActiveJawPair(), type ) &&
                     !DataModel::getCrownsTree( DataModel::getActiveJawPair(), type )->children().empty() )
                {
                    auto occlusalDir = DataModel::getJawOcclusalDirectionLocal( DataModel::getActiveJawPair(), type );
                    auto jawObj = DataModel::getJawScan( DataModel::getActiveJawPair(), type );

                    const auto& crowns = DataModel::getCrownsTree( DataModel::getActiveJawPair(), type )->children();
                    size_t shift = teeth.size();
                    teeth.resize( teeth.size() + crowns.size() );
                    tbb::parallel_for(
                        (size_t)0, crowns.size(),
                        [&]( size_t index )
                        {
                            if ( const auto crownObj = std::dynamic_pointer_cast<DataModel::Crown>( crowns[index] ) )
                            {
                                teeth[index + shift] = matcher_.createRootForCrown( crownObj, occlusalDir );
                                currentProgress.fetch_add( 1 );
                                progress( float( currentProgress ) / teethCount );
                            }
                        } );
                }
            }
            return [this, teeth]()
            {
                size_t shift = 0;
                for ( auto type : { JawType::Upper, JawType::Lower } )
                {
                    if ( DataModel::getCrownsTree( DataModel::getActiveJawPair(), type ) &&
                         !DataModel::getCrownsTree( DataModel::getActiveJawPair(), type )->children().empty() )
                    {
                        auto occlusalDir =
                            DataModel::getJawOcclusalDirectionLocal( DataModel::getActiveJawPair(), type );
                        auto jawObj = DataModel::getJawScan( DataModel::getActiveJawPair(), type );

                        const auto& crowns =
                            DataModel::getCrownsTree( DataModel::getActiveJawPair(), type )->children();
                        for ( int i = 0; i < crowns.size(); ++i )
                        {
                            if ( const auto crownObj = std::dynamic_pointer_cast<DataModel::Crown>( crowns[i] ) )
                            {
                                matcher_.createToothObj( teeth[i + shift], crownObj, occlusalDir, jawObj );
                            }
                        }
                        Matching::addTeethArches( DataModel::getActiveJawPair() );

                        shift += crowns.size();
                    }
                }
                if ( callbackActionAfter_ )
                    callbackActionAfter_();
            };
        } );
}

bool MatchTeethPlugin::onMouseDown_( MR::MouseButton btn, int /*modifiers*/ )
{
    if ( btn == MR::MouseButton::Left )
        selectPickedTooth_();

    return false;
}

void MatchTeethPlugin::setupVisibility_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    Visibility::setJawsVisible( true, jawPair );
    Visibility::setJawScansVisible( false, jawPair );
    Visibility::setCrownsTreesVisible( true, jawPair );
    Visibility::setGingivaScansVisible( false, jawPair );
    Visibility::setGingivasVisible( false, jawPair );
    Visibility::setPonticsTreesVisible( false, jawPair );
}

std::function<void()> MatchTeethPlugin::autoFixIntersectionAction_( std::function<void()> mainThreadPostProcessing )
{
    bool isSuccess = true;
    currentStep_ = 0;
    const auto progress = MR::ProgressBar::callBackSetProgress;
    stepsCount_ = DataModel::getTeeth( jawPair_ ).count() - 1;

    const auto& teeth = DataModel::getTeethIds( jawPair_ );

    if ( teeth.count() < 2 )
        return mainThreadPostProcessing;

    for ( auto it = std::next( teeth.begin() ); it != teeth.end(); ++it )
    {
        if ( MR::ProgressBar::isCanceled() )
        {
            cancelProgress_();
            return [this]()
            {
                const std::string pluginName = HelpersUI::getPluginRibbonName( this );
                HelpersUI::ImGuiShowModalDialog( {
                    .dialogType = HelpersUI::ModalDialogType::Error,
                    .name = pluginName + s_tr( " Error!" ),
                    .texts =
                        { { s_tr( "Not all IP contacts was checked and resolved." ) },
                          { s_tr( "Better restart Fix Intersection or reset teeth and rematch." ) } },
                } );
            };
        }
        auto prev = std::prev( it );
        ToothID tid1 = *it, tid2 = *prev;
        if ( tid1.isUpper() == tid2.isUpper() )
        {
            constexpr bool autoMode = true, forceResolve = false;
            isSuccess = matcher_.fixIntersections( tid1, tid2, autoMode, forceResolve ) && isSuccess;
        }
        if ( progress )
        {
            progress( float( currentStep_ ) / stepsCount_ );
            currentStep_.fetch_add( 1 );
        }
    }
    return mainThreadPostProcessing;
}

bool MatchTeethPlugin::autoFixIntersection()
{
    bool isSuccess = true;

    if ( callbackActionBefore_ )
        callbackActionBefore_();

    auto progressHolder = startProgressHolding_();

    std::function<void()> mainThreadPostProcessing = [this, progressHolder]()
    {
        finishMatchingRun_( true );
    };

    auto matchToothProgressBarFunction = [this, mainThreadPostProcessing]() -> std::function<void()>
    {
        return autoFixIntersectionAction_( mainThreadPostProcessing );
    };

    addHistoryCheckPoint_( _t( "Fix Intersections" ) );
    std::string progressBarMessage = s_tr( "Fix Intersections" );
    MR::ProgressBar::orderWithMainThreadPostProcessing( progressBarMessage.c_str(), matchToothProgressBarFunction );

    return isSuccess;
}

void MatchTeethPlugin::drawFixIntersectionTable_()
{
    MatchingTools::drawFixIntersectionTable(
        jawPair_,
        [this]( ToothID tid1, ToothID tid2 )
        {
            constexpr bool autoMode = false;
            constexpr bool forceResolve = true;
            matcher_.fixIntersections( tid1, tid2, autoMode, forceResolve );
        } );
}

void MatchingTools::drawFixIntersectionTable(
    const std::shared_ptr<DataModel::JawPair>& jawPair, std::function<void( ToothID tid1, ToothID tid2 )> apply )
{
    const auto& upperTeeth = DataModel::getTeethIds( jawPair, JawType::Upper );
    const auto& lowerTeeth = DataModel::getTeethIds( jawPair, JawType::Lower );

    if ( ImGui::BeginTable( "FixIntersectionTable", 2, ImGuiTableFlags_RowBg ) )
    {
        auto renderRow = [&apply, &jawPair]( ToothID tid1, ToothID tid2, int col )
        {
            ImGui::TableSetColumnIndex( col );
            const std::string caption = fmt::format( f_tr( "Fix {}-{}" ), toString( tid2 ), toString( tid1 ) );
            // the FDI pair keeps the ids apart: two pontics both draw as the bare pontic label
            const std::string label = fmt::format( "{}##fixIpContact{}_{}", caption, tid2.fdi(), tid1.fdi() );
            if ( SI::UI::button( SI::UI::ButtonType::Option, label.c_str(), {} ) )
            {
                auto tooth1 = DataModel::getTooth( jawPair, tid1 );
                auto tooth2 = DataModel::getTooth( jawPair, tid2 );

                if ( ( !tooth1 ) || ( !tooth2 ) )
                {
                    Logs::warn( "Incorrect IP contact to fix. No tooth ID {} or {}", tid1.fdi(), tid2.fdi() );
                }
                else
                {
                    constexpr ToothID allTeeth; // invalid by default, which means all teeth in current context
                    MatchingTools::addHistoryCheckPoint( jawPair, allTeeth, label );
                    apply( tid1, tid2 );
                    tooth1->setDirtyFlags( MR::DIRTY_ALL );
                    tooth2->setDirtyFlags( MR::DIRTY_ALL );
                }
            }
        };

        const size_t maxSize = std::max(
            upperTeeth.count() >= 2 ? upperTeeth.count() - 1 : 0,
            lowerTeeth.count() >= 2 ? lowerTeeth.count() - 1 : 0 );

        for ( size_t i = 0; i < maxSize; ++i )
        {
            ImGui::TableNextRow();

            if ( upperTeeth.count() >= 2 && i < upperTeeth.count() - 1 )
            {
                auto it1 = std::next( upperTeeth.begin(), i + 1 );
                auto it0 = std::next( upperTeeth.begin(), i );
                renderRow( *it1, *it0, 0 );
            }
            else
            {
                ImGui::TableSetColumnIndex( 0 );
            }

            if ( lowerTeeth.count() >= 2 && i < lowerTeeth.count() - 1 )
            {
                auto it1 = std::next( lowerTeeth.begin(), i + 1 );
                auto it0 = std::next( lowerTeeth.begin(), i );
                renderRow( *it1, *it0, 1 );
            }
            else
            {
                ImGui::TableSetColumnIndex( 1 );
            }
        }

        ImGui::EndTable();
    }
}

// Fix teeth intersections block
// In force mode we do not protect crown and use full mesh for resolve IP contact.
// In auto mode we automatically fix IP contacts less then param `maximumDistanceForAutoFixIntersection` setup

void MatchTeethPlugin::enableIPContacts_( const bool enabled )
{
    if ( const auto ipPlugin = IPLabelsPlugin::instance() )
    {
        if ( enabled )
        {
            if ( !DataModel::getArch( DataModel::getActiveJawPair(), JawType::Upper ) ||
                 !DataModel::getArch( DataModel::getActiveJawPair(), JawType::Lower ) )
            {
                // arch is required to correct ip contacts view, thus, create it if required
                createArchForm();
                // but do not show
                Visibility::setArchesVisible( false, DataModel::getActiveJawPair() );
            }
        }
        ipPlugin->enable( enabled );
    }
}

void MatchTeethPlugin::enagleTeethBasisEditPlugins_( const bool enable ) const
{
    if ( const auto abPlugin = AnatomicalBasisShowerPlugin::instance() )
    {
        abPlugin->enable( enable );
    }
}

void MatchTeethPlugin::enableGingiva_( const bool enabled, const bool visible ) const
{
    // Matching/fixIntersection changes tooth meshes; previously cached margins become
    // inconsistent with the updated mesh and shift the fake-gingiva margin line. Drop them
    // so that the next gingiva generation recomputes them on the current (final) mesh.
    if ( enabled )
        resetMargins_();

    GingivaDeformPlugins::enable( enabled );
    Visibility::setGingivaVisible( visible, jawPair_, JawType::Upper );
    Visibility::setGingivaVisible( visible, jawPair_, JawType::Lower );
}

void MatchTeethPlugin::resetMargins_() const
{
    for ( const JawType jawType : { JawType::Upper, JawType::Lower } )
    {
        if ( const auto fakeGingiva = DataModel::getFakeGingiva( jawPair_, jawType ) )
            fakeGingiva->setMargins( {} );
    }
}

void MatchTeethPlugin::colorizeObjectsCrown_( const bool selected ) const
{
    for ( const std::shared_ptr<DataModel::Crown>& crown : DataModel::getCrowns( jawPair_ ) )
    {
        crown->select( selected );
    }
}

void MatchTeethPlugin::selectPickedTooth_()
{
    const auto [obj, pick] = viewer->viewport().pick_render_object();
    const auto tooth = std::dynamic_pointer_cast<DataModel::Tooth>( obj );
    const auto crown = std::dynamic_pointer_cast<DataModel::Crown>( obj );

    if ( tooth )
        selectPickedToothId_( tooth->getToothID() );
    else if ( crown )
        selectPickedToothId_( crown->getToothID() );
    else
    {
        selectPickedToothId_( ToothID() ); // select all
        signalShowAllTeeth();
    }
}

void MatchTeethPlugin::selectPickedToothId_( const ToothID tid )
{
    selectedTid_ = tid;

    if ( selectedTid_.isValid() )
    {
        // Taken when isolation begins only: later it would be isolated view itself. In current viewport, as
        // visibility chart sets it: other viewports, shown or not, keep what chart hid visible
        if ( !shownBeforeIsolation_ )
        {
            const MR::ViewportMask viewportMask = viewer->viewport().id;
            ShownBeforeIsolation shown;
            for ( const std::shared_ptr<DataModel::Crown>& crown : DataModel::getCrowns( jawPair_ ) )
            {
                if ( Visibility::isCrownVisible( jawPair_, crown->getToothID(), viewportMask ) )
                    shown.crowns.insert( crown->getToothID() );
            }
            for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jawPair_ ) )
            {
                if ( Visibility::isToothVisible( jawPair_, tooth->getToothID(), viewportMask ) )
                    shown.teeth.insert( tooth->getToothID() );
            }
            shownBeforeIsolation_ = std::move( shown );
        }
        for ( const std::shared_ptr<DataModel::Crown>& crown : DataModel::getCrowns( jawPair_ ) )
        {
            Visibility::setCrownVisible( selectedTid_ == crown->getToothID(), jawPair_, crown->getToothID() );
        }
        for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jawPair_ ) )
        {
            Visibility::setToothVisible( selectedTid_ == tooth->getToothID(), jawPair_, tooth->getToothID() );
        }
    }
    else
    {
        // Back to what was shown before isolation; all, when nothing was isolated
        for ( const std::shared_ptr<DataModel::Crown>& crown : DataModel::getCrowns( jawPair_ ) )
        {
            const ToothID toothId = crown->getToothID();
            Visibility::setCrownVisible(
                !shownBeforeIsolation_ || shownBeforeIsolation_->crowns[toothId], jawPair_, toothId );
        }
        for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jawPair_ ) )
        {
            const ToothID toothId = tooth->getToothID();
            Visibility::setToothVisible(
                !shownBeforeIsolation_ || shownBeforeIsolation_->teeth[toothId], jawPair_, toothId );
        }
        shownBeforeIsolation_.reset();
    }
    colorizeObjectsCrown_( true );
}

// It is a just debug method for visual control correctness of crown selector
void MatchTeethPlugin::selectTeethCrownRegion_() const
{
    for ( std::shared_ptr<DataModel::Tooth> t : DataModel::getTeeth( jawPair_ ) )
    {
        if ( const auto& maybeCrownRegion = t->getCrownFaces() )
            t->selectFaces( *maybeCrownRegion );
    }
}

void MatchTeethPlugin::addHistoryCheckPoint_( const std::string& checkPointName ) const
{
    MatchingTools::addHistoryCheckPoint( jawPair_, selectedTid_, checkPointName );
}

void MatchingTools::addHistoryCheckPoint(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& selectedTid, const std::string& checkPointName )
{
    if ( selectedTid.isValid() )
    {
        const auto tooth = DataModel::getTooth( jawPair, selectedTid );
        SCOPED_HISTORY( checkPointName + " tooth " + toString( tooth->getToothID() ) );
        MR::AppendHistory<MR::ChangeXfAction>( "Change tooth xf " + toString( tooth->getToothID() ), tooth );
        MR::AppendHistory<MR::ChangeMeshPointsAction>(
            "Change tooth points " + toString( tooth->getToothID() ), tooth );
    }
    else
    {
        SCOPED_HISTORY( checkPointName );
        for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jawPair ) )
        {
            MR::AppendHistory<MR::ChangeXfAction>( "Change tooth xf " + toString( tooth->getToothID() ), tooth );
            MR::AppendHistory<MR::ChangeMeshPointsAction>(
                "Change tooth points " + toString( tooth->getToothID() ), tooth );
        }
    }
}

void MatchTeethPlugin::updateSelectedLibrary_()
{
    if ( library_.index != library_.requestedIndex )
    {
        std::shared_ptr<DataModel::Library> loadedLibrary;
        if ( library_.requestedIndex < 0 )
        {
            Logs::warn( "Load default library due to index less than 0" );
            loadedLibrary = Libraries::getLibrary( DataModel::getActiveCaseType() );
        }
        else
        {
            loadedLibrary = Libraries::LibrariesTeeth::instance().getLibraryFromPath(
                availableLibrariesForCurrentCase_[library_.requestedIndex].path );
        }

        // If loaded to actual select change
        if ( loadedLibrary )
        {
            library_.index = library_.requestedIndex;
            library_.ptr = std::move( loadedLibrary );
        }
        else
        {
            Logs::error( "Failed to select library" );
            // Avoid subsequent load retries
            library_.requestedIndex = library_.index;
            MR::pushNotification( { .text = _tr( "Library selection failed" ), .type = MR::NotificationType::Error } );
        }
    }
}

std::shared_ptr<DataModel::Library> MatchTeethPlugin::getStoreLibrary_() const
{
    return ( library_.ptr ) ? library_.ptr : Libraries::getLibrary( DataModel::getActiveCaseType() );
}

void MatchTeethPlugin::UsedLibrary::reset()
{
    index = -1;
    requestedIndex = -2;
    ptr = nullptr;
}

std::shared_ptr<MatchTeethDialogStyle> MatchTeethPlugin::style() const
{
    return std::dynamic_pointer_cast<MatchTeethDialogStyle>( style_ );
}

void MatchTeethPlugin::createDialogStyle_()
{
    style_ = std::make_unique<MatchTeethDialogStyle>();
}

MR_REGISTER_RIBBON_ITEM( MatchTeethPlugin )
