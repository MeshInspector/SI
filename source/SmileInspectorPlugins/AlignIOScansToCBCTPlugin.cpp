#include "AlignIOScansToCBCTPlugin.h"

#include "CBCTDataLoader.h"

#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/UIStyleGuards.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "SmileInspectorBasicUtils/PlatformUI.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "DataModel/CTTooth.h"
#include "DataModel/SkullBone.h"
#include "DataModel/SkullVoxels.h"

#include "Geometry/MeshFixingUtils.h"
#include "Geometry/MeshGeometryUtils.h"
#include "Geometry/VectorUtils.h"

#include "MRCommonPlugins/Basic/MRMoveObjectByMouse.h"

#include "MRMesh/MR2to3.h"
#include "MRMesh/MRAligningTransform.h"
#include "MRMesh/MRBestFit.h"
#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRChangeColoringActions.h"
#include "MRMesh/MRChangeNameAction.h"
#include "MRMesh/MRChangeObjectFields.h"
#include "MRMesh/MRChangePointCloudAction.h"
#include "MRMesh/MRChangeSceneAction.h"
#include "MRMesh/MRChangeXfAction.h"
#include "MRMesh/MRDirMax.h"
#include "MRMesh/MREdgePaths.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRLinesSave.h"
#include "MRMesh/MRLog.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshSave.h"
#include "MRMesh/MRObjectMesh.h"
#include "MRMesh/MRObjectPoints.h"
#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRParallelFor.h"
#include "MRMesh/MRPointCloud.h"
#include "MRMesh/MRPointsSave.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRTimer.h"
#include "MRSymbolMesh/MRChangeLabelAction.h"
#include "MRSymbolMesh/MRObjectLabel.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRBestView.h"
#include "MRViewer/MRGladGlfw.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRViewportParametersAction.h"

namespace
{

AlignIOScansToCBCTPlugin* sInstance{ nullptr };

constexpr const char* cAutoAlignActionName = _t( "Auto Align" );
constexpr const char* cAdjustViewportsActionName = _t( "Manual alignment adjust viewports" );

// the compared transforms come from setWorldXf() round-trips, so bitwise equality is not guaranteed
bool xfsAlmostEqual( const MR::AffineXf3f& a, const MR::AffineXf3f& b )
{
    constexpr float cLinearEps = 1e-6f, cTranslationEpsSq = 1e-6f; // mm, way below any real alignment shift
    return ( a.A - b.A ).normSq() < cLinearEps && ( a.b - b.b ).lengthSq() < cTranslationEpsSq;
}

// CT data is baked into the CBCT transform when added; re-apply the delta so it follows a later alignment.
void realignCTData( const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType, const MR::AffineXf3f& delta )
{
    DataModel::transformCTTeeth( jawPair, jawType, delta );
    if ( const auto bone = DataModel::getSkullBone( jawPair, jawType ); bone && bone->meshPtr() )
    {
        bone->varMesh()->transform( delta );
        bone->setDirtyFlags( MR::DIRTY_MESH );
    }
}

} // namespace

// TODO: refactor this class ( or delete! )
// Helper class to store information about objects being aligned
// All information (fixed/floating status, selected status, points, points numbers) is
// stored in scene to be consistent with undo/redo (also for diagnostic serializing)
class AlignIOScansToCBCTPlugin::AlignmentObject
{
    // MR::Object for alignment
    std::shared_ptr<MR::VisualObject> object_;

    // Floating objects must be either Upper or Lower strictly!
    JawType jawType_ = JawType::Unknown;

    // Cached value of findAverageSurfaceVector()
    MR::Vector3f surfaceVector_;
    // Ancillary points object
    // Stores fixed/floating status and selected status in `name()`
    // Child objects are labels with type `MR::ObjectLabel`, each corresponding to a point
    // Label name contains global point number (1-based)
    // Label text is empty, actual display is performed by creating corresponding MR::AncillaryImGuiLabel's
    // Points must be numbered sequentially, separately for each role
    // So there are two corresponding sequences for fixed and floating objects
    std::shared_ptr<MR::ObjectPoints> pointsObject_;

    // Possible point object names
    static constexpr const char* pointObjectNames[] = {
        "Manual alignment points (fixed)", "[SELECTED]Manual alignment points (fixed)",
        "Manual alignment points (floating)", "[SELECTED]Manual alignment points (floating)" };

    std::shared_ptr<MR::ObjectLabel> label( size_t index )
    {
        return std::dynamic_pointer_cast<MR::ObjectLabel>( pointsObject_->children()[index] );
    }

    std::vector<std::shared_ptr<MR::ObjectLabel>> labels()
    {
        std::vector<std::shared_ptr<MR::ObjectLabel>> labels;
        for ( auto& l : pointsObject_->children() )
            labels.push_back( std::dynamic_pointer_cast<MR::ObjectLabel>( l ) );
        return labels;
    }

    static std::shared_ptr<MR::ObjectLabel> makeLabelObject( MR::Vector3f pos, int number )
    {
        std::shared_ptr<MR::ObjectLabel> label = MR::AncillaryLabel::makeDetached( { std::to_string( number ), pos } );
        label->setName( std::to_string( number ) ); // Name is important: see pointsMap() !!!
        label->setVisualizeProperty( true, MR::LabelVisualizePropertyType::Contour, MR::ViewportMask::all() );
        return label;
    }
public:
    AlignmentObject( const std::shared_ptr<MR::VisualObject>& obj, const JawType jawType )
      : object_( obj ), jawType_( jawType ), surfaceVector_( findAverageSurfaceVector( *object_ ) )
    {}

    // Initialize ancillary objects
    void initPoints( const MR::Color& color )
    {
        const float menuScaling = MR::UI::scale();

        pointsObject_ = std::make_shared<MR::ObjectPoints>();
        pointsObject_->setFrontColor( color, false );
        pointsObject_->setColoringType( MR::ColoringType::SolidColor );
        pointsObject_->setPointCloud( std::make_shared<MR::PointCloud>() );

        const float pointSize = 10.0f * menuScaling;
        pointsObject_->setPointSize( pointSize );
        pointsObject_->setAncillary( true );
        pointsObject_->setPickable( false );

        if ( object_->asType<MR::ObjectPoints>() )
            // Points are not visible on point clouds
            pointsObject_->setVisualizeProperty( false, MR::VisualizeMaskType::DepthTest, MR::ViewportMask::all() );
        MR::AppendHistory<MR::ChangeSceneAction>(
            _t( "Initialize manual alignment points" ), pointsObject_, MR::ChangeSceneAction::Type::AddObject );
        object_->addChild( pointsObject_ );
    }

    // Properties access
    const std::shared_ptr<MR::VisualObject>& object() { return object_; }
    const MR::VertCoords& points() const { return pointsObject_->pointCloudPtr()->points; }
    MR::Vector3f surfaceVector()
    {
        // Note: converted to world coordinates
        return ( object_->worldXf().A.inverse().transposed() * surfaceVector_ ).normalized();
    }

    // Map visible numbers to points
    std::map<int, MR::Vector3f> pointsMap()
    {
        std::map<int, MR::Vector3f> m;
        size_t i = 0;
        for ( auto& p : points() )
            m[std::atoi( label( i++ )->name().c_str() )] = p;
        return m;
    }

    // GUI variables
    bool uiIsSelected = false;
    bool uiIsFixed = false;

    // History-related definitions
    static constexpr const char* cInitializeActionName = _t( "Start IO Scan Align To CBCT" );
    static constexpr const char* cDeleteActionName = _t( "Delete Pick Points" );
    static constexpr const char* cChangeFixedActionName = _t( "Change Fixed/Floating Objects" );
    static constexpr const char* cChangeSelectedActionName = _t( "Select Alignment Objects" );
    static constexpr const char* cPickPoint = _t( "Pick Point" );
    static constexpr const char* cAddAndTransformActionName = _t( "Pick Point and Align" );
    static constexpr const char* cEditPickPoints = _t( "Edit Pick Points" );
    static constexpr const char* cDeletePickPoints = _t( "Delete Pick Points" );
    static bool isAncillaryAction( const std::string& s )
    {
        // true if the action does not have visible effect after exit from the dialog
        return s == cInitializeActionName || s == cDeleteActionName || s == cChangeFixedActionName ||
            s == cChangeSelectedActionName || s == cPickPoint || s == cEditPickPoints || s == cDeletePickPoints;
    }

    // Fixed/floating status of the object
    bool isFixed() const { return jawType_ == JawType::Unknown; }

    JawType jawType() const { return jawType_; }

    // Selected status of the object
    bool isSelected() { return pointsObject_->name().starts_with( "[SELECTED]" ); }
    void setSelected( bool selected )
    {
        if ( isSelected() == selected )
            return;
        MR::AppendHistory<MR::ChangeNameAction>( cChangeSelectedActionName, pointsObject_ );
        pointsObject_->setName(
            std::string( selected ? "[SELECTED]" : "" ) +
            ( isFixed() ? "Manual alignment points (fixed)" : "Manual alignment points (floating)" ) );
    }

    // Helper functions to modify object, creating history actions
    void setVisibilityMask( MR::ViewportMask mask ) { setVisibilityMask( object_, mask ); }
    static void setVisibilityMask( const std::shared_ptr<MR::Object>& object, MR::ViewportMask mask )
    {
        if ( object->visibilityMask() == mask )
            return;
        MR::AppendHistory<MR::ChangeObjectVisibilityAction>( "Change visibility", object );
        object->setVisibilityMask( mask );
    }

    void setWorldXf( MR::AffineXf3f xf, const char* actionName )
    {
        MR::AppendHistory<MR::ChangeXfAction>( actionName, object_ );
        object_->setWorldXf( xf );
    }

    // Add new point with specified visible number
    void addPoint( MR::Vector3f point, int pointNumber )
    {
        SCOPED_HISTORY( cPickPoint );
        MR::AppendHistory<MR::ChangePointCloudAction>( "Add manual alignment point", pointsObject_ );
        pointsObject_->varPointCloud()->points.push_back( point );
        pointsObject_->varPointCloud()->validPoints.autoResizeSet( MR::VertId( int( points().size() ) - 1 ) );
        pointsObject_->setDirtyFlags( MR::DIRTY_ALL );
        std::shared_ptr<MR::Object> label = makeLabelObject( point, pointNumber );
        MR::AppendHistory<MR::ChangeSceneAction>(
            "Add manual alignment label", label, MR::ChangeSceneAction::Type::AddObject );
        pointsObject_->addChild( label );
    }

    // Set points' visible numbers to a sequence, starting from specified number
    void enumeratePoints( int startNumber )
    {
        SCOPED_HISTORY( cEditPickPoints );
        for ( std::shared_ptr<MR::ObjectLabel>& l : labels() )
        {
            MR::AppendHistory<MR::ChangeNameAction>( "Edit manual alignment label", l );
            l->setName( std::to_string( startNumber++ ) );
        }
    }
    // Delete all points
    void deletePoints()
    {
        if ( points().size() == 0 )
            return;
        SCOPED_HISTORY( cDeletePickPoints );
        MR::AppendHistory<MR::ChangePointCloudAction>( "Delete manual alignment points", pointsObject_ );
        pointsObject_->varPointCloud()->points.clear();
        pointsObject_->varPointCloud()->validPoints.reset();
        pointsObject_->setDirtyFlags( MR::DIRTY_ALL );
        while ( !labels().empty() )
        {
            std::shared_ptr<MR::ObjectLabel> l = labels().back();
            MR::AppendHistory<MR::ChangeSceneAction>(
                "Delete manual alignment label", l, MR::ChangeSceneAction::Type::RemoveObject );
            l->detachFromParent();
        }
    }
    // Remove ancillary objects and revert changes when we are closing the plugin
    void deInit() { pointsObject_->detachFromParent(); }
    // Check if we need to close the plugin (ancillary objects can be removed by undo)
    bool shouldClose() const { return pointsObject_->parent() != object_.get(); }
};

// ------------------------------------------------------------------------------------------------

struct AlignIOScansToCBCTDialogStyle : BaseDialogStyle
{
    MR::Color fixedPointsColor, floatingPointsColor;
    MR::Color upperFloatingJawColor, lowerFloatingJawColor;

    AlignIOScansToCBCTDialogStyle()
    {
        fixedPointsColor = MLHelpers::getConfig<
            MR::Color, "technical.Plugins.AlignIOScansToCBCTPlugin.DialogStyle.fixedPointsColor">();
        floatingPointsColor = MLHelpers::getConfig<
            MR::Color, "technical.Plugins.AlignIOScansToCBCTPlugin.DialogStyle.floatingPointsColor">();
        upperFloatingJawColor = MLHelpers::getConfig<
            MR::Color, "technical.Plugins.AlignIOScansToCBCTPlugin.DialogStyle.upperFloatingJawColor">();
        lowerFloatingJawColor = MLHelpers::getConfig<
            MR::Color, "technical.Plugins.AlignIOScansToCBCTPlugin.DialogStyle.lowerFloatingJawColor">();
    }
};

AlignIOScansToCBCTPlugin::AlignIOScansToCBCTPlugin()
  : PluginParent( "Align IO Scans To CBCT", WorkflowType::None, MR::StatePluginTabs::Mesh )
{
    sInstance = this;
}

AlignIOScansToCBCTPlugin::~AlignIOScansToCBCTPlugin() noexcept
{
    sInstance = nullptr;
}

AlignIOScansToCBCTPlugin* AlignIOScansToCBCTPlugin::instance()
{
    return sInstance;
}

void AlignIOScansToCBCTPlugin::createDialogStyle_()
{
    style_ = std::make_unique<AlignIOScansToCBCTDialogStyle>();
}

void AlignIOScansToCBCTPlugin::drawDialogContent_( ImGuiContext* )
{
    drawActiveJawHeader_( s_tr( "Only the active jaws are aligned and moved." ) );

    const AlignMode oldAlignMode = alignMode_;
    if ( SI::UI::radioButton(
             ( s_tr( "Auto" ) + "##AlignIOScansToCBCT" ).c_str(), (int*)&alignMode_,
             static_cast<int>( AlignMode::Auto ) ) )
    {
        if ( oldAlignMode != AlignMode::Auto )
        {
            deleteAllPoints_();
            viewer->preciseFitDataViewport();
        }
    }
    ImGui::SameLine();
    SI::UI::radioButton(
        ( s_tr( "Manual" ) + "##AlignIOScansToCBCT" ).c_str(), (int*)&alignMode_,
        static_cast<int>( AlignMode::Manual ) );

    if ( alignMode_ == AlignMode::Auto )
    {
        drawAutoAlignDialog_();
    }
    else if ( alignMode_ == AlignMode::Manual )
    {
        drawManualAlignDialog_();
    }

    if ( MR::UI::button( _tr( "Reset Transforms" ), { -1, 0 } ) )
    {
        const auto& jawPair = DataModel::getActiveJawPair();

        for ( auto& [jawType, floating] : floatingObjs_ )
        {
            if ( ActiveJaw::isChosen( jawType ) )
            {
                const auto& jawObj = DataModel::getJaw( jawPair, jawType );
                if ( !jawObj )
                    continue;

                realignCTData( jawPair, jawType, jawObj->getCbctTransform() );
                jawObj->setCbctTransform( {} );
                jawObj->setAlignedToCbct( false );
                stateOnEnable_[jawType] = {}; // a later alignment is judged against this reset position
                floating->setWorldXf( {} );
            }
        }
        viewer->preciseFitDataViewport();
    }

    if ( ImGui::IsItemHovered() )
    {
        ImGui::SetTooltip( "%s", _tr( "Reset to initial unaligned position." ) );
    }

    // the mouse acts only in the manual mode, so there is nothing to tell of in the auto one
    if ( alignMode_ == AlignMode::Manual )
        drawInfoPanel_( ImGui::GetCurrentContext() );

    moveByMouse_.onDrawDialog();
}

void AlignIOScansToCBCTPlugin::drawInfoPanelContent_( ImGuiContext* ) const
{
    // Wrapped: a translation is longer than the line of the design
    ImGui::TextWrapped( "%s", _tr( "Pick matching points on the CBCT and on the IO scans, in the same order:" ) );

    if ( !ImGui::BeginTable( "Info table###AlignIOScansToCBCTPlugin", 2 ) )
        return;

    // The icons of the panel in its own colour, the hints in its smaller font
    const auto drawIcon = []( const std::string& iconFile )
    {
        SI::UI::icon(
            iconFile, SI::UI::cHintIconHeightUnscaled,
            SI::UI::styleColor( SI::UI::cInfoFrameStyle, HelpersUI::Style::iconColorKey ) );
    };
    const float innerSpacing = ImGui::GetStyle().ItemInnerSpacing.x;
    const auto drawHint = [&]( const char* text, const char* key, const char* hint )
    {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex( 0 );
        ImGui::AlignTextToFramePadding();
        ImGui::Text( "%s", text );

        ImGui::TableSetColumnIndex( 1 );
        HelpersUI::WithStyle hintStyle( SI::UI::cInfoFrameHintStyle );
        if ( key )
        {
            SI::UI::hintKey( key, {} );
            ImGui::SameLine( 0.f, innerSpacing );
            ImGui::AlignTextToFramePadding();
            ImGui::Text( "+" );
            ImGui::SameLine( 0.f, innerSpacing );
        }
        drawIcon( SI::UI::cMouseLeftIcon );
        if ( hint )
        {
            ImGui::SameLine( 0.f, innerSpacing );
            ImGui::AlignTextToFramePadding();
            ImGui::Text( "%s", hint );
        }
    };

    drawHint( _tr( "Pick Point on CBCT" ), nullptr, nullptr );
    drawHint( _tr( "Pick Point on IO Scan" ), nullptr, nullptr );
    drawHint( _tr( "Move IO Scans" ), nullptr, _tr( "Drag" ) );
    drawHint( _tr( "Rotate IO Scans" ), "Ctrl", _tr( "Drag" ) );

    ImGui::EndTable();
}

void AlignIOScansToCBCTPlugin::saveXfsToDataModel_()
{
    SCOPED_HISTORY( _t( "Save Calculated Transforms To Data Model" ) );

    const auto& jawPair = DataModel::getActiveJawPair();

    for ( auto& [jawType, floating] : floatingObjs_ )
    {
        const MR::AffineXf3f xfToCBCT = floating->worldXf();
        const auto& jawObj = DataModel::getJaw( jawPair, jawType );
        if ( !jawObj )
            continue;

        realignCTData( jawPair, jawType, xfToCBCT.inverse() * jawObj->getCbctTransform() );

        jawObj->setCbctTransform( xfToCBCT ); // the calculated transform has to be stored only here
    }
}

// items outside the plugin gate on this flag, hence the live update instead of one on the plugin's close
void AlignIOScansToCBCTPlugin::updateAlignedToCbctFlags_() const
{
    const auto& jawPair = DataModel::getActiveJawPair();

    for ( const auto& [jawType, floating] : floatingObjs_ )
    {
        const auto& jawObj = DataModel::getJaw( jawPair, jawType );
        const auto itOnEnable = stateOnEnable_.find( jawType );
        if ( !jawObj || itOnEnable == stateOnEnable_.end() )
            continue;

        const StateOnEnable& onEnable = itOnEnable->second;
        jawObj->setAlignedToCbct( onEnable.aligned || !xfsAlmostEqual( floating->worldXf(), onEnable.xf ) );
    }
}

void AlignIOScansToCBCTPlugin::drawAutoAlignDialog_()
{
    if ( MR::UI::button( ( s_tr( "Align" ) + "##AutoAlign" ).c_str(), { -1, 0 } ) )
    {
        SET_BUSY_BLOCK;

        if ( !cbctMeshToAlign_ )
            cbctMeshToAlign_ = std::make_shared<const MR::Mesh>( createCbctMeshToAlignTo_() );

        autoAlignScansToCbct_();
    }

    if ( ImGui::IsItemHovered() )
    {
        ImGui::SetTooltip( "%s", _tr( "Try to align from initial position." ) );
    }
}

void AlignIOScansToCBCTPlugin::drawManualAlignDialog_()
{
    // what the mouse does here is told by the info panel at the bottom of the dialog
    if ( anyPointsPicked_() )
        if ( MR::UI::button( ( s_tr( "Delete Picked Points" ) + "##ManualAlign" ).c_str(), { -1, 0 } ) )
            deleteAllPoints_();

    if ( MR::UI::button( ( s_tr( "Improve Alignment" ) + "##ManualAlign" ).c_str(), { -1, 0 } ) )
    {
        SET_BUSY_BLOCK;

        if ( !cbctMeshToAlign_ )
            cbctMeshToAlign_ = std::make_shared<const MR::Mesh>( createCbctMeshToAlignTo_() );

        alignScansToCbctAfterManualAdjustment_();
        deleteAllPoints_();
    }

    if ( ImGui::IsItemHovered() )
    {
        ImGui::SetTooltip( "%s", _tr( "Try to improve alignment from current position." ) );
    }
}

bool AlignIOScansToCBCTPlugin::onMouseClick_( MR::MouseButton button, int modifiers )
{
    if ( alignMode_ != AlignMode::Manual )
        return false;

    viewer->select_hovered_viewport();

    if ( button == MR::MouseButton::Left && modifiers == 0 )
    {
        auto [pickedObj, pick] = viewer->viewport().pick_render_object();
        auto it = std::find_if(
            objects_.begin(), objects_.end(), [&pickedObj = pickedObj]( auto& p ) { return p.object() == pickedObj; } );
        if ( it != objects_.end() )
        {
            placePoint_(
                AlignmentPoint{ .obj = &*it, .number = newPointNumber_( it->isFixed() ), .point = pick.point } );
            return true;
        }
    }
    return false;
}

bool AlignIOScansToCBCTPlugin::onDragStart_( MR::MouseButton button, int modifiers )
{
    if ( alignMode_ != AlignMode::Manual )
        return false;

    // TODO: we should use ExperimentalCompassPlugin.
    // For now use this little cheat for MR plugin to work.
    class Faker
    {
    public:
        Faker( std::map<JawType, std::shared_ptr<MR::ObjectMesh>>& floatingObjs ) : floatingObjs_( floatingObjs )
        {
            setAncillary( false );
        }

        ~Faker() { setAncillary( true ); }
    private:
        std::map<JawType, std::shared_ptr<MR::ObjectMesh>> floatingObjs_;
        void setAncillary( bool ancillary )
        {
            for ( auto& [_, obj] : floatingObjs_ )
            {
                obj->setAncillary( ancillary );
            }
        }
    };

    Faker faker( floatingObjs_ ); // make non-ancillary temporarily

    viewer->select_hovered_viewport();
    if ( button == MR::MouseButton::Left && ( modifiers & ~GLFW_MOD_CONTROL ) == 0 )
        if ( moveByMouse_.onMouseDown( button, modifiers ) )
            return true; // Started moving floating object(s)
    return false; // Do nothing (but let MouseController rotate scene etc.)
}

bool AlignIOScansToCBCTPlugin::onDrag_( int x, int y )
{
    if ( alignMode_ != AlignMode::Manual )
        return false;

    return moveByMouse_.onMouseMove( x, y );
}

bool AlignIOScansToCBCTPlugin::onDragEnd_( MR::MouseButton button, int modifiers )
{
    if ( alignMode_ != AlignMode::Manual )
        return false;

    return moveByMouse_.onMouseUp( button, modifiers );
}

void AlignIOScansToCBCTPlugin::postDraw_()
{
    updateAlignedToCbctFlags_();
}

void AlignIOScansToCBCTPlugin::placePoint_( const AlignmentPoint& newPoint )
{
    // Sync floating objects' selected state with the jaws actually chosen in the menu,
    // so that transform_ moves only the selected jaw(s).
    updateSelectedJawTypesToAlign_();

    // Try adding new point and see if it changes data
    TransformPlan oldPlan = getTransformPlan_();
    TransformPlan plan = getTransformPlan_( newPoint );

    if ( oldPlan.pointPairs.size() == plan.pointPairs.size() )
    {
        newPoint.obj->addPoint( newPoint.point, newPoint.number );
    }
    else
    {
        SCOPED_HISTORY( AlignmentObject::cAddAndTransformActionName );

        newPoint.obj->addPoint( newPoint.point, newPoint.number );
        MR::AffineXf3f xf = transform_( plan );

        MR::AppendHistory<MR::ViewportParametersAction>(
            cAdjustViewportsActionName, viewportIds_.floatingId | viewportIds_.previewId );

        viewer->viewport( viewportIds_.floatingId ).transformView( xf.inverse() );
        viewer->preciseFitDataViewport( viewportIds_.previewId );
    }
}

void AlignIOScansToCBCTPlugin::updateSelectedJawTypesVisibility_() const
{
    for ( auto& [jawType, floating] : floatingObjs_ )
    {
        floating->setVisible( ActiveJaw::isChosen( jawType ), viewportIds_.floatingId | viewportIds_.previewId );
    }
}

void AlignIOScansToCBCTPlugin::updatePluginStateWithNewJawOption_()
{
    updateSelectedJawTypesVisibility_();
    updateSelectedJawTypesToAlign_();
}

void AlignIOScansToCBCTPlugin::initObjects_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    const auto cbctObj = DataModel::getCBCT( jawPair );

    MR::Mesh mergedMesh;
    for ( const auto& [jaw, mesh] : jawMeshesToAlignMap_ )
    {
        mergedMesh.addMesh( *mesh );
    }
    mergedMesh_ = std::make_shared<MR::Mesh>( std::move( mergedMesh ) );

    std::vector<std::shared_ptr<MR::VisualObject>> objs;
    objs.reserve( 3 );
    objs.emplace_back( cbctObj ); // fixed object first !!

    AlignmentObject alignObjFixed( cbctObj, JawType::Unknown );

    const AlignIOScansToCBCTDialogStyle& style = static_cast<AlignIOScansToCBCTDialogStyle&>( *style_ );
    alignObjFixed.initPoints( style.fixedPointsColor ); // fixed
    alignObjFixed.setSelected( true );
    objects_.emplace_back( std::move( alignObjFixed ) );

    for ( const auto& [jaw, mesh] : jawMeshesToAlignMap_ )
    {
        std::shared_ptr<MR::ObjectMesh> objMesh = std::make_shared<MR::ObjectMesh>();
        objMesh->setMesh( mesh );
        objMesh->setAncillary( true ); // Make sure it is no way goes to backup
        objMesh->setName( "TmpFloating" );
        const auto jawObj = DataModel::getJaw( jawPair, jaw );
        objMesh->setWorldXf( jawObj->getCbctTransform() );
        stateOnEnable_.emplace( jaw, StateOnEnable{ jawObj->getCbctTransform(), jawObj->isAlignedToCbct() } );

        objs.emplace_back( objMesh );

        MR::SceneRoot::get().addChild( objMesh );
        floatingObjs_.emplace( jaw, objMesh );

        AlignmentObject alignObjFloating( objMesh, jaw );
        alignObjFloating.initPoints( style.floatingPointsColor );
        alignObjFloating.setSelected( true );
        MR::Color color = ( jaw == JawType::Upper ) ? style.upperFloatingJawColor : style.lowerFloatingJawColor;
        objMesh->setFrontColor( color, false );
        objects_.emplace_back( std::move( alignObjFloating ) );
    }
}

void AlignIOScansToCBCTPlugin::deInitObjects_()
{
    for ( AlignmentObject& obj : objects_ )
    {
        obj.deInit();
    }
    objects_.clear();

    for ( auto& [jaw, floating] : floatingObjs_ )
    {
        floating->detachFromParent();
    }

    floatingObjs_.clear();
    stateOnEnable_.clear();
    mergedMesh_.reset();
    jawMeshesToAlignMap_.clear();
}

void AlignIOScansToCBCTPlugin::updateObjectsForManualMode_()
{
    SCOPED_HISTORY( _t( "Update objects for manual mode" ) );

    updateVisibility_();
    MR::AppendHistory<MR::ViewportParametersAction>( cAdjustViewportsActionName );
    orientCameraToObjects_();
}

void AlignIOScansToCBCTPlugin::viewportOnEnable_()
{
    setupViewports_();
    updateObjectsForManualMode_();
    viewer->preciseFitDataViewport();
    updatePluginStateWithNewJawOption_();
}

void AlignIOScansToCBCTPlugin::connectDataOnEnable_()
{
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::CaseClosed )
            {
                resetAlignData_();
            }
            // both jaws chosen come as an unknown one: heard all the same, it shows the other jaw again
            else if ( event.type() == Event::Type::JawTypeSelected )
            {
                updatePluginStateWithNewJawOption_();
            }
        } );
}

void AlignIOScansToCBCTPlugin::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
}

bool AlignIOScansToCBCTPlugin::onSmilePluginEnable_()
{
    SET_BUSY_BLOCK;

    params_ = getConfigParams();

    if ( MR::MoveObjectByMouse* moveObject = MR::MoveObjectByMouse::instance() )
    {
        moveObject->enable( false );
    }

    if ( !createJawMeshesToAlignMap_() )
    {
        return false;
    }

    initObjects_();

    if ( auto hs = MR::HistoryStore::getViewerInstance() )
    {
        historyConnection_ = hs->changedSignal.connect(
            [&]( const MR::HistoryStore&, MR::HistoryStore::ChangeType, std::shared_ptr<MR::HistoryAction> ) {} );
    }

    return true;
}

void AlignIOScansToCBCTPlugin::resetAlignData_()
{
    cbctMeshToAlign_.reset();
    alignMode_ = AlignMode::Auto;

    deInitObjects_();
}

void AlignIOScansToCBCTPlugin::visibilityOnEnable_()
{
    Visibility::setJawsVisible( false, DataModel::getActiveJawPair() );
    Visibility::setCBCTVisible( true, DataModel::getActiveJawPair() );
}

void AlignIOScansToCBCTPlugin::visibilityOnDisable_()
{
    Visibility::setCBCTVisible( false, DataModel::getActiveJawPair() );
    Visibility::setJawsVisible( true, DataModel::getActiveJawPair() );
}

void AlignIOScansToCBCTPlugin::viewportOnDisable_()
{
    ManualAlignViewports::restoreSingleViewport();
    viewer->preciseFitDataViewport();
}

bool AlignIOScansToCBCTPlugin::onSmilePluginDisable_()
{
    SET_BUSY_BLOCK;

    saveXfsToDataModel_(); // !!

    historyConnection_.disconnect();
    MR::FilterHistoryByCondition(
        []( const std::shared_ptr<MR::HistoryAction>& action )
        {
            return AlignmentObject::isAncillaryAction( action->name() ) || action->name() == cAdjustViewportsActionName;
        },
        true );

    resetAlignData_();

    ManualAlignViewports::restoreVisibilityBackup( std::move( visibilityBackup_ ) );
    visibilityBackup_.clear();

    moveByMouse_.cancel();

    saveActivityDurationMetric_();

    return true;
}

std::string AlignIOScansToCBCTPlugin::disableReason_() const
{
    if ( const auto checkCaseOpenedAndEditable = DataModel::checkCaseOpenedAndEditable(); !checkCaseOpenedAndEditable )
        return checkCaseOpenedAndEditable.error();

    const auto& jawPair = DataModel::getActiveJawPair();

    if ( const auto checkCBCTScanExists = CBCTDataLoader::checkCBCTScanAvailable( jawPair ); !checkCBCTScanExists )
        return checkCBCTScanExists.error();

    if ( const auto checkJawScanExists = DataModel::checkJawScanExists( jawPair ); !checkJawScanExists )
        return checkJawScanExists.error();

    // EK: the best alignment is achieved with pre-segmented crowns
    // if ( const auto checkCrownsExist = DataModel::checkCrownsExists( jawPair );
    //     !checkCrownsExist )
    //    return checkCrownsExist.error();

    return "";
}

bool AlignIOScansToCBCTPlugin::shouldClose_() const
{
    if ( PluginUpdateOr<PluginCloseOnSelectedObjectRemove, PluginCloseOnChangeMesh>::shouldClose_() )
        return true;
    for ( const auto& obj : objects_ )
        if ( obj.shouldClose() )
            return true;
    return false;
}

AlignIOScansToCBCTPlugin::TransformPlan AlignIOScansToCBCTPlugin::getTransformPlan_(
    AlignmentPoint newPoint /*= { nullptr, 0, {} }*/ )
{
    TransformPlan data;
    std::map<int, MR::Vector3f> fixedPoints, floatingPoints;
    for ( AlignmentObject& obj : objects_ )
        if ( obj.isSelected() )
        {
            std::map<int, MR::Vector3f> pointsMap = obj.pointsMap();
            if ( newPoint.obj == &obj )
                pointsMap[newPoint.number] = newPoint.point;
            for ( auto& [n, p] : pointsMap )
                ( obj.isFixed() ? fixedPoints : floatingPoints )[n] = obj.object()->worldXf()( p );
            ( obj.isFixed() ? data.fixedObjects : data.floatingObjects ).push_back( &obj );
        }
    for ( auto& [n, p] : floatingPoints )
        if ( auto it = fixedPoints.find( n ); it != fixedPoints.end() )
            data.pointPairs.push_back( { .fixed = it->second, .floating = p } );
    return data;
}

MR::AffineXf3f AlignIOScansToCBCTPlugin::transform_( const TransformPlan& plan )
{
    if ( plan.pointPairs.empty() )
        return {};

    MR::AffineXf3f xf;

    // For 1 or 2 point pairs, simple formulas are better at preserving initial orientation
    if ( plan.pointPairs.size() > 2 )
    {
        MR::PointToPointAligningTransform at;
        for ( auto& pair : plan.pointPairs )
            at.add( MR::Vector3d( pair.floating ), MR::Vector3d( pair.fixed ) );

        xf = MR::AffineXf3f( at.findBestRigidXf() );
    }
    else if ( plan.pointPairs.size() == 2 )
    {
        MR::Quaternion q(
            plan.pointPairs[1].floating - plan.pointPairs[0].floating,
            plan.pointPairs[1].fixed - plan.pointPairs[0].fixed );

        xf = MR::AffineXf3f(
            q,
            0.5f *
                ( ( plan.pointPairs[0].fixed + plan.pointPairs[1].fixed ) -
                  q( plan.pointPairs[0].floating + plan.pointPairs[1].floating ) ) );
    }
    else
    {
        xf = MR::AffineXf3f::translation( plan.pointPairs[0].fixed - plan.pointPairs[0].floating );
    }

    // Transform objects
    for ( AlignmentObject* obj : plan.floatingObjects )
        obj->setWorldXf( xf * obj->object()->worldXf(), "Align object" );

    return xf;
}

bool AlignIOScansToCBCTPlugin::anyPointsPicked_() const
{
    for ( const AlignmentObject& obj : objects_ )
        if ( !obj.points().empty() )
            return true;
    return false;
}

void AlignIOScansToCBCTPlugin::deleteAllPoints_()
{
    SCOPED_HISTORY( AlignmentObject::cDeleteActionName );
    for ( AlignmentObject& obj : objects_ )
        obj.deletePoints();
}

void AlignIOScansToCBCTPlugin::setupViewports_()
{
    viewportIds_ = ManualAlignViewports::setupFixedFloatingPreviewViewports();
    visibilityBackup_ = ManualAlignViewports::prepareVisibilityBackup();
}

void AlignIOScansToCBCTPlugin::updateVisibility_()
{
    for ( AlignmentObject& obj : objects_ )
    {
        MR::ViewportMask viewports = !obj.isSelected() ? MR::ViewportMask()
            : obj.isFixed()                            ? viewportIds_.fixedId
                                                       : viewportIds_.floatingId;
        if ( obj.isSelected() || obj.isFixed() )
            viewports |= viewportIds_.previewId;
        obj.setVisibilityMask( viewports );
    }
    // Ensure objects are visible even if their parents are hidden
    for ( AlignmentObject& obj : objects_ )
        for ( MR::Object* p = obj.object()->parent(); p && p->parent(); p = p->parent() )
            if ( std::shared_ptr<MR::Object> ps = p->getSharedPtr() )
                AlignmentObject::setVisibilityMask( ps, p->visibilityMask() | obj.object()->visibilityMask() );
}

void AlignIOScansToCBCTPlugin::orientCameraToObjects_( bool floatingOnly /*= false*/ )
{
    // Orient the camera so that it faces the surfaces
    // Does not adjust position or zoom, so preciseFitDataViewport should be called
    for ( bool fixed : { false, true } )
    {
        if ( floatingOnly && fixed )
            continue;
        MR::Vector3f bestDir;
        for ( AlignmentObject& obj : objects_ )
            if ( obj.isSelected() && obj.isFixed() == fixed )
                bestDir += obj.surfaceVector();
        if ( bestDir.lengthSq() > 0.1f )
        {
            MR::Vector3f up = MR::Vector3f::plusZ();
            if ( std::abs( dot( bestDir.normalized(), up ) ) > 0.9f )
                up = MR::Vector3f::plusY();
            viewer->viewport( fixed ? viewportIds_.fixedId : viewportIds_.floatingId )
                .cameraLookAlong( -bestDir, cross( bestDir, cross( up, bestDir ) ) );
        }
    }
}

int AlignIOScansToCBCTPlugin::newPointNumber_( bool fixed ) const
{
    int pointIndex = 1;
    for ( const auto& obj : objects_ )
        if ( obj.isFixed() == fixed )
            pointIndex += int( obj.points().size() );
    return pointIndex;
}

MR::ObjAndPick AlignIOScansToCBCTPlugin::MoveObjectByMouse::pickObjects_(
    std::vector<std::shared_ptr<MR::Object>>& objects, int /*modifiers*/ ) const
{
    MR::Viewer& viewerInstance = MR::getViewerInstance();
    MR::Viewport& viewport = viewerInstance.viewport( viewerInstance.getHoveredViewportId() );

    // Pick an object under cursor
    auto objPick = viewport.pickRenderObject();
    auto& [obj, pick] = objPick;
    if ( !obj )
    {
        objects = {};
        return objPick;
    }

    objects = {};

    // move simultaneously all active floating objects
    for ( auto [jawType, floatingObj] : parent_->floatingObjs_ )
    {
        if ( ActiveJaw::isChosen( jawType ) )
        {
            // if ( obj == floatingObj ) //add check if we always want separate movements
            {
                objects.push_back( floatingObj );
            }
        }
    }
    return objPick;
}

// ------------------------------------------------------------------------------------------------
// geometry

MR::Vector3f AlignIOScansToCBCTPlugin::calculateInitialOcclusal_( const JawType jawType ) const
{
    const auto& jawPair = DataModel::getActiveJawPair();
    const auto jawScan = DataModel::getJawScan( jawPair, jawType );
    return GeometryUtils::getAverageSurfaceNormal( *jawScan->meshPtr() );
}

MR::Vector3f AlignIOScansToCBCTPlugin::calculateOcclusal_() const
{
    const auto& jawPair = DataModel::getActiveJawPair();
    const JawType jawType = DataModel::checkJawScanExists( jawPair, JawType::Lower ) ? JawType::Lower : JawType::Upper;

    const MR::Vector3f initOcclusalDir = calculateInitialOcclusal_( jawType );

    if ( const auto& maybeOcclusal = jawPair->getGlobalOcclusalDirection() )
    {
        return maybeOcclusal.value();
    }
    else if ( DataModel::hasCrowns( jawPair, jawType ) )
    {
        std::vector<MR::Vector3f> crownCenters;

        for ( const std::shared_ptr<DataModel::Crown>& crownObj : DataModel::getCrowns( jawPair ) )
        {
            crownCenters.emplace_back( crownObj->meshPtr()->findCenterFromBBox() );
        }

        MR::PointAccumulator acc;
        for ( const MR::Vector3f& center : crownCenters )
        {
            acc.addPoint( center );
        }

        MR::Plane3f plane = acc.getBestPlanef();
        if ( MR::dot( initOcclusalDir, plane.n ) < 0 )
        {
            plane = -plane;
        }

        return plane.n;
    }
    else
    {
        return initOcclusalDir;
    }
}

MR::Vector3f AlignIOScansToCBCTPlugin::calculateFacial_() const
{
    const auto& jawPair = DataModel::getActiveJawPair();

    if ( const auto& maybeFacial = jawPair->getGlobalFacialDirection() )
    {
        return maybeFacial.value();
    }
    else if ( DataModel::hasCrowns( jawPair ) )
    {
        std::optional<MR::Vector3f> upperFacial, lowerFacial;

        for ( const JawType jawType : DataModel::getActiveJawTypes() )
        {
            if ( !DataModel::hasCrowns( jawPair, jawType ) )
                continue;

            const auto jawScan = DataModel::getJawScan( jawPair, jawType );
            if ( !jawScan || !jawScan->meshPtr() )
                continue;

            const MR::Vector3f scanCenter = jawScan->meshPtr()->findCenterFromBBox();

            MR::Vector3f avgBuccal;
            for ( const std::shared_ptr<DataModel::Crown>& crownObj : DataModel::getCrowns( jawPair ) )
            {
                if ( crownObj && crownObj->meshPtr() )
                {
                    avgBuccal += ( crownObj->meshPtr()->findCenterFromBBox() - scanCenter ).normalized();
                }
            }

            ( jawType == JawType::Upper ? upperFacial : lowerFacial ) = avgBuccal.normalized();
        }

        if ( upperFacial && lowerFacial )
            return ( *upperFacial + *lowerFacial ).normalized();
        else if ( upperFacial )
            return *upperFacial;
        else if ( lowerFacial )
            return *lowerFacial;
        else
            return MR::Vector3f::minusY(); // same as CBCT facial, weird branch
    }
    else
    {
        MR::Mesh scansMesh;
        for ( const JawType jawType : DataModel::getActiveJawTypes() )
        {
            if ( const auto jawScan = DataModel::getJawScan( jawPair, jawType ); jawScan && jawScan->meshPtr() )
            {
                scansMesh.addMesh( *jawScan->meshPtr() );
            }
        }

        return ( scansMesh.findCenterFromPoints() - scansMesh.findCenterFromBBox() ).normalized();
    }
}

MR::Mesh AlignIOScansToCBCTPlugin::createJawScanMeshToAlignWithoutCrowns_( const MR::Mesh& scan ) const
{
    const MR::Vector3f occlusal = GeometryUtils::getAverageSurfaceNormal( scan );
    const MR::Vector3f topPoint = GeometryUtils::getTopPoint( occlusal, scan );
    const MR::Vector3f bottomPoint = GeometryUtils::getTopPoint( -occlusal, scan );

    constexpr float ratio = 0.5f;
    const MR::Vector3f planePoint = ratio * topPoint + ( 1.f - ratio ) * bottomPoint;
    const MR::Plane3f cutPlane = MR::Plane3f::fromDirAndPt( occlusal, planePoint );

    MR::Mesh res = GeometryUtils::getMeshPartAbovePlane( scan, cutPlane );
    MeshFixingUtils::removeComponentsExceptLargest( res );

    return res;
}

MR::Mesh AlignIOScansToCBCTPlugin::collectMeshToAlign_( const std::vector<JawType>& jawsToAlign ) const
{
    MR::Mesh meshToAlign;
    for ( const JawType jawType : jawsToAlign )
    {
        meshToAlign.addMesh( *jawMeshesToAlignMap_.at( jawType ) );
    }

    return meshToAlign;
}

bool AlignIOScansToCBCTPlugin::createJawMeshesToAlignMap_() const
{
    jawMeshesToAlignMap_.clear(); // always rebuild to pick up crowns if they now exist

    const auto& jawPair = DataModel::getActiveJawPair();
    for ( const JawType jawType : DataModel::getActiveJawTypes() )
    {
        MR::Mesh jawMeshToAlign;

        if ( DataModel::hasCrowns( jawPair, jawType ) )
        {
            for ( const std::shared_ptr<DataModel::Crown>& crownObj : DataModel::getCrowns( jawPair, jawType ) )
            {
                jawMeshToAlign.addMesh( *crownObj->meshPtr() );
            }
        }
        else
        {
            if ( const auto jawScan = DataModel::getJawScan( jawPair, jawType ) )
            {
                jawMeshToAlign = createJawScanMeshToAlignWithoutCrowns_( *jawScan->meshPtr() );
            }
        }

        // a jaw with neither a scan nor crowns has nothing to align: it gets no floating object, and the active
        // choice naming it moves nothing
        if ( jawMeshToAlign.topology.numValidFaces() == 0 )
            continue;
        jawMeshesToAlignMap_.emplace( jawType, std::make_shared<MR::Mesh>( std::move( jawMeshToAlign ) ) );
    }

    return !jawMeshesToAlignMap_.empty();
}

void AlignIOScansToCBCTPlugin::updateSelectedJawTypesToAlign_()
{
    for ( auto& obj : objects_ )
    {
        if ( !obj.isFixed() )
        {
            JawType jawType = obj.jawType();
            obj.setSelected( ActiveJaw::isChosen( jawType ) );
        }
    }
}

MR::Mesh AlignIOScansToCBCTPlugin::createCbctMeshToAlignTo_() const
{
    // EK: for improvement it's possible to reduce the CBCT bounding box in Y and Z directions +
    // removeSmallComponentsByArea() with 3000 mm^2

    const auto& jawPair = DataModel::getActiveJawPair();
    const auto cbctObj = DataModel::getCBCT( jawPair );

    const MR::Mesh& cbct = *cbctObj->meshPtr();

    MR::FaceBitSet cbctUsefulFaces( cbct.topology.getValidFaces().size(), false );

    constexpr int cComponentsNumLimitToExtractAllComponents = 2000;
    auto numComponents = MR::MeshComponents::getNumComponents( cbct );
    if ( numComponents < cComponentsNumLimitToExtractAllComponents )
    {
        std::vector<MR::FaceBitSet> components = MR::MeshComponents::getAllComponents( cbct );
        constexpr int cLargestComponentsNum = 10; // to remove small components
        if ( components.size() > cLargestComponentsNum )
        {
            std::partial_sort(
                components.begin(), components.begin() + cLargestComponentsNum, components.end(),
                []( const MR::FaceBitSet& s1, const MR::FaceBitSet& s2 ) { return s1.count() > s2.count(); } );

            for ( size_t i = 0; i < cLargestComponentsNum; ++i )
                cbctUsefulFaces |= components[i];
        }
        else
        {
            cbctUsefulFaces = cbct.topology.getValidFaces();
        }
    }
    else
    {
        Logs::trace( "CBCT surface representation has too much components number - {}", numComponents );
        size_t sz = cbct.topology.getValidFaces().size();
        float sizeMB = float( sz ) / float( 1024 * 1024 ) / 8;
        Logs::trace(
            "That means all components size might be {}x{}={} MB in the worst case", sizeMB, numComponents,
            sizeMB * numComponents );

        cbctUsefulFaces = cbct.topology.getValidFaces();
    }
    const MR::Vector3f& facial = params_.cbctFacialDirection;
    const MR::Vector3f& occlusal = params_.cbctOcclusalDirection;

    const MR::Vector3f chinDirection = facial - occlusal;
    const MR::Vector3f topChinPoint = GeometryUtils::getTopPoint( chinDirection, { cbct, &cbctUsefulFaces } );

    const MR::Vector3f pointToRemoveChin =
        topChinPoint + params_.distanceBetweenChinAndLowerJawTeethRootAlongZ * occlusal;
    const MR::Plane3f planeToRemoveChin = MR::Plane3f::fromDirAndPt( occlusal, pointToRemoveChin );
    cbctUsefulFaces = GeometryUtils::getFacesAbovePlane( { cbct, &cbctUsefulFaces }, planeToRemoveChin );

    const MR::Vector3f pointToRemoveNose =
        pointToRemoveChin + params_.distanceBetweenIncisorTeethRootsAlongZ * occlusal;
    const MR::Plane3f planeToRemoveNose = MR::Plane3f::fromDirAndPt( -occlusal, pointToRemoveNose );
    cbctUsefulFaces = GeometryUtils::getFacesAbovePlane( { cbct, &cbctUsefulFaces }, planeToRemoveNose );

    MR::Mesh cbctPart;
    cbctPart.addMeshPart( { cbct, &cbctUsefulFaces } );

    return cbctPart;
}

MR::AffineXf3f AlignIOScansToCBCTPlugin::calculateRoughScansXfToCbct_() const
{
    // This method is to very roughly estimate positions of jaws (as a whole) relatively to skull
    const MR::Mesh& meshToAlign = *mergedMesh_;

    const MR::Vector3f occlusal = calculateOcclusal_();
    const MR::Vector3f facial = VectorUtils::normalComponentOfTo( calculateFacial_(), occlusal );

    const MR::Matrix3f rotZ = MR::Matrix3f::rotation( occlusal, params_.cbctOcclusalDirection );
    const MR::AffineXf3f xfZ = MR::AffineXf3f::linear( rotZ );

    const MR::Matrix3f rotX = MR::Matrix3f::rotation( xfZ.A * facial, params_.cbctFacialDirection );
    const MR::AffineXf3f xfX = MR::AffineXf3f::linear( rotX );

    const MR::AffineXf3f rotXf = xfX * xfZ;

    const MR::Vector3f topFacialScansPoint = GeometryUtils::getTopPoint( facial, meshToAlign );

    // On all our samples patient looks in that direction.
    constexpr MR::Vector3f cSkullFacialDir = MR::Vector3f::minusY();
    const MR::Vector3f topFacialCbctPoint = GeometryUtils::getTopPoint( cSkullFacialDir, *cbctMeshToAlign_ );

    const MR::AffineXf3f translation = MR::AffineXf3f::translation( topFacialCbctPoint - rotXf( topFacialScansPoint ) );
    const MR::AffineXf3f roughXf = translation * rotXf;

    return roughXf;
}

MR::ICPProperties AlignIOScansToCBCTPlugin::getAccurateICPProps_( const float distThreshold ) const
{
    MR::ICPProperties params;

    params.method = MR::ICPMethod::Combined;
    params.icpMode = MR::ICPMode::AnyRigidXf;
    params.distThresholdSq = MR::sqr( distThreshold );
    params.cosThreshold = 0.7f;
    params.farDistFactor = 1.5f;
    params.iterLimit = 100;
    params.badIterStopCount = 10;

    return params;
}

MR::AffineXf3f AlignIOScansToCBCTPlugin::calculateAccurateScanXfToCbct_(
    const MR::AffineXf3f& initialXf, const float distThreshold, const JawType jawToAlign )
{
    const MR::Mesh& meshToAlign = *floatingObjs_.at( jawToAlign )->meshPtr();

    const int n = params_.numExtraCandidatesForInitial / 2; // split between up and down
    const float offsetStep = params_.candidatesForInitialOffsetsStep;

    MR::AffineXf3f bestXf = initialXf;
    float minRMS = FLT_MAX;
    for ( int i = -n; i <= n; ++i )
    {
        MR::AffineXf3f extraInitialXf = MR::AffineXf3f::translation( offsetStep * i * MR::Vector3f::plusZ() );
        MR::ICP icp( meshToAlign, *cbctMeshToAlign_, extraInitialXf * initialXf, {}, params_.voxelSizeForAlignment );

        const MR::ICPProperties params = getAccurateICPProps_( distThreshold );
        icp.setParams( params );

        MR::AffineXf3f cansidateXf = icp.calculateTransformation();
        size_t numActivePairs = icp.getNumActivePairs();
        // Low number is evidently bad (at least here, in general it may be good)
        if ( numActivePairs > 25 )
        {
            float candidateRMS = icp.getMeanSqDistToPlane();
            if ( candidateRMS < minRMS )
            {
                minRMS = candidateRMS;
                bestXf = cansidateXf;
            }
        }
    }

    return bestXf;
}

void AlignIOScansToCBCTPlugin::autoAlignScansToCbct_()
{
    SCOPED_HISTORY( cAutoAlignActionName );

    const MR::AffineXf3f roughXf = calculateRoughScansXfToCbct_();

    MR::ICP icp( *mergedMesh_, *cbctMeshToAlign_, roughXf, {}, params_.voxelSizeForAlignment );
    const MR::ICPProperties params = getAccurateICPProps_( params_.initialAccurateDistanceThreshold );
    icp.setParams( params );

    const MR::AffineXf3f accurateCommonXf = icp.calculateTransformation();

    for ( const auto& [jawType, floating] : floatingObjs_ )
    {
        if ( !ActiveJaw::isChosen( jawType ) )
            continue;
        MR::AffineXf3f alignedXf =
            calculateAccurateScanXfToCbct_( accurateCommonXf, params_.finalAccurateDistanceThreshold, jawType );
        floating->setWorldXf( alignedXf );
    }

    updateSelectedJawTypesVisibility_();
    viewer->preciseFitDataViewport();
}

void AlignIOScansToCBCTPlugin::alignScansToCbctAfterManualAdjustment_()
{
    SCOPED_HISTORY( cAutoAlignActionName );

    for ( const auto& [jawType, floating] : floatingObjs_ )
    {
        if ( !ActiveJaw::isChosen( jawType ) )
            continue;
        auto& floatingObj = *floating;
        MR::AffineXf3f initialXf = floatingObj.worldXf();

        const MR::Mesh& meshToAlign = *floatingObj.meshPtr();
        const MR::ICPProperties params = getAccurateICPProps_( params_.initialAccurateDistanceThreshold );
        MR::ICP icp( meshToAlign, *cbctMeshToAlign_, initialXf, {}, params_.voxelSizeForAlignment );
        icp.setParams( params );
        MR::AffineXf3f alignedXf = icp.calculateTransformation();

        floatingObj.setWorldXf( alignedXf );
    }

    updateSelectedJawTypesVisibility_();
}

MR_REGISTER_RIBBON_ITEM( AlignIOScansToCBCTPlugin )
