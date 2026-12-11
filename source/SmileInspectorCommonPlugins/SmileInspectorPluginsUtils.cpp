#include "SmileInspectorPluginsUtils.h"

#include "BottomPanelController.h"

#include "SmileInspectorBasicUtils/CameraUtils.h"

#include "Utils/ColorUtils.h"

#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRSystemPath.h"
#include "MRViewer/MRImGuiImage.h"
#include "MRViewer/MRRibbonMenu.h"

namespace
{

std::optional<bool> SHOW_VIEWPORT_AXIS;
bool SHOW_VIEWPORT_LABELS = false;

#ifdef VIEWER_ONLY
// every caller of this one is under VIEWER_ONLY too
const std::shared_ptr<MR::RibbonMenuItem> sRibbonMenuItemInfo( const char* itemName )
{
    auto it = MR::RibbonSchemaHolder::schema().items.find( itemName );
    if ( it != MR::RibbonSchemaHolder::schema().items.end() )
        return it->second.item;

    return {};
}

// class for ribbon items with behavior like state plugin  (enable/disable)
template <const char* PluginName>
class SplitViewButton : public MR::StatePlugin
{
public:
    SplitViewButton() : PluginParent( PluginName ) {}
    virtual ~SplitViewButton() = default;

    virtual bool blocking() const override { return false; }
    void enableWithSkipAction();
private:
    virtual void onPluginEnable_() override;

    bool skipAction_ = false;
};

using SingleView = SplitViewButton<SingleViewName>;
using HorizView = SplitViewButton<HorizViewName>;
using VertView = SplitViewButton<VertViewName>;
using QuadView = SplitViewButton<QuadViewName>;

template <const char* PluginName>
void SplitViewButton<PluginName>::enableWithSkipAction()
{
    skipAction_ = true;
    enable( true );
    skipAction_ = false;
}

template <const char* PluginName>
void SplitViewButton<PluginName>::onPluginEnable_()
{
    if ( PluginName == SingleViewName )
    {
        if ( !skipAction_ )
            sRibbonMenuItemInfo( "Single Viewport" )->action();

        std::dynamic_pointer_cast<MR::StatePlugin>( sRibbonMenuItemInfo( HorizViewName ) )->enable( false );
        std::dynamic_pointer_cast<MR::StatePlugin>( sRibbonMenuItemInfo( VertViewName ) )->enable( false );
        std::dynamic_pointer_cast<MR::StatePlugin>( sRibbonMenuItemInfo( QuadViewName ) )->enable( false );
    }
    else if ( PluginName == HorizViewName )
    {
        if ( !skipAction_ )
            sRibbonMenuItemInfo( "Horizontal Viewports" )->action();

        std::dynamic_pointer_cast<MR::StatePlugin>( sRibbonMenuItemInfo( SingleViewName ) )->enable( false );
        std::dynamic_pointer_cast<MR::StatePlugin>( sRibbonMenuItemInfo( VertViewName ) )->enable( false );
        std::dynamic_pointer_cast<MR::StatePlugin>( sRibbonMenuItemInfo( QuadViewName ) )->enable( false );
    }
    else if ( PluginName == VertViewName )
    {
        if ( !skipAction_ )
            sRibbonMenuItemInfo( "Vertical Viewports" )->action();

        std::dynamic_pointer_cast<MR::StatePlugin>( sRibbonMenuItemInfo( SingleViewName ) )->enable( false );
        std::dynamic_pointer_cast<MR::StatePlugin>( sRibbonMenuItemInfo( HorizViewName ) )->enable( false );
        std::dynamic_pointer_cast<MR::StatePlugin>( sRibbonMenuItemInfo( QuadViewName ) )->enable( false );
    }
    else if ( PluginName == QuadViewName )
    {
        if ( !skipAction_ )
            sRibbonMenuItemInfo( "Quad Viewports" )->action();

        std::dynamic_pointer_cast<MR::StatePlugin>( sRibbonMenuItemInfo( SingleViewName ) )->enable( false );
        std::dynamic_pointer_cast<MR::StatePlugin>( sRibbonMenuItemInfo( HorizViewName ) )->enable( false );
        std::dynamic_pointer_cast<MR::StatePlugin>( sRibbonMenuItemInfo( VertViewName ) )->enable( false );
    }
}

MR_REGISTER_RIBBON_ITEM( SingleView )
MR_REGISTER_RIBBON_ITEM( HorizView )
MR_REGISTER_RIBBON_ITEM( VertView )
MR_REGISTER_RIBBON_ITEM( QuadView )
#endif

} // namespace

MenuProperties getMenuProperties()
{
    MenuProperties props;
    props.availableRect = {
        { 0.f, 0.f },
        { (float)MR::getViewerInstance().framebufferSize.x, (float)MR::getViewerInstance().framebufferSize.y } };

    if ( const auto bottomPanelController = BottomPanelController::instance() )
    {
        props.bottomPanelHeight = bottomPanelController->getFixedPanelHeight();
    }

    if ( auto ribbon = MR::Viewer::instance()->getMenuPluginAs<MR::RibbonMenu>() )
    {
#ifndef VIEWER_ONLY
        props.ribbonHeight = (float)ribbon->getTopPanelCurrentHeight();
#endif
        props.leftMenuWidth = (float)ribbon->getSceneSize().x;
    }

    props.availableRect.min.x += props.leftMenuWidth;
    if ( props.availableRect.max.x < props.availableRect.min.x )
        props.availableRect.max.x = props.availableRect.min.x;

    props.availableRect.min.y += props.ribbonHeight * MR::UI::scale();
    props.availableRect.max.y -= props.bottomPanelHeight;
    if ( props.availableRect.max.y < props.availableRect.min.y )
        props.availableRect.max.y = props.availableRect.min.y;

    return props;
}

void drawPluginMenu( const std::string& name, const std::function<void()>& implementation, const float menuWidth )
{
    const auto& bounds = MR::Viewer::instance()->getViewportsBounds();
    const auto menuProperties = getMenuProperties();
    const auto scaledRibbonHeight = menuProperties.ribbonHeight * MR::UI::scale();
    const auto scaledMenuWidth = menuWidth * MR::UI::scale();

    ImGui::SetNextWindowPos( ImVec2( bounds.max.x - scaledMenuWidth, scaledRibbonHeight ) );
    ImGui::SetNextWindowSize( ImVec2( scaledMenuWidth, 0 ) );
    ImGui::SetNextWindowSizeConstraints( ImVec2( scaledMenuWidth, -1.0f ), ImVec2( scaledMenuWidth, -1.0f ) );
    ImGui::Begin(
        name.c_str(), nullptr,
        ImGuiWindowFlags_NoResize | ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoScrollbar );
    implementation();
    ImGui::End();
}

std::shared_ptr<std::shared_ptr<MR::ObjectMesh>> makeAutoDetachObjectMesh( const MR::Mesh& mesh )
{
    std::shared_ptr<std::shared_ptr<MR::ObjectMesh>> out = makeAutoDetachObject<MR::ObjectMesh>();
    ( *out )->setMesh( std::make_shared<MR::Mesh>( mesh ) );
    return out;
}

std::shared_ptr<std::shared_ptr<MR::ObjectLines>> makeAutoDetachObjectLines(
    const std::vector<MR::Vector3f>& points, const bool depthTest )
{
    auto objectLines = makeAutoDetachObject<MR::ObjectLines>();
    ( *objectLines )->setVisualizeProperty( depthTest, MR::VisualizeMaskType::DepthTest, MR::ViewportMask::all() );
    auto polyline = std::make_shared<MR::Polyline3>();
    polyline->addFromPoints( points.data(), points.size(), false );
    ( *objectLines )->setPolyline( polyline );
    return objectLines;
}

void singleViewCallback( const MR::ViewportMask, const MR::ViewportId )
{
    auto& viewportList = MR::Viewer::instanceRef().viewport_list;
    assert( viewportList.size() == 1 );

    CameraUtils::setFrontView( viewportList[0].id );
    viewportList[0].showAxes( isShowViewportAxes() );

#ifdef VIEWER_ONLY
    if ( const auto splitViewButton = sRibbonMenuItemInfo( SingleViewName ) )
        std::dynamic_pointer_cast<SingleView>( splitViewButton )->enableWithSkipAction();
#endif
}

void doubleVerticalViewCallback( const MR::ViewportMask, const MR::ViewportId )
{
    auto& viewportList = MR::Viewer::instanceRef().viewport_list;
    assert( viewportList.size() == 2 );

    CameraUtils::setBottomView( viewportList[0].id );
    CameraUtils::setTopView( viewportList[1].id );

    for ( int idx = 0; idx < 2; ++idx )
    {
        viewportList[idx].showAxes( isShowViewportAxes() );
    }

#ifdef VIEWER_ONLY
    if ( const auto splitViewButton = sRibbonMenuItemInfo( VertViewName ) )
        std::dynamic_pointer_cast<VertView>( splitViewButton )->enableWithSkipAction();
#endif
}

void doubleHorizontalViewCallback( const MR::ViewportMask, const MR::ViewportId )
{
    auto& viewportList = MR::Viewer::instanceRef().viewport_list;
    assert( viewportList.size() == 2 );

    CameraUtils::setBottomView( viewportList[1].id );
    CameraUtils::setTopView( viewportList[0].id );

    for ( int idx = 0; idx < 2; ++idx )
    {
        viewportList[idx].showAxes( isShowViewportAxes() );
    }

#ifdef VIEWER_ONLY
    if ( const auto splitViewButton = sRibbonMenuItemInfo( HorizViewName ) )
        std::dynamic_pointer_cast<HorizView>( splitViewButton )->enableWithSkipAction();
#endif
}

void fourViewCallback( const MR::ViewportMask, const MR::ViewportId )
{
    auto& viewportList = MR::Viewer::instanceRef().viewport_list;
    assert( viewportList.size() == 4 );

    CameraUtils::setRightView( viewportList[0].id );
    CameraUtils::setFrontView( viewportList[1].id );
    CameraUtils::setTopView( viewportList[2].id );
    CameraUtils::setBottomView( viewportList[3].id );

    for ( int idx = 0; idx < 4; ++idx )
    {
        viewportList[idx].showAxes( isShowViewportAxes() );
    }

#ifdef VIEWER_ONLY
    if ( const auto splitViewButton = sRibbonMenuItemInfo( QuadViewName ) )
        std::dynamic_pointer_cast<QuadView>( splitViewButton )->enableWithSkipAction();
#endif
}

void hexViewCallback( const MR::ViewportMask, const MR::ViewportId )
{
    auto& viewportList = MR::Viewer::instanceRef().viewport_list;
    assert( viewportList.size() == 6 );

    CameraUtils::setTopView( viewportList[0].id );
    CameraUtils::setRightView( viewportList[1].id );
    CameraUtils::setBackView( viewportList[2].id );
    CameraUtils::setFrontView( viewportList[3].id );
    CameraUtils::setBottomView( viewportList[4].id );
    CameraUtils::setLeftView( viewportList[5].id );

    for ( int idx = 0; idx < 6; ++idx )
    {
        viewportList[idx].showAxes( isShowViewportAxes() );
    }
}

float scaleScreenPoint( const float point )
{
    return point * MR::UI::scale();
}

ImVec2 convertToIm( const MR::Vector2f& vec )
{
    ImVec2 result = { vec.x, vec.y };
    return result;
}

ImVec4 convertToIm( const MR::Vector4f& vec )
{
    ImVec4 result = { vec.x, vec.y, vec.z, vec.w };
    return result;
}

ImVec4 convertToIm( const MR::Color& color )
{
    ImVec4 result = { color.r / 255.f, color.g / 255.f, color.b / 255.f, color.a / 255.f };
    return result;
}

ImVec2 addVec( const ImVec2& l, const ImVec2& r )
{
    return { l.x + r.x, l.y + r.y };
}

ImVec2 minusVec( const ImVec2& l, const ImVec2& r )
{
    return { l.x - r.x, l.y - r.y };
}

ImVec2 multiplyVec( const ImVec2& l, const ImVec2& r )
{
    return { l.x * r.x, l.y * r.y };
}

ImVec2 multiplyVecConst( const ImVec2& l, float v )
{
    return { l.x * v, l.y * v };
}

ImVec2 transformToScreenCoords( const MR::Viewport& viewport, const MR::Vector3f& point )
{
    /*
        IMPORTANT:
        Do not use ImGui::GetIO().DisplaySize (can be 0,0 with multi-viewports / multi-monitor).
        Do not use framebufferSize or manual OpenGL-style windowHeight - y outside ImGui viewport space.

        This version keeps the same math as the legacy implementation:
            baseX = rect.min.x
            baseY = (mainViewportHeight - rect.max.y)

        and then adds ImGui::GetMainViewport()->Pos to get absolute desktop coordinates.
    */

    const auto& rect = viewport.getViewportRect();
    const MR::Vector3f vp = viewport.projectToViewportSpace( point );

    const ImGuiViewport* mainVp = ImGui::GetMainViewport();
    const float mainH = mainVp->Size.y;

    const ImVec2 osWindowsPosition( rect.min.x + vp.x, ( mainH - rect.max.y ) + vp.y );
    // TODO After MeshLibUpdate use  return Window2ScreenSpaceImVec2(osWindowsPosition).
    return osWindowsPosition + mainVp->Pos;
}

std::vector<MR::VisualObject*> collectPickableObjects(
    const std::set<DataModel::MeshProtectedPropertyType>& availableProtectionTypes,
    const MR::ViewportMask viewportMask )
{
    const auto allObjs =
        MR::getAllObjectsInTree<DataModel::DentalMeshObject>( &MR::SceneRoot::get(), MR::ObjectSelectivityType::Any );

    std::vector<MR::VisualObject*> result;
    for ( const auto& obj : allObjs )
    {
        if ( availableProtectionTypes.find( obj->getMeshProtectedPropertyType() ) == availableProtectionTypes.end() )
            continue;

        if ( obj->globalVisibility( viewportMask ) && obj->isPickable() )
        {
            result.push_back( dynamic_cast<MR::VisualObject*>( obj.get() ) );
        }
    }
    return result;
}

std::vector<MR::VisualObject*> COREPLUGINS_API
collectPickableObjects( const DataModel::MeshProtectedPropertyType protectionType, const MR::ViewportMask viewportMask )
{
    return collectPickableObjects( std::set<DataModel::MeshProtectedPropertyType>{ protectionType }, viewportMask );
}

void setShowViewportAxes( bool on )
{
    SHOW_VIEWPORT_AXIS = on;
}

bool isShowViewportAxes()
{
    if ( !SHOW_VIEWPORT_AXIS )
        SHOW_VIEWPORT_AXIS = MLHelpers::getConfig<bool, "technical.ShowViewportAxes">();
    return *SHOW_VIEWPORT_AXIS;
}

bool isShowViewportLabels()
{
    return SHOW_VIEWPORT_LABELS;
}

void setShowViewportLabels( bool on )
{
    SHOW_VIEWPORT_LABELS = on;
}

void drawLabelWithMouseButtonIcon(
    const std::string& text, std::shared_ptr<MR::ImGuiImage> texture, ImDrawList* drawList, const ImVec2& startPos,
    float mouseButtonIconSize, float fontSize )
{
    ImVec2 mouseButtonTexture = { mouseButtonIconSize, mouseButtonIconSize };
    ImVec2 mouseButtonOffset = { 10.f, ( mouseButtonIconSize - fontSize ) / 2 };
    MR::UI::transparentTextWrapped( "%s", text.c_str() );
    ImGui::SameLine();
    ImVec2 iconPos = { ImGui::GetCursorPosX(), ImGui::GetCursorPosY() };
    iconPos = addVec( iconPos, startPos );
    iconPos = minusVec( iconPos, mouseButtonOffset );
    ImGui::NewLine();
    ImVec2 iconMax = addVec( iconPos, mouseButtonTexture );
    // an svg of an account that could not be read leaves the hint without its icon
    if ( texture )
        drawList->AddImage( texture->getImTextureId(), iconPos, iconMax, { 0.f, 1.f }, { 1.f, 0.f } );
};

bool useDocking()
{
    return MLHelpers::getConfig<bool, "technical.UseDocking">();
}
