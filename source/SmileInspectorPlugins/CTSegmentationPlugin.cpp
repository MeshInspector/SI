#include "CTSegmentationPlugin.h"

#include "CBCT/AICBCTSegmentationManager.h"
#include "CBCT/SeedsBrushWidget.h"
#include "CBCTDataLoader.h"
#include "CustomMRVolumeRenderingPlugin.h"

#include "SmileInspectorCommonPlugins/DeveloperModePlugin.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/UIShowModal.h"
#include "SmileInspectorCommonPlugins/UIStyleGuards.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "SmileInspectorBasicUtils/PlatformUI.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/WebServices/CMSCommunication.h"

#include "DataModel/CTTooth.h"
#include "DataModel/SkullBone.h"
#include "DataModel/SkullVoxels.h"

#include "Geometry/MeshFixingUtils.h"
#include "Geometry/MeshGeometryUtils.h"
#include "Geometry/PointCloudUtils.h"

#include "Utils/sha256utils.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRChangeMeshAction.h"
#include "MRMesh/MRCube.h"
#include "MRMesh/MREnums.h"
#include "MRMesh/MRExpected.h"
#include "MRMesh/MRExtractIsolines.h"
#include "MRMesh/MRMeshBuilder.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshLoad.h"
#include "MRMesh/MRMeshNormals.h"
#include "MRMesh/MRMeshRelax.h"
#include "MRMesh/MRMeshSubdivide.h"
#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRObjectMesh.h"
#include "MRMesh/MRObjectPoints.h"
#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRPointCloud.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRPolylineEdgeIterator.h"
#include "MRMesh/MRProgressCallback.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"
#include "MRMesh/MRZip.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRVoxels/MRDicom.h"
#include "MRVoxels/MRFloatGrid.h"
#include "MRVoxels/MRMoveMeshToVoxelMaxDeriv.h"
#include "MRVoxels/MRVDBConversions.h"
#include "MRVoxels/MRVDBFloatGrid.h"
#include "MRVoxels/MRVolumeSegment.h"
#include "MRVoxels/MRVoxelPath.h"

#include <GLFW/glfw3.h>
#include <openvdb/openvdb.h>
#include <openvdb/tools/Dense.h>
#include <openvdb/tools/Filter.h>
#include <openvdb/tools/GridOperators.h>
#include <openvdb/tools/Interpolation.h>
#include <tbb/parallel_for_each.h>

#include <regex>

namespace
{

class AddSeedsPointsAction : public MR::HistoryAction
{
public:
    AddSeedsPointsAction( MR::ObjectPoints& pointObj, int pointsAdded ) : pointObj_( pointObj ), n_( pointsAdded ) {};
    virtual std::string name() const override { return "Add Point Seeds"; }
    virtual void action( Type type ) override
    {
        MR::PointCloud& pc = *pointObj_.varPointCloud();
        // All points are valid and cloud has empty gaps
        if ( type == Type::Undo )
        {
            int pointsToDelete = n_;
            int last = pc.validPoints.find_last();
            assert( last == (int)pc.points.size() - 1 );

            while ( pointsToDelete > 0 )
            {
                pc.validPoints.set( MR::VertId( last ), false );

                pointsToRestore_.emplace( pc.points.back() );
                pc.points.pop_back();

                --last;
                --pointsToDelete;
            }
        }
        else
        {
            assert( type == Type::Redo );

            while ( !pointsToRestore_.empty() )
            {
                pc.addPoint( pointsToRestore_.top() );
                pointsToRestore_.pop();
            }
        }

        pointObj_.setDirtyFlags( MR::DIRTY_ALL );
    }
    [[nodiscard]] virtual size_t heapBytes() const override { return 0; }
private:
    MR::ObjectPoints& pointObj_;
    const int n_;
    std::stack<MR::Vector3f> pointsToRestore_;
};

class AddLineSeedsPolyAction : public MR::HistoryAction
{
public:
    AddLineSeedsPolyAction( MR::ObjectLines& lineObj ) : lineObj_( lineObj ) { poly_ = *lineObj_.polylinePtr(); };
    virtual std::string name() const override { return "Add Line Seeds"; }
    virtual void action( Type ) override
    {
        MR::Polyline3& poly = *lineObj_.varPolyline();
        std::swap( poly, poly_ );
        lineObj_.setDirtyFlags( MR::DIRTY_ALL );
    }
    [[nodiscard]] virtual size_t heapBytes() const override { return 0; }
private:
    MR::ObjectLines& lineObj_;

    // Polylines are small here. Making a simple copy
    MR::Polyline3 poly_;
};

class ResetLineSeedsAction : public AddLineSeedsPolyAction
{
public:
    ResetLineSeedsAction( MR::ObjectLines& lineObj ) : AddLineSeedsPolyAction( lineObj ) {}
    virtual std::string name() const override { return "Reset Line Seeds"; }
};

class ResetPointsSeedsAction : public MR::HistoryAction
{
public:
    ResetPointsSeedsAction( MR::ObjectPoints& pointObj ) : pointObj_( pointObj ) { pc_ = *pointObj_.pointCloudPtr(); };
    virtual std::string name() const override { return "Reset Points Seeds"; }
    virtual void action( Type ) override
    {
        MR::PointCloud& pc = *pointObj_.varPointCloud();
        std::swap( pc_, pc );
        pointObj_.setDirtyFlags( MR::DIRTY_ALL );
    }
    [[nodiscard]] virtual size_t heapBytes() const override { return 0; }
private:
    MR::ObjectPoints& pointObj_;
    MR::PointCloud pc_; // remember all content
};

class ChangeCTToothOriginAction : public MR::HistoryAction
{
public:
    ChangeCTToothOriginAction( std::shared_ptr<DataModel::CTTooth> ctTooth )
      : ctTooth_( std::move( ctTooth ) ), origin_( ctTooth_->getOrigin() )
    {}
    virtual std::string name() const override { return "Change CT Tooth Origin"; }
    virtual void action( Type ) override
    {
        const DataModel::CTToothOrigin currentOrigin = ctTooth_->getOrigin();
        ctTooth_->setOrigin( origin_ );
        origin_ = currentOrigin;
    }
    [[nodiscard]] virtual size_t heapBytes() const override { return 0; }
private:
    std::shared_ptr<DataModel::CTTooth> ctTooth_;
    DataModel::CTToothOrigin origin_;
};

static MR::MeshTexture sMakeTexture()
{
    MR::MeshTexture texture;
    texture.filter = MR::FilterType::Linear;
    texture.resolution = { 16, 16 };

    for ( int i = 0; i < 256; ++i )
    {
        uint8_t q = uint8_t( i );
        texture.pixels.emplace_back( q, q, q, 255 );
    }

    return texture;
}

static float sMinVoxelSide( const MR::Vector3f& voxelSize )
{
    return std::min( voxelSize.x, std::min( voxelSize.y, voxelSize.z ) );
}

// Makes  plane mesh from given number of rectangular cells with given cell size.
// Zero point is left-bottom point of this mesh
static MR::Mesh sMakeRectMesh( const float stepX, const float stepY, const int cellsX, const int cellsY )
{
    MR::Mesh plane;
    plane.points.reserve( ( cellsX + 1 ) * ( cellsY + 1 ) );

    auto& points = plane.points;
    for ( int i = 0; i <= cellsY; ++i )
    {
        for ( int j = 0; j <= cellsX; ++j )
        {
            points.emplace_back( stepX * float( j ), stepY * float( i ), 0.f );
        }
    }

    MR::Triangulation t;
    t.reserve( 2 * cellsX * cellsY );
    for ( int i = 0; i < cellsY; ++i )
    {
        for ( int j = 0; j < cellsX; ++j )
        {
            t.emplace_back(
                MR::ThreeVertIds{
                    MR::VertId( j + i * ( cellsX + 1 ) ), MR::VertId( ( j + 1 ) + i * ( cellsX + 1 ) ),
                    MR::VertId( j + ( i + 1 ) * ( cellsX + 1 ) ) } );
            t.emplace_back(
                MR::ThreeVertIds{
                    MR::VertId( ( j + 1 ) + i * ( cellsX + 1 ) ), MR::VertId( ( j + 1 ) + ( i + 1 ) * ( cellsX + 1 ) ),
                    MR::VertId( j + ( i + 1 ) * ( cellsX + 1 ) ) } );
        }
    }

    plane.topology = MR::MeshBuilder::fromTriangles( t );
    return plane;
}

} // namespace

struct CTSegmentationDialogStyle : public BaseDialogStyle
{
    CTSegmentationDialogStyle()
    {
        dialogWidth_ = MLHelpers::getConfig<float, "technical.Plugins.CTSegmentationPlugin.DialogStyle.dialogWidth">();
    }
};

const CTSegmentationPlugin::CTSegmentaionPluginParameters& getConfigParams()
{
    return MLHelpers::getConfig<
        CTSegmentationPlugin::CTSegmentaionPluginParameters,
        "technical.Plugins.CTSegmentationPlugin.CTSegmentationPluginParameters">();
}

CTSegmentationPlugin::CTSegmentationPlugin()
  : PluginParent( "CBCT Segmentation", WorkflowType::None, MR::StatePluginTabs::Mesh )
{}

bool CTSegmentationPlugin::anyManualSeedsExist_() const
{
    auto anyPointsSet = []( const DentalContainer<std::shared_ptr<MR::ObjectPoints>>& objects )
    {
        for ( const auto& object : objects )
        {
            if ( !object.value() )
                continue;
            const auto pc = object->get()->pointCloudPtr();
            if ( pc && pc->validPoints.any() )
                return true;
        }
        return false;
    };

    auto anyLinesSet = []( const DentalContainer<std::shared_ptr<MR::ObjectLines>>& objects )
    {
        for ( const auto& object : objects )
        {
            if ( !object.value() )
                continue;
            const auto pl = object->get()->polylinePtr();
            if ( pl && pl->topology.getValidVerts().any() )
                return true;
        }
        return false;
    };

    return anyPointsSet( manualSeeds_ ) || anyPointsSet( manualAntiSeeds_ ) || anyLinesSet( manualSeedsLines_ ) ||
        anyLinesSet( manualAntiSeedsLines_ );
}

void CTSegmentationPlugin::extractRoots_()
{
    SET_BUSY_BLOCK;
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Extracting" ),
        [this]() -> std::function<void()>
        {
            const auto progress = MR::ProgressBar::simpleCallBackSetProgress;

            // make user happy that process started
            MR::reportProgress( progress, 0.1f );

            auto cbSub = MR::subprogress( MR::ProgressBar::simpleCallBackSetProgress, 0.1f, 0.8f );
            std::map<ToothID, std::shared_ptr<MR::Mesh>> extractedRoots = segmentRootsFromCBCT_( cbSub );

            // showing 100% is not nice because we still do something afterwards
            MR::reportProgress( progress, 0.8f );

            return [this, extractedRoots]()
            {
                const auto& jawPair = DataModel::getActiveJawPair();

                for ( auto& [id, extractedMesh] : extractedRoots )
                {
                    std::shared_ptr<DataModel::CTTooth> ctTooth = std::make_shared<DataModel::CTTooth>();
                    ctTooth->setMesh( extractedMesh );
                    ctTooth->setToothID( id );
                    DataModel::addCTTooth( jawPair, ctTooth );
                }

                applyCurrentClippingToObjects_();
                Visibility::setCrownsTreesVisible( false, DataModel::getActiveJawPair() );

                // just select 1st
                DentalContainer<std::shared_ptr<DataModel::CTTooth>> ctteeth =
                    DataModel::getCTTeeth( DataModel::getActiveJawPair() );
                if ( !ctteeth.empty() )
                {
                    selectTooth_( ( *ctteeth.begin() ).value() );
                }

                MR::getViewerInstance().getGlobalHistoryStore()->clear();
            };
        } );
}

void CTSegmentationPlugin::drawDialogContent_( ImGuiContext* ctx )
{
    const MR::Vector2f extractButtonSize = { ImGuiHelpers::calcItemWidth( 1 ), 0 };
    if ( SI::UI::button( SI::UI::ButtonType::Standard, _tr( "Extract roots" ), extractButtonSize ) )
    {
        if ( anyManualSeedsExist_() )
            confirmExtractRoots_ = true;
        else
            extractRoots_();
    }

    if ( confirmExtractRoots_ )
    {
        auto dlgRes = HelpersUI::ImGuiDrawModalDialog(
            HelpersUI::ModalDialogType::YesNo, s_tr( "Confirm" ),
            s_tr( "All previous manual seeds will be removed. Continue?" ) );
        confirmExtractRoots_ = dlgRes.action == HelpersUI::ModalDialogAction::ContinueShow;

        if ( dlgRes.action == HelpersUI::ModalDialogAction::StopShowReasonPressedYesOk )
        {
            confirmExtractRoots_ = false;
            extractRoots_();
        }
    }

    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        ImGui::Separator();
        ImGui::Text( "%s", _tr( "Dev: AI CBCT segmentation" ) );
        ImGui::TextWrapped(
            "%s",
            _tr( "Use \"Create AI CBCT Segmentation Task\" and \"Get AI CBCT Segmentation Results\" "
                 "in the main CBCT menu to run the workflow." ) );

        auto& aiMgr = AICBCTSegmentationManager::instance();

        auto api = aiMgr.api();
        if ( SI::UI::comboByEnum( _tr( "Dev: AI CBCT segmentation service" ), &api ) )
            aiMgr.setApi( api );

        // workflow-jobs-service has none of these
        if ( api == AICBCTSegmentationManager::Api::old )
        {
            if ( ImGuiHelpers::plainButton( _tr( "Dev: Check authorization" ) ) )
            {
                aiMgr.checkToken();
            }

            if ( ImGuiHelpers::plainButton( _tr( "Dev: Query active tasks (see log)" ) ) )
            {
                aiMgr.queryActiveTasks();
            }

            if ( ImGuiHelpers::plainButton( _tr( "Dev: Get queue length (see log)" ) ) )
            {
                aiMgr.getQueueLength();
            }
        }

        if ( ImGuiHelpers::plainButton( _tr( "Dev: Check cache path" ) ) )
        {
            aiMgr.checkCachePathAvailability();
        }

        ImGui::Text(
            "%s: %8s", _tr( "Last task submitted" ),
            aiMgr.hasSubmittedTask() ? aiMgr.submittedTaskUID()->c_str() : _tr( "no task" ) );
        ImGui::Text( "%s: %s", _tr( "Last task submitted status" ), aiMgr.lastStatusStr().c_str() );

        std::string deleteTaskTooltip = _tr( "Delete task. Use only it failed or download url are outdated." );
        std::string deteteTaskDisableReason;
        if ( !aiMgr.hasSubmittedTask() )
            deteteTaskDisableReason = _tr( "No current task" );
        else if ( aiMgr.submittedTaskApi() != AICBCTSegmentationManager::Api::old )
            deteteTaskDisableReason = _tr( "The workflow service cannot delete a task" );
        if ( SI::UI::button(
                 SI::UI::ButtonType::Cancel, _tr( "Dev: Delete task(for problems only!)" ), {},
                 deleteTaskTooltip.c_str(), deteteTaskDisableReason.c_str() ) )
        {
            aiMgr.deleteSubmittedTask();
        }

        ImGui::Separator();
        if ( SI::UI::button( SI::UI::ButtonType::Standard, _tr( "Dev: Push to VoxelMax deriv" ), extractButtonSize ) )
        {
            SET_BUSY_BLOCK;
            for ( std::shared_ptr<DataModel::CTTooth> ctTooth : DataModel::getCTTeeth( DataModel::getActiveJawPair() ) )
            {
                MR::Mesh& ctMesh = *ctTooth->varMesh();
                const auto& cbct = DataModel::getCBCT( DataModel::getActiveJawPair() );
                MR::MoveMeshToVoxelMaxDerivSettings mmtvmdSettings;
                if ( auto mayBeMovedVertices = MR::moveMeshToVoxelMaxDeriv(
                         ctMesh, ctTooth->worldXf(), cbct->vdbVolume(), cbct->worldXf(), mmtvmdSettings ) )
                {
                    ctMesh.invalidateCaches();
                    ctTooth->setDirtyFlags( MR::DIRTY_ALL );
                }
            }

            MR::getViewerInstance().getGlobalHistoryStore()->clear();
        }
    }

    SI::UI::sectionHeaderInline( _tr( "Adjust Segmentation" ) );
    drawToothByToothProgress_();

    drawInfoPanel_( ctx );

    drawPerToothProcessingPart_();
    drawClipPlaneOptions_();

    if ( ImGuiHelpers::collapsingHeader( _tr( "Advanced" ) ) )
    {
        if ( ImGuiHelpers::collapsingHeader( _tr( "Seeds visibility" ) ) )
        {
            drawSeedsVisibilityOptions_();
        }
    }
}

void CTSegmentationPlugin::createDialogStyle_()
{
    style_ = std::make_unique<CTSegmentationDialogStyle>();
}

void CTSegmentationPlugin::visibilityOnEnable_()
{
    Visibility::setOriginalScansVisible( false, DataModel::getActiveJawPair() );
    Visibility::setJawScansVisible( false, DataModel::getActiveJawPair() );
    Visibility::setGingivaScansVisible( false, DataModel::getActiveJawPair() );
    Visibility::setGingivasVisible( false, DataModel::getActiveJawPair() );
    Visibility::setArchesVisible( false, DataModel::getActiveJawPair() );
    Visibility::setTeethTreesVisible( false, DataModel::getActiveJawPair() );
    Visibility::setSkullBonesVisible( false, DataModel::getActiveJawPair() );

    const bool hasCTTeeth = DataModel::hasCTTeeth( DataModel::getActiveJawPair() );
    Visibility::setCrownsTreesVisible( !hasCTTeeth, DataModel::getActiveJawPair() );

    Visibility::setCTTeethTreesVisible( true, DataModel::getActiveJawPair() );

    Visibility::setCBCTVisible( true, DataModel::getActiveJawPair() );
}

void CTSegmentationPlugin::visibilityOnDisable_()
{
    // This also turns off visibility of CTTeeth container.
    PluginParent::visibilityOnDisable_();

    // But we want to force visibility (not globalVisibility!) of separate teeth within container
    // because this plugin changes them individually.
    for ( std::shared_ptr<DataModel::CTTooth> tooth : DataModel::getCTTeeth( DataModel::getActiveJawPair() ) )
    {
        tooth->setVisible( true );
    }
    saveActivityDurationMetric_();
}

bool CTSegmentationPlugin::onMouseDown_( MR::MouseButton btn, [[maybe_unused]] int modifiers )
{
    if ( btn != MR::MouseButton::Left )
    {
        return false;
    }

    firstPointForSeedLine_.reset();

    const auto& mousePos = MR::getViewerInstance().mouseController().getMousePos();
    mousePressPoint_.emplace( mousePos.x, mousePos.y );

    if ( behaviour_ == TOOTH_SELECT )
    {
        MR::Viewport& viewport = MR::getViewerInstance().viewport();
        auto [obj, pick] = viewport.pick_render_object();
        if ( obj )
        {
            if ( std::shared_ptr<DataModel::CTTooth> toothObj = std::dynamic_pointer_cast<DataModel::CTTooth>( obj ) )
            {
                if ( selectedCTTooth_ != toothObj )
                {
                    selectTooth_( toothObj );
                    return true;
                }
            }
        }
        else
        {
            dropToothSelection_();
        }
    }
    else if ( behaviour_ == PICK_SEEDS )
    {
        MR::Viewport& viewport = MR::getViewerInstance().viewport();
        auto [obj, pick] = viewport.pick_render_object();
        if ( obj )
        {
            if ( std::shared_ptr<DataModel::CTTooth> toothObj = std::dynamic_pointer_cast<DataModel::CTTooth>( obj ) )
            {
                if ( selectedCTTooth_ == toothObj )
                {
                    const ToothID id = selectedCTTooth_->getToothID();
                    const MR::AffineXf3f xfToCbct = DataModel::getXfToCbctForJaw( id.jawType() );
                    MR::Vector3f p = xfToCbct( pick.point );

                    firstPointForSeedLine_ = p;
                    return true;
                }
            }

            if ( clipPlaneGfx_ == obj )
            {
                if ( selectedCTTooth_ )
                {
                    MR::Vector3f p = pick.point; // point on clipplane
                    firstPointForSeedLine_ = p;
                }

                return true;
            }
        }
    }
    else if ( behaviour_ == BRUSH_SEEDS )
    {
        MR::Viewport& viewport = MR::getViewerInstance().viewport();
        auto [obj, pick] = viewport.pick_render_object();
        if ( !obj )
            dropToothSelection_();
    }

    return false;
}

bool CTSegmentationPlugin::onMouseUp_( MR::MouseButton btn, [[maybe_unused]] int modifiers )
{
    if ( btn != MR::MouseButton::Left )
    {
        return false;
    }

    const auto& mousePos = MR::getViewerInstance().mouseController().getMousePos();
    ImVec2 currentPos( (float)mousePos.x, (float)mousePos.y );

    if ( behaviour_ == PICK_SEEDS && firstPointForSeedLine_.has_value() )
    {
        std::optional<MR::Vector3f> secondPointForSeedLine;
        if ( mousePressPoint_ != currentPos )
        {
            // user draws line of seeds
            MR::Viewport& viewport = MR::getViewerInstance().viewport();
            auto [obj, pick] = viewport.pick_render_object();
            if ( obj )
            {
                if ( std::shared_ptr<DataModel::CTTooth> toothObj =
                         std::dynamic_pointer_cast<DataModel::CTTooth>( obj ) )
                {
                    if ( selectedCTTooth_ == toothObj )
                    {
                        const ToothID id = selectedCTTooth_->getToothID();
                        const MR::AffineXf3f xfToCbct = DataModel::getXfToCbctForJaw( id.jawType() );
                        MR::Vector3f p = xfToCbct( pick.point );

                        secondPointForSeedLine = p;
                    }
                }

                if ( clipPlaneGfx_ == obj )
                {
                    if ( selectedCTTooth_ )
                    {
                        MR::Vector3f p = pick.point; // point on clipplane
                        secondPointForSeedLine = p;
                    }
                }
            }
        }

        const ToothID id = selectedCTTooth_->getToothID();
        if ( secondPointForSeedLine.has_value() )
        {
            addSeedLine_(
                id, firstPointForSeedLine_.value(), secondPointForSeedLine.value(), modifiers == GLFW_MOD_SHIFT );
        }
        else
        {
            // add point seed
            const MR::Vector3f& p = firstPointForSeedLine_.value();
            // Add seeds or antiseeds to selected tooth
            if ( modifiers == GLFW_MOD_SHIFT )
            {
                addSeed_( *manualSeeds_[id], id, p );
            }
            else
            {
                addSeed_( *manualAntiSeeds_[id], id, p );
            }
        }
    }

    if ( behaviour_ == SELECT_CLIP_PLANE )
    {
        if ( mousePressPoint_.has_value() )
        {
            MR::Viewport& viewport = MR::getViewerInstance().viewport();

            const ImVec2& p1 = mousePressPoint_.value();
            const ImVec2 p2( float( mousePos.x ), float( mousePos.y ) );
            if ( p2 != p1 ) // can be minimal distance in pixels. (now effectively 1)
            {
                MR::Vector3f pSpace1 =
                    viewport.unprojectFromViewportSpace( viewer->screenToViewport( { p1.x, p1.y, 0.f }, viewport.id ) );

                MR::Vector3f pSpace2 =
                    viewport.unprojectFromViewportSpace( viewer->screenToViewport( { p2.x, p2.y, 0.f }, viewport.id ) );

                MR::Vector3f toUser = viewport.getBackwardDirection();

                MR::Plane3f plane =
                    MR::Plane3f::fromDirAndPt( MR::cross( pSpace1 - pSpace2, toUser ).normalized(), pSpace1 );

                const auto& cbct = DataModel::getCBCT( DataModel::getActiveJawPair() );
                const MR::Box3i& activeBounds = cbct->getActiveBounds();
                const MR::Vector3f& voxelSize = cbct->voxelSize();

                MR::Box3f activeBox = {
                    MR::mult( MR::Vector3f( activeBounds.min ), voxelSize ),
                    MR::mult( MR::Vector3f( activeBounds.max ), voxelSize ) };

                MR::Vector3f c = plane.project( activeBox.center() );

                setClipPlanePosition_( c, plane.n );
                setClipPlaneStatus_( true );

                // User forgets to switch back before he tries to add seeds.
                if ( selectedCTTooth_ )
                {
                    behaviour_ = BRUSH_SEEDS;
                    makeBrushes_();
                }
                else
                {
                    behaviour_ = TOOTH_SELECT;
                    clearBrushes_();
                }
            }
        }
    }

    mousePressPoint_.reset();

    return false;
}

void CTSegmentationPlugin::preDraw_()
{
    // a modal opened while a progress bar is ordered closes that bar, and its post-processing never runs
    if ( crownsAlignmentWarningPending_ && !MR::ProgressBar::isOrdered() )
    {
        crownsAlignmentWarningPending_ = false;
        HelpersUI::ImGuiShowModalDialog(
            HelpersUI::ModalDialogType::Warning, s_tr( "Please check crowns alignment." ),
            s_tr( "Probably IO scans are not properly aligned to CBCT data." ) );
    }

    if ( clipPlaneOn_ && autoFlipClipPlaneNormal_ )
    {
        MR::Vector3f toUser = viewer->viewport().getBackwardDirection();
        if ( MR::dot( toUser, clipPlaneNormal_ ) < 0.f )
        {
            // TODO
            // No need to raise flag that plane gfx is obsolete.
            // It is on the same position but opposite clipping normal
            setClipPlanePosition_( clipCentralPoint_, -clipPlaneNormal_ );
        }
    }

    // Show clouds only for selected tooth!
    auto setCloudsVisibility =
        [this]( DentalContainer<std::shared_ptr<MR::ObjectPoints>>& cloudObjs, const bool visible )
    {
        for ( auto q : cloudObjs )
        {
            const ToothID& id = q.id();
            MR::ObjectPoints& cloudObj = *q.value();
            cloudObj.setVisible( visible && selectedCTTooth_ != nullptr && selectedCTTooth_->getToothID() == id );
        }
    };
    setCloudsVisibility( seeds_, showSeedsClouds_ );
    setCloudsVisibility( antiSeeds_, showAntiSeedsClouds_ );
    setCloudsVisibility( fakeRootsSeeds_, showFakeRootSeedsClouds_ );
    setCloudsVisibility( manualSeeds_, showManualSeedsClouds_ );
    setCloudsVisibility( manualAntiSeeds_, showManualAntiSeedsClouds_ );

    auto setLinesVisibility = [this]( DentalContainer<std::shared_ptr<MR::ObjectLines>>& lineObjs, const bool visible )
    {
        for ( auto q : lineObjs )
        {
            const ToothID& id = q.id();
            MR::ObjectLines& lineObj = *q.value();
            lineObj.setVisible( visible && selectedCTTooth_ != nullptr && selectedCTTooth_->getToothID() == id );
        }
    };

    // same flags!
    setLinesVisibility( manualSeedsLines_, showManualSeedsClouds_ );
    setLinesVisibility( manualAntiSeedsLines_, showManualAntiSeedsClouds_ );

    if ( behaviour_ == SELECT_CLIP_PLANE )
    {
        if ( mousePressPoint_.has_value() )
        {
            auto drawList = ImGui::GetBackgroundDrawList();
            const auto& currentPos = MR::getViewerInstance().mouseController().getMousePos();
            ImVec2& startPos = mousePressPoint_.value();
            ImVec2 viewPortPos = ImGui::GetMainViewport()->Pos;

            drawList->AddLine(
                startPos + viewPortPos, ImVec2( float( currentPos.x ), float( currentPos.y ) ) + viewPortPos,
                MR::Color::green().getUInt32() );
        }
    }

    if ( behaviour_ == PICK_SEEDS && mousePressPoint_.has_value() )
    {
        if ( firstPointForSeedLine_.has_value() )
        {
            auto drawList = ImGui::GetBackgroundDrawList();
            const auto& currentPos = MR::getViewerInstance().mouseController().getMousePos();

            // user draws line of seeds
            ImVec2& startPos = mousePressPoint_.value();
            ImVec2 viewPortPos = ImGui::GetMainViewport()->Pos;

            MR::Color color = ( ImGui::GetIO().KeyShift ) ? MR::Color::green() : MR::Color::red();
            drawList->AddLine(
                startPos + viewPortPos, ImVec2( float( currentPos.x ), float( currentPos.y ) ) + viewPortPos,
                color.getUInt32() );
        }
    }

    updateClipPlaneGfx_();
}

bool CTSegmentationPlugin::onKeyDown_( int key, [[maybe_unused]] int modifier )
{
    // That should be a shortcut described as application shortcut.
    // But at the moment it is 1st playable and there is no sense to add all that required staff.
    if ( key == GLFW_KEY_SPACE && modifier == 0 )
    {
        onNextPressed_();
        return true;
    }

    if ( key == GLFW_KEY_SPACE && modifier == GLFW_MOD_CONTROL )
    {
        onPrevPressed_();
        return true;
    }

    if ( behaviour_ == BRUSH_SEEDS )
    {
        if ( key == GLFW_KEY_LEFT_SHIFT || key == GLFW_KEY_RIGHT_SHIFT )
        {
            if ( brush_ )
                brush_->setAreaColor( MR::Color::green() );
            if ( brushPlane_ )
                brushPlane_->setAreaColor( MR::Color::green() );

            return true;
        }
    }

    return false;
}

bool CTSegmentationPlugin::onKeyUp_( int key, [[maybe_unused]] int modifier )
{
    if ( behaviour_ == BRUSH_SEEDS && brush_ )
    {
        if ( key == GLFW_KEY_LEFT_SHIFT || key == GLFW_KEY_RIGHT_SHIFT )
        {
            if ( brush_ )
                brush_->setAreaColor( MR::Color::red() );
            if ( brushPlane_ )
                brushPlane_->setAreaColor( MR::Color::red() );
            return true;
        }
    }

    return false;
}

bool CTSegmentationPlugin::onKeyRepeat_( int key, [[maybe_unused]] int modifier )
{
    // This is not an important functionality.
    // Turn off for EMSCRIPTEN because on that platform GLFW_REPEAT
    // is sent immediately in pair with GLFW_PRESS.
    // Here it causes jump over next tooth (instead of just jumping to next).
#ifndef EMSCRIPTEN
    // That should be a shortcut described as application shortcut.
    // But at the moment it is 1st playable and there is no sense to add all that required staff.
    if ( key == GLFW_KEY_SPACE && modifier == 0 )
    {
        onNextPressed_();
        return true;
    }

    if ( key == GLFW_KEY_SPACE && modifier == GLFW_MOD_CONTROL )
    {
        onPrevPressed_();
        return true;
    }
#endif

    return false;
}

bool CTSegmentationPlugin::onMouseScroll_( float delta )
{
    if ( brush_ )
    {
        if ( ImGui::GetIO().KeyCtrl )
        {
            auto changeBrushRadius = []( SeedsBrushWidget& bw, const float delta )
            {
                constexpr float stepSize = 0.2f;
                auto settings = bw.getSettings();
                settings.radius += delta * stepSize;
                if ( settings.radius < stepSize )
                {
                    settings.radius = stepSize;
                }

                bw.setSettings( settings );
            };

            if ( brush_ )
                changeBrushRadius( *brush_, delta );

            if ( brushPlane_ )
                changeBrushRadius( *brushPlane_, delta );

            return true;
        }
    }

    return false;
}

std::string CTSegmentationPlugin::disableReason_() const
{
    if ( const auto checkCaseOpenedAndEditable = DataModel::checkCaseOpenedAndEditable(); !checkCaseOpenedAndEditable )
        return checkCaseOpenedAndEditable.error();

    if ( const auto checkCBCTScanExists = CBCTDataLoader::checkCBCTScanAvailable( DataModel::getActiveJawPair() );
         !checkCBCTScanExists )
        return checkCBCTScanExists.error();

    const auto& jawPair = DataModel::getActiveJawPair();
    if ( const auto checkCrownsExist = DataModel::checkCrownsExists( jawPair ); !checkCrownsExist )
        return checkCrownsExist.error();

    if ( const auto checkTeethExist = DataModel::checkTeethExists( jawPair ); !checkTeethExist )
        return checkTeethExist.error();

    if ( const auto checkScansFacialOcclusalAdjusted = DataModel::checkScansFacialOcclusalAdjusted();
         !checkScansFacialOcclusalAdjusted )
        return checkScansFacialOcclusalAdjusted.error();

    return {};
}

bool CTSegmentationPlugin::onSmilePluginEnable_()
{
    SET_BUSY_BLOCK;
    behaviour_ = TOOTH_SELECT;
    textureMode_ = DENSITY;
    params_ = getConfigParams();

    showSeedsClouds_ = false;
    showFakeRootSeedsClouds_ = false;
    showAntiSeedsClouds_ = false;

    showManualSeedsClouds_ = true;
    showManualAntiSeedsClouds_ = true;

    clipPlaneOn_ = false;
    clipPlaneGfxOutdated_ = true;
    autoFlipClipPlaneNormal_ = false;

    prepareSegmentationObjects_();

    setAllTeethAsActiveArea_( true );

    auto cbct = DataModel::getCBCT( DataModel::getActiveJawPair() );
    cbct->setPickable( false );
    forceTextureContrastLimits_();
    clipPlaneGlobalAlpha_ = (uint8_t)params_.clipPlaneAlpha;

    setClipPlanePosition_(
        MR::mult( MR::Vector3f( cbct->getActiveBounds().center() ), cbct->voxelSize() ), MR::Vector3f::plusY() );

    if ( CustomMRVolumeRenderingPlugin* customMRVolumeRenderingPlugin = CustomMRVolumeRenderingPlugin::instance() )
    {
        // Explicitly select the CBCT so VR plugin picks it up reliably, regardless of how the CBCT
        // was loaded (at case open or mid-session). The default auto-select logic in VR uses
        // getDepthFirstObject<ObjectVoxels>(Selectable) which can fail for CBCTs added mid-session.
        // The guard saves and later restores the previous selection so we don't leak CBCT selection
        // into the user's scene state.
        DataModel::ResetSelectedObjectsGuard selectionGuard;
        cbct->select( true );
        customMRVolumeRenderingPlugin->setDoAutoSelectOnStart( false );
        customMRVolumeRenderingPlugin->enable( true );
        customMRVolumeRenderingPlugin->setDoAutoSelectOnStart( true );
    }

    return true;
}

bool CTSegmentationPlugin::onSmilePluginDisable_()
{
    auto cbct = DataModel::getCBCT( DataModel::getActiveJawPair() );
    cbct->setPickable( true );

    clearSegmentationObjects_();
    // the next enable recreates seeds only for teeth with a crown, so a kept selection may point at one without seeds
    selectedCTTooth_.reset();
    firstPointForSeedLine_.reset();
    mousePressPoint_.reset();
    crownsAlignmentWarningPending_ = false;
    setFullSkullAsActiveArea_();
    clearClipPlaneGfx_();
    clearBrushes_();

    gradientMagnitudeGrid_.reset();
    laplaceGrid_.reset();

    return true;
}

std::map<ToothID, std::shared_ptr<MR::Mesh>> CTSegmentationPlugin::segmentRootsFromCBCT_(
    MR::ProgressCallback& cb ) const
{
    std::map<ToothID, std::shared_ptr<MR::Mesh>> extractedRoots;

    struct SegmentationTask
    {
        ToothID id;
        std::function<std::shared_ptr<MR::Mesh>()> lambda;
        std::shared_ptr<MR::Mesh> result;
    };
    std::vector<SegmentationTask> unitsToDo;

    const auto& jawPair = DataModel::getActiveJawPair();

    for ( const JawType type : { JawType::Upper, JawType::Lower } )
    {
        if ( DataModel::getCrownsTree( jawPair, type ) &&
             !DataModel::getCrownsTree( jawPair, type )->children().empty() )
        {
            const auto& crowns = DataModel::getCrownsTree( jawPair, type )->children();

            for ( int i = 0; i < crowns.size(); ++i )
            {
                const auto crownObj = std::dynamic_pointer_cast<DataModel::Crown>( crowns[i] );
                if ( crownObj )
                {
                    ToothID id = crownObj->getToothID();
                    unitsToDo.emplace_back(
                        id, [this, id]() -> std::shared_ptr<MR::Mesh> { return extractRoot_( id ); }, nullptr );
                }
            }
        }
    }

    // parallel process
    size_t counter = 0;

    std::mutex m;
    tbb::parallel_for_each(
        std::begin( unitsToDo ), std::end( unitsToDo ),
        [&m, &cb, &counter, numUnitsToDo = unitsToDo.size()]( SegmentationTask& t )
        {
            t.result = t.lambda();
            std::lock_guard<std::mutex> lock( m );
            MR::reportProgress( cb, float( counter ) / numUnitsToDo );
            ++counter;
        } );

    // collect
    for ( SegmentationTask& q : unitsToDo )
    {
        if ( q.result )
        {
            extractedRoots.emplace( q.id, std::move( q.result ) );
        }
        // todo: message on fail - do along with parallelization
        // TODO: probably makes sense to add some simple surface
        // like filled crown
    }

    return extractedRoots;
}

void CTSegmentationPlugin::prepareMeshPointsForSeeds_(
    const MR::Mesh& crownMesh, std::vector<MR::Vector3f>& points, const bool fillHole,
    std::optional<float> mayBeOffset )
{
    MR::Mesh crownMeshCopy = crownMesh;

    if ( fillHole )
    {
        MeshFixingUtils::fillAllHolesComplexWithAvgEdgeSize( crownMeshCopy, false );
    }

    if ( mayBeOffset.has_value() )
    {
        const float& offset = mayBeOffset.value();
        auto normals = MR::computePerVertNormals( crownMeshCopy );
        for ( const MR::VertId v : crownMeshCopy.topology.getValidVerts() )
        {
            points.emplace_back( crownMeshCopy.points[v] + normals[v] * offset );
        }
    }
    else
    {
        for ( const MR::VertId v : crownMeshCopy.topology.getValidVerts() )
        {
            points.emplace_back( crownMeshCopy.points[v] );
        }
    }
}

std::shared_ptr<MR::Mesh> CTSegmentationPlugin::extractRoot_( ToothID tId ) const
{
    std::shared_ptr<MR::Mesh> result;
    const auto& cbct = DataModel::getCBCT( DataModel::getActiveJawPair() );

    Logs::info( "Extracting root fdi={}", tId.fdi() );
    const auto time0 = std::chrono::system_clock::now();

    // For regular cbct it is just identity matrix.
    // We may use cropped cbct with world transform to visually match main cbct scan
    const MR::AffineXf3f worldToVoxelXf = cbct->worldXf().inverse();
    MR::VolumeSegmenter segmenter( cbct->vdbVolume() );
    const MR::Box3f cbctFullBox( MR::Vector3f(), MR::mult( MR::Vector3f( cbct->dimensions() ), cbct->voxelSize() ) );

    const auto addSeedsLambda =
        []( std::vector<MR::Vector3i>& seedsAccum, const MR::ObjectVoxels& voxels, const MR::Box3f cbctFullBox,
            const MR::PointCloud& pc,
            const MR::AffineXf3f& pcPointXf /*probably it always will be identity and dropped later*/ )
    {
        for ( const MR::VertId v : pc.validPoints )
        {
            const MR::Vector3f& seedPoint = pc.points[v];
            const MR::Vector3f seedPointTransformed = pcPointXf( seedPoint );
            // Drop all seed points outside actual box to avoid crashes.
            // Usually it happens when trying to extract teeth with not aligned crowns
            if ( cbctFullBox.contains( seedPointTransformed ) )
            {
                MR::VoxelId voxelId = voxels.getVoxelIdByPoint( seedPointTransformed );
                seedsAccum.emplace_back( voxels.getCoordinateByVoxelId( voxelId ) );
            }
        }
    };
    ;

    std::vector<MR::Vector3i> seedsInt;
    addSeedsLambda( seedsInt, *cbct, cbctFullBox, *seeds_[tId]->pointCloudPtr(), worldToVoxelXf );
    addSeedsLambda( seedsInt, *cbct, cbctFullBox, *manualSeeds_[tId]->pointCloudPtr(), worldToVoxelXf );
    addSeedsLambda( seedsInt, *cbct, cbctFullBox, *fakeRootsSeeds_[tId]->pointCloudPtr(), worldToVoxelXf );
    segmenter.setSeeds( seedsInt, MR::VolumeSegmenter::Inside );

    std::vector<MR::Vector3i> antiSeedsInt;
    addSeedsLambda( antiSeedsInt, *cbct, cbctFullBox, *antiSeeds_[tId]->pointCloudPtr(), worldToVoxelXf );
    addSeedsLambda( antiSeedsInt, *cbct, cbctFullBox, *manualAntiSeeds_[tId]->pointCloudPtr(), worldToVoxelXf );
    segmenter.setSeeds( antiSeedsInt, MR::VolumeSegmenter::Outside );

    const auto addPathSeedsLambda =
        []( MR::VolumeSegmenter& segmenter, const MR::ObjectVoxels& voxels, const MR::Box3f cbctFullBox,
            const MR::Polyline3& poly, const MR::VolumeSegmenter::SeedType seedType,
            const MR::AffineXf3f& pcPointXf /*probably it always will be identity and dropped later*/ )
    {
        for ( auto ue : MR::undirectedEdges( poly.topology ) )
        {
            MR::EdgeId e( ue );
            MR::VertId v1 = poly.topology.org( e );
            MR::VertId v2 = poly.topology.dest( e );

            MR::Vector3f p1 = poly.points[v1];
            MR::Vector3f p2 = poly.points[v2];

            // probably always identity  transform will be
            p1 = pcPointXf( p1 );
            p2 = pcPointXf( p2 );

            if ( cbctFullBox.contains( p1 ) && cbctFullBox.contains( p2 ) )
            {
                MR::VoxelMetricParameters params;
                params.start = voxels.getVoxelIdByPoint( p1 );
                params.stop = voxels.getVoxelIdByPoint( p2 );

                segmenter.addPathSeeds( params, seedType );
            }
        }
    };

    addPathSeedsLambda(
        segmenter, *cbct, cbctFullBox, *manualSeedsLines_[tId]->polylinePtr(), MR::VolumeSegmenter::Inside,
        worldToVoxelXf );

    addPathSeedsLambda(
        segmenter, *cbct, cbctFullBox, *manualAntiSeedsLines_[tId]->polylinePtr(), MR::VolumeSegmenter::Outside,
        worldToVoxelXf );

    const auto time1 = std::chrono::system_clock::now();
    const auto dt1 = std::chrono::duration_cast<std::chrono::milliseconds>( time1 - time0 );
    Logs::info( "Seed points to VoxelsBV dt={}ms", dt1.count() );

    // 0.025f - 0.15f is a good range to search individually best results.
    // But we need good setting for all cases.
    constexpr float cSegmentationExponentModifier = 0.04f;
    constexpr int cVoxelsExpansion = 25;

    if ( auto mayBeVoxelsBV = segmenter.segmentVolume( cSegmentationExponentModifier, cVoxelsExpansion ) )
    {
        MR::VoxelBitSet& voxelsBV = mayBeVoxelsBV.value();

        const auto time2 = std::chrono::system_clock::now();
        const auto dt2 = std::chrono::duration_cast<std::chrono::milliseconds>( time2 - time1 );
        Logs::info( "segmentVolume() call dt={}ms", dt2.count() );
        const MR::VolumeIndexer indexerVolumePart( segmenter.getVolumePartDimensions() );
        const MR::Vector3f& voxelSize = cbct->voxelSize();

        // Smooth volume selection
        const float expandShrinkDepth = 0.5f; // mm, todo - move to config //* smoothLevel_;
        const float maxSideOfVoxel = std::max( voxelSize.x, std::max( voxelSize.y, voxelSize.z ) );
        const int cSteps = (int)std::ceil( expandShrinkDepth / maxSideOfVoxel );
        MR::shrinkVoxelsMask( voxelsBV, indexerVolumePart, cSteps );
        MR::expandVoxelsMask( voxelsBV, indexerVolumePart, cSteps );

        const auto time3 = std::chrono::system_clock::now();
        const auto dt3 = std::chrono::duration_cast<std::chrono::milliseconds>( time3 - time2 );
        Logs::info( "Shrink-expand VoxelsMask dt={}ms", dt3.count() );

        if ( auto maybeMeshFromVoxels = segmenter.createMeshFromSegmentation( voxelsBV ) )
        {
            const MR::Mesh& meshFromVoxels = maybeMeshFromVoxels.value();
            const MR::FaceBitSet largestComponent = MR::MeshComponents::getLargestComponent( meshFromVoxels );

            MR::Mesh extractedMesh;
            extractedMesh.addMeshPart( MR::MeshPart( meshFromVoxels, &largestComponent ) );

            const auto time4 = std::chrono::system_clock::now();
            const auto dt4 = std::chrono::duration_cast<std::chrono::milliseconds>( time4 - time3 );
            Logs::info( "createMeshFromSegmentation() call dt={}ms", dt4.count() );

            // TODO: make smoothing a controllable parameter
            {
                MR::relax( extractedMesh, { { .iterations = 10 } } );
                MR::relaxKeepVolume( extractedMesh, { { .iterations = 20 } } );
                MR::relax( extractedMesh, { { .iterations = 10 } } );
            }

            // 2000 iterations takes time roughly as segmentVolume() does take.
            // I do not want to spend so much time at least when interactive mode.
            // As for me even 200 is enough ( with force = 0.250 ).
            MR::relaxKeepVolume( extractedMesh, { { .iterations = 500, .force = 0.250 } } );

            const auto time5 = std::chrono::system_clock::now();
            const auto dt5 = std::chrono::duration_cast<std::chrono::milliseconds>( time5 - time4 );
            Logs::info( "Postprocess extracted mesh dt={}ms", dt5.count() );

            MR::AffineXf3f xfToCBCT = DataModel::getXfToCbctForJaw( tId.jawType() );
            extractedMesh.transform( xfToCBCT.inverse() * worldToVoxelXf.inverse() );

            result = std::make_shared<MR::Mesh>( std::move( extractedMesh ) );
        }
    }

    Logs::info( "Extracting root fdi={} finished. Status = {}", tId.fdi(), result ? "OK" : "Failed" );

    return result;
}

void CTSegmentationPlugin::applyExtractedRoot_( std::shared_ptr<MR::Mesh> extractedMesh, ToothID tId ) const
{
    if ( extractedMesh )
    {
        MR::AppendHistory<MR::ChangeMeshAction>( "Apply Extracted Mesh", selectedCTTooth_, extractedMesh );
        if ( selectedCTTooth_->getOrigin() != DataModel::CTToothOrigin::Manual )
        {
            MR::AppendHistory<ChangeCTToothOriginAction>( selectedCTTooth_ );
            selectedCTTooth_->setOrigin( DataModel::CTToothOrigin::Manual );
        }
    }
    else
    {
        MR::pushNotification(
            { .text = s_tr( "Failed to extract tooth with given seeds" ), .type = MR::NotificationType::Error } );
        HelpersUI::ImGuiShowModalDialog(
            { .dialogType = HelpersUI::ModalDialogType::Ok,
              .name = s_tr( "Tooth extraction error!" ),
              .texts = {
                  { fmt::format( f_tr( "Failed to extract tooth {} with given seeds." ), toString( tId ) ) } } } );
    }
}

void CTSegmentationPlugin::prepareSegmentationObjects_()
{
    for ( auto type : { JawType::Upper, JawType::Lower } )
    {
        if ( DataModel::getCrownsTree( DataModel::getActiveJawPair(), type ) &&
             !DataModel::getCrownsTree( DataModel::getActiveJawPair(), type )->children().empty() )
        {
            const auto& crowns = DataModel::getCrownsTree( DataModel::getActiveJawPair(), type )->children();

            const MR::AffineXf3f xfToCBCT = DataModel::getXfToCbctForJaw( type );

            for ( int i = 0; i < crowns.size(); ++i )
            {
                const auto crownObj = std::dynamic_pointer_cast<DataModel::Crown>( crowns[i] );
                if ( crownObj && crownObj->meshPtr() )
                {
                    const MR::Mesh& crownMesh = *crownObj->meshPtr();
                    const ToothID tId = crownObj->getToothID();

                    createSeeds_( tId, crownMesh, xfToCBCT );
                    createFakeRootsSeeds_( tId, xfToCBCT );
                    createAntiSeeds_( tId, crownMesh, xfToCBCT );
                    createManualSeeds_( tId );
                    createManualAntiSeeds_( tId );
                }
            }
        }
    }
}

static std::shared_ptr<MR::ObjectPoints> sPrepareCloudForSeeds( const MR::Color& color, const char name[] )
{
    std::shared_ptr<MR::ObjectPoints> cloudObj = std::make_shared<MR::ObjectPoints>();
    cloudObj->setPointCloud( std::make_shared<MR::PointCloud>() ); // empty
    cloudObj->setPointSize( 5.f );
    cloudObj->setName( name );
    cloudObj->setFrontColor( color, false );
    cloudObj->setAncillary( true );
    cloudObj->setPickable( true );
    cloudObj->setVisible( false );

    return cloudObj;
}

void CTSegmentationPlugin::createSeeds_( const ToothID& tId, const MR::Mesh& crownMesh, const MR::AffineXf3f& xfToCBCT )
{
    std::shared_ptr<MR::ObjectPoints> seedPoints = sPrepareCloudForSeeds( MR::Color::green(), "seeds" );
    MR::SceneRoot::get().addChild( seedPoints );

    std::vector<MR::Vector3f> seedPts;
    // Seeds are inside crown.
    // Functions also fill holes  and use that filled part for seeding.
    prepareMeshPointsForSeeds_( crownMesh, seedPts, true, -0.1f );

    XfUtils::applyXf( seedPts, xfToCBCT );

    seedPoints->setPointCloud( std::make_shared<MR::PointCloud>( PointCloudUtils::makePointCloudFromPts( seedPts ) ) );
    seedPoints->setDirtyFlags( MR::DIRTY_ALL );

    seeds_[tId] = seedPoints;
}

void CTSegmentationPlugin::createAntiSeeds_(
    const ToothID& tId, const MR::Mesh& crownMesh, const MR::AffineXf3f& xfToCBCT )
{
    // Create anti-seeds from neighbours
    std::shared_ptr<MR::ObjectPoints> antiSeeds = sPrepareCloudForSeeds( MR::Color::red(), "antiseeds" );
    MR::SceneRoot::get().addChild( antiSeeds );

    std::vector<MR::Vector3f> antiseedPts;

    // for current crown we must not fill hole (that would be antiseeds within tooth)
    prepareMeshPointsForSeeds_( crownMesh, antiseedPts, false, 0.5f );

    DentalBitset neighborIds = DataModel::getNeighborTeethIds(
        DataModel::getActiveJawPair(), tId, 0, DataModel::OppositeNeighborsToInclude::Five );

    for ( const ToothID& neighborId : neighborIds )
    {
        auto neighborToothObj = DataModel::getCrown( DataModel::getActiveJawPair(), neighborId );
        if ( !neighborToothObj || !neighborToothObj->meshPtr() )
            continue;
        // we may fill hole for neighbours ( yet probably it does not matter).
        prepareMeshPointsForSeeds_(
            *neighborToothObj->meshPtr(), antiseedPts, true,
            std::nullopt /* expanding may make god points antiseeds 0.5f */ );
    }

    XfUtils::applyXf( antiseedPts, xfToCBCT );

    antiSeeds->setPointCloud(
        std::make_shared<MR::PointCloud>( PointCloudUtils::makePointCloudFromPts( antiseedPts ) ) );
    antiSeeds->setDirtyFlags( MR::DIRTY_ALL );

    antiSeeds_[tId] = antiSeeds;
}

void CTSegmentationPlugin::createFakeRootsSeeds_( const ToothID& tId, const MR::AffineXf3f& xfToCBCT )
{
    // Create pseudo-roots seeds
    std::shared_ptr<MR::ObjectPoints> autoSeeds = sPrepareCloudForSeeds( MR::Color::yellow(), "fakerootseeds" );
    MR::SceneRoot::get().addChild( autoSeeds );

    auto toothObj = DataModel::getTooth( DataModel::getActiveJawPair(), tId );
    std::vector<MR::Vector3f> autoSeedPts;

    // Note: tooth, not crown used!
    // prepareMeshPointsForSeeds_( *toothObj->mesh(), autoSeedPts, false, -0.25f );
    // prepareMeshPointsForSeeds_( *toothObj->mesh(), autoSeedPts, false, -0.5f );
    if ( toothObj && toothObj->meshPtr() )
    {
        prepareMeshPointsForSeeds_( *toothObj->meshPtr(), autoSeedPts, false, -1.f );
        prepareMeshPointsForSeeds_( *toothObj->meshPtr(), autoSeedPts, false, -2.f );
    }

    XfUtils::applyXf( autoSeedPts, xfToCBCT );

    autoSeeds->setPointCloud(
        std::make_shared<MR::PointCloud>( PointCloudUtils::makePointCloudFromPts( autoSeedPts ) ) );
    autoSeeds->setDirtyFlags( MR::DIRTY_ALL );

    fakeRootsSeeds_[tId] = autoSeeds;
}

void CTSegmentationPlugin::prepareSegmentationObjectsForToothWithoutCrown_( const DataModel::CTTooth& ctTooth )
{
    const ToothID tId = ctTooth.getToothID();
    const MR::AffineXf3f xfToCBCT = DataModel::getXfToCbctForJaw( tId.jawType() );

    createSeeds_( tId, *ctTooth.meshPtr(), xfToCBCT );
    createAntiSeedsFromNeighborCTTeeth_( ctTooth, xfToCBCT );

    fakeRootsSeeds_[tId] = sPrepareCloudForSeeds( MR::Color::yellow(), "fakerootseeds" );
    MR::SceneRoot::get().addChild( fakeRootsSeeds_[tId] );

    createManualSeeds_( tId );
    createManualAntiSeeds_( tId );
}

void CTSegmentationPlugin::createAntiSeedsFromNeighborCTTeeth_(
    const DataModel::CTTooth& ctTooth, const MR::AffineXf3f& xfToCBCT )
{
    std::shared_ptr<MR::ObjectPoints> antiSeeds = sPrepareCloudForSeeds( MR::Color::red(), "antiseeds" );
    MR::SceneRoot::get().addChild( antiSeeds );

    constexpr float cNeighborSearchDistance = 2.f; // mm
    const MR::Box3f toothBoxInCBCT = ctTooth.meshPtr()
                                         ->computeBoundingBox( &xfToCBCT )
                                         .expanded( MR::Vector3f::diagonal( cNeighborSearchDistance ) );

    std::vector<MR::Vector3f> antiseedPts;
    for ( std::shared_ptr<DataModel::CTTooth> neighborCTTooth : DataModel::getCTTeeth( DataModel::getActiveJawPair() ) )
    {
        if ( neighborCTTooth->getToothID() == ctTooth.getToothID() )
        {
            continue;
        }

        const MR::AffineXf3f neighborXfToCBCT = DataModel::getXfToCbctForJaw( neighborCTTooth->getToothID().jawType() );
        if ( !toothBoxInCBCT.intersects( neighborCTTooth->meshPtr()->computeBoundingBox( &neighborXfToCBCT ) ) )
        {
            continue;
        }

        std::vector<MR::Vector3f> neighborPts;
        prepareMeshPointsForSeeds_( *neighborCTTooth->meshPtr(), neighborPts, false );
        XfUtils::applyXf( neighborPts, neighborXfToCBCT );
        antiseedPts.insert( antiseedPts.end(), neighborPts.begin(), neighborPts.end() );
    }

    antiSeeds->setPointCloud(
        std::make_shared<MR::PointCloud>( PointCloudUtils::makePointCloudFromPts( antiseedPts ) ) );
    antiSeeds->setDirtyFlags( MR::DIRTY_ALL );

    antiSeeds_[ctTooth.getToothID()] = antiSeeds;
}

void CTSegmentationPlugin::createManualSeeds_( const ToothID& tId )
{
    std::shared_ptr<MR::ObjectPoints> seedPoints = sPrepareCloudForSeeds( MR::Color::green(), "manual seeds" );
    MR::SceneRoot::get().addChild( seedPoints );

    manualSeeds_[tId] = seedPoints;

    std::shared_ptr<MR::ObjectLines> seedsLines = std::make_shared<MR::ObjectLines>();
    seedsLines->setName( "lines seeds" );
    seedsLines->setFrontColor( MR::Color::green(), false );
    seedsLines->setPolyline( std::make_shared<MR::Polyline3>() );
    seedsLines->setLineWidth( 3.f );
    seedsLines->setAncillary( true );
    MR::SceneRoot::get().addChild( seedsLines );

    manualSeedsLines_[tId] = seedsLines;
}

void CTSegmentationPlugin::createManualAntiSeeds_( const ToothID& tId )
{
    std::shared_ptr<MR::ObjectPoints> seedPoints = sPrepareCloudForSeeds( MR::Color::red(), "manual antiseeds" );
    MR::SceneRoot::get().addChild( seedPoints );

    manualAntiSeeds_[tId] = seedPoints;

    std::shared_ptr<MR::ObjectLines> seedsLines = std::make_shared<MR::ObjectLines>();
    seedsLines->setName( "lines antiseeds" );
    seedsLines->setFrontColor( MR::Color::red(), false );
    seedsLines->setPolyline( std::make_shared<MR::Polyline3>() );
    seedsLines->setLineWidth( 3.f );
    seedsLines->setAncillary( true );
    MR::SceneRoot::get().addChild( seedsLines );

    manualAntiSeedsLines_[tId] = seedsLines;
}

void CTSegmentationPlugin::clearSegmentationObjects_()
{
    auto removeObjectsFromScene = []( DentalContainer<std::shared_ptr<MR::ObjectPoints>> objects )
    {
        for ( const auto& object : objects )
        {
            if ( object.value() )
            {
                object->get()->detachFromParent();
            }
        }
    };

    removeObjectsFromScene( seeds_ );
    removeObjectsFromScene( antiSeeds_ );
    removeObjectsFromScene( fakeRootsSeeds_ );

    removeObjectsFromScene( manualSeeds_ );
    removeObjectsFromScene( manualAntiSeeds_ );

    auto removeLinesFromScene = []( DentalContainer<std::shared_ptr<MR::ObjectLines>> objects )
    {
        for ( const auto& object : objects )
        {
            if ( object.value() )
            {
                object->get()->detachFromParent();
            }
        }
    };

    removeLinesFromScene( manualSeedsLines_ );
    removeLinesFromScene( manualAntiSeedsLines_ );

    seeds_.clear();
    antiSeeds_.clear();
    fakeRootsSeeds_.clear();

    manualSeeds_.clear();
    manualAntiSeeds_.clear();

    manualSeedsLines_.clear();
    manualAntiSeedsLines_.clear();
}

void CTSegmentationPlugin::drawSeedsVisibilityOptions_()
{
    SI::UI::checkbox( _tr( "Toggle seeds visibility" ), &showSeedsClouds_ );
    SI::UI::checkbox( _tr( "Toggle anti seeds visibility" ), &showAntiSeedsClouds_ );
    SI::UI::checkbox( _tr( "Toggle fake root seeds visibility" ), &showFakeRootSeedsClouds_ );

    ImGui::Spacing();

    SI::UI::checkbox( _tr( "Toggle manual seeds visibility" ), &showManualSeedsClouds_ );
    SI::UI::checkbox( _tr( "Toggle manual anti seeds visibility" ), &showManualAntiSeedsClouds_ );
}

void CTSegmentationPlugin::setClipPlanePosition_( const MR::Vector3f& centralPoint, const MR::Vector3f& planeNormal )
{
    clipCentralPoint_ = centralPoint;
    clipPlaneNormal_ = planeNormal;
    clipPlaneGfxOutdated_ = true;

    // To avoid see-through glitches
    constexpr float cLittleOffset = 0.1f; // mm
    MR::Vector3f centralPointWithOffset = centralPoint - cLittleOffset * planeNormal;

    viewer->viewport().setClippingPlane( MR::Plane3f::fromDirAndPt( planeNormal, centralPointWithOffset ) );
}

void CTSegmentationPlugin::setClipPlaneStatus_( bool on )
{
    clipPlaneOn_ = on;
    if ( clipPlaneOn_ && clipPlaneGfx_ )
    {
        if ( behaviour_ == BRUSH_SEEDS )
            makeBrushOnPlane_();
    }
    else
    {
        brushPlane_.reset();
    }

    applyCurrentClippingToObjects_();
}

void CTSegmentationPlugin::applyCurrentClippingToObjects_()
{
    // Probably we should  go recursively over scene.
    // But for now just main objects.

    for ( const std::shared_ptr<DataModel::CTTooth>& tooth : DataModel::getCTTeeth( DataModel::getActiveJawPair() ) )
    {
        tooth->setVisualizeProperty( clipPlaneOn_, MR::VisualizeMaskType::ClippedByPlane, MR::ViewportMask::all() );
    }

    const auto& cbct = DataModel::getCBCT( DataModel::getActiveJawPair() );
    cbct->setVisualizeProperty( clipPlaneOn_, MR::VisualizeMaskType::ClippedByPlane, MR::ViewportMask::all() );

    if ( clipPlaneGfx_ )
    {
        clipPlaneGfx_->setVisible( clipPlaneOn_ );
    }
}

void CTSegmentationPlugin::dropToothSelection_()
{
    if ( selectedCTTooth_ )
    {
        selectedCTTooth_ = nullptr;
        clearBrushes_();
        behaviour_ = TOOTH_SELECT;

        for ( std::shared_ptr<DataModel::CTTooth> tooth : DataModel::getCTTeeth( DataModel::getActiveJawPair() ) )
        {
            tooth->setVisible( true );
        }

        setAllTeethAsActiveArea_();

        // instead we may want to setup new position of clip plane (setClipPlanePosition_())
        // When user decides to turn on clip plane it will be there.
        clipPlaneGfxOutdated_ = true;
        setClipPlaneStatus_( false );

        // teeth and some voxels
        viewer->preciseFitDataViewport( MR::ViewportMask::all() );

        MR::getViewerInstance().getGlobalHistoryStore()->clear();
    }
}

void CTSegmentationPlugin::setAllTeethAsActiveArea_( bool showMessage )
{
    SET_BUSY_BLOCK;
    const auto& cbct = DataModel::getCBCT( DataModel::getActiveJawPair() );
    const MR::Box3f maxBox = { MR::Vector3f(), MR::mult( cbct->voxelSize(), MR::Vector3f( cbct->dimensions() ) ) };

    MR::Box3f box;
    const auto& crowns = DataModel::getCrowns( DataModel::getActiveJawPair() );

    if ( crowns.empty() )
    {
        Logs::error( "Case is not segmented." );
        HelpersUI::ImGuiShowModalDialog(
            HelpersUI::ModalDialogType::Warning, s_tr( "IO scans are not segmented." ),
            s_tr( "Please perform segmentation." ) );
    }

    bool someCrownsAreOutside = false;
    DentalContainer<MR::Vector3f> crownCenters;
    for ( const auto& crown : crowns )
    {
        const MR::Vector3f center = crown->get()->meshPtr()->findCenterFromBBox();
        const MR::AffineXf3f& xfToSkull = DataModel::getXfToCbctForJaw( crown.id().jawType() );
        const MR::Vector3f centerTransformed = xfToSkull( center );
        box.include( centerTransformed );

        someCrownsAreOutside = someCrownsAreOutside || !maxBox.contains( centerTransformed );
    }

    constexpr float cBoxExpansion = 25.f; // mm
    box = box.expanded( MR::Vector3f::diagonal( cBoxExpansion ) );
    box.intersect( maxBox );

    if ( someCrownsAreOutside || !box.valid() ) // box validness is checked just in case
    {
        Logs::error( "Invalid bounding box. Probably io scans are not aligned to cbct." );
        if ( showMessage )
            crownsAlignmentWarningPending_ = true;
        return;
    }

    // Ensure correct work of getVoxelIdByPoint()
    box = box.expanded( -0.1f * cbct->voxelSize() );

    MR::Box3i boxCells;
    boxCells.min = cbct->getCoordinateByVoxelId( cbct->getVoxelIdByPoint( box.min ) );
    boxCells.max = cbct->getCoordinateByVoxelId( cbct->getVoxelIdByPoint( box.max ) );

    const float minVoxelSideSize = sMinVoxelSide( cbct->voxelSize() );
    MR::ObjectVoxels::VolumeRenderingParams volumeRenderingParams = cbct->getVolumeRenderingParams();
    volumeRenderingParams.samplingStep = 3.f * minVoxelSideSize;
    volumeRenderingParams.alphaLimit = 30; // compensate rare samples
    cbct->setVolumeRenderingParams( volumeRenderingParams );

    cbct->setActiveBounds( boxCells, nullptr, false );
}

void CTSegmentationPlugin::setFullSkullAsActiveArea_()
{
    SET_BUSY_BLOCK;
    const auto& cbct = DataModel::getCBCT( DataModel::getActiveJawPair() );
    const MR::Box3i maxBox = { MR::Vector3i(), cbct->dimensions() };

    cbct->setActiveBounds( maxBox );

    const float minVoxelSideSize = sMinVoxelSide( cbct->voxelSize() );
    MR::ObjectVoxels::VolumeRenderingParams volumeRenderingParams = cbct->getVolumeRenderingParams();
    volumeRenderingParams.samplingStep = 5.f * minVoxelSideSize;
    volumeRenderingParams.alphaLimit = 50; // compensate rare samples
    cbct->setVolumeRenderingParams( volumeRenderingParams );
}

void CTSegmentationPlugin::setSingleToothAsActiveArea_( const DataModel::CTTooth& ctTooth )
{
    SET_BUSY_BLOCK;
    const auto& cbct = DataModel::getCBCT( DataModel::getActiveJawPair() );
    const MR::AffineXf3f& xfToSkull = DataModel::getXfToCbctForJaw( ctTooth.getToothID().jawType() );

    MR::Box3f box = ctTooth.meshPtr()->getBoundingBox();
    box = MR::transformed( box, xfToSkull );

    constexpr float cBoxExpansionAroundUnit = 5.f; // mm
    box = box.expanded( MR::Vector3f::diagonal( cBoxExpansionAroundUnit ) );
    const MR::Box3f maxBox{ MR::Vector3f(), MR::mult( cbct->voxelSize(), MR::Vector3f( cbct->dimensions() ) ) };
    box.intersect( maxBox );

    // Ensure correct work of getVoxelIdByPoint()
    box = box.expanded( -0.1f * cbct->voxelSize() );

    MR::Box3i boxCells{
        cbct->getCoordinateByVoxelId( cbct->getVoxelIdByPoint( box.min ) ),
        cbct->getCoordinateByVoxelId( cbct->getVoxelIdByPoint( box.max ) ) };

    cbct->setActiveBounds( boxCells, {}, false );

    const float minVoxelSideSize = sMinVoxelSide( cbct->voxelSize() );
    MR::ObjectVoxels::VolumeRenderingParams volumeRenderingParams = cbct->getVolumeRenderingParams();
    volumeRenderingParams.samplingStep = minVoxelSideSize; // -1.f; // default - max. quality ( and it not sampling  by
                                                           // each intersection of ray with voxels as far as I know)
    volumeRenderingParams.alphaLimit = 10; // default
    cbct->setVolumeRenderingParams( volumeRenderingParams );
}

void CTSegmentationPlugin::selectTooth_( std::shared_ptr<DataModel::CTTooth> toothObj )
{
    selectedCTTooth_ = toothObj;
    if ( !seeds_.index()[selectedCTTooth_->getToothID()] )
    {
        prepareSegmentationObjectsForToothWithoutCrown_( *selectedCTTooth_ );
    }
    setSingleToothAsActiveArea_( *selectedCTTooth_ );

    behaviour_ = BRUSH_SEEDS;
    makeBrushes_();

    const auto& cbct = DataModel::getCBCT( DataModel::getActiveJawPair() );
    setClipPlaneStatus_( false );
    setClipPlanePosition_(
        MR::mult( MR::Vector3f( cbct->getActiveBounds().center() ), cbct->voxelSize() ), MR::Vector3f::plusY() );

    for ( std::shared_ptr<DataModel::CTTooth> tooth : DataModel::getCTTeeth( DataModel::getActiveJawPair() ) )
    {
        tooth->setVisible( tooth == selectedCTTooth_ );
    }

    MR::getViewerInstance().getGlobalHistoryStore()->clear();

    // Fit does not happen properly for volume rendered skull (to be fixed in future MR).
    // (Probably because we do not force update of mesh with setActiveBounds() for tooth and teeth selection.)
    // We want to show tooth and some place around.
    viewer->preciseFitDataViewport(
        MR::ViewportMask::all(),
        MR::Viewport::FitDataParams( 0.5f, false, MR::FitMode::CustomObjectsList, { selectedCTTooth_ } ) );
}

void CTSegmentationPlugin::addSeed_( MR::ObjectPoints& cloudObj, const ToothID id, const MR::Vector3f& p )
{
    SCOPED_HISTORY( _t( "Add Seed point" ) );
    MR::PointCloud& pc = *cloudObj.varPointCloud();
    pc.addPoint( p );
    pc.invalidateCaches();
    cloudObj.setDirtyFlags( MR::DIRTY_ALL );

    MR::AppendHistory<AddSeedsPointsAction>( cloudObj, 1 );

    // TODO: full rebuild of voxel bitvectors happen.
    // Instead just 1 bit to be added
    std::shared_ptr<MR::Mesh> extractedMesh = extractRoot_( id );
    applyExtractedRoot_( std::move( extractedMesh ), id );
}

void CTSegmentationPlugin::addSeedLine_( const ToothID id, const MR::Vector3f& p0, const MR::Vector3f& p1, bool isSeed )
{
    SCOPED_HISTORY( _t( "AddSeedLine" ) );
    std::shared_ptr<MR::ObjectLines>& objLines = isSeed ? manualSeedsLines_[id] : manualAntiSeedsLines_[id];
    MR::AppendHistory<AddLineSeedsPolyAction>( *objLines );

    auto& poly = *objLines->varPolyline();
    MR::Vector3f arr[2] = { p0, p1 };
    poly.addFromPoints( arr, 2 );
    poly.invalidateCaches();
    objLines->setDirtyFlags( MR::DIRTY_ALL );

    std::shared_ptr<MR::Mesh> extractedMesh = extractRoot_( id );
    applyExtractedRoot_( std::move( extractedMesh ), id );
}

void CTSegmentationPlugin::clearClipPlaneGfx_()
{
    if ( clipPlaneGfx_ )
    {
        // drop oldPlane
        clipPlaneGfx_->detachFromParent();
        clipPlaneGfx_ = nullptr;
    }

    brushPlane_.reset();

    clipPlaneGfxOutdated_ = true;
}

void CTSegmentationPlugin::updateClipPlaneGfx_()
{
    if ( clipPlaneOn_ && clipPlaneGfxOutdated_ )
    {
        clearClipPlaneGfx_();

        const auto& cbct = DataModel::getCBCT( DataModel::getActiveJawPair() );
        const MR::Box3i& activeBounds = cbct->getActiveBounds();
        const MR::Vector3f& voxelSize = cbct->voxelSize();

        const float minVoxelSideSize = sMinVoxelSide( voxelSize );

        MR::Box3f activeBox = {
            MR::mult( MR::Vector3f( activeBounds.min ), voxelSize ),
            MR::mult( MR::Vector3f( activeBounds.max ), voxelSize ) };

        const int nCells = (int)std::ceil( activeBox.diagonal() / minVoxelSideSize );
        MR::Mesh mesh = sMakeRectMesh( minVoxelSideSize, minVoxelSideSize, nCells, nCells );

        mesh.transform(
            MR::AffineXf3f( MR::Matrix3f::rotation( MR::Vector3f::plusZ(), clipPlaneNormal_ ), clipCentralPoint_ ) *
            MR::AffineXf3f::translation(
                MR::Vector3f( -0.5f * nCells * minVoxelSideSize, -0.5f * nCells * minVoxelSideSize, 0.f ) ) );

        std::shared_ptr<MR::ObjectMesh> planeGfx = std::make_shared<MR::ObjectMesh>();

        auto t1 = std::chrono::system_clock::now();

        planeGfx->setMesh( std::make_shared<MR::Mesh>( mesh ) );
        planeGfx->setFrontColor( MR::Color::black(), false );
        planeGfx->setBackColor( MR::Color::black() );
        planeGfx->setAncillary( true );
        planeGfx->setName( "ClipPlaneGfx" );
        planeGfx->setPickable( true );
        planeGfx->setVisualizeProperty(
            true, MR::MeshVisualizePropertyType::BordersHighlight, MR::ViewportMask::all() );
        planeGfx->setBordersColor( MR::Color::blue() );

        // planeGfx->setVisualizeProperty(
        //     true, MR::MeshVisualizePropertyType::Edges, MR::ViewportMask::all() );

        planeGfx->setTextures( { sMakeTexture() } );
        planeGfx->setVisualizeProperty( true, MR::MeshVisualizePropertyType::Texture, MR::ViewportMask::all() );

        // Can be removed if we do not fully recreate object
        planeGfx->setVisible( clipPlaneOn_ );

        planeGfx->setGlobalAlpha( clipPlaneGlobalAlpha_ );

        MR::SceneRoot::get().addChild( planeGfx );
        clipPlaneGfx_ = planeGfx;

        // const MR::Vector3f& voxelSize = cbct->voxelSize();

        updateClipPlaneUVsAnyType_();

        auto t2 = std::chrono::system_clock::now();
        auto dt = std::chrono::duration_cast<std::chrono::milliseconds>( t2 - t1 );
        Logs::info( "Update planeGfx object dt={}", dt.count() );

        planeGfx->setDirtyFlags( MR::DIRTY_ALL );

        if ( behaviour_ == BRUSH_SEEDS )
        {
            makeBrushOnPlane_();
        }

        clipPlaneGfxOutdated_ = false;
        clipPlaneUVOutdated_ = false;
    }

    if ( clipPlaneOn_ && clipPlaneUVOutdated_ )
    {
        updateClipPlaneUVsAnyType_();
        clipPlaneUVOutdated_ = false;
    }
}

void CTSegmentationPlugin::drawIncludeExcludeControl_()
{
    // Exclude / include
    bool addActive = ImGui::GetIO().KeyShift;
    const float width = ImGui::GetContentRegionAvail().x;
    const float h = 2.f * ImGui::GetFontSize();
    const float rounding = ImGui::GetStyle().FrameRounding;
    ImVec2 leftTop = ImGui::GetCursorScreenPos();
    ImVec2 rightBottom = leftTop + ImVec2( width, h );

    ImU32 txtColor = ImGui::GetColorU32( ImGui::GetStyle().Colors[ImGuiCol_Text] );
    ImU32 borderColor = ImGui::GetColorU32( ImGui::GetStyle().Colors[ImGuiCol_Border] );

    // todo
    // Not clear what color to use. Need own style guard anyway.
    ImU32 backSelected = ImGui::GetColorU32( ImGui::GetStyle().Colors[ImGuiCol_WindowBg] );
    ImU32 backCommon = ImGui::GetColorU32( ImGui::GetStyle().Colors[ImGuiCol_TitleBgActive] );

    ImDrawList& drawList = *ImGui::GetWindowDrawList();
    drawList.AddRectFilled( leftTop, rightBottom, backCommon, rounding );

    std::string excludeStr = _tr( "Exclude" );
    std::string includeStr = _tr( "Include" );
    const ImVec2 excludeStrSize = ImGui::CalcTextSize( excludeStr.c_str() );
    const ImVec2 includeStrSize = ImGui::CalcTextSize( includeStr.c_str() );
    const float xMiddle = 0.5f * ( leftTop.x + rightBottom.x );
    if ( addActive )
    {
        ImVec2 middleBottom{ xMiddle, rightBottom.y };
        drawList.AddRectFilled( leftTop, middleBottom, backSelected, rounding );
        drawList.AddRect( leftTop, middleBottom, borderColor, rounding );
    }
    else
    {
        ImVec2 middleUp{ xMiddle, leftTop.y };
        drawList.AddRectFilled( middleUp, rightBottom, backSelected, rounding );
        drawList.AddRect( middleUp, rightBottom, borderColor, rounding );
    }

    ImVec2 includeStrPos = leftTop + ImVec2( 0.25f * width, 0.5f * h ) - 0.5f * includeStrSize;
    drawList.AddText( includeStrPos, txtColor, includeStr.c_str() );

    ImVec2 excludeStrPos = leftTop + ImVec2( 0.75f * width, 0.5f * h ) - 0.5f * excludeStrSize;
    drawList.AddText( excludeStrPos, txtColor, excludeStr.c_str() );

    if ( ImGuiHelpers::invisibleButton( "##include_area", { 0.5f * width, h } ) )
    {
        std::cout << "Include" << std::endl;
        // TODO - not supported by app yet
    }

    if ( ImGui::IsItemHovered() )
    {
        ImGui::SetTooltip( "%s", _tr( "Grow material" ) );
    }

    ImGui::SameLine();
    if ( ImGuiHelpers::invisibleButton( "##exclude_area", { 0.5f * width, h } ) )
    {
        std::cout << "Exclude" << std::endl;
        // TODO- not supported by app yet
    }

    if ( ImGui::IsItemHovered() )
    {
        ImGui::SetTooltip( "%s", _tr( "Block growth" ) );
    }
}

void CTSegmentationPlugin::drawPerToothProcessingPart_()
{
    SI::UI::sectionHeaderInline( _tr( "Root Refinement Markers" ) );

    drawIncludeExcludeControl_();

    const auto anyManualSeedAdded = [this]( const ToothID id ) -> bool
    {
        return manualSeeds_[id]->pointCloudPtr()->validPoints.any() ||
            manualAntiSeeds_[id]->pointCloudPtr()->validPoints.any() ||
            manualSeedsLines_[id]->polylinePtr()->topology.getValidVerts().any() ||
            manualAntiSeedsLines_[id]->polylinePtr()->topology.getValidVerts().any();
    };

    const auto clearCloud = []( MR::ObjectPoints& cloudObj )
    {
        MR::PointCloud& pc = *cloudObj.varPointCloud();

        pc.points.clear();
        pc.normals.clear();
        pc.validPoints.clear();
        pc.invalidateCaches();
        cloudObj.setDirtyFlags( MR::DIRTY_ALL );
    };

    const auto clearLine = []( MR::ObjectLines& lineObj )
    {
        MR::Polyline3& poly = *lineObj.varPolyline();
        poly = MR::Polyline3{};
        poly.invalidateCaches();
        lineObj.setDirtyFlags( MR::DIRTY_ALL );
    };

    if ( ImGui::BeginTable( "##tooth_by_tooth_progress", 2 ) )
    {
        const float availableWidth = ImGui::GetContentRegionAvail().x;
        ImGui::TableSetupColumn( "##1ForReset", ImGuiTableColumnFlags_WidthFixed, 0.5f * availableWidth );
        ImGui::TableSetupColumn( "##2ColPrevNext", ImGuiTableColumnFlags_WidthFixed, 0.5f * availableWidth );

        ImGui::TableNextRow();
        ImGui::TableNextColumn();

        std::string clearSeedsDisableReason = selectedCTTooth_ ? anyManualSeedAdded( selectedCTTooth_->getToothID() )
                ? ""
                : _tr( "No manual seeds added to tooth selected." )
                                                               : _tr( "No tooth selected." );

        if ( SI::UI::button(
                 SI::UI::ButtonType::Cancel, ( s_tr( "Reset" ) + "##Clear manual seeds" ).c_str(),
                 { 0.25f * availableWidth, 0 }, _tr( "Clear all manual seeds and anti-seeds for selected tooth." ),
                 clearSeedsDisableReason.c_str() ) )
        {
            const ToothID id = selectedCTTooth_->getToothID();

            SCOPED_HISTORY( _t( "Clear all seeds on selected tooth" ) );

            auto& manualSeeds = *manualSeeds_[id];
            auto& manualAntiSeeds = *manualAntiSeeds_[id];
            auto& manualSeedsLines = *manualSeedsLines_[id];
            auto& manualAntiSeedsLines = *manualAntiSeedsLines_[id];
            MR::AppendHistory<ResetPointsSeedsAction>( manualSeeds );
            MR::AppendHistory<ResetPointsSeedsAction>( manualAntiSeeds );
            MR::AppendHistory<ResetLineSeedsAction>( manualSeedsLines );
            MR::AppendHistory<ResetLineSeedsAction>( manualAntiSeedsLines );
            clearCloud( manualSeeds );
            clearCloud( manualAntiSeeds );
            clearLine( manualSeedsLines );
            clearLine( manualAntiSeedsLines );

            std::shared_ptr<MR::Mesh> extractedMesh = extractRoot_( id );
            applyExtractedRoot_( std::move( extractedMesh ), id );
        }

        ImGui::TableNextColumn();
        // 2 buttons in the cell
        const MR::Vector2f prevNextButtonSize = { ImGuiHelpers::calcItemWidth( 2 ), 0 };
        std::string disableReason =
            DataModel::hasCTTeeth( DataModel::getActiveJawPair() ) ? "" : _tr( "No CT teeth extracted yet." );

        if ( SI::UI::button(
                 SI::UI::ButtonType::Previous, ( s_tr( "Previous" ) + "##CT_prev" ).c_str(), prevNextButtonSize,
                 _tr( "Switch to previous tooth. Use CTRL + SPACE shortcut." ), disableReason.c_str() ) )
        {
            onPrevPressed_();
        }

        ImGui::SameLine();
        if ( SI::UI::button(
                 SI::UI::ButtonType::AcceptGoNext, ( s_tr( "Accept" ) + "##CT_proceede" ).c_str(), prevNextButtonSize,
                 _tr( "Accept and switch to next tooth. Use SPACE shortcut." ), disableReason.c_str() ) )
        {
            onNextPressed_();
        }

        ImGui::EndTable();
    }

    ImGui::Separator();
    int mode = static_cast<int>( behaviour_ );

    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        // Most probably this variant will be deleted. Keep it for a while.
        if ( SI::UI::buttonUnique(
                 SI::UI::ButtonType::Standard, _tr( "Dev:Seeds to tooth" ), { 0.f, 0.f }, mode,
                 static_cast<int>( PICK_SEEDS ), _tr( "Add seeds to extracted CT tooth" ) ) )
        {
            behaviour_ = BRUSH_SEEDS;
            clearBrushes_();
        }

        if ( ImGui::IsItemHovered() )
        {
            ImGui::SetTooltip(
                "%s",
                _tr( "In this mode LMB click on selected tooth or clip plane to add anti-seed.\n"
                     "Use Shift + LMB Click on selected tooth or clip plane to add seed." ) );
        }

        ImGui::SameLine();

        std::string brushSeedsDisableReason = selectedCTTooth_ ? "" : _tr( "No tooth selected." );
        if ( SI::UI::buttonUnique(
                 SI::UI::ButtonType::Standard, _tr( "Dev:Brush seeds to tooth" ), { 0.f, 0.f }, mode,
                 static_cast<int>( BRUSH_SEEDS ), _tr( "Add seeds to extracted CT tooth with brush" ),
                 brushSeedsDisableReason.c_str() ) )
        {
            behaviour_ = BRUSH_SEEDS;
            if ( selectedCTTooth_ )
            {
                makeBrushes_();
            }
        }

        if ( ImGui::IsItemHovered() )
        {
            ImGui::SetTooltip(
                "%s",
                _tr( "In this mode use mouse brush on selected tooth or clip plane to add anti-seeds.\n"
                     "Press Shift to add seed." ) );
        }

        if ( SI::UI::buttonUnique(
                 SI::UI::ButtonType::Standard, _tr( "Dev:Select tooth" ), { 0.f, 0.f }, mode,
                 static_cast<int>( TOOTH_SELECT ), _tr( "Select tooth with mouse click" ) ) )
        {
            dropToothSelection_();
            behaviour_ = TOOTH_SELECT;
        }
    }

    if ( SI::UI::buttonUnique(
             SI::UI::ButtonType::Standard, _tr( "Adjust clip plane" ), { 0.f, 0.f }, mode,
             static_cast<int>( SELECT_CLIP_PLANE ), _tr( "Select to make change clip plane" ) ) )
    {
        if ( behaviour_ == SELECT_CLIP_PLANE )
        {
            // to default mode
            behaviour_ = BRUSH_SEEDS;
            if ( selectedCTTooth_ )
            {
                makeBrushes_();
            }
        }
        else
        {
            behaviour_ = SELECT_CLIP_PLANE;
            clearBrushes_();
        }
    }
}

void CTSegmentationPlugin::onNextPressed_()
{
    DentalContainer<std::shared_ptr<DataModel::CTTooth>> ctteeth =
        DataModel::getCTTeeth( DataModel::getActiveJawPair() );

    auto beginIt = std::begin( ctteeth );
    auto endIt = std::end( ctteeth );

    if ( selectedCTTooth_ )
    {
        selectedCTTooth_->setAccepted( true ); // Next is named "Accept" in the UI
        auto it = std::find_if(
            beginIt, endIt, [id = selectedCTTooth_->getToothID()]( const auto& ref ) { return ref.id() == id; } );

        if ( it != endIt )
        {
            ++it;
            // Try to find not accepted after currently selected
            auto itNotAccepted =
                std::find_if( it, endIt, []( const auto& ref ) { return !ref.value()->isAccepted(); } );
            if ( itNotAccepted == endIt )
            {
                // Try to find not accepted before currently selected
                itNotAccepted =
                    std::find_if( beginIt, it, []( const auto& ref ) { return !ref.value()->isAccepted(); } );
            }

            if ( itNotAccepted == endIt )
            {
                // All teeth accepted, just drop any selection
                dropToothSelection_();
                return;
            }

            it = itNotAccepted;
        }
        else
        {
            // not found - should not ever happen - just take 1st non-accepted
            it = std::find_if( beginIt, endIt, []( const auto& ref ) { return !ref.value()->isAccepted(); } );
        }

        if ( it != endIt )
        {
            selectTooth_( ( *it ).value() );
        }
    }
    else
    {
        auto it = std::find_if( beginIt, endIt, []( const auto& ref ) { return !ref.value()->isAccepted(); } );
        if ( it != endIt )
        {
            selectTooth_( ( *it ).value() );
        }
        else
        {
            if ( beginIt != endIt )
                selectTooth_( ( *beginIt ).value() );
        }
    }
}

void CTSegmentationPlugin::onPrevPressed_()
{
    DentalContainer<std::shared_ptr<DataModel::CTTooth>> ctteeth =
        DataModel::getCTTeeth( DataModel::getActiveJawPair() );

    auto beginIt = std::begin( ctteeth );
    auto endIt = std::end( ctteeth );

    if ( selectedCTTooth_ )
    {
        auto it = std::find_if(
            beginIt, endIt, [id = selectedCTTooth_->getToothID()]( const auto& ref ) { return ref.id() == id; } );

        if ( it != endIt )
        {
            if ( it == beginIt )
            {
                dropToothSelection_();
                return;
            }
            else
            {
                --it;
            }
            if ( it == endIt )
            {
                it = beginIt;
            }
        }
        else
        {
            // not found - should not ever happen - just take 1st
            it = beginIt;
        }

        if ( it != endIt )
        {
            selectTooth_( ( *it ).value() );
        }
    }
    else
    {
        if ( beginIt != endIt )
        {
            auto it = std::prev( endIt );
            selectTooth_( ( *it ).value() );
        }
    }
}

void CTSegmentationPlugin::onBrushApply_( const MR::VertBitSet& region )
{
    SCOPED_HISTORY( _t( "AddBrushPoints" ) );
    assert( selectedCTTooth_ );
    const MR::Mesh& mesh = *selectedCTTooth_->meshPtr();

    const ToothID id = selectedCTTooth_->getToothID();
    const MR::AffineXf3f xfToCbct = DataModel::getXfToCbctForJaw( id.jawType() );

    MR::ObjectPoints& cloudObj = ImGui::GetIO().KeyShift ? *manualSeeds_[id] : *manualAntiSeeds_[id];
    MR::PointCloud& pc = *cloudObj.varPointCloud();
    for ( const MR::VertId v : region )
    {
        pc.addPoint( xfToCbct( mesh.points[v] ) );
    }

    MR::AppendHistory<AddSeedsPointsAction>( cloudObj, (int)region.count() );

    pc.invalidateCaches();
    cloudObj.setDirtyFlags( MR::DIRTY_ALL );

    std::shared_ptr<MR::Mesh> extractedMesh = extractRoot_( id );
    applyExtractedRoot_( std::move( extractedMesh ), id );
}

void CTSegmentationPlugin::onBrushOnPlaneApply_( const MR::VertBitSet& region )
{
    SCOPED_HISTORY( _t( "AddBrushPointsOnClipPlane" ) );
    assert( selectedCTTooth_ );
    const MR::Mesh& mesh = *clipPlaneGfx_->meshPtr();

    const ToothID id = selectedCTTooth_->getToothID();

    // the clip plane mesh is already built in CBCT space, so no xfToCbct here
    MR::ObjectPoints& cloudObj = ImGui::GetIO().KeyShift ? *manualSeeds_[id] : *manualAntiSeeds_[id];
    MR::PointCloud& pc = *cloudObj.varPointCloud();
    for ( const MR::VertId v : region )
    {
        pc.addPoint( mesh.points[v] );
    }

    MR::AppendHistory<AddSeedsPointsAction>( cloudObj, (int)region.count() );

    pc.invalidateCaches();
    cloudObj.setDirtyFlags( MR::DIRTY_ALL );

    std::shared_ptr<MR::Mesh> extractedMesh = extractRoot_( id );
    applyExtractedRoot_( std::move( extractedMesh ), id );
}

void CTSegmentationPlugin::makeBrush_()
{
    std::shared_ptr<SeedsBrushWidget> brush = std::make_shared<SeedsBrushWidget>();

    brush->init( selectedCTTooth_ );
    brush->setIgnoreOcclusion( true );
    brush->setCallBackMouseUp( [this]( const MR::VertBitSet& region ) { onBrushApply_( region ); } );
    brush->setAreaColor( MR::Color::red() );

    brush_ = std::move( brush );
}

void CTSegmentationPlugin::makeBrushOnPlane_()
{
    std::shared_ptr<SeedsBrushWidget> brush = std::make_shared<SeedsBrushWidget>();

    // Trick: make an additional transparent plane object.
    // Brush will appear on that object and will not kill texture of main object.
    std::shared_ptr<MR::ObjectMesh> clipPlaneForSeedsGfx =
        std::static_pointer_cast<MR::ObjectMesh>( clipPlaneGfx_->clone() );
    clipPlaneGfx_->addChild( clipPlaneForSeedsGfx );

    clipPlaneForSeedsGfx->setFrontColor( MR::Color::transparent(), false );
    clipPlaneForSeedsGfx->setBackColor( MR::Color::transparent() );
    clipPlaneForSeedsGfx->setVisualizeProperty(
        false, MR::MeshVisualizePropertyType::Texture, MR::ViewportMask::all() );

    brush->init( clipPlaneForSeedsGfx );
    brush->setIgnoreOcclusion( true );
    brush->setCallBackMouseUp( [this]( const MR::VertBitSet& region ) { onBrushOnPlaneApply_( region ); } );
    brush->setAreaColor( MR::Color::red() );

    brushPlane_ = std::move( brush );
}

void CTSegmentationPlugin::makeBrushes_()
{
    makeBrush_();

    if ( clipPlaneGfx_ )
    {
        makeBrushOnPlane_();
    }
}

void CTSegmentationPlugin::clearBrushes_()
{
    brush_.reset();
    brushPlane_.reset();
}

void CTSegmentationPlugin::drawClipPlaneOptions_()
{
    bool currentClipPlaneStatus = clipPlaneOn_;
    if ( SI::UI::checkbox( _tr( "Clip plane" ), &currentClipPlaneStatus ) )
    {
        setClipPlaneStatus_( currentClipPlaneStatus );
    }

    SI::UI::checkbox( _tr( "Auto flip clip plane" ), &autoFlipClipPlaneNormal_ );

    ImGui::BeginDisabled( !clipPlaneGfx_ || !clipPlaneOn_ );
    int clipPlaneGlobalAlpha = clipPlaneGlobalAlpha_;
    // Do not allow full opacity (255) because it breaks tricky rendering of seeds brush.
    // (Used additional plane object.)
    if ( SI::UI::slider( _tr( "Clip plane opacity" ), clipPlaneGlobalAlpha, 25, 254, "" ) )
    {
        clipPlaneGlobalAlpha_ = (uint8_t)clipPlaneGlobalAlpha;
        clipPlaneGfx_->setGlobalAlpha( clipPlaneGlobalAlpha_ );
    }

    if ( ImGuiHelpers::collapsingHeader( _tr( "Texture settings" ) ) )
    {
        bool changed = false;

// for 32 bit wasm that is too much
#if !defined( EMSCRIPTEN ) || defined( __wasm64__ )
        int mode = static_cast<int>( textureMode_ );
        if ( SI::UI::buttonUnique(
                 SI::UI::ButtonType::Standard, _tr( "Density" ), { 0.f, 0.f }, mode, static_cast<int>( DENSITY ),
                 _tr( "Show density texture" ) ) )
        {
            textureMode_ = DENSITY;
            changed = true;
        }

        ImGui::SameLine();
        if ( SI::UI::buttonUnique(
                 SI::UI::ButtonType::Standard, _tr( "Gradient magnitude" ), { 0.f, 0.f }, mode,
                 static_cast<int>( GRADIENT_MAGNITUDE ), _tr( "Show gradient magnitude texture" ) ) )
        {
            textureMode_ = GRADIENT_MAGNITUDE;
            changed = true;
        }

        ImGui::SameLine();
        if ( SI::UI::buttonUnique(
                 SI::UI::ButtonType::Standard, _tr( "Laplace" ), { 0.f, 0.f }, mode, static_cast<int>( LAPLACE ),
                 _tr( "Show laplace texture" ) ) )
        {
            textureMode_ = LAPLACE;
            changed = true;
        }
#endif
        switch ( textureMode_ )
        {
        case CTSegmentationPlugin::DENSITY:
            changed = drawDensityControls_() || changed;
            break;
        case CTSegmentationPlugin::GRADIENT_MAGNITUDE:
            changed = drawGradientControls_() || changed;
            break;
        case CTSegmentationPlugin::LAPLACE:
            changed = drawLaplaceControls_() || changed;
            break;
        default:
            break;
        }

        if ( changed )
        {
            clipPlaneUVOutdated_ = true;
        }
    }
    ImGui::EndDisabled();
}

void CTSegmentationPlugin::updateClipPlaneUVs_(
    const MR::FloatGrid& grid, const MR::Vector3f& voxelSize,
    const CTSegmentationPlugin::ContrastLevels& contrastLevels )
{
    const MR::Mesh& mesh = *clipPlaneGfx_->meshPtr();

    const openvdb::FloatGrid& openVdbGrid = *grid;
    const float& minLevel = contrastLevels.minLevel;
    const float& maxLevel = contrastLevels.maxLevel;

    MR::Vector<MR::UVCoord, MR::VertId> uvs;
    uvs.reserve( mesh.topology.lastValidVert() + 1 );
    auto t1 = std::chrono::system_clock::now();

    // For details please check
    // https://www.openvdb.org/documentation/doxygen/codeExamples.html#sInterpolation
    //
    // Note: accessor must be one per thread (otherwise at least noise defects I see)
    // Thus it is not easy to use MR::BitSetParallelFor
    // (simple way of getting accessor per index is slower)
    auto accessor = openVdbGrid.getConstAccessor();
    for ( const MR::VertId v : mesh.topology.getValidVerts() )
    {
        const MR::Vector3f& p = mesh.points[v];

        const openvdb::Vec3R ijk( p.x / voxelSize.x, p.y / voxelSize.y, p.z / voxelSize.z );
        auto worldValue = openvdb::tools::QuadraticSampler::sample( accessor, ijk );

        float q = 0.f;
        const float linearGap = maxLevel - minLevel;
        if ( linearGap < 1.e-3f )
        {
            if ( worldValue > minLevel )
            {
                q = 1.f;
            }
        }
        else
        {
            q = ( worldValue - minLevel ) / linearGap;
            q = std::clamp( q, 0.f, 1.f );
        }

        uint8_t k = uint8_t( 255 * q );

        // implied that mesh is packed
        uvs.emplace_back( ( k % 16 ) / 16.f, ( k / 16 ) / 16.f );
    }

    auto t2 = std::chrono::system_clock::now();
    auto dt = std::chrono::duration_cast<std::chrono::milliseconds>( t2 - t1 );
    Logs::info( "Update UV dt={}", dt.count() );

    clipPlaneGfx_->setUVCoords( uvs );
    clipPlaneUVOutdated_ = false;
}

void CTSegmentationPlugin::forceTextureContrastLimits_()
{
    // Some real CT data has weird range this will force settings to good values.
    const auto& cbct = DataModel::getCBCT( DataModel::getActiveJawPair() );
    const MR::Histogram& histogram = cbct->histogram();
    const float minDensity = histogram.getMin();
    const float maxDensity = histogram.getMax();

    float& minLevel = params_.sectionTextureParams.densityTextureParams.contrastLevels.minLevel;
    float& maxLevel = params_.sectionTextureParams.densityTextureParams.contrastLevels.maxLevel;

    minLevel = std::clamp( minLevel, minDensity, maxDensity );
    maxLevel = std::clamp( maxLevel, minDensity, maxDensity );
}

void CTSegmentationPlugin::makeGradientMagnutudeGrid_()
{
    SET_BUSY_BLOCK;
    auto t1 = std::chrono::system_clock::now();
    const auto& cbct = DataModel::getCBCT( DataModel::getActiveJawPair() );
    const MR::Vector3i dims = cbct->dimensions();
    const auto activeBoundsBackup = cbct->getActiveBounds();
    const MR::Box3i boxFull{ {}, cbct->dimensions() };
    if ( activeBoundsBackup != boxFull )
        cbct->setActiveBounds( boxFull, nullptr, false );

    const MR::FloatGrid& grid = cbct->vdbVolume().data;

    // Make transformed
    auto clonedVoxels = grid->deepCopy();
    openvdb::tools::Filter filter( *clonedVoxels );
    filter.gaussian();

    openvdb::SharedPtr<openvdb::FloatGrid> transformedVoxelsGrid =
        openvdb::tools::magnitude( *openvdb::tools::gradient( *clonedVoxels ) );

    auto accessorTransformed = transformedVoxelsGrid->getAccessor();
    for ( int x = 0; x < dims.x; ++x )
    {
        for ( int y = 0; y < dims.y; ++y )
        {
            for ( int z = 0; z < dims.z; ++z )
            {
                assert( accessorTransformed.isValueOn( { x, y, z } ) );
                float v = accessorTransformed.getValue( { x, y, z } );

                // cut off junk parts on borders of scan box
                const float upperLimit = 1000.f; // 0.005f;
                if ( v > upperLimit )
                    v = upperLimit; // For gradient (on borders of cube large values)

                accessorTransformed.setValue( { x, y, z }, v );
            }
        }
    }

    gradientMagnitudeGrid_ = MR::MakeFloatGrid( std::move( transformedVoxelsGrid ) );
    auto minMax = openvdb::tools::minMax( gradientMagnitudeGrid_->tree() );
    gradientMax_ = minMax.max();

    auto t2 = std::chrono::system_clock::now();
    auto dt = std::chrono::duration_cast<std::chrono::milliseconds>( t2 - t1 );
    Logs::info( "gradientMagnitudeGrid dt={}", dt.count() );

    if ( activeBoundsBackup != boxFull )
        cbct->setActiveBounds( activeBoundsBackup, nullptr, false );
}

void CTSegmentationPlugin::makeLaplaceGrid_()
{
    SET_BUSY_BLOCK;
    auto t1 = std::chrono::system_clock::now();
    const auto& cbct = DataModel::getCBCT( DataModel::getActiveJawPair() );
    const MR::Vector3i dims = cbct->dimensions();
    const auto activeBoundsBackup = cbct->getActiveBounds();
    const MR::Box3i boxFull{ {}, cbct->dimensions() };
    if ( activeBoundsBackup != boxFull )
        cbct->setActiveBounds( boxFull, nullptr, false );

    const MR::FloatGrid& grid = cbct->vdbVolume().data;

    // Make transformed
    auto clonedVoxels = grid->deepCopy();
    openvdb::tools::Filter filter( *clonedVoxels );
    filter.gaussian();

    openvdb::SharedPtr<openvdb::FloatGrid> transformedVoxelsGrid = openvdb::tools::laplacian( *clonedVoxels );

    auto accessorTransformed = transformedVoxelsGrid->getAccessor();
    for ( int x = 0; x < dims.x; ++x )
    {
        for ( int y = 0; y < dims.y; ++y )
        {
            for ( int z = 0; z < dims.z; ++z )
            {
                assert( accessorTransformed.isValueOn( { x, y, z } ) );
                float v = accessorTransformed.getValue( { x, y, z } );

                // cut off junk parts on borders of scan box
                // for laplacian cut off junk parts
                // const float limit = 1.f; // 0.002f;
                // if ( v > limit )
                //    v = limit;
                // if ( v < -limit )
                //    v = -limit;

                // A matter of taste. I think negative is better looking.
                v = -v;
                accessorTransformed.setValue( { x, y, z }, v );
            }
        }
    }

    laplaceGrid_ = MR::MakeFloatGrid( std::move( transformedVoxelsGrid ) );
    auto minMax = openvdb::tools::minMax( laplaceGrid_->tree() );
    laplaceMax_ = minMax.max();
    laplaceMin_ = minMax.min();

    auto t2 = std::chrono::system_clock::now();
    auto dt = std::chrono::duration_cast<std::chrono::milliseconds>( t2 - t1 );
    Logs::info( "laplaceGrid dt={}", dt.count() );

    if ( activeBoundsBackup != boxFull )
        cbct->setActiveBounds( activeBoundsBackup, nullptr, false );
}

bool CTSegmentationPlugin::drawDensityControls_()
{
    bool changed = false;
    const auto& cbct = DataModel::getCBCT( DataModel::getActiveJawPair() );
    const MR::Histogram& histogram = cbct->histogram();
    const float minDensity = histogram.getMin();
    const float maxDensity = histogram.getMax();

    float& minLevel = params_.sectionTextureParams.densityTextureParams.contrastLevels.minLevel;
    float& maxLevel = params_.sectionTextureParams.densityTextureParams.contrastLevels.maxLevel;

    if ( SI::UI::slider( ( s_tr( "Black level" ) + "##density" ).c_str(), minLevel, minDensity, maxDensity ) )
    {
        changed = true;
    }

    if ( SI::UI::slider( ( s_tr( "White level" ) + "##density" ).c_str(), maxLevel, minDensity, maxDensity ) )
    {
        changed = true;
    }

    if ( SI::UI::button( SI::UI::ButtonType::Standard, ( s_tr( "Reset contrast" ) + "##density" ).c_str(), {} ) )
    {
        params_.sectionTextureParams.densityTextureParams = MLHelpers::getConfig<
            CTSegmentationPlugin::DensityTextureParams,
            "technical.Plugins.CTSegmentationPlugin.CTSegmentationPluginParameters.SectionTextureParams.DensityTextureParams">();
        forceTextureContrastLimits_();
        changed = true;
    }

    if ( changed )
    {
        if ( minLevel > maxLevel )
        {
            minLevel = maxLevel;
        }
    }

    return changed;
}

bool CTSegmentationPlugin::drawGradientControls_()
{
    bool changed = false;

    const float minGradient = 0.f;
    const float maxGradient = gradientMax_;

    float& minLevel = params_.sectionTextureParams.gradientMagnitudeTextureParams.contrastLevels.minLevel;
    float& maxLevel = params_.sectionTextureParams.gradientMagnitudeTextureParams.contrastLevels.maxLevel;

    if ( SI::UI::slider( ( s_tr( "Black level" ) + "##gradient" ).c_str(), minLevel, minGradient, maxGradient ) )
    {
        changed = true;
    }

    if ( SI::UI::slider( ( s_tr( "White level" ) + "##gradient" ).c_str(), maxLevel, minGradient, maxGradient ) )
    {
        changed = true;
    }

    if ( SI::UI::button( SI::UI::ButtonType::Standard, ( s_tr( "Reset contrast" ) + "##gradient" ).c_str(), {} ) )
    {
        params_.sectionTextureParams.gradientMagnitudeTextureParams = MLHelpers::getConfig<
            CTSegmentationPlugin::GradientMagnitudeTextureParams,
            "technical.Plugins.CTSegmentationPlugin.CTSegmentationPluginParameters.SectionTextureParams.GradientMagnitudeTextureParams">();
        minLevel = std::clamp( minLevel, minGradient, maxGradient );
        maxLevel = std::clamp( maxLevel, minGradient, maxGradient );
        changed = true;
    }

    if ( changed )
    {
        if ( minLevel > maxLevel )
        {
            minLevel = maxLevel;
        }
    }

    return changed;
}

bool CTSegmentationPlugin::drawLaplaceControls_()
{
    bool changed = false;

    const float minLaplace = laplaceMin_;
    const float maxLaplace = laplaceMax_;

    float& minLevel = params_.sectionTextureParams.laplaceTextureParams.contrastLevels.minLevel;
    float& maxLevel = params_.sectionTextureParams.laplaceTextureParams.contrastLevels.maxLevel;

    if ( SI::UI::slider( ( s_tr( "Black level" ) + "##laplace" ).c_str(), minLevel, minLaplace, maxLaplace ) )
    {
        changed = true;
    }

    if ( SI::UI::slider( ( s_tr( "White level" ) + "##laplace" ).c_str(), maxLevel, minLaplace, maxLaplace ) )
    {
        changed = true;
    }

    if ( SI::UI::button( SI::UI::ButtonType::Standard, ( s_tr( "Reset contrast" ) + "##laplace" ).c_str(), {} ) )
    {
        params_.sectionTextureParams.laplaceTextureParams = MLHelpers::getConfig<
            CTSegmentationPlugin::LaplaceTextureParams,
            "technical.Plugins.CTSegmentationPlugin.CTSegmentationPluginParameters.SectionTextureParams.LaplaceTextureParams">();
        minLevel = std::clamp( minLevel, minLaplace, maxLaplace );
        maxLevel = std::clamp( maxLevel, minLaplace, maxLaplace );
        changed = true;
    }

    if ( changed )
    {
        if ( minLevel > maxLevel )
        {
            minLevel = maxLevel;
        }
    }

    return changed;
}

void CTSegmentationPlugin::updateClipPlaneUVsAnyType_()
{
    const auto& cbct = DataModel::getCBCT( DataModel::getActiveJawPair() );
    const MR::Vector3f& voxelSize = cbct->voxelSize();

    switch ( textureMode_ )
    {
    case CTSegmentationPlugin::DENSITY:
        {
            const ContrastLevels& contrastLevels = params_.sectionTextureParams.densityTextureParams.contrastLevels;
            updateClipPlaneUVs_( cbct->grid(), voxelSize, contrastLevels );
        }
        break;
    case CTSegmentationPlugin::GRADIENT_MAGNITUDE:
        {
            // Long! Progress?
            if ( !gradientMagnitudeGrid_ )
                makeGradientMagnutudeGrid_();

            const ContrastLevels& contrastLevels =
                params_.sectionTextureParams.gradientMagnitudeTextureParams.contrastLevels;
            updateClipPlaneUVs_( gradientMagnitudeGrid_, voxelSize, contrastLevels );
        }
        break;
    case CTSegmentationPlugin::LAPLACE:
        {
            // Long! Progress?
            if ( !laplaceGrid_ )
                makeLaplaceGrid_();

            const ContrastLevels& contrastLevels = params_.sectionTextureParams.laplaceTextureParams.contrastLevels;
            updateClipPlaneUVs_( laplaceGrid_, voxelSize, contrastLevels );
        }
        break;
    default:
        break;
    }
}

void CTSegmentationPlugin::drawToothByToothProgress_()
{
    if ( ImGui::BeginTable( "##tooth_by_tooth_progress", 2 /*, ImGuiTableFlags_Borders */ ) )
    {
        HelpersUI::WithStyle styleGuard( "CTSectionProgressTable" );
        const ImU32 selectedToothBackground = ImGui::GetColorU32( ImGuiCol_Button );

        const auto textInTheMiddle = []( const std::string& s )
        {
            float x = ImGui::GetCursorPosX();
            ImVec2 txtSize = ImGui::CalcTextSize( s.c_str() );
            x += 0.5f * ( ImGui::GetContentRegionAvail().x - txtSize.x );
            ImGui::SetCursorPosX( x );
            ImGui::Text( "%s", s.c_str() );
        };

        const float columnWidth = ImGui::GetContentRegionAvail().x * 0.5f;
        ImGui::TableSetupColumn( "##1Col", ImGuiTableColumnFlags_WidthFixed, columnWidth );
        ImGui::TableSetupColumn( "##2Col", ImGuiTableColumnFlags_WidthFixed, columnWidth );

        const ImVec2 cellPaddingCurrent = ImGui::GetStyle().CellPadding;
        const float fontSize = ImGui::GetFontSize();
        const ImVec2 cellPadding{ cellPaddingCurrent.x, 0.5f * fontSize };
        ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, cellPadding );

        ImGui::TableNextRow();
        ImGui::TableNextColumn();

        ImDrawList& drawList = *ImGui::GetWindowDrawList();
        const std::string selectedToothLabel = _tr( "Selected tooth" );
        const ImVec2 txtSize = ImGui::CalcTextSize( selectedToothLabel.c_str() );
        ImVec2 posMin = ImGui::GetCursorScreenPos();
        const float extraSpace = 0.75f * fontSize;
        // round rect might be bigger than cell but we do not draw borders
        posMin.y -= 0.5f * extraSpace;

        const float totalHeight = txtSize.y + extraSpace;
        ImVec2 posMax = posMin + ImVec2{ ImGui::GetContentRegionAvail().x, totalHeight };

        const float rounding = 0.5f * totalHeight;
        drawList.AddRectFilled( posMin, posMax, selectedToothBackground, rounding );
        textInTheMiddle( selectedToothLabel );
        ImGui::TableNextColumn();

        textInTheMiddle( _tr( "Progress" ) );
        ImGui::PopStyleVar();

        ImGui::TableNextRow();
        ImGui::TableNextColumn();

        std::string selectedToothStr =
            selectedCTTooth_ ? toString( selectedCTTooth_->getToothID() ) : _tr( "no selection" );
        textInTheMiddle( selectedToothStr );
        ImGui::TableNextColumn();

        // Such direct search on each draw is not a perfect solution but simple and safe.
        // And anyway it is not a bottleneck.
        auto teeth = DataModel::getCTTeeth( DataModel::getActiveJawPair() );
        int count = teeth.count();

        int acceptedCount = 0;
        for ( const std::shared_ptr<DataModel::CTTooth>& t : teeth )
        {
            if ( t->isAccepted() )
                ++acceptedCount;
        }

        textInTheMiddle( std::format( "{}/{}", acceptedCount, count ) );

        ImGui::EndTable();
    }
}

void CTSegmentationPlugin::drawInfoPanelContent_( ImGuiContext* ) const
{
    if ( ImGui::BeginTable( "Info table###CTSegmentation", 2 ) )
    {
        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::Text( "%s", _tr( "Block growth" ) );

        ImGui::TableNextColumn();
        ImGui::Text( "%s", _tr( "Use brush on tooth or clip plane" ) );

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::Text( "%s", _tr( "Grow" ) );

        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::Text( "%s", _tr( "Use brush with" ) );
        ImGui::SameLine();
        SI::UI::hintKey( "Shift", {} );

        ImGui::TableNextRow();
        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::Text( "%s", _tr( "Brush radius" ) );

        ImGui::TableNextColumn();
        ImGui::AlignTextToFramePadding();
        ImGui::Text( "%s", _tr( "Use" ) );
        ImGui::SameLine();
        SI::UI::hintKey( "Ctrl", {} );
        ImGui::SameLine();
        ImGui::Text( "%s", _tr( "+ mouse wheel to change" ) );

        ImGui::EndTable();
    }
}
