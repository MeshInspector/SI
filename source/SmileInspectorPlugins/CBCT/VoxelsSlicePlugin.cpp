#include "VoxelsSlicePlugin.h"

#include "CbctToolAccess.h"

#include "DataModelUtils/i18n.h"

#include "DataModel/DataModelUtils.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRImageSave.h"
#include "MRMesh/MRIOFormatsRegistry.h"
#include "MRMesh/MRLine3.h"
#include "MRMesh/MRMatrix3.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshBuilder.h"
#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRObjectMesh.h"
#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRSphereObject.h"
#include "MRMesh/MRZip.h"
#include "MRPch/MRFmt.h"
#include "MRViewer/ImGuiHelpers.h"
#include "MRViewer/MRFileDialog.h"
#include "MRViewer/MRGladGlfw.h"
#include "MRViewer/MRImGuiMeasurementIndicators.h"
#include "MRViewer/MRImGuiMultiViewport.h"
#include "MRViewer/MRMarkedVoxelSlice.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonButtonDrawer.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRShortcutManager.h"
#include "MRViewer/MRUIStyle.h"
#include "MRViewer/MRUnits.h"
#include "MRViewer/MRViewer.h"
#include "MRViewer/MRViewport.h"
#include "MRVoxels/MRFloatGrid.h"
#include "MRVoxels/MRObjectVoxels.h"
#include "MRVoxels/MRVoxelsSave.h"

#include "imgui_internal.h"

namespace CbctTools
{

using namespace MR;

static constexpr Color inactiveVoxelColor( 255, 0, 0, 127 );

VoxlesSlicePlugin::VoxlesSlicePlugin() :
    PluginParent( cVoxelsSliceItemName, StatePluginTabs::Voxels )
{
}

VoxlesSlicePlugin::~VoxlesSlicePlugin()
{
}

void VoxlesSlicePlugin::drawDialog( ImGuiContext* )
{
    auto windowSize = viewer->viewport().getViewportRect();
    auto menuWidth = 280.0f * UI::scale();
    auto minWidth = 100.0f * UI::scale();

    ImVec2 sliceWindowSize;
    static bool isSliceCollapsed = false;
    static ImVec2 changedSize{ 0.0f, 0.0f };
    bool axisChanged = false;

    if ( !ImGuiBeginWindow_( { .width = menuWidth } ) )
        return;

    const auto& dims = obj_->dimensions();

    const auto w = ImGui::GetContentRegionAvail().x;
    const auto p = ImGui::GetStyle().FramePadding.x;
    const auto itemWidth1 = ( w - p ) * .40f;
    const auto itemWidth2 = ( w - p ) * .60f;

    auto planeBefore = plane_;
    auto mainVoxelBackUp = selectedVoxel_[plane_];

    ImGui::SetNextItemWidth( itemWidth1 );
    UI::radioButton( _tr("Slice YZ"), ( int* ) &plane_, YZ );
    ImGui::SameLine( itemWidth1 );
    ImGui::SetNextItemWidth( itemWidth2 );
    UI::drag<NoUnit>( (s_tr("X") + "###x").c_str(), selectedVoxel_.x, 1, 0, dims.x - 1 );

    ImGui::SetNextItemWidth( itemWidth1 );
    UI::radioButton( _tr("Slice ZX"), ( int* ) &plane_, ZX );
    ImGui::SameLine( itemWidth1 );
    ImGui::SetNextItemWidth( itemWidth2 );
    UI::drag<NoUnit>( (s_tr("Y") + "###y").c_str(), selectedVoxel_.y, 1, 0, dims.y - 1 );

    ImGui::SetNextItemWidth( itemWidth1 );
    UI::radioButton( _tr("Slice XY"), ( int* ) &plane_, XY );
    ImGui::SameLine( itemWidth1 );
    ImGui::SetNextItemWidth( itemWidth2 );
    UI::drag<NoUnit>( (s_tr("Z") + "###z").c_str(), selectedVoxel_.z, 1, 0, dims.z - 1 );

    ImGui::SetNextItemWidth( itemWidth1 );
    if ( UI::checkbox( _tr("Show Inactive Voxels "), &showInactiveVoxels_ ) )
    {
        auto params = image_->getParameters();
        if ( showInactiveVoxels_ )
            params.inactiveVoxelColor = inactiveVoxelColor;
        else
            params.inactiveVoxelColor.reset();
        image_->setParameters( params );
    }
    UI::setTooltipIfHovered( _tr("Highlight inactive voxels with red color") );

    ImGui::SetNextItemWidth( itemWidth1 );
    if ( UI::checkbox( _tr("Highlight Current Voxel"), &highlightSelectedVoxel_ ) )
        selectedVoxelObject_->setVisible( highlightSelectedVoxel_ );
    UI::setTooltipIfHovered( _tr("Highlight selected voxel on the slice and in the scene") );

    if ( highlightSelectedVoxel_ )
    {
        ImGui::SetNextItemWidth( itemWidth1 );
        if ( UI::drag<NoUnit>( _tr("Marker radius"), highlightSelectedVoxelRaduis_, 0.25f, 0.25f, 10.f ) )
            updateMarkerRadius_();
        UI::setTooltipIfHovered( _tr("Radius of the 3d marker, measured in number of voxels") );
    }

    axisChanged = plane_ != planeBefore;
    if ( axisChanged )
        image_->setActivePlane( plane_ );
    if ( mainVoxelBackUp != selectedVoxel_[plane_] || axisChanged )
    {
        image_->setActiveVoxel( selectedVoxel_ );
        updatePlane_();
    }

    // the measurement lives on the slice it was picked on
    if ( distA_ && ( distPlane_ != plane_ || ( *distA_ )[plane_] != selectedVoxel_[plane_] ) )
        clearDistance_();

    auto currMinBackUp = currMin_;
    auto currMaxBackUp = currMax_;
    ImGui::SetNextItemWidth( ( w - p ) * .40f );
    UI::drag<NoUnit>( _tr("Min"), currMin_, 1e-4f, min_, currMax_ );
    ImGui::SameLine( ( w - p ) * .55f );
    ImGui::SetNextItemWidth( ( w - p ) * .40f );
    UI::drag<NoUnit>( _tr("Max"), currMax_, 1e-4f, currMin_, max_ );

    if ( currMinBackUp != currMin_ )
        image_->setMin( currMin_ );

    if ( currMaxBackUp != currMax_ )
        image_->setMax( currMax_ );

    const auto buttonWidth = ( ImGui::GetContentRegionAvail().x - p ) * 0.5f;

    if ( UI::button( _tr("Save current slice"), { buttonWidth, 0 } ) )
    {
        const auto cb = [this] ( const std::filesystem::path& path )
        {
            if ( path.empty() )
                return;
            ProgressBar::orderWithMainThreadPostProcessing( "Save current slice", [this, path]
            {
                VdbVolume volume {
                    {
                        .data = obj_->grid(),
                        .dims = obj_->getActiveBounds().max,
                        .voxelSize = obj_->voxelSize()
                    },
                    {
                        currMin_,
                        currMax_
                    }
                };
                auto res = VoxelsSave::saveSliceToImage( path, volume, plane_, selectedVoxel_[plane_], ProgressBar::callBackSetProgress );
                return [res] ()
                {
                    if ( !res.has_value() )
                        showError( res.error() );
                };
            } );
        };
        saveFileDialogAsync( cb, {
            .filters = ImageSave::getFilters(),
        } );
    }

    ImGui::SameLine( 0, p );

    if ( UI::button( _tr("Save all slices"), { buttonWidth, 0 } ) )
    {
        const auto saveToFolder = [this] ( const std::filesystem::path& path )
        {
            const VdbVolume volume {
                {
                    .data = obj_->grid(),
                    .dims = obj_->getActiveBounds().max,
                    .voxelSize = obj_->voxelSize()
                },
                {
                    currMin_,
                    currMax_
                }
            };
            return VoxelsSave::saveAllSlicesToImage( volume, {
                .path = path,
                #ifdef __EMSCRIPTEN__
                .format = "slice_{0:0{1}}.png",
                #else
                .format = "slice_{0:0{1}}.tif",
                #endif
                .slicePlane = plane_,
                .cb = ProgressBar::callBackSetProgress,
            } );
        };
#ifdef __EMSCRIPTEN__
        ProgressBar::orderWithMainThreadPostProcessing( "Save all slices", [this, saveToFolder] () -> std::function<void ()>
        {
            static const auto makeError = [] ( const std::string& error )
            {
                return [error] { showError( error ); };
            };

            static const std::filesystem::path cBaseTempDir( "/.voxels_slice_tmp" );
            std::error_code ec;
            if ( !std::filesystem::exists( cBaseTempDir, ec ) && !std::filesystem::create_directory( cBaseTempDir, ec ) )
                return makeError( "Failed to create temporary storage" );

            const auto dir = cBaseTempDir / obj_->name();
            if ( !std::filesystem::create_directory( dir, ec ) )
                return makeError( "Failed to create temporary storage" );
            MR_FINALLY {
                std::error_code ec;
                std::filesystem::remove_all( dir, ec );
            };

            auto res = saveToFolder( dir );
            if ( !res )
                return makeError( res.error() );

            auto zipPath = cBaseTempDir / obj_->name();
            zipPath.replace_extension( ".zip" );
            res = compressZip( zipPath, dir, CompressZipSettings() );
            if ( !res )
                return makeError( res.error() );

            return [this, zipPath]
            {
                const auto cb = [zipPath] ( const std::filesystem::path& path )
                {
                    std::error_code ec;
                    std::filesystem::rename( zipPath, path, ec );
                };
                saveFileDialogAsync( cb, {
                    .fileName = fmt::format( "{}.zip", obj_->name() ),
                    .filters = {
                        { "ZIP files (.zip)", "*.zip" },
                    },
                } );
            };
        } );
#else
        if ( const auto path = openFolderDialog(); !path.empty() )
            ProgressBar::orderWithMainThreadPostProcessing( "Save all slices", [path, saveToFolder]
            {
                auto res = saveToFolder( path );
                return [res] ()
                {
                    if ( !res.has_value() )
                        showError( res.error() );
                };
            } );
#endif
    }

    if ( UI::button( _tr("Clear Distance"), bool( distA_ ), { buttonWidth, 0 } ) )
        clearDistance_();
    UI::transparentTextWrapped( "%s", fmt::format( f_tr("{}+LMB on the slice: measure distance"), ShortcutManager::getModifierString( getGlfwModPrimaryCtrl() ) ).c_str() );

    ImGui::EndCustomStatePlugin();

    const auto& voxSize = obj_->voxelSize();
    auto imageSizeX = image_->getImageWidth() * voxSize[( plane_ + 1 ) % 3];
    auto imageSizeY = image_->getImageHeight() * voxSize[( plane_ + 2 ) % 3];

    ImGui::SetNextWindowPos( ImVec2( width( windowSize ) - menuWidth, 150 * UI::scale() ), ImGuiCond_FirstUseEver );
    sliceWindowSize = ImVec2( menuWidth, menuWidth );
    if ( imageSizeX > imageSizeY )
        sliceWindowSize.y = std::round( sliceWindowSize.x * imageSizeY / imageSizeX );
    else
        sliceWindowSize.x = std::round( sliceWindowSize.y * imageSizeX / imageSizeY );

    if ( sliceWindowSize.x < minWidth )
    {
        sliceWindowSize.x *= minWidth / sliceWindowSize.x;
        sliceWindowSize.y *= minWidth / sliceWindowSize.x;
    }

    if ( axisChanged || ( changedSize.x == 0.0f && changedSize.y == 0.0f ) )
    {
        changedSize = { imageSizeX * pixelScale_, imageSizeY * pixelScale_ };
    }

    ImGui::SetNextWindowSizeConstraints( sliceWindowSize, ImVec2( sliceWindowSize.x * 50.0f, sliceWindowSize.y * 50.0f ), &resizeCallback_, ( void* ) this );

    ImVec2 position = ImGuiMV::Window2ScreenSpaceImVec2( ImGui::GetDownPosition( sliceWindowSize.x ) );
    if ( !ImGui::BeginCustomStatePlugin( "Slice", &dialogIsOpen_,
                                         {
                                              .collapsed = &isSliceCollapsed,
                                              .width = sliceWindowSize.x,
                                              .height = sliceWindowSize.y,
                                              .position = &position,
                                              .pivot = ImVec2{ 0.0f, 1.0f },
                                              .flags = ImGuiWindowFlags_None,
                                              .changedSize = &changedSize } ) )
                                              return;

    pixelScale_ = changedSize.x / imageSizeX;

    ImVec2 availableSize = ImGui::GetContentRegionAvail();
    const float borderSize = ImGui::GetStyle().WindowBorderSize * UI::scale();
    availableSize.y -= 2 * borderSize;

    auto pos = ImGui::GetCursorScreenPos();
    ImGui::Image( *image_, availableSize );

    if ( highlightSelectedVoxel_ )
    {
        if ( const auto center = voxelToScreen_( selectedVoxel_, pos, availableSize ) )
            ImGui::GetWindowDrawList()->AddCircle( *center, 5.f, ImGui::GetColorU32( { 1.f, 0, 0, 1.f } ) );
    }

    if ( distA_ )
    {
        // screen positions are recomputed every frame, so the measurement follows the window on resize
        ImGuiMeasurementIndicators::Params params;
        params.list = ImGui::GetWindowDrawList();
        const auto a = voxelToScreen_( *distA_, pos, availableSize );
        const auto b = distB_ ? voxelToScreen_( *distB_, pos, availableSize ) : std::nullopt;
        if ( a )
            ImGuiMeasurementIndicators::point( ImGuiMeasurementIndicators::Element::both, params, *a );
        if ( b )
            ImGuiMeasurementIndicators::point( ImGuiMeasurementIndicators::Element::both, params, *b );
        if ( a && b && *distA_ != *distB_ )
        {
            // between voxel centers in world space
            const auto toWorld = [this] ( const Vector3i& voxel )
            {
                return obj_->worldXf()( mult( Vector3f( voxel ) + Vector3f::diagonal( 0.5f ), obj_->voxelSize() ) );
            };
            const float dist = ( toWorld( *distB_ ) - toWorld( *distA_ ) ).length();
            ImGuiMeasurementIndicators::distance( ImGuiMeasurementIndicators::Element::both, params, *a, *b, valueToString<LengthUnit>( dist ) );
        }
    }

    if ( ImGui::IsItemHovered() )
    {
        const auto coord = pixelToVoxel_( ImGui::GetImagePointerCoord( *image_, availableSize, pos ) );
        ImGui::BeginTooltip();

        ImGui::Text( "x: %d, y: %d, z: %d", coord[0], coord[1], coord[2] );
        ImGui::Text( "%s: %.3f", _tr("Density"), getValue( obj_->grid(), coord ) );

        const auto& io = ImGui::GetIO();

        if ( io.MouseClicked[0]/*LMB*/ )
        {
            if ( ImGui::IsKeyDown( UI::getImGuiModPrimaryCtrl() ) )
            {
                pickDistancePoint_( coord );
            }
            else if ( io.KeyMods == ImGuiMod_None )
            {
                selectedVoxel_ = coord;
                image_->setActiveVoxel( selectedVoxel_ );
                updatePlane_();
            }
        }
        ImGui::EndTooltip();
    }
    ImGui::EndCustomStatePlugin();

}

bool VoxlesSlicePlugin::onMouseDown_( Viewer::MouseButton button, int modifiers )
{
    if ( button != MouseButton::Left || modifiers != 0 )
        return false;

    if ( !obj_->meshPtr() )
        return false;

    planeObject_->setPickable( false );
    const auto [obj, res] = viewer->viewport().pickRenderObject();
    planeObject_->setPickable( true );
    if ( !obj || obj != obj_ )
        return false;

    selectedVoxel_ = obj_->getCoordinateByVoxelId( obj_->getVoxelIdByPoint( res.point ) );

    image_->setActiveVoxel( selectedVoxel_ );
    updatePlane_();

    return true;
}

std::string VoxlesSlicePlugin::isAvailable( const std::vector<std::shared_ptr<const Object>>& ) const
{
    return unavailableReason();
}

bool VoxlesSlicePlugin::onEnable_()
{
    // tool takes selected volume: select it for the time of enabling
    DataModel::ResetSelectedObjectsGuard selectionGuard;
    selectFirstVolume();

    auto selected = getAllObjectsInTree<ObjectVoxels>( &SceneRoot::get(), ObjectSelectivityType::Selected );
    if ( selected.size() != 1 )
        return false;
    auto objectVoxels = selected[0];
    if ( !objectVoxels )
        return false;
    if ( !objectVoxels->grid() )
    {
        objectVoxels = nullptr;
        return false;
    }

    obj_ = objectVoxels;
    selectedVoxel_ = Vector3i::diagonal( 0 );
    plane_ = XY;
    clearDistance_();

    min_ = obj_->histogram().getMin();
    max_ = obj_->histogram().getMax();
    currMin_ = min_;
    currMax_ = max_;

    selectedVoxelObject_ = std::make_shared<SphereObject>();
    selectedVoxelObject_->setName( "Current Voxel" );
    selectedVoxelObject_->setAncillary( true );
    selectedVoxelObject_->setFrontColor( Color( 255, 0, 0 ), false );
    selectedVoxelObject_->setGlobalAlpha( 255 );
    selectedVoxelObject_->setMainFeatureAlpha( 1.f );
    selectedVoxelObject_->setVisualizeProperty( false, DimensionsVisualizePropertyType::diameter, ViewportMask::all() );
    selectedVoxelObject_->setDecorationsColor( Color::transparent(), false );
    updateMarkerRadius_();
    selectedVoxelObject_->setVisible( highlightSelectedVoxel_ );
    obj_->addChild( selectedVoxelObject_ );

    Mesh mesh;
    mesh.points.reserve( 4 );
    mesh.points.push_back( { -0.5f,-0.5f,0.f } );
    mesh.points.push_back( { -0.5f,0.5f,0.f } );
    mesh.points.push_back( { 0.5f,0.5f,0.f } );
    mesh.points.push_back( { 0.5f,-0.5f,0.f } );
    mesh.topology = MeshBuilder::fromTriangles( Triangulation{ {VertId( 0 ),VertId( 1 ),VertId( 2 ) },{VertId( 2 ),VertId( 3 ),VertId( 0 ) } } );
    planeObject_ = std::make_shared<ObjectMesh>();
    planeObject_->setMesh( std::make_shared<Mesh>( std::move( mesh ) ) );
    planeObject_->setAncillary( true );
    planeObject_->setFlatShading( true );
    planeObject_->setFrontColor( Color( 127, 127, 127, 127 ), false );
    planeObject_->setBackColor( Color( 127, 127, 127, 127 ) );
    obj_->addChild( planeObject_ );

    updatePlane_();

    image_ = std::make_unique<MarkedVoxelSlice>( *obj_ );
    auto params = image_->getParameters();
    params.activePlane = plane_;
    params.activeVoxel = selectedVoxel_;
    params.min = currMin_;
    params.max = currMax_;
    if ( showInactiveVoxels_ )
        params.inactiveVoxelColor = inactiveVoxelColor;
    image_->setParameters( params );

    return true;
}

bool VoxlesSlicePlugin::onDisable_()
{
    if ( planeObject_ )
        planeObject_->detachFromParent();
    planeObject_.reset();

    if ( selectedVoxelObject_ )
        selectedVoxelObject_->detachFromParent();
    selectedVoxelObject_.reset();

    image_.reset();
    obj_ = nullptr;

    return true;
}

Vector3i sGetCoord( float voxelSize, const Vector3f& wordCoord )
{
    Vector3i res;
    res.x = int( wordCoord.x / voxelSize );
    res.y = int( wordCoord.y / voxelSize );
    res.z = int( wordCoord.z / voxelSize );
    return res;
}

void VoxlesSlicePlugin::updatePlane_()
{
    if ( !planeObject_ )
        return;

    Vector3f mainAxis;
    mainAxis[plane_] = 1.0f;

    const auto& voxelSize = obj_->voxelSize();
    const auto& dims = obj_->dimensions();

    Vector3f scaleVec = mult( Vector3f( dims ) + Vector3f::diagonal( 10.0f ), voxelSize );
    int xAxisInd = plane_ == SlicePlane::XY ? 0 : ( ( plane_ + 2 ) % 3 );
    int yAxisInd = plane_ == SlicePlane::XY ? 1 : ( ( plane_ + 1 ) % 3 );
    auto scale = AffineXf3f::linear( Matrix3f::scale( scaleVec[xAxisInd], scaleVec[yAxisInd], scaleVec[plane_] ) );

    auto rot = AffineXf3f::linear( Matrix3f::rotation( Vector3f::plusZ(), mainAxis ) );

    Vector3f center;
    center[( plane_ + 1 ) % 3] = float( dims[( plane_ + 1 ) % 3] / 2 );
    center[( plane_ + 2 ) % 3] = float( dims[( plane_ + 2 ) % 3] / 2 );
    center[plane_] = float( selectedVoxel_[plane_] );

    center = mult( center, voxelSize ) + voxelSize * 0.5f;

    auto move = AffineXf3f::translation( center );

    planeObject_->setXf( move * rot * scale );

    // the marker is in the center of the voxel, as the plane is
    selectedVoxelObject_->setCenter( mult( Vector3f( selectedVoxel_ ) + Vector3f::diagonal( 0.5f ), obj_->voxelSize() ) );
}

void VoxlesSlicePlugin::updateMarkerRadius_()
{
    const auto& voxelSize = obj_->voxelSize();
    selectedVoxelObject_->setRadius( highlightSelectedVoxelRaduis_ * std::min( { voxelSize.x, voxelSize.y, voxelSize.z } ) );
}

void VoxlesSlicePlugin::resizeCallback_( ImGuiSizeCallbackData* data )
{
    auto plugin = ( VoxlesSlicePlugin* ) data->UserData;
    if ( !plugin || !plugin->isActive() )
        return;

    if ( data->DesiredSize.x == data->CurrentSize.x && data->DesiredSize.y == data->CurrentSize.y )
        return;

    const auto& voxSize = plugin->obj_->voxelSize();
    auto imageSizeX = plugin->image_->getImageWidth() * voxSize[( plugin->plane_ + 1 ) % 3];
    auto imageSizeY = plugin->image_->getImageHeight() * voxSize[( plugin->plane_ + 2 ) % 3];

    auto diffX = data->DesiredSize.x - data->CurrentSize.x;
    auto diffY = data->DesiredSize.y - data->CurrentSize.y;

    auto cursorType = ImGui::GetCurrentContext()->MouseCursor;
    if ( cursorType == ImGuiMouseCursor_ResizeEW || cursorType == ImGuiMouseCursor_ResizeNS )
    {
        diffX = std::abs( diffX );
        diffY = std::abs( diffY );
    }

    if ( diffY < diffX )
        data->DesiredSize.y = std::round( data->DesiredSize.x * imageSizeY / imageSizeX );
    else
        data->DesiredSize.x = std::round( data->DesiredSize.y * imageSizeX / imageSizeY );
}

Vector3i VoxlesSlicePlugin::pixelToVoxel_( const Vector2i& pixel ) const
{
    const auto planeX = ( plane_ + 1 ) % 3;
    const auto planeY = ( plane_ + 2 ) % 3;
    const auto& activeMin = image_->getActiveBox().min;
    // GetImagePointerCoord returns width/height on the right/top edge of the image
    Vector3i res;
    res[plane_] = selectedVoxel_[plane_];
    res[planeX] = activeMin[planeX] + std::max( 0, std::min( pixel.x, image_->getImageWidth() - 1 ) );
    res[planeY] = activeMin[planeY] + std::max( 0, std::min( pixel.y, image_->getImageHeight() - 1 ) );
    return res;
}

std::optional<ImVec2> VoxlesSlicePlugin::voxelToScreen_( const Vector3i& voxel, const ImVec2& imagePos, const ImVec2& imageSize ) const
{
    const auto planeX = ( plane_ + 1 ) % 3;
    const auto planeY = ( plane_ + 2 ) % 3;
    const auto& activeMin = image_->getActiveBox().min;
    const int width = image_->getImageWidth();
    const int height = image_->getImageHeight();
    const int px = voxel[planeX] - activeMin[planeX];
    const int py = voxel[planeY] - activeMin[planeY];
    if ( px < 0 || px >= width || py < 0 || py >= height )
        return std::nullopt;
    // pixel center; the image is drawn bottom-up
    return ImVec2(
        imagePos.x + imageSize.x * ( float( px ) + 0.5f ) / float( width ),
        imagePos.y + imageSize.y - imageSize.y * ( float( py ) + 0.5f ) / float( height ) );
}

void VoxlesSlicePlugin::pickDistancePoint_( const Vector3i& voxel )
{
    if ( distA_ && !distB_ )
    {
        distB_ = voxel;
        return;
    }
    // first pick, or the start of a new measurement
    distA_ = voxel;
    distB_.reset();
    distPlane_ = plane_;
}

void VoxlesSlicePlugin::clearDistance_()
{
    distA_.reset();
    distB_.reset();
}

MR_REGISTER_RIBBON_ITEM( VoxlesSlicePlugin )

}
