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

#include "DentalGeometry/CreateArch.h"
#include "DentalGeometry/ToothBasisTransformation.h"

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
constexpr float minimalDistanceForForceCorrection = -0.005f; // a distance less than detection limit.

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

// the arch of each jaw through its teeth on the initial stage, drawn as the settings say, put into the case
void sAddTeethArches( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !jawPair )
        return;
    const int initialStage = DataModel::StageController::instance().getInitial().index;
    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        const auto arch =
            TeethArch::getArchForm( jawPair, jawType, DataModel::getTeeth( jawPair, jawType ), initialStage );
        if ( !arch )
            continue;
        auto archObj = std::make_shared<DataModel::Arch>();
        archObj->setName( jawType == JawType::Lower ? "Lower arch" : "Upper arch" );
        archObj->setLineWidth( MLHelpers::getConfig<float, "technical.Arch.width">() );
        archObj->setVisualizeProperty( false, MR::VisualizeMaskType::DepthTest, MR::ViewportMask::all() );
        archObj->setFrontColor( MR::Color( MLHelpers::getConfig<MR::Color, "technical.Arch.color">() ), false );
        archObj->setArchForm( arch );
        DataModel::addArch( jawPair, archObj, jawType );
    }
}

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

struct BoundingBoxFace
{
    MR::Vector3f faceCenter, faceDiagonal;
};

BoundingBoxFace getMostAlignedFace( MR::Box3f box, MR::Vector3f direction )
{
    BoundingBoxFace res;
    // Calculate the dot product of the direction with each face normal
    float dotProducts[6];
    dotProducts[0] = MR::dot( direction, MR::Vector3f( 1, 0, 0 ) ); // +X face
    dotProducts[1] = MR::dot( direction, MR::Vector3f( -1, 0, 0 ) ); // -X face
    dotProducts[2] = MR::dot( direction, MR::Vector3f( 0, 1, 0 ) ); // +Y face
    dotProducts[3] = MR::dot( direction, MR::Vector3f( 0, -1, 0 ) ); // -Y face
    dotProducts[4] = MR::dot( direction, MR::Vector3f( 0, 0, 1 ) ); // +Z face
    dotProducts[5] = MR::dot( direction, MR::Vector3f( 0, 0, -1 ) ); // -Z face

    // Find the face with the maximum dot product
    int maxIndex = 0;
    float maxDotProduct = dotProducts[0];
    for ( int i = 1; i < 6; i++ )
    {
        if ( dotProducts[i] > maxDotProduct )
        {
            maxIndex = i;
            maxDotProduct = dotProducts[i];
        }
    }

    // Calculate the face center and diagonal
    switch ( maxIndex )
    {
    case 0: // +X face
        res.faceCenter = MR::Vector3f( box.max.x, ( box.min.y + box.max.y ) / 2, ( box.min.z + box.max.z ) / 2 );
        res.faceDiagonal = MR::Vector3f( 0, box.max.y - box.min.y, box.max.z - box.min.z );
        break;
    case 1: // -X face
        res.faceCenter = MR::Vector3f( box.min.x, ( box.min.y + box.max.y ) / 2, ( box.min.z + box.max.z ) / 2 );
        res.faceDiagonal = MR::Vector3f( 0, box.max.y - box.min.y, box.max.z - box.min.z );
        break;
    case 2: // +Y face
        res.faceCenter = MR::Vector3f( ( box.min.x + box.max.x ) / 2, box.max.y, ( box.min.z + box.max.z ) / 2 );
        res.faceDiagonal = MR::Vector3f( box.max.x - box.min.x, 0, box.max.z - box.min.z );
        break;
    case 3: // -Y face
        res.faceCenter = MR::Vector3f( ( box.min.x + box.max.x ) / 2, box.min.y, ( box.min.z + box.max.z ) / 2 );
        res.faceDiagonal = MR::Vector3f( box.max.x - box.min.x, 0, box.max.z - box.min.z );
        break;
    case 4: // +Z face
        res.faceCenter = MR::Vector3f( ( box.min.x + box.max.x ) / 2, ( box.min.y + box.max.y ) / 2, box.max.z );
        res.faceDiagonal = MR::Vector3f( box.max.x - box.min.x, box.max.y - box.min.y, 0 );
        break;
    case 5: // -Z face
        res.faceCenter = MR::Vector3f( ( box.min.x + box.max.x ) / 2, ( box.min.y + box.max.y ) / 2, box.min.z );
        res.faceDiagonal = MR::Vector3f( box.max.x - box.min.x, box.max.y - box.min.y, 0 );
        break;
    }
    return res;
}

BoundingBoxFace getMostAlignedFace( MR::ObjectMesh* oMesh, MR::Vector3f localDirection )
{
    const auto& boundingBox = oMesh->getBoundingBox();
    const auto& localBasisMostAlignedFace = getMostAlignedFace( boundingBox, localDirection );
    return localBasisMostAlignedFace;
}

// Laplacian unable to work  with full mesh. So for teeth laplacian deformer we need at least one stable point.
MR::VertBitSet getValidVertWithoutRootPoint( const DataModel::Tooth* toothLibrary )
{
    // calculates a point for fix
    const auto toothRootPoint = MR::findDirMax( -toothLibrary->getOcclusalDirection(), *toothLibrary->meshPtr() );
    auto affectedVerts = toothLibrary->meshPtr()->topology.getValidVerts();
    affectedVerts.set( toothRootPoint, false );
    return affectedVerts;
}

bool isMatched( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !DataModel::hasTeeth( jawPair ) )
        return false;

    for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jawPair ) )
    {
        if ( !tooth->isMatchedToLibraryTooth() )
            return false;
    }
    return true;
}

bool hasArchForEachAvailableJaws()
{
    if ( const auto& jawPair = DataModel::getActiveJawPair() )
    {
        const auto& availableJaws = DataModel::getActiveJawTypes();
        for ( const auto jawType : availableJaws )
        {
            if ( !DataModel::getArch( jawPair, jawType ) )
            {
                return false;
            }
        }
        return true;
    }
    return false;
}

} // namespace

static MR::VertBitSet calculateToothCrownBoundedVerts(
    const std::shared_ptr<DataModel::Crown>& crown, const std::shared_ptr<DataModel::Tooth>& tooth,
    struct CrownDetectionParams& params )
{
    const MR::Mesh& crownMesh = *crown->meshPtr();
    const MR::Mesh& toothMesh = *tooth->meshPtr();

    const MR::VertBitSet vertsByIntersectRay =
        Geometry::getMeshBoundedPointsVertBitSet( crownMesh, toothMesh, params.maxDistanceForIntersectRay, true )
            .boundedVerts;

    const MR::VertBitSet vertsByProjection =
        Geometry::getMeshBoundedPointsVertBitSet( crownMesh, toothMesh, params.maxDistanceForProjectPoint, false )
            .boundedVerts;

    return vertsByIntersectRay | vertsByProjection;
}

MR::VertBitSet MatchTeethPlugin::getMarginRegionOnToothByToothScan( const ToothID tid, bool onRootPartOnly )
{
    const auto& tooth = DataModel::getTooth( jawPair_, tid );
    const auto& crown = DataModel::getCrown( jawPair_, tid );

    auto& meshFrom = *( crown->meshPtr() );
    auto& meshTo = *( tooth->meshPtr() );

    const auto* concaveParams = params_.marginRegionOnToothByToothScanParams.useBoundaryConcaveFaces
        ? &params_.boundaryConcaveFacesParams
        : nullptr;
    MR::FaceBitSet shrinkedFromBoundaryRegion = GeometryUtils::getMeshBoundaryRegion(
        meshFrom, params_.marginRegionOnToothByToothScanParams.crownBoundarySizeInTriangles, concaveParams );

    const auto& bv = Geometry::getVertexOnBoundary( meshFrom.topology, shrinkedFromBoundaryRegion );
    MR::VertBitSet borderVBS( meshTo.topology.lastValidVert() + 1, false );
    for ( auto v : bv )
    {
        auto vv = Geometry::getBestVertexCorrespondingToPoint( meshTo, meshFrom.points[v] );
        if ( vv )
            borderVBS.set( *vv, true );
    }

    auto borderExpandedWithCrown = borderVBS;
    MR::dilateRegion(
        meshTo, borderExpandedWithCrown,
        params_.marginRegionOnToothByToothScanParams.crownProjectionOnToothDilateDistanceWithCrown );

    auto crownBitSetVBS = calculateToothCrownBoundedVerts( crown, tooth, params_.crownDetectionParams );
    MR::shrink( meshTo.topology, crownBitSetVBS );
    borderVBS = borderExpandedWithCrown;
    if ( onRootPartOnly )
    {
        auto borderExpandedWithoutCrown = borderVBS;
        MR::dilateRegion(
            meshTo, borderExpandedWithoutCrown,
            params_.marginRegionOnToothByToothScanParams.crownProjectionOnToothDilateDistanceWithoutCrown );
        borderExpandedWithoutCrown = borderExpandedWithoutCrown - crownBitSetVBS;

        borderVBS = borderExpandedWithoutCrown | borderExpandedWithCrown;

        borderVBS = borderVBS - crownBitSetVBS;
    }

    return borderVBS;
}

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
    params_ = MLHelpers::getConfig<MatchingToolMethodsParams, "technical.Plugins.Matching.MethodsParams">();
    availableLibrariesForCurrentCase_ =
        Libraries::LibrariesTeeth::instance().getAvailableLibrariesForCaseType( DataModel::getActiveCaseType() );

    jawPair_ = DataModel::getActiveJawPair();
    teethExistBeforeMatching_ = true;

    teethStatusesBackup_ =
        std::make_shared<SI::HistoryActions::TeethStatusChanged>( DataModel::getTeethIds( jawPair_ ) );
    for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jawPair_ ) )
    {
        if ( DataModel::getToothStatus( tooth ) != ToothChartStatus::Exist )
            teethExistBeforeMatching_ = false;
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

    setupMatchingActions();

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
        loadTeethFromLibrary_( *jawType );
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
            processAction( MatchingActions::occlusalBoundingBoxFaceMatch, isParallel, drawNotification, *jawType );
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

    teethStatusesBackup_->action( MR::HistoryAction::Type::Undo );
    teethStatusesBackup_.reset();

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
        processAction( MatchingActions::resetTooth, isParallel );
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
        processAction( MatchingActions::resetTooth, isParallel );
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
        processAction( MatchingActions::resetTooth, isParallel );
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
        processAction( MatchingActions::fixSelfIntersections, mainActionsIsParallel );
    }
    ImGui::SameLine();

    const std::string FitTooltip = s_tr( "Refine the fit of crowns onto the segmented surface." );
    const auto fitLabel = s_tr( "Fit" ) + "##MatchTeethPlugin";
    if ( SI::UI::buttonIconicSvg(
             SI::UI::ButtonType::Option, cFitIcon, iconSize, fitLabel.c_str(), buttonsSize2inLine,
             FitTooltip.c_str() ) )
    {
        addHistoryCheckPoint_( _t( "Fit" ) );
        processAction( MatchingActions::registration, mainActionsIsParallel );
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
            loadTeethFromLibrary_();
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, "2). occlusal Bounding Box Face Match##MatchTeethPlugin",
                 devButtonSize ) )
        {
            Logs::info( "occlusal Bounding Box Face Match tid: {}", selectedTid_.fdi() );
            processAction( MatchingActions::occlusalBoundingBoxFaceMatch, mainActionsIsParallel );
        }

        if ( SI::UI::button( SI::UI::ButtonType::Standard, "3). Registration##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( MatchingActions::registration, mainActionsIsParallel );
        }

        if ( SI::UI::button( SI::UI::ButtonType::Standard, "3a). Rescale##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( MatchingActions::rescale, mainActionsIsParallel );
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, "3b). Rescale Buccal Distal##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( MatchingActions::rescaleBuccalDistal, mainActionsIsParallel );
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, "3c). Rescale Buccal Lingual##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( MatchingActions::rescaleBuccalLingual, mainActionsIsParallel );
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, "3d). Rescale Mesial Distal##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( MatchingActions::rescaleMesialDistal, mainActionsIsParallel );
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, "4). Laplacian :: Full Crown##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( MatchingActions::laplacianFullCrownDeformation, mainActionsIsParallel );
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, "5). Laplacian :: Boundary##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( MatchingActions::laplacianBoundaryDeformation, mainActionsIsParallel );
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, "6). Laplacian :: Top Point##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( MatchingActions::laplacianTopOcclusalToothPointDeformation, mainActionsIsParallel );
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, "7). Project Point Transformation##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( MatchingActions::projectPointTransformation, mainActionsIsParallel );
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, "8). Intersect Ray Transformation##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( MatchingActions::intersectRayTransformation, mainActionsIsParallel );
        }

        if ( SI::UI::button( SI::UI::ButtonType::Standard, "Relax Soft##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( MatchingActions::relaxToothSoft, mainActionsIsParallel );
        }
        ImGui::SameLine();
        if ( SI::UI::button( SI::UI::ButtonType::Standard, "Relax Strong##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( MatchingActions::relaxToothStrong, mainActionsIsParallel );
        }

        if ( SI::UI::button( SI::UI::ButtonType::Standard, "Relax Boundary Region##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( MatchingActions::relaxBoundaryRegion, mainActionsIsParallel );
        }

        if ( SI::UI::button(
                 SI::UI::ButtonType::Standard, "Relax Boundary Region KeepVolume##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( MatchingActions::relaxBoundaryRegionRootPart, mainActionsIsParallel );
        }

        if ( SI::UI::button( SI::UI::ButtonType::Standard, "Fix Spikes##MatchTeethPlugin", devButtonSize ) )
        {
            addHistoryCheckPoint_( _t( "Fix Spikes" ) );
            processAction( MatchingActions::fixSpikes, mainActionsIsParallel );
        }

        if ( SI::UI::button( SI::UI::ButtonType::Standard, "Fix Creases##MatchTeethPlugin", devButtonSize ) )
        {
            addHistoryCheckPoint_( _t( "Fix Creases" ) );
            processAction( MatchingActions::fixCreases, mainActionsIsParallel );
        }

        if ( SI::UI::button( SI::UI::ButtonType::Standard, "Relax KV Soft##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( MatchingActions::relaxToothKeepVolumeSoft, mainActionsIsParallel );
        }
        ImGui::SameLine();
        if ( SI::UI::button( SI::UI::ButtonType::Standard, "Relax KV Strong##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( MatchingActions::relaxToothKeepVolumeStrong, mainActionsIsParallel );
        }

        if ( SI::UI::button( SI::UI::ButtonType::Standard, "Calculate crowns##MatchTeethPlugin", devButtonSize ) )
        {
            processAction( MatchingActions::calculateToothCrown, mainActionsIsParallel );
        }

        if ( SI::UI::button( SI::UI::ButtonType::Cancel, "Remove all teeth##MatchTeethPlugin", devButtonSize ) )
        {
            removeAllTeethFromCase();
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
            DebugImGuiReflection::DrawObject( "MatchingToolMethodsParams", params_ );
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
            const bool matched = isMatched( jawPair );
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
            else if ( !hasArchForEachAvailableJaws() )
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
    if ( !isActive() || !teethExistBeforeMatching_ ||
         !MLHelpers::getConfig<bool, "technical.Plugins.Matching.CutTeethRootsByGingiva">() )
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
            CutRootsByGingivaPlugin::order(
                [this, progressHolder]( const MR::Expected<void>& result )
                {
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

namespace
{
float calculateOneDimensionalRescaleFactor(
    const MR::Mesh& sourceMesh, const MR::Mesh& targetMesh, const MR::Vector3f& axisDir,
    float targetToSourceMultiplier )
{
    const float sourceSize = Geometry::getMeshPartSizeAlongAxis( sourceMesh, axisDir );
    const float targetSize = Geometry::getMeshPartSizeAlongAxis( targetMesh, axisDir );

    if ( sourceSize <= 0.0f || targetSize <= 0.0f )
        return 1.0f;

    return ( targetSize / sourceSize ) * targetToSourceMultiplier;
}
} // namespace

bool MatchTeethPlugin::rescaleOneAxis(
    const ToothID& tid, const MR::Vector3f axisDir, const OneDimensionalRescaleParams& params )
{
    const auto& tooth = DataModel::getTooth( jawPair_, tid );
    const auto& crown = DataModel::getCrown( jawPair_, tid );
    if ( !tooth || !crown )
        return false;

    if ( params.transform )
        getParentBasisMeshTransform( tooth.get() );

    const float scaleFactor = calculateOneDimensionalRescaleFactor(
        *tooth->meshPtr(), *crown->meshPtr(), axisDir, params.targetToSourceMultiplier );

    const MR::Vector3f center = tooth->getOrigin();
    const MR::AffineXf3f scaleXf = Geometry::rescaleMeshOneDimension( *tooth->meshPtr(), center, axisDir, scaleFactor );

    tooth->setXf( scaleXf * tooth->xf() );

    if ( params.transform )
        getParentBasisMeshTransform( tooth.get() );

    return true;
};

bool MatchTeethPlugin::rescaleBuccalLingual( const ToothID& tid )
{
    const auto& tooth = DataModel::getTooth( jawPair_, tid );
    if ( !tooth )
        return false;
    return rescaleOneAxis( tid, tooth->getBuccalDirection(), params_.rescaleBuccalLingualParams );
}

bool MatchTeethPlugin::rescaleMesialDistal( const ToothID& tid )
{
    const auto& tooth = DataModel::getTooth( jawPair_, tid );
    if ( !tooth )
        return false;
    return rescaleOneAxis( tid, tooth->getMesialDirection(), params_.rescaleMesialDistalParams );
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

bool MatchTeethPlugin::rescale( const ToothID& tid )
{
    constexpr bool needRescale = true;
    return registration( tid, needRescale, params_.rescale );
}

bool MatchTeethPlugin::rescaleBuccalDistal( const ToothID& tid )
{
    constexpr bool needRescale = true;
    const auto& params = params_.rescaleBucalDistal;

    const auto& tooth = DataModel::getTooth( jawPair_, tid );
    if ( !tooth )
        return false;
    else if ( params.transform )
        getParentBasisMeshTransform( tooth.get() );

    MR::AffineXf3f registrationXf = getRegistrationXfBuccalDistalScalingOnly( tid, needRescale, params );

    if ( registrationXf == MR::AffineXf3f() )
        return false;

    tooth->setXf( registrationXf );

    if ( params.transform )
        getParentBasisMeshTransform( tooth.get() );

    return true;
}

bool MatchTeethPlugin::occlusalBoundingBoxFaceMatch( const ToothID& tid )
{
    if ( !tid.isValid() )
    {
        Logs::warn( "Matching :: Tooth id invalid in occlusalBoundingBoxFaceMatch" );
        assert( false );
        return false;
    }

    const auto& tooth = DataModel::getTooth( jawPair_, tid );
    const auto& crown = DataModel::getCrown( jawPair_, tid );

    if ( !tooth || !crown )
    {
        Logs::error( "Matching :: Unable to get tooth or crown tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    const auto& jawOcclDir = DataModel::getJawOcclusalDirectionLocal( jawPair_, tid.jawType() );

    getParentBasisMeshTransform( tooth.get() ); // transform tooth mesh.
    auto toothBBOcclFace = getMostAlignedFace( tooth.get(), jawOcclDir );
    const auto& crownBBOcclFace = getMostAlignedFace( crown.get(), jawOcclDir );

    float scaleFactor = 1.0f;
    MR::AffineXf3f scaleXf;
    if ( params_.occlusalBoundingBoxFaceMatch.rescale && false )
    {
        scaleFactor = crownBBOcclFace.faceDiagonal.length() / toothBBOcclFace.faceDiagonal.length();
        scaleXf = MR::AffineXf3f::linear( MR::Matrix3f::scale( scaleFactor ) );
        tooth->setXf( scaleXf * tooth->xf() );
        getParentBasisMeshTransform( tooth.get() ); // transform tooth mesh.
        toothBBOcclFace = getMostAlignedFace( tooth.get(), jawOcclDir ); // update occlusal face after transformation
        Logs::info(
            "Matching :: occlusalBoundingBoxFaceMatch :: rescale tooth tid:{} scaleFactor:{}", tid.fdi(), scaleFactor );
    }

    MR::AffineXf3f translationXf =
        MR::AffineXf3f::translation( crownBBOcclFace.faceCenter - toothBBOcclFace.faceCenter );
    tooth->setXf( translationXf * tooth->xf() );
    getParentBasisMeshTransform( tooth.get() ); // transform tooth mesh.
    Logs::info(
        "Matching :: occlusalBoundingBoxFaceMatch :: translate tooth tid:{} distance:{}", tid.fdi(),
        translationXf.b.length() );

    return true;
}

bool MatchTeethPlugin::registration( const ToothID& tid )
{
    constexpr bool needRescale = false;
    return registration( tid, needRescale, params_.registration );
}

MR::AffineXf3f MatchTeethPlugin::getRegistrationXf(
    const ToothID& tid, bool needRescale, const RegistrationParams& params )
{
    if ( !tid.isValid() )
    {
        Logs::warn( "Matching :: getRegistrationXf :: Tooth id invalid tid: {}", tid.fdi() );
        assert( false );
        return MR::AffineXf3f();
    }

    const auto& tooth = DataModel::getTooth( jawPair_, tid );
    const auto& crown = DataModel::getCrown( jawPair_, tid );

    if ( !tooth || !crown )
    {
        Logs::error( "Matching :: getRegistrationXf :: Unable to get tooth or crown tid: {}", tid.fdi() );
        assert( false );
        return MR::AffineXf3f();
    }

    MR::ICPProperties icpProp;
    icpProp.iterLimit = params.maxIteration;
    icpProp.cosThreshold = params.cosThreshold;
    icpProp.distThresholdSq = params.ICP_matchTwoObjectsMaxDistance * params.ICP_matchTwoObjectsMaxDistance;
    icpProp.method = params.method;
    icpProp.icpMode = params.enableRotationInFit ? MR::ICPMode::AnyRigidXf : MR::ICPMode::TranslationOnly;
    icpProp.farDistFactor = params.farDistFactor;
    icpProp.exitVal = params.exitVal;
    icpProp.mutualClosest = params.mutualPoints;

    const MR::Mesh& toothMesh = *tooth->meshPtr();
    const MR::Mesh& crownMesh = *crown->meshPtr();

    if ( needRescale )
        icpProp.icpMode = MR::ICPMode::RigidScale;

    const MR::FaceBitSet& crownBitSet =
        tooth->getCrownFaces() ? *tooth->getCrownFaces() : toothMesh.topology.getValidFaces();
    const MR::MeshPart toothCrownPart( toothMesh, &crownBitSet );

    auto icp = std::make_unique<MR::ICP>(
        crownMesh, toothCrownPart, crown->xf(), tooth->xf(), crownMesh.topology.getValidVerts(),
        toothMesh.topology.getValidVerts() );

    icp->setParams( icpProp );

    return icp->calculateTransformation().inverse();
}

namespace
{
int getBasisAxisIndexForGivenDirection( const MR::Vector3f& dir )
{
    constexpr float threshold = 0.98f;
    for ( int i = 0; i < 3; ++i )
    {
        if ( std::abs( dir[i] ) > threshold )
            return i;
    }
    return -1;
}
} // namespace

MR::AffineXf3f MatchTeethPlugin::getRegistrationXfBuccalDistalScalingOnly(
    const ToothID& tid, bool needRescale, const RegistrationParams& params )
{
    MR::AffineXf3f xf = getRegistrationXf( tid, needRescale, params );

    if ( xf == MR::AffineXf3f() )
        return xf;

    // Get the occlusion direction
    MR::Vector3f occlusalDirection = *jawPair_->getGlobalOcclusalDirection();

    // Rotation and scaling decomposition
    MR::Matrix3f rotation, scaling;
    MR::decomposeMatrix3( xf.A, rotation, scaling );

    // Remove scaling in occlusion direction
    int occlusalAxisIndex = getBasisAxisIndexForGivenDirection( occlusalDirection );
    if ( occlusalAxisIndex >= 0 && occlusalAxisIndex < 3 )
        scaling[occlusalAxisIndex][occlusalAxisIndex] = 1.0f;

    // Form a new transformation without scaling along the occlusion axis
    return MR::AffineXf3f( rotation * scaling, xf.b );
}

bool MatchTeethPlugin::registration( const ToothID& tid, bool needRescale, const RegistrationParams& params )
{
    const auto& tooth = DataModel::getTooth( jawPair_, tid );
    if ( !tooth )
        return false;
    else if ( params.transform )
        getParentBasisMeshTransform( tooth.get() );

    MR::AffineXf3f registrationXf = getRegistrationXf( tid, needRescale, params );

    if ( registrationXf == MR::AffineXf3f() )
        return false;

    tooth->setXf( registrationXf );

    if ( params.transform )
        getParentBasisMeshTransform( tooth.get() );

    return true;
}

bool MatchTeethPlugin::laplacianTopocclusalToothPointDeformation( const ToothID& tid )
{
    if ( !tid.isValid() )
    {
        Logs::warn( "Matching :: laplacianTopocclusalToothPointDeformation :: Tooth id invalid tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    auto tooth = DataModel::getTooth( jawPair_, tid ).get();
    const auto crown = DataModel::getCrown( jawPair_, tid ).get();

    if ( !tooth || !crown )
    {
        Logs::error(
            "Matching :: laplacianTopocclusalToothPointDeformation :: Unable to get tooth or crown tid: {}",
            tid.fdi() );
        assert( false );
        return false;
    }

    const auto& upDirection = tooth->getOcclusalDirection();
    Geometry::laplacianAttractionTopPoint( crown, tooth, upDirection, Geometry::BasisType::Parent );

    tooth->setDirtyFlags( MR::DIRTY_ALL );

    return true;
}

bool MatchTeethPlugin::laplacianFullCrownDeformation( const ToothID& tid )
{
    if ( !tid.isValid() )
    {
        Logs::warn( "Matching :: laplacianFullCrownDeformation :: Tooth id invalid tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    auto tooth = DataModel::getTooth( jawPair_, tid ).get();
    const auto crown = DataModel::getCrown( jawPair_, tid ).get();

    if ( !tooth || !crown )
    {
        Logs::error( "Matching :: laplacianFullCrownDeformation :: Unable to get tooth or crown tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    const auto* concaveParams =
        params_.laplacianFullCrownParams.useBoundaryConcaveFaces ? &params_.boundaryConcaveFacesParams : nullptr;
    const auto crownBoundary = GeometryUtils::getMeshBoundaryRegion(
        *crown->meshPtr(), params_.laplacianFullCrownParams.shrinkFromBoundary, concaveParams );

    Geometry::laplacianAttractionFullMesh(
        crown, tooth, getValidVertWithoutRootPoint( tooth ), crownBoundary, params_.laplacianFullCrownParams.sampling,
        Geometry::BasisType::Parent );

    tooth->setDirtyFlags( MR::DIRTY_ALL );

    return true;
}

bool MatchTeethPlugin::laplacianBoundaryDeformation( const ToothID tid )
{
    if ( !tid.isValid() )
    {
        Logs::warn( "Matching :: laplacianFullCrownDeformation :: Tooth id invalid tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    auto tooth = DataModel::getTooth( jawPair_, tid ).get();
    const auto crown = DataModel::getCrown( jawPair_, tid ).get();

    if ( !tooth || !crown )
    {
        Logs::error( "Matching :: laplacianFullCrownDeformation :: Unable to get tooth or crown tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    const auto* concaveParams =
        params_.laplacianBoundaryParams.useBoundaryConcaveFaces ? &params_.boundaryConcaveFacesParams : nullptr;
    const auto crownBoundary = GeometryUtils::getMeshBoundaryRegion(
        *crown->meshPtr(), params_.laplacianBoundaryParams.shrinkFromBoundary, concaveParams );

    Geometry::laplacianAttractionBoundary(
        crown, tooth, getValidVertWithoutRootPoint( tooth ), crownBoundary, params_.laplacianBoundaryParams.sampling,
        Geometry::BasisType::Parent );

    tooth->setDirtyFlags( MR::DIRTY_ALL );

    return true;
}

bool MatchTeethPlugin::removeToothFromCase( const ToothID& tid )
{
    Logs::debug( "Remove from tooth from case. fdi:{}", tid.fdi() );
    DataModel::removeTooth( DataModel::getActiveJawPair(), tid );
    return true;
}

void MatchTeethPlugin::loadTeethFromLibrary_( const JawType jawType )
{
    const auto& library = getStoreLibrary_();

    if ( !library )
    {
        MLHelpers::fatalError( "Matching :: resetTooth :: Unable to library" );
    }

    for ( const std::shared_ptr<DataModel::Crown>& crown : DataModel::getCrowns( jawPair_, jawType ) )
    {
        const auto tid = crown->getToothID();
        const auto& libTooth = DataModel::getTooth( library, tid );
        if ( libTooth )
            libTooth->setAncillary( false );
        else
        {
            const std::string error = fmt::format(
                "Matching :: loadTeethFromLibrary :: Failed to load tooth from library fdi:{}", tid.fdi() );
            MLHelpers::fatalError( error );
        }

        Logs::info( "Copy library tooth to case. fdi:{}", tid.fdi() );
        DataModel::addTooth( jawPair_, std::dynamic_pointer_cast<DataModel::Tooth>( libTooth->clone() ) );
        alignJawPair( tid, libTooth );
    }
}

MR::FaceBitSet MatchTeethPlugin::calculateToothCrownFaces( const ToothID tid )
{
    const auto& tooth = DataModel::getTooth( jawPair_, tid );
    const auto& crown = DataModel::getCrown( jawPair_, tid );

    if ( !tooth || !crown )
    {
        Logs::error( "Matching :: calculateTeethCrowns :: Unable to get tooth or crown tid: {}", tid.fdi() );
        assert( false );
        return {};
    }

    const MR::Mesh& toothMesh = *tooth->meshPtr();

    // true, if open, i.e., valid
    auto openMeshCheck = [&toothMesh, &tid]( const MR::FaceBitSet& crownFaces, std::string_view when ) -> bool
    {
        MR::Mesh crownMesh;
        crownMesh.addMeshPart( { toothMesh, &crownFaces } );
        if ( crownMesh.topology.isClosed() )
        {
            Logs::error( "Closed crown area defined after {} for tooth #{}.", when, toString( tid ) );
            return false;
        }
        return true;
    };

    const int expandValue = params_.crownDetectionParams.ipRegionFillExpand;
    const int shrinkValue = params_.crownDetectionParams.ipRegionFillShrink;

    const MR::VertBitSet crownVerts = calculateToothCrownBoundedVerts( crown, tooth, params_.crownDetectionParams );
    // impossible to be closed initially
    MR::FaceBitSet crownRegion = MR::getIncidentFaces( toothMesh.topology, crownVerts );
    crownRegion &= toothMesh.topology.getValidFaces(); // validify
    MR::FaceBitSet crownRegionBackup = crownRegion;

    bool fallbackNeededAfterExpand = false; // very unlikely here
    MR::expand( toothMesh.topology, crownRegion, expandValue );
    if ( openMeshCheck( crownRegion, "1st expand" ) )
    {
        crownRegionBackup = crownRegion; // valid
    }
    else
    {
        crownRegion = crownRegionBackup; // fallback
        fallbackNeededAfterExpand = true;
    }

    // sometimes we have more (than one) holes in the crown-faces bitset (e.g. SI-1962, UR7)
    // so it might be useful to "fill" small ones (keeping the largest one)
    // it's best to do it in-between expand-shrink procedure
    // the result bitset might be closed if there is a tunnel on the mesh (also very unlikely)
    GeometryUtils::floodFillHolesExceptLargestInsideRegion( toothMesh, crownRegion );
    if ( openMeshCheck( crownRegion, "flood filling holes" ) )
    {
        crownRegionBackup = crownRegion; // valid
    }
    else
    {
        crownRegion = crownRegionBackup; // fallback
    }

    if ( !fallbackNeededAfterExpand )
    {
        MR::shrink( toothMesh.topology, crownRegion, shrinkValue );

        { // 2nd improvement to get a better border (for further margin generation)
            MR::expand( toothMesh.topology, crownRegion, expandValue );
            if ( openMeshCheck( crownRegion, "2nd expand" ) )
            {
                // EK: intentionally using expand-value for not to make difference at more than one row of triangles
                MR::shrink( toothMesh.topology, crownRegion, expandValue );
            }
            else
            {
                crownRegion = crownRegionBackup; // fallback
            }
        }
    }

    return crownRegion;
}

bool MatchTeethPlugin::calculateAndSetTeethCrowns( const ToothID tid )
{
    const auto& tooth = DataModel::getTooth( jawPair_, tid );
    tooth->setCrownFaces( calculateToothCrownFaces( tid ) );
    return true;
}

bool MatchTeethPlugin::alignJawPair( const ToothID tid, const std::shared_ptr<DataModel::Tooth>& libTooth )
{
    const auto& tooth = DataModel::getTooth( jawPair_, tid );

    if ( tooth && libTooth )
    {
        tooth->setWorldXf( libTooth->worldXf() );
    }
    else
    {
        Logs::warn( "Failed to align case and library O/F directions, requested fdi:{}", tid.fdi() );
        return false;
    }

    return true;
}

bool MatchTeethPlugin::removeAllTeethFromCase()
{
    Logs::info( "Matching :: remove all teeth from case" );
    bool isRealRemove = false;
    for ( auto type : { JawType::Upper, JawType::Lower } )
    {
        auto objTeeth = DataModel::getTeethTree( jawPair_, type );
        if ( objTeeth )
        {
            objTeeth->detachFromParent();
            isRealRemove = true;
        }
    }
    return isRealRemove;
}

bool MatchingTools::fixSelfIntersectionsOnTooth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& tid,
    const FixSelfIntersections::RelaxSelfIntersectionsParams& fixSelfIntersectionsParams )
{
    if ( !tid.isValid() )
    {
        Logs::warn( "Matching :: relaxTooth :: Tooth id invalid tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    auto tooth = DataModel::getTooth( jawPair, tid ).get();

    if ( !tooth )
    {
        Logs::error( "Matching :: relaxTooth :: Unable to get tooth or crown tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    FixSelfIntersections::relaxSelfIntersections( *tooth->varMesh(), fixSelfIntersectionsParams );
    tooth->setDirtyFlags( MR::DIRTY_ALL );

    return true;
}

bool MatchTeethPlugin::fixSelfIntersections( const ToothID& tid )
{
    return MatchingTools::fixSelfIntersectionsOnTooth( jawPair_, tid, params_.fixSelfIntersectionsParams );
}

bool MatchingTools::fixSpikesOnTooth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& tid,
    const FixSelfIntersections::RelaxSpikesParams& fixSpikeParams )
{
    if ( !tid.isValid() )
    {
        Logs::warn( "Matching :: relaxTooth :: Tooth id invalid tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    auto tooth = DataModel::getTooth( jawPair, tid ).get();

    if ( !tooth )
    {
        Logs::error( "Matching :: relaxTooth :: Unable to get tooth or crown tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    FixSelfIntersections::relaxSpikes( tooth->varMesh().get(), fixSpikeParams );
    tooth->setDirtyFlags( MR::DIRTY_MESH );

    return true;
}

bool MatchTeethPlugin::fixSpikes( const ToothID& tid )
{
    return MatchingTools::fixSpikesOnTooth( jawPair_, tid, params_.fixSpikeParams );
}

bool MatchingTools::fixCreasesOnTooth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& tid,
    const FixSelfIntersections::RelaxCreasesParams& fixCreasesParams )
{
    if ( !tid.isValid() )
    {
        Logs::warn( "Matching :: relaxTooth :: Tooth id invalid tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    auto tooth = DataModel::getTooth( jawPair, tid ).get();

    if ( !tooth )
    {
        Logs::error( "Matching :: relaxTooth :: Unable to get tooth or crown tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    FixSelfIntersections::relaxCreases( tooth->varMesh().get(), fixCreasesParams );
    tooth->setDirtyFlags( MR::DIRTY_MESH );

    return true;
}

bool MatchTeethPlugin::fixCreases( const ToothID& tid )
{
    return MatchingTools::fixCreasesOnTooth( jawPair_, tid, params_.fixCreasesParams );
}

bool MatchingTools::fixAllTopologicalProblemsOnTooth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& tid,
    const MatchingToolMethodsParams& methodsParams )
{
    bool result = true;
    result = fixSelfIntersectionsOnTooth( jawPair, tid, methodsParams.fixSelfIntersectionsParams ) && result;
    result = fixSpikesOnTooth( jawPair, tid, methodsParams.fixSpikeParams ) && result;
    result = fixCreasesOnTooth( jawPair, tid, methodsParams.fixCreasesParams ) && result;
    return result;
}

bool MatchTeethPlugin::fixAllTopologicalProblems( const ToothID& tid )
{
    bool result = true;
    result = fixSelfIntersections( tid ) && result;
    result = fixSpikes( tid ) && result;
    result = fixCreases( tid ) && result;

    return result;
}

bool MatchTeethPlugin::resetTooth( const ToothID& tid )
{
    const auto& library = getStoreLibrary_();

    if ( !library )
    {
        MLHelpers::fatalError( "Matching :: resetTooth :: Unable to library" );
    }
    auto tooth = DataModel::getTooth( jawPair_, tid );
    const auto libTooth = DataModel::getTooth( library, tid );
    if ( tooth && libTooth )
    {
        auto newTooth = std::dynamic_pointer_cast<DataModel::Tooth>( libTooth->cloneTree() );
        DataModel::addTooth( jawPair_, newTooth );
        alignJawPair( tid, libTooth );
        matchingActions_[MatchingActions::occlusalBoundingBoxFaceMatch]( tid );
    }
    else
        return false;

    return true;
}

bool MatchTeethPlugin::relaxTooth( const ToothID& tid, const RelaxToothParams& relaxToothParams )
{
    if ( !tid.isValid() )
    {
        Logs::warn( "Matching :: relaxTooth :: Tooth id invalid tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    auto tooth = DataModel::getTooth( jawPair_, tid ).get();

    if ( !tooth )
    {
        Logs::error( "Matching :: relaxTooth :: Unable to get tooth or crown tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    MR::VertBitSet relaxRegion;
    switch ( relaxToothParams.regionType )
    {
    case RelaxToothParams::UsedRegion::FullMesh:
        relaxRegion = getValidVertWithoutRootPoint( tooth );
        break;
    case RelaxToothParams::UsedRegion::FullCrownBoundary:
        relaxRegion = getMarginRegionOnToothByToothScan( tooth->getToothID(), false );
        break;
    case RelaxToothParams::UsedRegion::CrownBoundaryOnRoot:
        relaxRegion = getMarginRegionOnToothByToothScan( tooth->getToothID(), true );
        break;
    default:
        break;
    }

    if ( relaxToothParams.keepVolume )
        MR::relaxKeepVolume(
            *tooth->varMesh(),
            MLHELPERS_ADJUST(
            MR::MeshRelaxParams{}, _.iterations = relaxToothParams.relaxCount, _.region =
    &relaxRegion ) );
    else
        MR::relax(
            *tooth->varMesh(),
            MLHELPERS_ADJUST( MR::MeshRelaxParams{}, _.iterations =
    relaxToothParams.relaxCount, _.region = &relaxRegion ) );

    tooth->setDirtyFlags( MR::DIRTY_ALL );
    return true;
}

std::function<void()> MatchTeethPlugin::matchAction_( std::function<void()> mainThreadPostProcessing )
{
    currentStep_ = 0;
    const auto progress = MR::ProgressBar::callBackSetProgress;
    auto matchToothActions = MLHelpers::getConfig<MatchingSteps, "technical.Plugins.Matching.MatchToothSteps">();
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
    MatchingActions action, bool parallel /*= true*/, bool drawNotification /*= true*/,
    const JawType jawType /*= JawType::Unknown*/, MR::ProgressCallback progressCb /*= {}*/,
    bool runBeforeAfterCallbacks /* = true*/ )
{
    if ( runBeforeAfterCallbacks && callbackActionBefore_ )
        callbackActionBefore_();

    auto doAction = [this, action]( const ToothID& tid )
    {
        if ( tid.isValid() )
        {
            matchingActions_[action]( tid );
            DataModel::getTooth( jawPair_, tid )->setDirtyFlags( MR::DIRTY_ALL );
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
    if ( jawPair && !hasArchForEachAvailableJaws() )
    {
        sAddTeethArches( jawPair );
    }
}

bool MatchTeethPlugin::perPointsTransformation( const ToothID tid, bool useIntersectRay )
{
    if ( !tid.isValid() )
    {
        Logs::warn( "Matching :: projectPointTransformation :: Tooth id invalid tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    auto tooth = DataModel::getTooth( jawPair_, tid ).get();
    const auto crown = DataModel::getCrown( jawPair_, tid ).get();

    if ( !tooth || !crown )
    {
        Logs::error( "Matching :: projectPointTransformation :: Unable to get tooth or crown tid: {}", tid.fdi() );
        assert( false );
        return false;
    }

    const auto& projectionTransformationParams = useIntersectRay ? params_.intersectRayObjectTransformationParams
                                                                 : params_.projectPointObjectTransformationParams;

    const auto* concaveParams =
        projectionTransformationParams.useBoundaryConcaveFaces ? &params_.boundaryConcaveFacesParams : nullptr;
    const auto crownBoundary = GeometryUtils::getMeshBoundaryRegion(
        *crown->meshPtr(), projectionTransformationParams.shrinkFromBoundaryHops, concaveParams );

    Geometry::projectPointObjectTransformationWithIntersectRayControll(
        crown, tooth, projectionTransformationParams, Geometry::BasisType::Parent, crownBoundary );

    tooth->setDirtyFlags( MR::DIRTY_ALL );

    return true;
}

void MatchTeethPlugin::createRoots_()
{
    if ( callbackActionBefore_ )
        callbackActionBefore_();

    removeAllTeethFromCase();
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
                                teeth[index + shift] = createRootForCrown_( crownObj, occlusalDir );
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
                                createToothObj_( teeth[i + shift], crownObj, occlusalDir, jawObj );
                            }
                        }
                        sAddTeethArches( DataModel::getActiveJawPair() );

                        shift += crowns.size();
                    }
                }
                if ( callbackActionAfter_ )
                    callbackActionAfter_();
            };
        } );
}

void MatchTeethPlugin::createToothObj_(
    std::shared_ptr<MR::Mesh> toothMesh, const std::shared_ptr<DataModel::Crown>& crown,
    const MR::Vector3f& occlusalDir, const std::shared_ptr<DataModel::JawScan>& jaw )
{
    std::shared_ptr<DataModel::Tooth> toothObj = std::make_shared<DataModel::Tooth>();
    toothObj->setMesh( toothMesh );
    std::ostringstream nameStr;
    nameStr << "Tooth " << crown->getToothID().fdi();
    toothObj->setName( nameStr.str() );
    toothObj->setToothID( crown->getToothID() );
    toothObj->setVisible( true );
    toothObj->setOcclusalDirection( occlusalDir );
    auto center = toothMesh->getBoundingBox().center();
    auto jawCenter = jaw->meshPtr()->getBoundingBox().center();
    auto occlusalPlane = MR::Plane3f::fromDirAndPt( occlusalDir, { 0, 0, 0 } );
    auto buccalDir = ( occlusalPlane.project( center ) - occlusalPlane.project( jawCenter ) ).normalized();
    toothObj->setBuccalDirection( buccalDir );
    DataModel::addTooth( DataModel::getActiveJawPair(), toothObj );
}

bool MatchTeethPlugin::onMouseDown_( MR::MouseButton btn, int /*modifiers*/ )
{
    if ( btn == MR::MouseButton::Left )
        selectPickedTooth_();

    return false;
}

std::shared_ptr<MR::Mesh> MatchTeethPlugin::createRootForCrown_(
    const std::shared_ptr<DataModel::Crown>& crown, const MR::Vector3f& occlusalDir )
{
    const auto& toothMesh = std::make_shared<MR::Mesh>( *crown->meshPtr() );

    auto holes = toothMesh->topology.findHoleRepresentiveEdges();

    // find largest hole
    std::sort(
        holes.begin(), holes.end(),
        [&]( const auto& a, const auto& b ) { return toothMesh->holePerimeter( a ) > toothMesh->holePerimeter( b ); } );

    auto edge = holes[0];

    if ( !edge.valid() || toothMesh->topology.left( edge ).valid() )
        assert( false );

    MR::FillHoleNicelySettings settings{
        .triangulateParams =
            { .metric = MR::getComplexFillMetric( *toothMesh, edge ),
              .multipleEdgesResolveMode = MR::FillHoleParams::MultipleEdgesResolveMode::Strong,
              .maxPolygonSubdivisions = 20 },
        .triangulateOnly = false,
        .subdivideSettings = { .maxEdgeLen = 0, .maxEdgeSplits = 20'000 },
        .smoothCurvature = true,
        .smoothSettings = { .edgeWeights = MR::EdgeWeights::Cotan },
    };
    const auto& newFaces = MR::fillHoleNicely( *toothMesh, edge, settings );

    auto laplacian = std::make_shared<MR::Laplacian>( *toothMesh );
    laplacian->init( MR::getInnerVerts( toothMesh->topology, newFaces ), MR::EdgeWeights::Cotan );

    MR::VertBitSet boundaryVertIdsOnPick = MR::VertBitSet( toothMesh->topology.vertSize() );
    MR::VertCoords boundaryCoordsOnPick = MR::VertCoords( toothMesh->topology.vertSize() );
    const std::vector<MR::EdgeLoop> res = MR::findLeftBoundary( toothMesh->topology, newFaces );
    for ( const MR::EdgeLoop& eloop : res )
    {
        for ( MR::EdgeId e : eloop )
        {
            const MR::VertId v = toothMesh->topology.dest( e );
            boundaryVertIdsOnPick.set( v );
            boundaryCoordsOnPick[v] = toothMesh->points[v];
        }
    }

    for ( const MR::VertId v : boundaryVertIdsOnPick )
    {
        laplacian->fixVertex( v, boundaryCoordsOnPick[v] );
    }

    auto center = toothMesh->getBoundingBox().center();
    auto mir = MR::rayMeshIntersect( *toothMesh, MR::Line3f{ center, -occlusalDir } );

    if ( mir )
    {
        auto vert = toothMesh->getClosestVertex( mir.mtp( toothMesh->topology ) );
        auto initPos = toothMesh->points[vert];
        laplacian->fixVertex( vert, initPos - occlusalDir * 4.f );
        laplacian->apply();
    }

    return toothMesh;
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
            isSuccess = fixIntersections( tid1, tid2, autoMode, forceResolve ) && isSuccess;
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

namespace
{

// ipVerstFreeFromCrownTooth -- This is a region on the tooth located in the inaccessible to the IP scanner area
// between the teeth. Therefore, these vertices are simply taken from the library tooth. But there is no actual data
// on the scan, therefore (formally) they are completely artificial. Therefore, these are the vertices that can be
// moved to regulate the IP contacts.
MR::VertBitSet prepareVertBitSetForInterproximalContactFix(
    DataModel::Tooth* tooth, DataModel::Crown* crown, const InterproximalAreaDetectionParams& params, bool force )
{
    MR::VertBitSet ipVerstFreeFromCrownTooth;
    // In force mode we do not protect crown and use full mesh for resolve IP contact.
    if ( force )
    {
        ipVerstFreeFromCrownTooth = tooth->meshPtr()->topology.getValidVerts();
    }
    else
    {
        const MR::Mesh& crownMesh = *crown->meshPtr();
        const MR::Mesh& toothMesh = *tooth->meshPtr();

        const MR::VertBitSet intersectRayRegion =
            Geometry::getMeshBoundedPointsVertBitSet( crownMesh, toothMesh, params.maxDistanceForIntersectRay, true )
                .boundedVerts;
        const MR::VertBitSet projectPointRegion =
            Geometry::getMeshBoundedPointsVertBitSet( crownMesh, toothMesh, params.maxDistanceForProjectPoint, false )
                .boundedVerts;

        ipVerstFreeFromCrownTooth = intersectRayRegion | projectPointRegion;

        MR::shrink( toothMesh.topology, ipVerstFreeFromCrownTooth, params.ipRegionShrinkSize );

        ipVerstFreeFromCrownTooth = ipVerstFreeFromCrownTooth.flip() & toothMesh.topology.getValidVerts();
    }

    // tooth->selectFaces( getIncidentFaces( toothMesh.topology, ipVerstFreeFromCrownTooth ) );
    return ipVerstFreeFromCrownTooth;
}

void interproximalIntersectionCorrectionUsingRelax(
    DataModel::Tooth* tooth, int relaxHops, const Geometry::MeshIntersectionResult& intersection,
    const MR::VertBitSet& ipVerstFreeFromCrownTooth )
{
    MR::VertBitSet ipRegionForRelaxObj = intersection.crossingRegion & ipVerstFreeFromCrownTooth;

    relax(
        *tooth->varMesh(),
        MLHELPERS_ADJUST(
                        MR::MeshRelaxParams{}, _.iterations  = relaxHops,
                        _.region = &ipRegionForRelaxObj ) );

    tooth->varMesh()->invalidateCaches();
}

void postFixIntersectionIPRegionBoundarySmooth(
    DataModel::Tooth* tooth, const MR::VertBitSet& movedRegion,
    const PostFixIntersectionIPRegionBoundarySmoothParams& params )
{
    if ( !tooth || !params.enabled )
        return;

    if ( movedRegion.none() )
        return;

    auto toothMesh = tooth->varMesh();
    if ( !toothMesh )
        return;

    const auto& topology = toothMesh->topology;

    auto movedRegionInnerRegionFBS = MR::getInnerFaces( topology, movedRegion );
    MR::VertBitSet boundaryRegion = Geometry::getVertexOnBoundary( topology, movedRegionInnerRegionFBS );
    if ( boundaryRegion.none() )
        return;

    MR::VertBitSet smoothRegion = boundaryRegion;

    if ( params.expandHops > 0 )
        MR::expand( topology, smoothRegion, params.expandHops );

    smoothRegion &= topology.getValidVerts();

    if ( smoothRegion.none() )
        return;

    if ( params.keepVolume )
    {
        MR::relaxKeepVolume(
            *toothMesh,
            MLHELPERS_ADJUST(
                MR::MeshRelaxParams{},
                _.iterations = params.relaxIterations,
                _.region = &smoothRegion,
                _.hardSmoothTetrahedrons = params.hardSmoothTetrahedrons ) );
    }
    else
    {
        MR::relax(
            *toothMesh,
            MLHELPERS_ADJUST(
                MR::MeshRelaxParams{},
                _.iterations = params.relaxIterations,
                _.region = &smoothRegion,
                _.hardSmoothTetrahedrons = params.hardSmoothTetrahedrons ) );
    }

    toothMesh->invalidateCaches();
}

void twoTeethInterproximalIntersectionCorrectionUsingRelax(
    DataModel::Tooth* tooth1, DataModel::Tooth* tooth2, int maxLoops, int relaxHops,
    const Geometry::MeshIntersectionResult& intersection12, const Geometry::MeshIntersectionResult& intersection21,
    const MR::VertBitSet& ipVerstFreeFromCrownTooth1, const MR::VertBitSet& ipVerstFreeFromCrownTooth2 )
{
    for ( auto i = 0; i < maxLoops; ++i )
    {
        // Possible TODO. Following main login better to check minimal distance less than
        // `minimalDistanceForForceCorrection`, but it is not so fast as just check CollidingTriangles
        const auto collision = MR::findCollidingTriangles( *tooth1->meshPtr(), *tooth2->meshPtr() );
        if ( collision.size() > 0 )
        {
            interproximalIntersectionCorrectionUsingRelax(
                tooth1, relaxHops, intersection12, ipVerstFreeFromCrownTooth1 );
            interproximalIntersectionCorrectionUsingRelax(
                tooth2, relaxHops, intersection21, ipVerstFreeFromCrownTooth2 );
        }
    }
}

void interproximalIntersectionCorrectionUsingLaplacian(
    DataModel::Tooth* tooth, MR::VertBitSet ipRegionForLaplacianObj1, const MR::VertBitSet ipVerstFreeFromCrownTooth1,
    const Geometry::MeshIntersectionResult& intersection12, bool bothContactsNonMovable, int stage,
    const MR::Vector3f& middlePoint, const MR::Vector3f& ipDirection,
    const InterproximalIntersectionLaplacianParams& params )
{
    // Then use laplacian to set up two closest point into the same position, the effect must be pretty minimal
    ipRegionForLaplacianObj1.set( intersection12.deepestPoint, true );

    MR::dilateRegion( *tooth->meshPtr(), ipRegionForLaplacianObj1, params.laplacianIPAdjustDilateMM );

    MR::expand( tooth->meshPtr()->topology, ipRegionForLaplacianObj1, params.laplacianIPAdjustExpandHops );

    ipRegionForLaplacianObj1 = ( ipRegionForLaplacianObj1 & ipVerstFreeFromCrownTooth1 );

    if ( bothContactsNonMovable )
    {
        auto obligatoryRegion1 = intersection12.crossingRegion;
        expand( tooth->meshPtr()->topology, obligatoryRegion1, 1 );
        ipRegionForLaplacianObj1 = ( ipRegionForLaplacianObj1 & ipVerstFreeFromCrownTooth1 ) | obligatoryRegion1;
    }

#if 0
    //  TODO Remove debug
    tooth->selectFaces( getIncidentFaces( tooth->meshPtr()->topology, ipRegionForLaplacianObj1 ) );
#endif

    // Preparing and apply laplacian for both objects
    std::unique_ptr<MR::Laplacian> laplacian1;
    laplacian1 = std::make_unique<MR::Laplacian>( *tooth->varMesh() );
    laplacian1->init( ipRegionForLaplacianObj1, MR::EdgeWeights::Unit );

    // In case of positive distance artificially creating an intersection and then fix it again. It turns out
    // much more anatomically.
    if ( ( intersection12.minDist < 0.0f ) || ( stage != 0 ) )
    {
        laplacian1->fixVertex( intersection12.deepestPoint, middlePoint );
    }
    else
    {
        // Create an artificial intersection which will be fix in a next stage
        // For exceed an area of a contact spot.
        // Use it for more less significant IP contact only.
        float artificialIntersectionForPositiveContacts =
            ( intersection12.deepestPoint > params.maxDistanceForUseArtificialIntersection )
            ? params.artificialIntersectionForPositiveContacts
            : 0.0f;

        laplacian1->fixVertex(
            intersection12.deepestPoint, middlePoint - ipDirection * artificialIntersectionForPositiveContacts );
    }
    laplacian1->apply();
}

} // namespace

void MatchTeethPlugin::drawFixIntersectionTable_()
{
    MatchingTools::drawFixIntersectionTable(
        jawPair_,
        [this]( ToothID tid1, ToothID tid2 )
        {
            constexpr bool autoMode = false;
            constexpr bool forceResolve = true;
            fixIntersections( tid1, tid2, autoMode, forceResolve );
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

bool MatchingTools::fixIntersectionsForContact(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& tid1, const ToothID& tid2,
    const FixInterproximalIntersectionParams& fixInterproximalIntersectionParams, const bool autoMode /*= false*/,
    const bool force /*= false*/ )
{
    Logs::debug( "MatchTeethPlugin :: fixIntersections  tid1: {}.  tid2: {}. ", tid1.fdi(), tid2.fdi() );

    if ( !tid1.isValid() || !tid2.isValid() )
    {
        Logs::warn( "Matching :: fixIntersections :: Tooth id invalid tid1: {} or tid2:{}.", tid1.fdi(), tid2.fdi() );
        assert( false );
        return false;
    }

    auto tooth1 = DataModel::getTooth( jawPair, tid1 ).get();
    auto tooth2 = DataModel::getTooth( jawPair, tid2 ).get();
    auto crown1 = DataModel::getCrown( jawPair, tid1 ).get();
    auto crown2 = DataModel::getCrown( jawPair, tid2 ).get();
    if ( !tooth1 || !tooth2 || !crown1 || !crown2 )
    {
        Logs::error(
            "Matching :: fixIntersections :: Unable to get tooth or crown  tid1: {} or tid2: {}",
            tooth1->getToothID().fdi(), tooth2->getToothID().fdi() );
        assert( false );
        return false;
    }

    const auto& tooth1Mesh = getParentBasisMeshTransform( tooth1 );
    const auto& tooth2Mesh = getParentBasisMeshTransform( tooth2 );

    Geometry::MeshIntersectionResult intersection12, intersection21;

    // ipVerstFreeFromCrownTooth -- This is a region on the tooth located in the inaccessible to the IP scanner area
    // between the teeth. Therefore, these vertices are simply taken from the library tooth. But there is no actual
    // data on the scan, therefore (formally) they are completely artificial. Therefore, these are the vertices that
    // can be moved to regulate the IP contacts.

    auto ipVerstFreeFromCrownTooth1 = prepareVertBitSetForInterproximalContactFix(
        tooth1, crown1, fixInterproximalIntersectionParams.interproximalAreaDetectionParams, force );

    auto ipVerstFreeFromCrownTooth2 = prepareVertBitSetForInterproximalContactFix(
        tooth2, crown2, fixInterproximalIntersectionParams.interproximalAreaDetectionParams, force );

    // If contact < 0 then artificially create teeth intersection.
    constexpr int stageMax = 2;
    for ( auto stage = 0; stage < stageMax; ++stage )
    {
        // min_dist could be positive and negative. It is not a module  |d|. It is a real d
        auto ipDistanceMinimal = Geometry::findTwoObjectsIntersections(
            tooth1, tooth2, intersection12, intersection21, ipVerstFreeFromCrownTooth1, ipVerstFreeFromCrownTooth2 );
        if ( ( ipDistanceMinimal < fixInterproximalIntersectionParams.maximumDistanceForAutoFixIntersection ) ||
             ( autoMode == false ) )
        {
            // Laplacian bitset are the same for positive and negative regions
            MR::VertBitSet ipRegionForLaplacianObj1 = intersection12.crossingRegion & ipVerstFreeFromCrownTooth1;
            MR::VertBitSet ipRegionForLaplacianObj2 = intersection21.crossingRegion & ipVerstFreeFromCrownTooth2;

            // Correct region using expand Shrink Filter
            GeometryUtils::expandShrink(
                tooth1->meshPtr()->topology, ipRegionForLaplacianObj1,
                fixInterproximalIntersectionParams.expandShinkHopsForIPArea );
            GeometryUtils::expandShrink(
                tooth2->meshPtr()->topology, ipRegionForLaplacianObj2,
                fixInterproximalIntersectionParams.expandShinkHopsForIPArea );

#if 0
            MR::FaceBitSet f1, f2;
            f1 = MR::getIncidentFaces( tooth1->meshPtr()->topology, ipRegionForLaplacianObj1 );
            f2 = MR::getIncidentFaces( tooth2->meshPtr()->topology, ipRegionForLaplacianObj2 );
            tooth1->selectFaces( f1 );
            tooth2->selectFaces( f2 );
#endif

            // Relax region a bit before laplacian
            MR::relax(
                             *tooth1->varMesh(),
                             MLHELPERS_ADJUST( MR::MeshRelaxParams{}, _.iterations =
                 fixInterproximalIntersectionParams.relaxHopsBeforeLaplacian, _.region =
                 &ipRegionForLaplacianObj1, _.hardSmoothTetrahedrons =
                 fixInterproximalIntersectionParams.hardSmoothTetrahedrons ) );
            MR::relax(
                             *tooth2->varMesh(),
                             MLHELPERS_ADJUST( MR::MeshRelaxParams{}, _.iterations =
                 fixInterproximalIntersectionParams.relaxHopsBeforeLaplacian, _.region =
                 &ipRegionForLaplacianObj2, _.hardSmoothTetrahedrons =
                fixInterproximalIntersectionParams.hardSmoothTetrahedrons ) );

            // Calculate middlePoint for current contact. If for one of toot midPoint is places on a locked area use
            // another tooth only.
            auto middlePoint =
                ( tooth1Mesh->points[intersection12.deepestPoint] + tooth2Mesh->points[intersection21.deepestPoint] ) /
                2.0f;

            //  check if the movable part of one tooth is in contact with the fixed part of the other
            if ( ( ipVerstFreeFromCrownTooth1.test( intersection12.deepestPoint ) ) &&
                 ( !( ipVerstFreeFromCrownTooth2.test( intersection21.deepestPoint ) ) ) )
            {
                middlePoint = tooth2Mesh->points[intersection21.deepestPoint];
            }

            if ( !( ipVerstFreeFromCrownTooth1.test( intersection12.deepestPoint ) ) &&
                 ( ( ipVerstFreeFromCrownTooth2.test( intersection21.deepestPoint ) ) ) )
            {
                middlePoint = tooth2Mesh->points[intersection21.deepestPoint];
            }

            auto ipContactDirection =
                ( tooth1Mesh->points[intersection12.deepestPoint] - tooth2Mesh->points[intersection21.deepestPoint] )
                    .normalized();

            // in case of bosh left and right tooth crossing by non movable regions expand ipVerstFreeFromCrownTooth
            // regions
            bool bothContactsNonMovable =
                ( !( ipVerstFreeFromCrownTooth1.test( intersection12.deepestPoint ) ) &&
                  ( !( ipVerstFreeFromCrownTooth2.test( intersection21.deepestPoint ) ) ) );

            // ------------------- Laplacian fix --------------
            interproximalIntersectionCorrectionUsingLaplacian(
                tooth1, ipRegionForLaplacianObj1, ipVerstFreeFromCrownTooth1, intersection12, bothContactsNonMovable,
                stage, middlePoint, ipContactDirection,
                fixInterproximalIntersectionParams.interproximalIntersectionLaplacianParams );

            interproximalIntersectionCorrectionUsingLaplacian(
                tooth2, ipRegionForLaplacianObj2, ipVerstFreeFromCrownTooth2, intersection21, bothContactsNonMovable,
                stage, middlePoint, -ipContactDirection,
                fixInterproximalIntersectionParams.interproximalIntersectionLaplacianParams );

            // Relax intersected teeth regions.
            if ( ipDistanceMinimal < minimalDistanceForForceCorrection )
            {
                twoTeethInterproximalIntersectionCorrectionUsingRelax(
                    tooth1, tooth2, fixInterproximalIntersectionParams.relaxLoops,
                    fixInterproximalIntersectionParams.relaxHops, intersection12, intersection21,
                    ipVerstFreeFromCrownTooth1, ipVerstFreeFromCrownTooth2 );

                ipDistanceMinimal = Geometry::findTwoObjectsIntersections(
                    tooth1, tooth2, intersection12, intersection21, ipVerstFreeFromCrownTooth1,
                    ipVerstFreeFromCrownTooth2 );
                ipRegionForLaplacianObj1 = intersection12.crossingRegion;
                ipRegionForLaplacianObj2 = intersection21.crossingRegion;

                if ( ( ipDistanceMinimal < minimalDistanceForForceCorrection ) && ( stage == stageMax - 1 ) )
                {
                    // expand ipVerstFreeFromCrownTooth and try to fix intersection using relax one more time
                    for ( auto forceFixIpExpandHops = 0;
                          forceFixIpExpandHops < fixInterproximalIntersectionParams.forceFixIpMaxExpandHops;
                          ++forceFixIpExpandHops )
                    {
                        MR::expand( tooth1->meshPtr()->topology, ipVerstFreeFromCrownTooth1 );
                        MR::expand( tooth2->meshPtr()->topology, ipVerstFreeFromCrownTooth2 );
                        MR::expand( tooth1->meshPtr()->topology, intersection12.crossingRegion );
                        MR::expand( tooth2->meshPtr()->topology, intersection21.crossingRegion );

                        twoTeethInterproximalIntersectionCorrectionUsingRelax(
                            tooth1, tooth2, fixInterproximalIntersectionParams.relaxLoops,
                            fixInterproximalIntersectionParams.relaxHops, intersection12, intersection21,
                            ipVerstFreeFromCrownTooth1, ipVerstFreeFromCrownTooth2 );
                    }
                }
            }
        }
    }

    auto ipDistanceMinimal = Geometry::findTwoObjectsIntersections(
        tooth1, tooth2, intersection12, intersection21, ipVerstFreeFromCrownTooth1, ipVerstFreeFromCrownTooth2 );

    // Apply boundary smoothing once using the up-to-date crossing region.
    // Calling it here (rather than inside twoTeethInterproximalIntersectionCorrectionUsingRelax) ensures:
    //  - it runs exactly once regardless of how many relax/expand iterations were needed,
    //  - it operates on the actual post-fix contact region, not the stale pre-fix one.
    postFixIntersectionIPRegionBoundarySmooth(
        tooth1, intersection12.crossingRegion,
        fixInterproximalIntersectionParams.postFixIntersectionIPRegionBoundarySmoothParams );
    postFixIntersectionIPRegionBoundarySmooth(
        tooth2, intersection21.crossingRegion,
        fixInterproximalIntersectionParams.postFixIntersectionIPRegionBoundarySmoothParams );

    Logs::info(
        "MatchTeeth :: FixIntersections :: tid1: {} tid2: {} intersection: {}", tid1.fdi(), tid2.fdi(),
        ipDistanceMinimal );

    return true;
}

bool MatchTeethPlugin::fixIntersections(
    const ToothID& tid1, const ToothID& tid2, const bool autoMode /*= false*/, const bool force /*= false*/ )
{
    // Crete data for fixSelfIntersection

    auto retVal = MatchingTools::fixIntersectionsForContact(
        jawPair_, tid1, tid2, params_.fixInterproximalIntersectionParams, autoMode, force );

    // ---------------- Fix self-intersections ----------
    retVal = fixAllTopologicalProblems( tid1 ) && retVal;
    retVal = fixAllTopologicalProblems( tid2 ) && retVal;

    return retVal;
}

void MatchTeethPlugin::setupMatchingActions()
{
    Logs::info( "Setup matching actions. Fill map of matching methods" );

    matchingActions_[MatchingActions::resetTooth] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::resetTooth( tid );
    };
    matchingActions_[MatchingActions::occlusalBoundingBoxFaceMatch] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::occlusalBoundingBoxFaceMatch( tid );
    };
    matchingActions_[MatchingActions::registration] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::registration( tid );
    };
    matchingActions_[MatchingActions::laplacianTopOcclusalToothPointDeformation] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::laplacianTopocclusalToothPointDeformation( tid );
    };
    matchingActions_[MatchingActions::laplacianFullCrownDeformation] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::laplacianFullCrownDeformation( tid );
    };
    matchingActions_[MatchingActions::laplacianBoundaryDeformation] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::laplacianBoundaryDeformation( tid );
    };
    matchingActions_[MatchingActions::projectPointTransformation] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::perPointsTransformation( tid, false );
    };
    matchingActions_[MatchingActions::intersectRayTransformation] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::perPointsTransformation( tid, true );
    };
    matchingActions_[MatchingActions::calculateToothCrown] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::calculateAndSetTeethCrowns( tid );
    };
    matchingActions_[MatchingActions::relaxToothStrong] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::relaxTooth( tid, params_.relaxStrongParams );
    };
    matchingActions_[MatchingActions::relaxBoundaryRegion] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::relaxTooth( tid, params_.relaxBoundaryRegionParams );
    };
    matchingActions_[MatchingActions::relaxBoundaryRegionRootPart] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::relaxTooth( tid, params_.relaxBoundaryRegionRootPartParams );
    };
    matchingActions_[MatchingActions::relaxToothSoft] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::relaxTooth( tid, params_.relaxSoftParams );
    };
    matchingActions_[MatchingActions::relaxToothKeepVolumeStrong] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::relaxTooth( tid, params_.relaxKeepVolumeStrongParams );
    };
    matchingActions_[MatchingActions::relaxToothKeepVolumeSoft] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::relaxTooth( tid, params_.relaxKeepVolumeSoftParams );
    };
    matchingActions_[MatchingActions::fixSelfIntersections] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::fixSelfIntersections( tid );
    };
    matchingActions_[MatchingActions::rescale] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::rescale( tid );
    };
    matchingActions_[MatchingActions::rescaleBuccalDistal] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::rescaleBuccalDistal( tid );
    };
    matchingActions_[MatchingActions::fixSpikes] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::fixSpikes( tid );
    };
    matchingActions_[MatchingActions::fixAllTopologicalProblems] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::fixAllTopologicalProblems( tid );
    };
    matchingActions_[MatchingActions::rescaleBuccalLingual] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::rescaleBuccalLingual( tid );
    };

    matchingActions_[MatchingActions::rescaleMesialDistal] = [this]( ToothID tid )
    {
        this->MatchTeethPlugin::rescaleMesialDistal( tid );
    };
}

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
