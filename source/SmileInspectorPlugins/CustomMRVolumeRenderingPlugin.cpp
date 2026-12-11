#include "CustomMRVolumeRenderingPlugin.h"

#include "CBCTDataLoader.h"

#include "SmileInspectorCommonPlugins/SIUIElements.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "DataModel/SkullVoxels.h"

#include "MRMesh/MR2to3.h"
#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRBox.h"
#include "MRMesh/MRChangeMeshAction.h"
#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRUnitInfo.h"
#include "MRPch/MRFmt.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRColorTheme.h"
#include "MRViewer/MRImGuiImage.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRVoxels/MRChangeVoxelsAction.h"
#include "MRVoxels/MRVDBFloatGrid.h"

namespace
{
CustomMRVolumeRenderingPlugin* sInstance{ nullptr };
}

// History Helper
class ChangeActiveVoxelsAction : public MR::HistoryAction
{
public:
    ChangeActiveVoxelsAction( std::shared_ptr<MR::ObjectVoxels>& obj ) : obj_{ obj }
    {
        if ( obj_ )
            activeVoxels_ = obj_->getVolumeRenderActiveVoxels();
    };
    virtual std::string name() const override { return "Change Active Voxels"; }
    virtual void action( Type ) override
    {
        if ( !obj_ )
            return;
        MR::VoxelBitSet activeVoxels = obj_->getVolumeRenderActiveVoxels();
        obj_->setVolumeRenderActiveVoxels( activeVoxels_ );
        activeVoxels_ = std::move( activeVoxels );
    }
    [[nodiscard]] virtual size_t heapBytes() const override
    {
        return 0; // this undo action will be deleted in plugin disable
    }
private:
    std::shared_ptr<MR::ObjectVoxels> obj_;
    MR::VoxelBitSet activeVoxels_;
};

///////////////////////////////////////////////////////////////////

struct CustomMRVolumeRenderingStyle : BaseDialogStyle
{
    CustomMRVolumeRenderingStyle()
    {
        dialogWidth_ =
            MLHelpers::getConfig<float, "technical.Plugins.CustomMRVolumeRenderingPlugin.DialogStyle.dialogWidth">();
    }
};

const std::vector<ImVec2>& vectorVec2fToImVec2( const std::vector<MR::Vector2f>& vec )
{
    assert( sizeof( MR::Vector2f ) == sizeof( ImVec2 ) );
    return reinterpret_cast<const std::vector<ImVec2>&>( vec );
}

CustomMRVolumeRenderingPlugin::CustomMRVolumeRenderingPlugin() : PluginParent( "Volume Render" )
{
    sInstance = this;
}

CustomMRVolumeRenderingPlugin::~CustomMRVolumeRenderingPlugin()
{
    sInstance = nullptr;
}

CustomMRVolumeRenderingPlugin* CustomMRVolumeRenderingPlugin::instance()
{
    return sInstance;
}

std::string CustomMRVolumeRenderingPlugin::disableReason_() const
{
    if ( const auto checkCaseOpenedAndEditable = DataModel::checkCaseOpenedAndEditable(); !checkCaseOpenedAndEditable )
        return checkCaseOpenedAndEditable.error();

    if ( const auto checkCBCTScanExists = CBCTDataLoader::checkCBCTScanAvailable( DataModel::getActiveJawPair() );
         !checkCBCTScanExists )
        return checkCBCTScanExists.error();

    return "";
    // edit ended
}

void CustomMRVolumeRenderingPlugin::createDialogStyle_()
{
    style_ = std::make_unique<CustomMRVolumeRenderingStyle>();
}

void CustomMRVolumeRenderingPlugin::drawDialogContent_( ImGuiContext* )
{
    const float menuScaling = MR::UI::scale();

    const auto backupParams = params_;
    ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x );
    bool minChanged =
        MR::UI::slider<MR::RatioUnit>( "##Min", minMax_.x, 0.0f, 100.0f, { .sourceUnit = MR::RatioUnit::percents } );
    bool needFixupMin = ImGui::IsItemDeactivatedAfterEdit();
    MR::UI::setTooltipIfHovered(
        _tr( "Voxels with value lower than minimum are transparent.\n(CTRL+LMB to set set value by keyboard)" ) );
    ImGui::SetNextItemWidth( ImGui::GetContentRegionAvail().x );
    bool maxChanged =
        MR::UI::slider<MR::RatioUnit>( "##Max", minMax_.y, 0.0f, 100.0f, { .sourceUnit = MR::RatioUnit::percents } );
    bool needFixupMax = ImGui::IsItemDeactivatedAfterEdit();
    MR::UI::setTooltipIfHovered(
        _tr( "Voxels with value higher than maximum are transparent.\n(CTRL+LMB to set set value by keyboard)" ) );
    if ( needFixupMin && minMax_.y < minMax_.x )
        minMax_.y = minMax_.x;
    if ( needFixupMax && minMax_.x > minMax_.y )
        minMax_.x = minMax_.y;
    minMax_.x = std::clamp( minMax_.x, 0.0f, 100.0f );
    minMax_.y = std::clamp( minMax_.y, 0.0f, 100.0f );
    const auto& volume = obj_->vdbVolume();
    auto size = ( volume.max - volume.min ) * 1e-2f;
    if ( minChanged || maxChanged )
    {
        params_.min = minMax_.x * size + volume.min;
        params_.max = minMax_.y * size + volume.min;
    }

    auto plotPos = ImGui::GetCursorScreenPos();
    auto plotSize = ImVec2( style_->dialogWidth() - ImGui::GetStyle().WindowPadding.x * 2.0f, 200.0f * menuScaling );
    const auto& hist = obj_->histogram();
    ImGui::PlotLines(
        "##hist", getter_, (void*)&hist, int( hist.getBins().size() ), 0, nullptr, FLT_MAX, FLT_MAX, plotSize );

    auto drawList = ImGui::GetWindowDrawList();

    float alpha = float( params_.alphaLimit ) / 255.0f * 100.0f;
    if ( MR::UI::slider<MR::RatioUnit>(
             _tr( "Opacity limit" ), alpha, 0.0f, 100.0f, { .sourceUnit = MR::RatioUnit::percents } ) )
    {
        alpha = std::clamp( alpha, 0.0f, 100.0f );
        params_.alphaLimit = uint8_t( alpha * 1e-2f * 255 );
    }
    MR::UI::setTooltipIfHovered( _tr( "Opacity limit of voxels in range.\n(CTRL+LMB to set set value by keyboard)" ) );

    ImGui::PushStyleVar(
        ImGuiStyleVar_ItemInnerSpacing,
        { MR::cDefaultItemSpacing * menuScaling, MR::cDefaultItemSpacing * menuScaling } );

    const std::vector<std::string> clutOptions = { _tr( "Gray shades" ), _tr( "Rainbow" ), _tr( "One color" ) };
    ImGui::SetNextItemWidth( 160.0f * menuScaling );
    SI::UI::combo( _tr( "Color look up table" ), (int*)&params_.lutType, clutOptions );

    if ( params_.lutType == MR::ObjectVoxels::VolumeRenderingParams::LutType::OneColor )
    {
        MR::UI::colorEdit4(
            _tr( "Color" ), params_.oneColor,
            ImGuiColorEditFlags_PickerHueWheel | ImGuiColorEditFlags_NoAlpha | ImGuiColorEditFlags_NoInputs );
    }

    const std::vector<std::string> alphaOptions = {
        _tr( "Constant" ),
        _tr( "Linear increasing" ),
        _tr( "Linear decreasing" ),
    };
    ImGui::SetNextItemWidth( 160.0f * menuScaling );
    SI::UI::combo( _tr( "Opacity mode" ), (int*)&params_.alphaType, alphaOptions );

    if ( SI::UI::collapsingHeader(
             ( s_tr( "Advanced" ) + "##CustomMRVolumeRenderingPlugin" ).c_str(), ImGuiTreeNodeFlags_None ) )
    {
        const std::vector<std::string> filterOptions = { _tr( "Linear" ), _tr( "Discrete" ) };
        ImGui::SetNextItemWidth( 160.0f * menuScaling );
        int filterType = int( params_.volumeFilterType );
        SI::UI::combo( _tr( "Filter type" ), &filterType, filterOptions );
        params_.volumeFilterType = MR::FilterType( filterType );

        const std::vector<std::string> shadingOptions = {
            _tr( "None" ), _tr( "Value Gradient" ), _tr( "Alpha Gradient" ) };
        ImGui::SetNextItemWidth( 160.0f * menuScaling );
        SI::UI::combo( _tr( "Shading type" ), (int*)&params_.shadingType, shadingOptions );

        ImGui::SetNextItemWidth( 160.0f * menuScaling );
        auto voxelSize = obj_->voxelSize();
        auto minSize = std::min( { voxelSize.x, voxelSize.y, voxelSize.z } );
        float step = std::max( minSize, params_.samplingStep );
        MR::UI::drag<MR::LengthUnit>( _tr( "Sampling Step" ), step, minSize * 1e-2f, minSize, 1000 * minSize );
        params_.samplingStep = step <= minSize ? -1.0f : step;
    }

    if ( params_ != backupParams )
        obj_->setVolumeRenderingParams( params_ );
    auto minLineP1 = plotPos;
    minLineP1.x = ( 1.0f - minMax_.x * 1e-2f ) * ( plotPos.x + ImGui::GetStyle().FrameBorderSize ) +
        ( minMax_.x * 1e-2f ) * ( plotPos.x + plotSize.x - ImGui::GetStyle().FrameBorderSize );
    float yAddition = ( ImGui::GetStyle().FrameBorderSize + ImGui::GetStyle().FrameRounding );
    minLineP1.y += yAddition;
    auto minLineP2 = minLineP1;
    minLineP2.y = minLineP2.y + plotSize.y - 2.0f * ( yAddition );

    auto maxLineP1 = plotPos;
    maxLineP1.x = ( 1.0f - minMax_.y * 1e-2f ) * ( plotPos.x + ImGui::GetStyle().FrameBorderSize ) +
        ( minMax_.y * 1e-2f ) * ( plotPos.x + plotSize.x - ImGui::GetStyle().FrameBorderSize );
    maxLineP1.y += yAddition;
    auto maxLineP2 = maxLineP1;
    maxLineP2.y = maxLineP2.y + plotSize.y - 2.0f * ( yAddition );

    auto isoRatio = ( obj_->getIsoValue() - volume.min ) / size;
    auto isoLineP1 = plotPos;
    isoLineP1.x = ( 1.0f - isoRatio * 1e-2f ) * ( plotPos.x + ImGui::GetStyle().FrameBorderSize ) +
        ( isoRatio * 1e-2f ) * ( plotPos.x + plotSize.x - ImGui::GetStyle().FrameBorderSize );
    isoLineP1.y += yAddition;
    auto isoLineP2 = isoLineP1;
    isoLineP2.y = isoLineP2.y + plotSize.y - 2.0f * ( yAddition );

    auto alphaLineP1 = minLineP1;
    auto alphaLineP2 = maxLineP1;
    auto alphaRatio = alpha * 0.9e-2f + 0.1f;
    if ( params_.alphaType == MR::ObjectVoxels::VolumeRenderingParams::AlphaType::Constant )
    {
        alphaLineP1.y = ( 1.0f - alphaRatio ) * minLineP2.y + alphaRatio * minLineP1.y;
        alphaLineP2.y = alphaLineP1.y;
    }
    else if ( params_.alphaType == MR::ObjectVoxels::VolumeRenderingParams::AlphaType::LinearIncreasing )
    {
        alphaLineP1.y = 0.9f * minLineP2.y + 0.1f * minLineP1.y;
        alphaLineP2.y = ( 1.0f - alphaRatio ) * minLineP2.y + alphaRatio * minLineP1.y;
    }
    else
    {
        alphaLineP1.y = ( 1.0f - alphaRatio ) * minLineP2.y + alphaRatio * minLineP1.y;
        alphaLineP2.y = 0.9f * minLineP2.y + 0.1f * minLineP1.y;
    }

    // draw palette
    if ( params_.lutType == MR::ObjectVoxels::VolumeRenderingParams::LutType::OneColor )
    {
        auto color = params_.oneColor;
        color.a = 127;
        drawList->AddQuadFilled( minLineP2, maxLineP2, alphaLineP2, alphaLineP1, color.getUInt32() );
    }
    else
    {
        drawList->AddImageQuad( getTexture_(), minLineP2, maxLineP2, alphaLineP2, alphaLineP1 );
    }

    // draw lines
    drawList->AddLine(
        alphaLineP1, alphaLineP2, ImGui::ColorConvertFloat4ToU32( ImGui::GetStyleColorVec4( ImGuiCol_Text ) ),
        menuScaling );
    drawList->AddLine(
        minLineP1, minLineP2, ImGui::ColorConvertFloat4ToU32( ImGui::GetStyleColorVec4( ImGuiCol_Text ) ),
        2.0f * menuScaling );
    drawList->AddLine(
        maxLineP1, maxLineP2, ImGui::ColorConvertFloat4ToU32( ImGui::GetStyleColorVec4( ImGuiCol_Text ) ),
        2.0f * menuScaling );
    drawList->AddLine(
        isoLineP1, isoLineP2, ImGui::ColorConvertFloat4ToU32( ImGui::GetStyleColorVec4( ImGuiCol_PlotHistogram ) ),
        menuScaling );

    bool clipIsOpened = false;
    const std::vector<std::string> changeVisualizeOptions = {
        _tr( "None" ), _tr( "Clip Plane" ), _tr( "Active Voxels" ) };
    ImGui::SetNextItemWidth( 160.0f * menuScaling );
    const auto voxelsCutMode = voxelsCutMode_;
    if ( SI::UI::combo( _tr( "Voxels Cut Mode" ), (int*)&voxelsCutMode_, changeVisualizeOptions ) &&
         ( voxelsCutMode_ != voxelsCutMode ) )
    {
        if ( voxelsCutMode_ != VoxelsCutMode::ClipPlane )
        {
            obj_->setVisualizePropertyMask( MR::VisualizeMaskType::ClippedByPlane, MR::ViewportMask() );
            isoPreview_->setVisualizePropertyMask( MR::VisualizeMaskType::ClippedByPlane, MR::ViewportMask() );
            if ( planeWidget_.getPlaneObject() )
                planeWidget_.getPlaneObject()->setVisibilityMask( MR::ViewportMask() );
            connectWidget_( false );
            setMode_( ViewMode::Volume );
        }
        else
        {
            if ( planeWidget_.getPlaneObject() )
                planeWidget_.getPlaneObject()->setVisibilityMask( MR::ViewportMask::all() );
        }
    }

    if ( voxelsCutMode_ == VoxelsCutMode::ClipPlane )
    {
        connectWidget_( true );
        clipIsOpened = true;
        ImGui::Plane( planeWidget_ );
        if ( planeWidget_.getPlaneObject() )
        {
            ImGui::PushStyleVar(
                ImGuiStyleVar_FramePadding, { ImGui::GetStyle().FramePadding.x, MR::cCheckboxPadding * menuScaling } );
            SI::UI::checkbox( _tr( "Clip volume" ), &clipObjects_ );
            ImGui::PopStyleVar();
        }
        ImGui::Separator();
        if ( canPickIso_() )
        {
            MR::UI::transparentTextWrapped(
                _tr( "Hold mouse over section plane to see voxel value in the section point." ) );
            MR::UI::transparentTextWrapped( _tr( "CTRL+LMB on section plane to pick volume ISO value." ) );
            pickAndDrawIsoValue_( false );
        }
        if ( planeWidget_.getPlaneObject() )
        {
            if ( clipObjects_ )
            {
                obj_->setVisualizePropertyMask( MR::VisualizeMaskType::ClippedByPlane, MR::ViewportMask::all() );
                isoPreview_->setVisualizePropertyMask( MR::VisualizeMaskType::ClippedByPlane, MR::ViewportMask::all() );
            }
            else
            {
                obj_->setVisualizePropertyMask( MR::VisualizeMaskType::ClippedByPlane, MR::ViewportMask() );
                isoPreview_->setVisualizePropertyMask( MR::VisualizeMaskType::ClippedByPlane, MR::ViewportMask() );
            }
        }
        ViewMode mode = mode_;
        SI::UI::radioButton( _tr( "Volume" ), (int*)&mode, int( ViewMode::Volume ) );
        ImGui::SameLine( style_->dialogWidth() * 0.5f - ImGui::GetStyle().WindowPadding.x );
        SI::UI::radioButton( _tr( "Iso" ), (int*)&mode, int( ViewMode::Iso ) );
        setMode_( mode );
    }
    else if ( voxelsCutMode_ == VoxelsCutMode::ActiveVoxels )
    {
        ImGui::TextWrapped( "%s", _tr( "Press and hold LMB to make screen lasso to select active voxels." ) );
        ImGui::TextWrapped(
            "%s",
            _tr( "Hold:\n"
                 "NONE - select from previous\n"
                 "CTRL - add to previous\n"
                 "SHIFT - unselect in previous" ) );
        if ( MR::UI::button( _tr( "Reset Active Voxels" ), { -1, 0 } ) )
            obj_->setVolumeRenderActiveVoxels( {} );
    }

    prevHeaderState_ = clipIsOpened;

    ImGui::PopStyleVar();
}

bool CustomMRVolumeRenderingPlugin::blocking() const
{
    return false;
}

void CustomMRVolumeRenderingPlugin::setDoAutoSelectOnStart( bool doAutoSelectOnStart )
{
    doAutoSelectOnStart_ = doAutoSelectOnStart;
}

void CustomMRVolumeRenderingPlugin::setMode_( ViewMode mode )
{
    if ( mode_ == ViewMode::Iso && obj_->isVisible() )
    {
        mode = ViewMode::Volume;
    }
    if ( mode == mode_ )
        return;
    mode_ = mode;
    if ( mode_ == ViewMode::Volume )
    {
        isoPreview_->setVisibilityMask( MR::ViewportMask() );
        obj_->setVisibilityMask( MR::ViewportMask::all() );
    }
    else
    {
        isoPreview_->setVisibilityMask( MR::ViewportMask::all() );
        obj_->setVisibilityMask( MR::ViewportMask() );
    }
}

ImTextureID CustomMRVolumeRenderingPlugin::getTexture_()
{
    MR::ImGuiImage* texture{ nullptr };
    bool needUpdate = false;
    if ( params_.lutType == MR::ObjectVoxels::VolumeRenderingParams::LutType::Rainbow )
    {
        if ( !rainbowTexture_ )
        {
            rainbowTexture_ = std::make_unique<MR::ImGuiImage>();
            needUpdate = true;
        }
        texture = rainbowTexture_.get();
    }
    else
    {
        if ( !grayShadesTexture_ )
        {
            grayShadesTexture_ = std::make_unique<MR::ImGuiImage>();
            needUpdate = true;
        }
        texture = grayShadesTexture_.get();
    }
    if ( needUpdate )
    {
        MR::MeshTexture data;
        data.filter = MR::FilterType::Linear;
        data.wrap = MR::WrapType::Clamp;
        if ( params_.lutType == MR::ObjectVoxels::VolumeRenderingParams::LutType::Rainbow )
        {
            data.pixels = { MR::Color::red(),  MR::Color( 255, 127, 0 ), MR::Color::yellow(),     MR::Color::green(),
                            MR::Color::blue(), MR::Color( 75, 0, 130 ),  MR::Color( 148, 0, 211 ) };
        }
        else
        {
            data.pixels = { MR::Color::black(), MR::Color::white() };
        }
        data.resolution = MR::Vector2i( int( data.pixels.size() ), 1 );
        for ( auto& p : data.pixels )
            p.a = 127;
        texture->update( data );
    }
    return texture->getImTextureId();
}

void CustomMRVolumeRenderingPlugin::updateBox_()
{
    planeWidget_.updateBox( transformed(
        MR::Box3f( MR::Vector3f(), mult( MR::Vector3f( obj_->vdbVolume().dims ), obj_->vdbVolume().voxelSize ) ),
        obj_->worldXf() ) );
}

void CustomMRVolumeRenderingPlugin::connectWidget_( bool on )
{
    if ( isWidgetConnected_ == on )
        return;
    isWidgetConnected_ = on;
    if ( on )
        planeWidget_.connect( &MR::getViewerInstance(), 10, boost::signals2::at_front );
    else
        planeWidget_.disconnect();
}

bool CustomMRVolumeRenderingPlugin::canPickIso_() const
{
    return planeWidget_.getPlaneObject() &&
        planeWidget_.getPlaneObject()->isVisible( MR::getViewerInstance().getPresentViewports() );
}

void CustomMRVolumeRenderingPlugin::pickAndDrawIsoValue_( bool changeIso )
{
    auto& v = MR::getViewerInstance();
    auto mousePos = v.mouseController().getMousePos();
    auto vpId = v.getHoveredViewportId();
    auto& vp = v.viewport( vpId );
    if ( targetCross_ )
        targetCross_->setVisibilityMask( MR::ViewportMask() );

    auto [obj, pick] = vp.pickRenderObject(
        std::array{ static_cast<MR::VisualObject*>( planeWidget_.getPlaneObject().get() ) },
        { .point = MR::to2dim( v.screenToViewport( to3dim( MR::Vector2f( mousePos ) ), vpId ) ) } );
    if ( obj != planeWidget_.getPlaneObject() )
        return;

    auto point = obj_->worldXf().inverse()( obj->worldXf()( pick.point ) );
    MR::Box3f box{ MR::Vector3f(), mult( MR::Vector3f( obj_->vdbVolume().dims ), obj_->vdbVolume().voxelSize ) };
    if ( !box.contains( point ) )
        return;

    if ( !targetCross_ )
    {
        targetCross_ = std::make_shared<MR::ObjectLines>();
        planeWidget_.getPlaneObject()->addChild( targetCross_ );
        targetCross_->setAncillary( true );
        std::shared_ptr<MR::Polyline3> polyline = std::make_shared<MR::Polyline3>();
        MR::Vector3f verts[2];

        polyline->addFromPoints( verts, 2, false );
        polyline->addFromPoints( verts, 2, false );
        targetCross_->setPolyline( polyline );
    }

    if ( targetCross_ )
    {
        using namespace MR;

        targetCross_->setVisibilityMask( vpId );
        targetCross_->varPolyline()->points[0_v] = MR::Vector3f( pick.point.x, -0.5f, 0.0f );
        targetCross_->varPolyline()->points[1_v] = MR::Vector3f( pick.point.x, 0.5f, 0.0f );

        targetCross_->varPolyline()->points[2_v] = MR::Vector3f( -0.5f, pick.point.y, 0.0f );
        targetCross_->varPolyline()->points[3_v] = MR::Vector3f( 0.5f, pick.point.y, 0.0f );
        targetCross_->setDirtyFlags( DIRTY_POSITION );
    }

    auto voxCoord = obj_->getCoordinateByVoxelId( obj_->getVoxelIdByPoint( point ) );
    float value = obj_->vdbVolume().data->getConstUnsafeAccessor().getValue(
        openvdb::Coord{ voxCoord.x, voxCoord.y, voxCoord.z } );

    if ( !changeIso )
    {
        auto drawList = ImGui::GetBackgroundDrawList();
        auto line = fmt::format( "{:.3f}", value );
        auto size = ImGui::CalcTextSize( line.c_str() );
        size.x += 2.0f * ImGui::GetStyle().WindowPadding.x;
        size.y += 2.0f * ImGui::GetStyle().WindowPadding.y;
        auto pos = ImGui::GetIO().MousePos;
        pos.y -= ( ImGui::GetFontSize() + ImGui::GetStyle().WindowPadding.y );
        drawList->AddRectFilled(
            pos, ImVec2( pos.x + size.x, pos.y + size.y ),
            MR::ColorTheme::getRibbonColor( MR::ColorTheme::RibbonColorsType::FrameBackground ).getUInt32(), 5.0f );
        pos.x += ImGui::GetStyle().WindowPadding.x;
        pos.y += ImGui::GetStyle().WindowPadding.y;
        drawList->AddText(
            pos, MR::ColorTheme::getRibbonColor( MR::ColorTheme::RibbonColorsType::Text ).getUInt32(), line.c_str() );
    }
    else
    {
        MR::ProgressBar::orderWithMainThreadPostProcessing(
            _tr( "Build ISO-surface" ),
            [this, obj = obj_, preview = isoPreview_, iso = value]() -> std::function<void()>
            {
                auto newSurfaceRes = obj->recalculateIsoSurface( iso, MR::ProgressBar::simpleCallBackSetProgress );
                if ( newSurfaceRes.has_value() )
                    return [this, obj, iso, preview, newSurface = *newSurfaceRes]()
                    {
                        SCOPED_HISTORY( _t( "Change ISO" ) );
                        MR::Historian<MR::ChangeIsoAction> h( "ISO", obj );
                        MR::Historian<MR::ChangeSurfaceAction> hs( "Surface", obj );
                        MR::Historian<MR::ChangeMeshAction> hsp( "Surface", preview );
                        (void)obj->setIsoValue( iso, {}, false ); // TODO: process potential error
                        obj->updateIsoSurface( newSurface );
                        preview->setMesh( newSurface );
                        setMode_( ViewMode::Iso );
                    };
                return [error = newSurfaceRes.error()]()
                {
                    MR::showError( error );
                };
            } );
    }
}

bool CustomMRVolumeRenderingPlugin::onSmilePluginEnable_()
{
    if ( doAutoSelectOnStart_ )
    {
        DataModel::ResetSelectedObjectsGuard temporarySelectVoxelGuard;
        // lock guard, save selection and unselect all objects

        if ( auto obj = MR::getDepthFirstObject<MR::ObjectVoxels>(
                 &MR::SceneRoot::get(), MR::ObjectSelectivityType::Selectable ) )
        {
            obj->select( true );
        }

        obj_ = MR::getDepthFirstObject<MR::ObjectVoxels>( &MR::SceneRoot::get(), MR::ObjectSelectivityType::Selected );

        // release guard, restore selection
    }
    else
    {
        obj_ = MR::getDepthFirstObject<MR::ObjectVoxels>( &MR::SceneRoot::get(), MR::ObjectSelectivityType::Selected );
    }

    if ( !obj_ )
        obj_ = DataModel::getCBCT( DataModel::getActiveJawPair() );
    if ( !obj_ )
        return false;

    const auto& volume = obj_->vdbVolume();
    minMax_ = MR::Vector2f( ( obj_->getIsoValue() - volume.min ) / ( volume.max - volume.min ) * 1e2f, 100.0f );
    params_ = obj_->getVolumeRenderingParams();
    params_.min = obj_->getIsoValue();
    params_.max = volume.max;
    params_.alphaLimit = 10;

    if ( params_.samplingStep == -1.f )
    {
        // workaround for crash with current MR
        auto voxelSize = obj_->voxelSize();
        auto minSize = std::min( { voxelSize.x, voxelSize.y, voxelSize.z } );
        params_.samplingStep = minSize;
    }

    obj_->setVolumeRenderingParams( params_ );
    prevHeaderState_ = false;
    xfChangedCon_ = obj_->worldXfChangedSignal.connect(
        [this]()
        {
            updateBox_();
            if ( isoPreview_ )
                isoPreview_->setXf( obj_->xf() );
        } );
    updateBox_();
    isWidgetConnected_ = false;

    isoPreview_ = std::make_shared<MR::ObjectMesh>();
    isoPreview_->setName( "Iso preview" );
    isoPreview_->setAncillary( true );
    isoPreview_->setVisibilityMask( MR::ViewportMask() );
    isoPreview_->setXf( obj_->xf() );
    isoPreview_->setMesh( obj_->surface() );
    obj_->parent()->addChild( isoPreview_ );

    mode_ = ViewMode::Volume;
    clipObjects_ = true;

    planeWidget_.setOnPlaneUpdateCallback(
        [&]()
        {
            auto plane = planeWidget_.getPlane();
            plane.d -= 0.25f * obj_->vdbVolume().voxelSize.length();
            for ( auto& vp : MR::getViewerInstance().viewport_list )
                vp.setClippingPlane( -plane );
        } );

    obj_->setVolumeRenderActiveVoxels( {} );

    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Volume Rendering" ),
        [this]() -> std::function<void()>
        {
            std::function<void()> returnFunction = [this]()
            {
                this->dialogIsOpen_ = false;
            };
            if ( obj_->prepareDataForVolumeRendering( MR::ProgressBar::callBackSetProgress ) )
            {
                returnFunction = [this]()
                {
                    obj_->enableVolumeRendering( true );
                };
            }
            return returnFunction;
        } );
    return true;
}

bool CustomMRVolumeRenderingPlugin::onSmilePluginDisable_()
{
    MR::FilterHistoryByCondition(
        [&]( const std::shared_ptr<MR::HistoryAction>& action )
        { return bool( std::dynamic_pointer_cast<ChangeActiveVoxelsAction>( action ) ); }, false );

    setMode_( ViewMode::Volume );
    if ( isoPreview_ )
        isoPreview_->detachFromParent();
    isoPreview_.reset();

    if ( targetCross_ )
        targetCross_->detachFromParent();
    targetCross_.reset();
    xfChangedCon_.disconnect();
    planeWidget_.undefinePlane();
    connectWidget_( false );
    obj_->setVisualizePropertyMask( MR::VisualizeMaskType::ClippedByPlane, MR::ViewportMask() );
    obj_->enableVolumeRendering( false );
    obj_.reset();

    voxelsCutMode_ = VoxelsCutMode::None;

    loopLMB_ = false;
    screenLasso_.clear();

    return true;
}

bool CustomMRVolumeRenderingPlugin::onMouseDown_( MR::MouseButton button, int modifier )
{
    if ( voxelsCutMode_ == VoxelsCutMode::None || button != MR::Viewer::MouseButton::Left )
        return false;

    if ( voxelsCutMode_ == VoxelsCutMode::ClipPlane && bool( modifier & GLFW_MOD_CONTROL ) && canPickIso_() )
    {
        pickAndDrawIsoValue_( true );
        return true;
    }

    if ( voxelsCutMode_ != VoxelsCutMode::ActiveVoxels )
        return false;

    if ( ( modifier & GLFW_MOD_CONTROL ) && ( modifier & GLFW_MOD_SHIFT ) )
        return false;

    viewer->select_hovered_viewport();

    loopLMB_ = true;
    auto pos = MR::getViewerInstance().mouseController().getDownMousePos();
    MR::Vector2f p( pos );
    if ( screenLasso_.empty() || screenLasso_.back() != p )
        screenLasso_.push_back( p );

    return true;
}

bool CustomMRVolumeRenderingPlugin::onMouseUp_( MR::MouseButton button, int modifier )
{
    if ( voxelsCutMode_ != VoxelsCutMode::ActiveVoxels || button != MR::Viewer::MouseButton::Left || !loopLMB_ )
        return false;

    loopLMB_ = false;

    if ( screenLasso_.size() < 2 )
    {
        screenLasso_.clear();
        return false;
    }

    selectScreenLoop_( modifier & GLFW_MOD_CONTROL, modifier & GLFW_MOD_SHIFT );
    screenLasso_.clear();

    return true;
}

bool CustomMRVolumeRenderingPlugin::onMouseMove_( int mouse_x, int mouse_y )
{
    if ( !loopLMB_ )
        return false;

    MR::Vector2f p( (float)mouse_x, (float)mouse_y );
    if ( screenLasso_.empty() || screenLasso_.back() != p )
        screenLasso_.push_back( p );
    return true;
}

void CustomMRVolumeRenderingPlugin::preDraw_()
{
    if ( obj_ )
    {
        params_ = obj_->getVolumeRenderingParams();
    }
}

void CustomMRVolumeRenderingPlugin::postDraw_()
{
    if ( voxelsCutMode_ == VoxelsCutMode::ActiveVoxels )
        drawScreenLoop_();
}

float CustomMRVolumeRenderingPlugin::getter_( void* data, int ind )
{
    const MR::Histogram& histData = *(const MR::Histogram*)( data );
    float res = float( histData.getBins()[ind] );
    return res <= 0.0f ? 0.0f : std::log( res );
}

void CustomMRVolumeRenderingPlugin::drawScreenLoop_()
{
    if ( screenLasso_.empty() )
        return;
    const std::vector<ImVec2>& loop = vectorVec2fToImVec2( screenLasso_ );

    auto drawList = ImGui::GetBackgroundDrawList();
    drawList->AddPolyline( loop.data(), (int)loop.size(), MR::Color::white().getUInt32(), false, 3.0f );
    drawList->AddLine( loop.front(), loop.back(), MR::Color::red().getUInt32(), 3.0f );
}

void CustomMRVolumeRenderingPlugin::selectScreenLoop_( bool ctrl, bool shift )
{
    if ( ctrl && shift )
        return;
    auto selectedPixels = calculateSelectedPixelsInsidePolygon( screenLasso_ );
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Calculate active voxels" ),
        [=, this]() -> std::function<void()>
        {
            const auto bounds = obj_->getActiveBounds();
            const MR::Vector3i dims = bounds.size();

            MR::VoxelBitSet activeVoxels = obj_->getVolumeRenderActiveVoxels();
            if ( ctrl )
                activeVoxels.flip();
            if ( activeVoxels.empty() )
                activeVoxels.resize( size_t( dims.x ) * dims.y * dims.z, true );

            MR::VoxelBitSet newActiveVoxels;
            if ( ctrl != shift )
                newActiveVoxels = obj_->getVolumeRenderActiveVoxels();
            if ( newActiveVoxels.empty() )
                newActiveVoxels.resize( size_t( dims.x ) * dims.y * dims.z, ctrl != shift );

            const int dimX = dims.x;
            const int dimXY = dims.x * dims.y;
            const auto xf = obj_->worldXf();
            const MR::Vector3f voxelSize = obj_->voxelSize();
            const int width =
                int( MR::getViewerInstance().viewport().getViewportRect().max.x -
                     MR::getViewerInstance().viewport().getViewportRect().min.x );

            BitSetParallelFor(
                activeVoxels,
                [&, newVal = ctrl || !shift]( MR::VoxelId v )
                {
                    const int voxelCoordZ = int( v ) / dimXY;
                    const int voxelCoordY = ( int( v ) % dimXY ) / dimX;
                    const int voxelCoordX = int( v ) % dimX;
                    const MR::Vector3i voxelCoord = MR::Vector3i( voxelCoordX, voxelCoordY, voxelCoordZ ) + bounds.min;
                    const MR::Vector3f voxelCoordWorld =
                        xf( mult( MR::Vector3f( voxelCoord ), voxelSize ) + voxelSize / 2.f );
                    const MR::Vector3f voxelScreenCoord =
                        MR::getViewerInstance().viewport().projectToViewportSpace( voxelCoordWorld );
                    const int pixelId = int( voxelScreenCoord.x ) + int( voxelScreenCoord.y ) * width;
                    if ( selectedPixels.test( pixelId ) )
                        newActiveVoxels.set( v, newVal );
                },
                MR::ProgressBar::setProgress );
            return [this, newActiveVoxels]()
            {
                AppendHistory<ChangeActiveVoxelsAction>( obj_ );
                obj_->setVolumeRenderActiveVoxels( newActiveVoxels );
            };
        } );
}

using CustomMRVolumeRenderPlugin = CustomizeSmileToolMixin<CustomMRVolumeRenderingPlugin>;

MR_REGISTER_RIBBON_ITEM( CustomMRVolumeRenderPlugin )
