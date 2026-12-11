#include "SelectPrimitivesPlugin.h"

#include "ScreenSpaceSelector.h"
#include "SegmentationPlugin.h"

#include "SmileInspectorCommonPlugins/DeveloperModePlugin.h"
#include "SmileInspectorCommonPlugins/HistoryActions.h"
#include "SmileInspectorCommonPlugins/ShortcutManager.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/UIShowModal.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "Geometry/MeshGeometryUtils.h"

#include "MRMesh/MR2to3.h"
#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRChangePointCloudAction.h"
#include "MRMesh/MRChangeSelectionAction.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRPointCloud.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRColorTheme.h"
#include "MRViewer/MRObjectMeshHistory.h"
#include "MRViewer/MRRibbonButtonDrawer.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonRegisterItem.h"
#include "MRViewer/MRSelectScreenLasso.h"

namespace
{

SelectPrimitivesPlugin* sInstance{ nullptr };

// point clouds selection actions take: those selected in scene
std::vector<std::shared_ptr<MR::ObjectPoints>> sSelectedPointClouds()
{
    return MR::getAllObjectsInTree<MR::ObjectPoints>( &MR::SceneRoot::get(), MR::ObjectSelectivityType::Selected );
}

void sInverseSelection( const std::vector<std::shared_ptr<MR::ObjectMesh>>& meshes )
{
    const auto clouds = sSelectedPointClouds();
    if ( meshes.empty() && clouds.empty() )
        return;

    SCOPED_HISTORY( _t( "Inverse selection" ) );
    for ( const auto& obj : meshes )
    {
        if ( const auto* mesh = obj->meshPtr() )
        {
            MR::AppendHistory<MR::ChangeMeshFaceSelectionAction>( "Inverse selection in ObjectMesh", obj );
            obj->selectFaces( mesh->topology.getValidFaces() - obj->getSelectedFaces() );
        }
    }
    for ( const auto& obj : clouds )
    {
        if ( const auto* points = obj->pointCloudPtr() )
        {
            MR::AppendHistory<MR::ChangePointPointSelectionAction>( "Inverse selection in ObjectPoints", obj );
            obj->selectPoints( points->validPoints - obj->getSelectedPoints() );
        }
    }
}

// one ring of triangles more (expand) or less (shrink)
void sGrowSelection( const std::vector<std::shared_ptr<MR::ObjectMesh>>& meshes, const bool expand )
{
    SCOPED_HISTORY( expand ? _t( "Expand Selection" ) : _t( "Shrink Selection" ) );
    for ( const auto& obj : meshes )
    {
        if ( const auto* mesh = obj->meshPtr() )
        {
            auto region = expand ? MR::expandFaces( mesh->topology, obj->getSelectedFaces(), &obj->getSelectedEdges() )
                                 : MR::shrinkFaces( mesh->topology, obj->getSelectedFaces(), &obj->getSelectedEdges() );
            MR::AppendHistory<MR::ChangeMeshFaceSelectionAction>( "obj", obj );
            obj->selectFaces( region );
        }
    }
}

void sDeleteSelection( const std::vector<std::shared_ptr<MR::ObjectMesh>>& meshes )
{
    const auto clouds = sSelectedPointClouds();
    const bool anySelected =
        std::any_of( meshes.begin(), meshes.end(), []( const auto& obj ) { return obj->getSelectedFaces().any(); } ) ||
        std::any_of( clouds.begin(), clouds.end(), []( const auto& obj ) { return obj->getSelectedPoints().any(); } );
    if ( !anySelected )
        return;

    SCOPED_HISTORY( _t( "Delete Selection" ) );
    for ( const auto& obj : meshes )
    {
        if ( !obj->getSelectedFaces().any() )
            continue;
        if ( const auto* mesh = obj->meshPtr() )
        {
            // partial change: dental data is updated, backup kept, see the action
            auto newMesh = std::make_shared<MR::Mesh>( *mesh );
            newMesh->topology.deleteFaces( obj->getSelectedFaces() );
            MR::AppendHistory<SI::HistoryActions::DentalMeshPartialChangeAndUpdateDentalDataWithBackup>(
                "mesh", obj, newMesh );
            MR::AppendHistory<MR::ChangeMeshFaceSelectionAction>( "face selection", obj, MR::FaceBitSet{} );
            MR::excludeLoneEdgesWithHistory( obj );
        }
    }
    for ( const auto& obj : clouds )
    {
        if ( !obj->getSelectedPoints().any() )
            continue;
        if ( const auto* pointCloud = obj->pointCloudPtr() )
        {
            auto newCloud = std::make_shared<MR::PointCloud>( *pointCloud );
            for ( const auto v : obj->getSelectedPoints() )
                newCloud->validPoints.set( v, false );
            MR::AppendHistory<MR::ChangePointCloudAction>( "Change PointCloud", obj, std::move( newCloud ) );
            MR::AppendHistory<MR::ChangePointPointSelectionAction>( "set selection", obj, MR::VertBitSet{} );
        }
    }
}

void deselectAllObjectFaces()
{
    auto objects =
        MR::getAllObjectsInTree<MR::ObjectMesh>( &MR::SceneRoot::get(), MR::ObjectSelectivityType::Selectable );

    for ( const auto& object : objects )
        object->selectFaces( {} );
}

bool leaveLargestHoleUnfilled( const MR::VisualObject* obj )
{
    return dynamic_cast<const DataModel::JawScan*>( obj ) || dynamic_cast<const DataModel::GingivaScan*>( obj ) ||
        dynamic_cast<const DataModel::Crown*>( obj );
};

std::vector<std::shared_ptr<MR::ObjectMesh>> getObjects()
{
    auto objs = MR::getAllObjectsInTree<MR::ObjectMesh>(
        DataModel::getActiveJawPair().get(), MR::ObjectSelectivityType::Selectable );
    objs.erase(
        std::remove_if(
            objs.begin(), objs.end(),
            []( const std::shared_ptr<MR::ObjectMesh>& obj )
            {
                auto dental = std::dynamic_pointer_cast<DataModel::DentalMeshObject>( obj );
                if ( !dental )
                    return true;

                auto protectedType = dental->getMeshProtectedPropertyType();
                return protectedType == DataModel::MeshProtectedPropertyType::Full ||
                    protectedType == DataModel::MeshProtectedPropertyType::Topology ||
                    protectedType == DataModel::MeshProtectedPropertyType::Vertices;
            } ),
        objs.end() );
    return objs;
}

} // namespace

void RenderSamplingHolder::update( const std::vector<std::shared_ptr<MR::ObjectPoints>>& objs )
{
    for ( const auto& obj : objs )
    {
        if ( renderMaxPointsValues_.contains( obj ) )
        {
            assert( obj->getRenderDiscretization() == 1 || !"OK if sampling changed by user" );
            continue;
        }
        renderMaxPointsValues_.emplace( obj, obj->getMaxRenderingPoints() );
        obj->setMaxRenderingPoints( MR::ObjectPoints::MaxRenderingPointsUnlimited );
    }
    for ( auto it = renderMaxPointsValues_.begin(); it != renderMaxPointsValues_.end(); )
    {
        const auto& [obj, maxPoints] = *it;
        if ( std::find( objs.begin(), objs.end(), obj ) == objs.end() )
        {
            obj->setMaxRenderingPoints( maxPoints );
            it = renderMaxPointsValues_.erase( it );
        }
        else
        {
            ++it;
        }
    }
}

void RenderSamplingHolder::clear()
{
    for ( const auto& [obj, maxPoints] : renderMaxPointsValues_ )
    {
        assert( obj->getRenderDiscretization() == 1 || !"OK if sampling changed by user" );
        obj->setMaxRenderingPoints( maxPoints );
    }
    renderMaxPointsValues_.clear();
}

template <typename V>
MR::Box<V> fromCorners( const V& a, const V& b )
{
    MR::Box<V> result;
    for ( auto i = 0; i < V::elements; ++i )
        std::tie( result.min[i], result.max[i] ) = std::minmax( a[i], b[i] );
    return result;
}

MR::Vector2i screenPointToPixel( const MR::Vector2i& point, const MR::ViewportId& viewportId )
{
    const auto& viewer = MR::getViewerInstance();
    return MR::Vector2i( MR::to2dim( viewer.screenToViewport( MR::to3dim( MR::Vector2f( point ) ), viewportId ) ) );
}

MR::BitSet screenRectToPixels( const MR::Box2i& rect, const MR::Viewport& viewport )
{
    const MR::Box2i viewportRect( viewport.getViewportRect() );
    const auto dims = viewportRect.size();

    assert( rect.valid() );
    const MR::Box2i pixelRect{
        screenPointToPixel( rect.min, viewport.id ),
        screenPointToPixel( rect.max, viewport.id ),
    };

    MR::BitSet result( dims.x * dims.y );
    MR::BitSetParallelForAll(
        result, [&]( size_t i ) { result.set( i, pixelRect.contains( { int( i % dims.x ), int( i / dims.x ) } ) ); } );
    return result;
}

std::array<const char*, int( SelectPrimitivesWidget::Mode::Count )> SelectPrimitivesWidget::modeNames_{
    "Lasso", "Rect", "Polygon", "Reversed Brush", "Brush", "Pick",
};

void SelectPrimitivesWidget::drawModeButtons_()
{
    const float menuScaling = MR::UI::scale();

    static constexpr std::array<const char*, int( Mode::Count )> iconNames{
        "lasso_tool.svg",         "rectangle_tool.svg", "polygon_tool.svg",
        "cleanup_brush_tool.svg", "brush_tool.svg",     "pick_tool.svg",
    };

    const std::array<std::string, int( Mode::Count )> modeTooltips{
        s_tr( "Select triangles/points within a shape bounded by a drawn curve" ),
        s_tr( "Select triangles/points within a rectangle defined by a mouse drag" ),
        s_tr( "Select triangles/points within polygon drawn by its vertices" ),
        s_tr( "Select inverted area under expanded drawn curve" ),
        s_tr( "Select triangles/points under a drawn curve" ),
        s_tr( "Select a single triangle/point by a mouse click" ),
    };

    constexpr int cButtonsInRowNum = 3;
    const ImVec2 buttonSize( ImGuiHelpers::calcItemWidth( cButtonsInRowNum ), 32 * menuScaling );

    for ( int modeIt = 0; modeIt < int( Mode::Count ); ++modeIt )
    {
        const std::string modeName = s_tr( modeNames_[modeIt] ) + "##CleanupWidget";
        if ( SI::UI::buttonIconicUniqueSvg(
                 SI::UI::ButtonType::Standard, iconNames[modeIt], SI::UI::buttonIconSize(), modeName.c_str(),
                 buttonSize, (int&)mode_, modeIt, modeTooltips[modeIt].c_str() ) )
        {
            screenLasso_.clear(); // on mode change
        }

        if ( ( modeIt + 1 ) % cButtonsInRowNum != 0 )
            ImGui::SameLine();
    }
}

void SelectPrimitivesWidget::drawModifyButtons_() const
{
    const float menuScaling = MR::UI::scale();
    const MR::Vector2f selectionIconSize = SI::UI::buttonIconSize();
    const float selectionButtonWidth = ImGuiHelpers::calcItemWidth( 2 );
    const ImVec2 selectionButtonSize( selectionButtonWidth, 32 * menuScaling );
    const auto inverseSelLabel = s_tr( "Inverse Selection" ) + "##CleanupWidget";
    if ( SI::UI::buttonIconicSvg(
             SI::UI::ButtonType::Main, "inverse_selection.svg", selectionIconSize, inverseSelLabel.c_str(),
             selectionButtonSize ) )
    {
        sInverseSelection( getObjectsByVisibility() );
    }

    ImGui::SameLine();

    const auto deleteSelLabel = s_tr( "Delete Selection" ) + "##CleanupWidget";
    if ( SI::UI::buttonIconicSvg(
             SI::UI::ButtonType::Destructive, "delete_selection.svg", selectionIconSize, deleteSelLabel.c_str(),
             selectionButtonSize ) )
    {
        bool applyDelete = true;

        for ( auto currentObj : getObjectsByVisibility() )
        {
            if ( auto currentDentalObj = std::dynamic_pointer_cast<DataModel::DentalMeshObject>( currentObj ) )
            {
                auto protectedType = currentDentalObj->getMeshProtectedPropertyType();
                if ( protectedType == DataModel::MeshProtectedPropertyType::Full ||
                     protectedType == DataModel::MeshProtectedPropertyType::Topology ||
                     protectedType == DataModel::MeshProtectedPropertyType::Vertices )
                {
                    applyDelete = false;
                }
                else if ( protectedType == DataModel::MeshProtectedPropertyType::Region )
                {
                    const MR::FaceBitSet protectedRegion = currentDentalObj->getProtectedRegion();
                    const MR::FaceBitSet selectedRegion = currentObj->getSelectedFaces();
                    const MR::FaceBitSet intersection = protectedRegion & selectedRegion;
                    if ( intersection.any() )
                    {
                        HelpersUI::ImGuiShowModalDialog(
                            HelpersUI::ModalDialogType::Warning, s_tr( "Delete Selection" ),
                            s_tr( "An attempt to delete faces of the protected region: subtract it from selection." ) );
                        Logs::warn( "An attempt to delete faces of the protected region: subtract it from selection." );
                        MR::FaceBitSet regionToDelete = selectedRegion - protectedRegion;
                        currentObj->selectFaces( regionToDelete );
                    }
                }
            }
        }

        if ( applyDelete )
        {
            sDeleteSelection( getObjectsByVisibility() );
        }
    }
}

void SelectPrimitivesWidget::setDialogStyle( std::shared_ptr<BaseDialogStyle> pluginDialogStyle )
{
    style_ = pluginDialogStyle;
}

void SelectPrimitivesWidget::drawWidget( ImGuiContext* )
{
    const float menuScaling = MR::UI::scale();

    SI::UI::sectionHeaderInline( _tr( "Tools" ) );

    drawModeButtons_();

    if ( drawSettingsControls_ )
    {
        switch ( mode_ )
        {
        case Mode::Lasso:
            drawLassoWidget_();
            break;
        case Mode::Rect:
            drawRectWidget_();
            break;
        case Mode::Polygon:
            drawPolygonWidget_();
            break;
        case Mode::Brush:
        case Mode::CleanupBrush:
            drawBrushWidget_();
            break;
        case Mode::Pick:
            drawPickWidget_();
            break;
        case Mode::Count:
            break;
        }
    }

    SI::UI::sectionHeaderInline( _tr( "Modiify selection" ) );

    drawModifyButtons_();

    const MR::Vector2f fillHolesButtonSize = { ImGuiHelpers::calcItemWidth( 3 ), 32.f * menuScaling };
    // Duplication here will be eliminated, when we are able to compute leaveLargestHoleUnfilled based on object
    // type (i.e. Data Model is ready) and we have only one button left
    const auto fillHolesLabel = s_tr( "Fill Holes" ) + "##CleanupWidget";
    if ( SI::UI::buttonIconicSvg(
             SI::UI::ButtonType::Standard, "fill_holes.svg", SI::UI::buttonIconSize(), fillHolesLabel.c_str(),
             fillHolesButtonSize, _tr( "Automatically fill mesh holes." ) ) )
    {
        for ( auto* obj :
              collectPickableObjects( DataModel::MeshProtectedPropertyType::None, MR::ViewportMask::any() ) )
        {
            MR::ObjectMesh* objMesh = dynamic_cast<MR::ObjectMesh*>( obj );
            assert( objMesh );
            if ( objMesh )
            {
                const bool leaveLargesUnfilled = leaveLargestHoleUnfilled( objMesh );
                GeometryUtils::fillMeshHole( *objMesh->varMesh(), leaveLargesUnfilled );
                objMesh->setDirtyFlags( MR::DIRTY_ALL );
            }
        }
    }

    const auto hotkeysLabel = s_tr( "Hotkeys" ) + "##CleanupWidget";
    if ( SI::UI::collapsingHeader( hotkeysLabel.c_str(), ImGuiTreeNodeFlags_None ) )
    {
        const auto& style = ImGui::GetStyle();
        const float absolutePadding = 108 * menuScaling;

        // modifiers held while selecting, see ScreenSpaceSelector::selectPrimitivesWithUndo
        const auto modifierRow = [&]( const char* id, const std::vector<const char*>& keys, const char* text )
        {
            for ( size_t i = 0; i < keys.size(); ++i )
            {
                if ( i > 0 )
                    ImGui::SameLine( 0.0f, style.ItemInnerSpacing.x );
                const auto label = std::string( i + 1 < keys.size() ? "+" : "" ) + "##" + id + std::to_string( i );
                MR::UI::inputTextCenteredReadOnly( label.c_str(), keys[i] );
            }
            if ( !keys.empty() )
                ImGui::SameLine( absolutePadding );
            MR::UI::transparentText( "%s", text );
        };
        modifierRow( "SelectNew", {}, _tr( "Select New" ) );
        modifierRow( "AddToPrevious", { "Ctrl" }, _tr( "Add to Previous" ) );
        modifierRow( "UnselectInPrevious", { "Shift" }, _tr( "Unselect in Previous" ) );
        modifierRow( "ReverseSelection", { "Shift", "Ctrl" }, _tr( "Reverse Selection" ) );

        MR::UI::inputTextCenteredReadOnly( "+##Ctrl_SelectAllPrimitives", "Ctrl" );
        ImGui::SameLine( 0.0f, style.ItemInnerSpacing.x );
        MR::UI::inputTextCenteredReadOnly( "##A_SelectAllPrimitives", "A" );
        ImGui::SameLine( absolutePadding );
        MR::UI::transparentText( _tr( "Select All Primitives" ) );

        if ( mode_ == Mode::Brush || mode_ == Mode::CleanupBrush )
        {
            MR::UI::inputTextCenteredReadOnly( "+##wheel", "Ctrl" );
            ImGui::SameLine( 0.0f, style.ItemInnerSpacing.x );
            MR::UI::inputTextCenteredReadOnly( "##brushSize", "Scroll" );
            ImGui::SameLine( absolutePadding );
            MR::UI::transparentTextWrapped( _tr( "Change brush radius in scene" ) );
        }

        if ( mode_ == Mode::Polygon && screenLasso_.size() > 2 )
        {
            MR::UI::inputTextCenteredReadOnly( "##Enter_ClosePolyline", "Enter" );
            ImGui::SameLine( absolutePadding );
            MR::UI::transparentText( _tr( "Close Polyline" ) );
        }

        // const float absolutePadding = 108 * menuScaling;
        MR::UI::inputTextCenteredReadOnly( "+##Ctrl_ExpandSelection", "Ctrl" );
        ImGui::SameLine( 0.0f, style.ItemInnerSpacing.x );
        MR::UI::inputTextCenteredReadOnly( "##+_ExpandSelection", "+" );
        ImGui::SameLine( absolutePadding );
        MR::UI::transparentText( _tr( "Expand Selection" ) );

        // const float absolutePadding = 108 * menuScaling;
        MR::UI::inputTextCenteredReadOnly( "+##Ctrl_ShrinkSelection", "Ctrl" );
        ImGui::SameLine( 0.0f, style.ItemInnerSpacing.x );
        MR::UI::inputTextCenteredReadOnly( "##-_ShrinkSelection", "-" );
        ImGui::SameLine( absolutePadding );
        MR::UI::transparentText( _tr( "Shrink Selection" ) );
    }
}

void SelectPrimitivesWidget::updateSelection( const std::vector<std::shared_ptr<const MR::Object>>& objs )
{
    std::vector<std::shared_ptr<MR::ObjectPoints>> selectedPointClouds;
    for ( const auto& obj : objs )
        if ( auto objPoints = std::dynamic_pointer_cast<const MR::ObjectPoints>( obj ) )
            selectedPointClouds.emplace_back( std::const_pointer_cast<MR::ObjectPoints>( objPoints ) );
    renderSamplingHolder_.update( selectedPointClouds );
}

bool SelectPrimitivesWidget::toggle( bool enable )
{
    if ( enable )
    {
        const auto selectedPointClouds =
            MR::getAllObjectsInTree<MR::ObjectPoints>( &MR::SceneRoot::get(), MR::ObjectSelectivityType::Selected );
        renderSamplingHolder_.update( selectedPointClouds );

        MultiListener::connect( &MR::getViewerInstance(), 10, boost::signals2::at_front );
    }
    else
    {
        MultiListener::disconnect();

        renderSamplingHolder_.clear();
    }
    return true;
}

bool SelectPrimitivesWidget::enable()
{
    // edit: select jaw
    DataModel::resetSelectedObjectsInTree();
    // edit

    return toggle( true );
}

bool SelectPrimitivesWidget::disable()
{
    // edit: deselect jaws
    DataModel::resetSelectedObjectsInTree();
    deselectAllObjectFaces();
    // edit

    mousePressed_ = false;
    screenLasso_.clear();
    return toggle( false );
}

void SelectPrimitivesWidget::setBeforeSelectChangedCallback(
    const BeforeSelectChangedCallback& beforeSelectChangedCallback )
{
    beforeSelectChangedCallback_ = beforeSelectChangedCallback;
}

std::vector<std::shared_ptr<MR::ObjectMesh>> SelectPrimitivesWidget::getObjectsByVisibility( bool visible ) const
{
    auto objs = getObjects();
    objs.erase(
        std::remove_if(
            objs.begin(), objs.end(), [visible]( const std::shared_ptr<MR::ObjectMesh>& obj )
            { return obj->globalVisibility( MR::Viewer::instance()->viewport().id ) != visible; } ),
        objs.end() );
    return objs;
}

void SelectPrimitivesWidget::postDraw_()
{
    switch ( mode_ )
    {
    case Mode::Lasso:
    case Mode::Polygon:
        drawLassoScene_();
        break;
    case Mode::Rect:
        drawRectScene_();
        break;
    case Mode::Brush:
    case Mode::CleanupBrush:
        drawBrushScene_();
        break;
    case Mode::Pick:
        drawPickScene_();
        break;
    case Mode::Count:
        break;
    }
}

bool SelectPrimitivesWidget::onMouseDown_( MR::MouseButton button, int modifiers )
{
    if ( button != MR::MouseButton::Left || mousePressed_ ||
         ( modifiers & ~( GLFW_MOD_SHIFT | GLFW_MOD_CONTROL ) ) != 0 )
        return false;

    // edit: drop selection of invisible objects

    auto objs = getObjectsByVisibility( false );

    for ( const auto& obj : objs )
        obj->selectFaces( {} );

    //

    // edit: select the object under mouse

    if ( mode_ == Mode::Pick )
    {
        const auto [obj, point] = MR::getViewerInstance().viewport().pick_render_object();

        if ( !obj || !( obj->asType<MR::ObjectMesh>() || obj->asType<MR::ObjectPoints>() ) )
            return false; // Allow handle by e.g. camera operations
    }

    // :edit

    mousePressed_ = true;
    modifiers_ = Modifier( modifiers & ( GLFW_MOD_SHIFT | GLFW_MOD_CONTROL ) );

    if ( mode_ == Mode::Polygon || mode_ == Mode::Brush || mode_ == Mode::CleanupBrush )
    {
        MR::Vector2f p = MR::ImGuiMV::Window2ScreenSpaceImVec2(
            MR::Vector2f( MR::getViewerInstance().mouseController().getMousePos() ) );
        screenLasso_.push_back( p );
        if ( mode_ == Mode::Polygon && screenLasso_.size() == 1 )
            screenLasso_.push_back( p ); // polygon starts with at least 2 points to change the last one on mouse move
    }

    return true;
}

void SelectPrimitivesWidget::addLassoPointNoDup_( const MR::Vector2f& p )
{
    // add new point if it is distinct from current last
    if ( screenLasso_.empty() || screenLasso_.back() != p )
        screenLasso_.push_back( p );
}

bool SelectPrimitivesWidget::onMouseMove_( int x, int y )
{
    if ( !mousePressed_ )
        return false;

    const MR::Vector2f p = MR::ImGuiMV::Window2ScreenSpaceVector2f( MR::Vector2f( (float)x, (float)y ) );
    switch ( mode_ )
    {
    case Mode::Lasso:
        addLassoPointNoDup_( p );
        break;
    case Mode::Rect:
        break;
    case Mode::Polygon:
        {
            assert( !screenLasso_.empty() );
            if ( !screenLasso_.empty() )
                screenLasso_.back() = p; // move last point to current mouse position
            break;
        }
    case Mode::Brush:
    case Mode::CleanupBrush:
        addLassoPointNoDup_( p );
        break;
    case Mode::Pick:
        break;
    case Mode::Count:
        break;
    }

    return true;
}

bool SelectPrimitivesWidget::onMouseUp_( MR::MouseButton button, int modifiers )
{
    if ( button != MR::MouseButton::Left || !mousePressed_ )
        return false;

    mousePressed_ = false;
    modifiers_ = Modifier( modifiers & ( GLFW_MOD_SHIFT | GLFW_MOD_CONTROL ) );

    if ( mode_ == Mode::Polygon )
    {
        MR::Vector2f p = MR::ImGuiMV::Window2ScreenSpaceVector2f(
            MR::Vector2f( MR::getViewerInstance().mouseController().getMousePos() ) );
        assert( !screenLasso_.empty() );
        if ( screenLasso_.empty() )
            return true;
        while ( screenLasso_.size() > 1 && screenLasso_.back() == p )
            screenLasso_.pop_back();
        addLassoPointNoDup_( p );
        constexpr float autoCloseDistSq = MR::sqr( 3.0f );
        if ( screenLasso_.size() <= 2 || ( screenLasso_.front() - p ).lengthSq() > autoCloseDistSq )
            return true; // continue drawing polygon with next mouse down
        // stop drawing, select, and rest polyline
    }

    ScreenSpaceSelector s3;
    std::unique_ptr<MR::ScopeHistory> scope;

    switch ( mode_ )
    {
    case Mode::Polygon:
        [[fallthrough]];

    case Mode::Lasso:
        {
            MR::Contour2f windowLasso = MR::ImGuiMV::Screen2WindowSpaceContour2f( screenLasso_ );
            s3.findUnderPixelMask(
                MR::calculateSelectedPixelsInsidePolygon( windowLasso ), selectVisibleOnly_, selectBackFaces_ );
            screenLasso_.clear();
            break;
        }
    case Mode::Rect:
        {
            const auto& mouseController = MR::getViewerInstance().mouseController();
            const auto& viewport = MR::getViewerInstance().viewport();

            const auto screenRect = fromCorners( mouseController.getDownMousePos(), mouseController.getMousePos() );
            const auto selectedPixels = screenRectToPixels( screenRect, viewport );

            s3.findUnderPixelMask( selectedPixels, selectVisibleOnly_, selectBackFaces_ );
            break;
        }

    case Mode::CleanupBrush:
        {
            // scope operation for history and fall through to Brush
            scope = std::make_unique<MR::ScopeHistory>( "Select Primitives by Cleanup Brush" );
            [[fallthrough]];
        }
    case Mode::Brush:
        {
            MR::Contour2f windowLasso = MR::ImGuiMV::Screen2WindowSpaceContour2f( screenLasso_ );
            s3.findUnderPixelMask(
                MR::calculateSelectedPixelsNearPolygon( windowLasso, brushRadius_.getValue() ), selectVisibleOnly_,
                selectBackFaces_ );
            screenLasso_.clear();
            break;
        }
    case Mode::Pick:
        {
            s3.findUnderCursor();
            break;
        }
    case Mode::Count:
        break;
    }
    if ( beforeSelectChangedCallback_ )
        beforeSelectChangedCallback_();
    s3.selectPrimitivesWithUndo( std::string( "Select Primitives by " ) + modeNames_[(int)mode_], modifiers );

    if ( mode_ == Mode::CleanupBrush )
    {
        for ( auto currentObj : getObjectsByVisibility() )
        {
            if ( currentObj && currentObj->meshPtr() )
            {
                int hops =
                    MLHelpers::getConfig<int, "technical.Plugins.SelectPrimitivesPlugin.cleanupBrushExpandHops">();

                if ( currentObj->numSelectedFaces() == 0 )
                {
                    currentObj->selectFaces( currentObj->meshPtr()->topology.getValidFaces() );
                    continue;
                }

                MR::FaceBitSet region = currentObj->getSelectedFaces();
                MR::expand( currentObj->meshPtr()->topology, region, hops );
                currentObj->selectFaces( region );
            }
        }

        sInverseSelection( getObjectsByVisibility() );
    }
    return true;
}

bool SelectPrimitivesWidget::onMouseScroll_( float delta )
{
    if ( mode_ != Mode::Brush && mode_ != Mode::CleanupBrush )
        return false;

    if (
#ifndef __APPLE__
        glfwGetKey( MR::getViewerInstance().window, GLFW_KEY_LEFT_CONTROL ) == GLFW_PRESS ||
        glfwGetKey( MR::getViewerInstance().window, GLFW_KEY_RIGHT_CONTROL ) == GLFW_PRESS
#else
        glfwGetKey( MR::getViewerInstance().window, GLFW_KEY_LEFT_SUPER ) == GLFW_PRESS ||
        glfwGetKey( MR::getViewerInstance().window, GLFW_KEY_RIGHT_SUPER ) == GLFW_PRESS
#endif
    )
    {
        brushRadius_.setValue( brushRadius_.getValue() + delta );
        return true;
    }
    return false;
}

bool SelectPrimitivesWidget::onKeyDown_( int key, int mod )
{
    if ( key == GLFW_KEY_A && mod == GLFW_MOD_CONTROL )
    {
        ScreenSpaceSelector s3;
        s3.findAll();
        s3.selectPrimitivesWithUndo( "Select All Primitives", 0 );
        return true;
    }

    if ( ( key == GLFW_KEY_ENTER || key == GLFW_KEY_KP_ENTER ) && mode_ == Mode::Polygon && screenLasso_.size() > 2 )
    {
        ScreenSpaceSelector s3;
        MR::Contour2f windowLasso = MR::ImGuiMV::Screen2WindowSpaceContour2f( screenLasso_ );
        s3.findUnderPixelMask(
            MR::calculateSelectedPixelsInsidePolygon( windowLasso ), selectVisibleOnly_, selectBackFaces_ );
        screenLasso_.clear();
        s3.selectPrimitivesWithUndo( std::string( "Select Primitives by " ) + modeNames_[(int)mode_], mod );
        return true;
    }

    if ( key == GLFW_KEY_KP_ADD && mod == GLFW_MOD_CONTROL )
    {
        sGrowSelection( getObjectsByVisibility(), true );
    }

    if ( key == GLFW_KEY_KP_SUBTRACT && mod == GLFW_MOD_CONTROL )
    {
        sGrowSelection( getObjectsByVisibility(), false );
    }

    return false;
}

void SelectPrimitivesWidget::drawTwoCheckboxes_()
{
    if ( SI::UI::checkbox( _tr( "Select Back Triangles" ), &selectBackFaces_ ) )
    {
        Logs::info( "Cleanup plugin: 'Select Back Triangles' toggled to {}", selectBackFaces_ );
    }
    ImGuiHelpers::setEnabledTooltipIfHovered( _tr( "Whether to select triangles oriented away from the camera." ) );

    if ( SI::UI::checkbox( _tr( "Select Only Visible Triangles" ), &selectVisibleOnly_ ) )
    {
        Logs::info( "Cleanup plugin: 'Select Only Visible Triangles' toggled to {}", selectVisibleOnly_ );
    }
    ImGuiHelpers::setEnabledTooltipIfHovered(
        _tr( "Whether to select only visible triangles or also the triangles occluded by others." ) );
}

void SelectPrimitivesWidget::drawLassoWidget_()
{
    drawTwoCheckboxes_();
}

void SelectPrimitivesWidget::drawRectWidget_()
{
    drawTwoCheckboxes_();
}

void SelectPrimitivesWidget::drawPolygonWidget_()
{
    drawTwoCheckboxes_();
}

void SelectPrimitivesWidget::drawBrushWidget_()
{
    const float menuScaling = MR::UI::scale();

    drawTwoCheckboxes_();

    ImGui::PushItemWidth( 100.f * menuScaling );
    MR::UI::drag<MR::PixelSizeUnit>( _tr( "Brush Radius" ), brushRadius_.refValue(), 0.1f, 1.0f, 500.0f );
}

void SelectPrimitivesWidget::drawPickWidget_()
{
    // TODO: neighborhood threshold?
}

void SelectPrimitivesWidget::drawLassoScene_() const
{
    const MR::Color cLassoColor = MR::ColorTheme::getRibbonColor( MR::ColorTheme::RibbonColorsType::Text );
    constexpr MR::Color cLassoClosureColor = MR::Color::red();
    constexpr float cLassoWidth = 3.f;

    if ( screenLasso_.empty() )
        return;

    auto* drawList = ImGui::GetBackgroundDrawList();
    MR::UI::LineAntialiasingDisabler disableLineAntialiasing( *drawList );
    drawList->AddPolyline(
        reinterpret_cast<const ImVec2*>( screenLasso_.data() ), (int)screenLasso_.size(), cLassoColor.getUInt32(), 0,
        cLassoWidth );
    drawList->AddLine( screenLasso_.front(), screenLasso_.back(), cLassoClosureColor.getUInt32(), cLassoWidth );
}

void SelectPrimitivesWidget::drawRectScene_() const
{
    if ( !mousePressed_ )
        return;

    const MR::Color cRectBorderColor = MR::ColorTheme::getRibbonColor( MR::ColorTheme::RibbonColorsType::Text );
    const MR::Color cRectColor = cRectBorderColor.scaledAlpha( 0.5f );

    const auto& mouseController = MR::getViewerInstance().mouseController();
    const MR::Box2i rect{
        mouseController.getDownMousePos(),
        mouseController.getMousePos(),
    };
    const ImVec2 min = MR::ImGuiMV::Window2ScreenSpaceImVec2( MR::Vector2f( rect.min ) );
    const ImVec2 max = MR::ImGuiMV::Window2ScreenSpaceImVec2( MR::Vector2f( rect.max ) );

    auto* drawList = ImGui::GetBackgroundDrawList();
    drawList->AddRectFilled( min, max, cRectColor.getUInt32() );
    drawList->AddRect( min, max, cRectBorderColor.getUInt32() );
}

void SelectPrimitivesWidget::drawBrushScene_() const
{
    constexpr MR::Color cBrushColor = MR::Color::red();

    auto* drawList = ImGui::GetBackgroundDrawList();

    if ( !screenLasso_.empty() )
    {
        MR::UI::LineAntialiasingDisabler disableLineAntialiasing( *drawList );
        drawList->AddPolyline(
            reinterpret_cast<const ImVec2*>( screenLasso_.data() ), (int)screenLasso_.size(), cBrushColor.getUInt32(),
            0, brushRadius_.getValue() * 2.f );
        for ( const auto& p : screenLasso_ )
            drawList->AddCircleFilled( p, brushRadius_.getValue(), cBrushColor.getUInt32() );
    }
    else
    {
        drawList->AddCircleFilled(
            MR::ImGuiMV::Window2ScreenSpaceImVec2(
                MR::Vector2f( MR::getViewerInstance().mouseController().getMousePos() ) ),
            brushRadius_.getValue(), cBrushColor.getUInt32() );
    }
}

void SelectPrimitivesWidget::drawPickScene_() const
{
    // TODO: highlight underlying triangle/point?
    // TODO: show info about the underlying triangle/point?
}

struct SelectPrimitivesDialogStyle : public BaseDialogStyle
{
    SelectPrimitivesDialogStyle()
    {
        dialogWidth_ =
            MLHelpers::getConfig<float, "technical.Plugins.SelectPrimitivesPlugin.DialogStyle.dialogWidth">();

        infoTooltipText_ =
            _t( "<b>What:</b><br><tab>Select and delete unwanted mesh parts.<br><b>How:</b><br>"
                "<tab>1. Choose a selection tool (Lasso, Brush, Pick, etc.).<br>"
                "<tab>2. Mark areas on the model.<br>"
                "<tab>3. Click <b>Delete Selection</b> to remove.<br>"
                "<tab>4. Use <b>Inverse Selection</b> to flip selection if needed.<br>"
                "<tab>5. Click <b>Fill Holes</b> to repair gaps." );
    }
};

SelectPrimitivesPlugin::SelectPrimitivesPlugin()
  : SmileBasePlugin( "Select Area", WorkflowType::None, MR::StatePluginTabs::Selection )
{
    // edit: make visible facets only for selection
    widget_.setSelectVisibleOnly( true );
    // edit
    sInstance = this;
}

SelectPrimitivesPlugin::~SelectPrimitivesPlugin()
{
    sInstance = nullptr;
}

SelectPrimitivesPlugin* SelectPrimitivesPlugin::instance()
{
    return sInstance;
}

std::string SelectPrimitivesPlugin::disableReason_() const
{
    if ( const auto checkCaseOpenedAndEditable = DataModel::checkCaseOpenedAndEditable(); !checkCaseOpenedAndEditable )
        return checkCaseOpenedAndEditable.error();
    if ( auto segmentationPlugin = SegmentationPlugin::instance();
         segmentationPlugin && segmentationPlugin->isActive() )
        return _tr( "Not available while Segmentation is active." );

    return {};
}

std::vector<std::shared_ptr<MR::ObjectMesh>> SelectPrimitivesPlugin::getVisibleObjects() const
{
    return widget_.getObjectsByVisibility();
}

void SelectPrimitivesPlugin::createDialogStyle_()
{
    style_ = std::make_unique<SelectPrimitivesDialogStyle>();

    // pass to the corresponding widget
    widget_.setDialogStyle( style_ );
}

void SelectPrimitivesPlugin::drawDialogContent_( ImGuiContext* ctx )
{
    widget_.drawWidget( ctx );
}

void SelectPrimitivesPlugin::updateSelection( const std::vector<std::shared_ptr<const MR::Object>>& objs )
{
    widget_.updateSelection( objs );
}

bool SelectPrimitivesPlugin::onSmilePluginEnable_()
{
    return widget_.enable();
}

bool SelectPrimitivesPlugin::onSmilePluginDisable_()
{
    return widget_.disable();
}

MR_REGISTER_RIBBON_ITEM( SelectPrimitivesPlugin )
