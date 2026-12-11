#include "Gui2D.h"

#include "GuiViewPortLimitation.h"
#include "SmileInspectorPluginsUtils.h"

#include "SmileInspectorBasicUtils/PlatformUI.h"

#include "MRMesh/MRMeshIntersect.h"
#include "MRMesh/MRObjectMeshHolder.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonFontManager.h"

#include "imgui.h"

#ifdef EMSCRIPTEN
#include <GLES3/gl3.h>
#else
#include <glad/glad.h>
#endif

namespace
{

inline bool isMouseInsideRect( const ImRect& rectangle )
{
    ImVec2 mousePosition = ImGui::GetMousePos();
    return rectangle.Contains( mousePosition );
}

} // namespace

namespace HelpersUI::Gui2D
{

class Gui2DStyle
{
private:
    void setStyleGui2D_();
    void setButtonColorsGui2D_();
public:
    Gui2DStyle();
    ~Gui2DStyle();

    Gui2DStyle( const Gui2DStyle& ) = delete;
    Gui2DStyle& operator=( const Gui2DStyle& ) = delete;
};

// setup some 2D GUI styles
constexpr int counterBeforeSetStyleGui2D = __COUNTER__;
void Gui2DStyle::setStyleGui2D_()
{
    void( __COUNTER__ );
    ImGui::PushStyleVar( ImGuiStyleVar_WindowPadding, ImVec2( 1, 1 ) );
    void( __COUNTER__ );
    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImGui::GetStyle().ItemInnerSpacing );
    void( __COUNTER__ );
    ImGui::PushStyleVar( ImGuiStyleVar_FrameRounding, 4 );
    void( __COUNTER__ );
    ImGui::PushStyleVar( ImGuiStyleVar_WindowBorderSize, 0.0f );
};
constexpr int popStyleVarsCount = __COUNTER__ - counterBeforeSetStyleGui2D - 1;

constexpr int counterBeforeSetButtonColorsGui2D = __COUNTER__;
void Gui2DStyle::setButtonColorsGui2D_()
{
    auto backgroundColor = MR::Color::white().getUInt32();
    auto fontColor = MR::Color::black().getUInt32();
    auto hoveredColor = MR::Color::gray().getUInt32();

    void( __COUNTER__ );
    ImGui::PushStyleColor( ImGuiCol_Button, backgroundColor );
    void( __COUNTER__ );
    ImGui::PushStyleColor( ImGuiCol_Text, fontColor );
    void( __COUNTER__ );
    ImGui::PushStyleColor( ImGuiCol_ButtonHovered, hoveredColor );
};
constexpr int popButtonColorsCount = __COUNTER__ - counterBeforeSetButtonColorsGui2D - 1;

Gui2DStyle::Gui2DStyle()
{
    setStyleGui2D_();
    setButtonColorsGui2D_();
}
Gui2DStyle::~Gui2DStyle()
{
    ImGui::PopStyleVar( popStyleVarsCount );
    ImGui::PopStyleColor( popButtonColorsCount );
}

// Draw 2D button with text
bool drawTextButton( ImVec2 pos, const std::string& text, ImVec2 alignment, MR::ViewportId id )
{
    Gui2DStyle style;

    auto* font = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::Headline );
    ImGui::PushFont( font, 0.f /*keep current size*/ );
    MLHELPERS_FINALLY( ImGui::PopFont(); );

    ImVec2 textSize = ImGui::CalcTextSize( text.c_str() );
    ImVec2 padding = ImGui::GetStyle().FramePadding;
    ImVec2 size = textSize + padding * 2.f;

    ImVec2 min = pos - size * alignment;
    ImVec2 max = min + size;
    ImRect buttonBB( min, max );

    ImDrawList* drawList = ImGui::GetBackgroundDrawList();

    const auto& viewport = MR::Viewer::instanceRef().viewport( id );
    HelpersUI::LimitImGuiToViewport limit( viewport, { drawList } );

    bool hovered = isMouseInsideRect( buttonBB );
    if ( hovered )
        ImGui::GetIO().WantCaptureMouse = true;
    bool pressed = hovered && ImGui::IsMouseClicked( ImGuiMouseButton_Left );

    ImU32 bg = hovered ? ImGui::GetColorU32( ImGuiCol_ButtonHovered ) : ImGui::GetColorU32( ImGuiCol_Button );

    drawList->AddRectFilled( buttonBB.Min, buttonBB.Max, bg, ImGui::GetStyle().FrameRounding );
    drawList->AddText( min + padding, ImGui::GetColorU32( ImGuiCol_Text ), text.c_str() );

    return pressed;
}

// Draw 2D button with image / texture
bool drawImageButton( ImVec2 pos, ImageButtonParams params )
{
    ImDrawList* drawList = ImGui::GetBackgroundDrawList();

    const ImVec2 size = params.imageSize;
    const ImVec2 aligned = size * params.alignment;
    const ImVec2 min = pos - aligned;
    const ImVec2 max = min + size;
    ImRect buttonBB( min, max );

    const auto& viewport = MR::Viewer::instanceRef().viewport( params.viewportId );
    HelpersUI::LimitImGuiToViewport limit( viewport, { drawList } );

    const bool hovered = isMouseInsideRect( buttonBB );
    const bool pressed = hovered && ImGui::IsMouseClicked( ImGuiMouseButton_Left );

    if ( hovered )
        ImGui::GetIO().WantCaptureMouse = true;

    ImU32 tint = hovered ? ( ImGui::IsMouseDown( ImGuiMouseButton_Left ) ? params.holdColor : params.hoverColor )
                         : IM_COL32_WHITE;

    drawList->AddImage( params.textureId, buttonBB.Min, buttonBB.Max, ImVec2( 0, 1 ), ImVec2( 1, 0 ), tint );

    return pressed;
}

bool drawTextLabel(
    ImVec2 pos, const std::string& text, ImVec2 alignment /*= ImVec2( 0.5f, 0.5f )*/, MR::ViewportId id /*= {}*/ )
{
    Gui2DStyle style;

    auto* font = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::Headline );
    ImGui::PushFont( font, 0.f /*keep current size*/ );
    MLHELPERS_FINALLY( ImGui::PopFont(); );

    ImVec2 size = ImGui::CalcTextSize( text.c_str() );
    ImVec2 min = pos - size * alignment;

    ImDrawList* drawList = ImGui::GetBackgroundDrawList();

    const auto& viewport = MR::Viewer::instanceRef().viewport( id );
    HelpersUI::LimitImGuiToViewport limit( viewport, { drawList } );

    drawList->AddText( min, ImGui::GetColorU32( ImGuiCol_Text ), text.c_str() );
    return true;
}

void drawDashedLine(
    ImDrawList* drawList, const MR::Vector2f& p1, const MR::Vector2f& p2, ImU32 color, float thickness,
    float dashLength, float gapLength )
{
    const float length = ( p2 - p1 ).length();
    const ImVec2 dir = convertToIm( ( p2 - p1 ) * ( 1.0f / length ) );

    for ( float t = 0.0f; t < length; t += dashLength + gapLength )
    {
        const float dashEnd = ImMin( t + dashLength, length );

        drawList->PathClear();
        drawList->PathLineTo( convertToIm( p1 ) + dir * t );
        drawList->PathLineTo( convertToIm( p1 ) + dir * dashEnd );
        drawList->PathStroke( color, 0, thickness );
    }
}

void drawHexagon( ImDrawList* drawList, ImVec2 center, ImVec2 radius, ImU32 color, float thickness )
{
    constexpr float cSin60 = 0.86602540f;
    // unit hexagon, vertices every 60 degrees starting from the right one - as ImDrawList::AddNgon lays them out
    constexpr ImVec2 cVertices[] = { { 1.f, 0.f },  { 0.5f, cSin60 },   { -0.5f, cSin60 },
                                     { -1.f, 0.f }, { -0.5f, -cSin60 }, { 0.5f, -cSin60 } };

    // ImDrawList::AddNgon shrinks the radius by half the stroke width, keep the same look here
    const ImVec2 r = radius - ImVec2( 0.5f, 0.5f );

    drawList->PathClear();
    for ( const ImVec2& v : cVertices )
        drawList->PathLineTo( center + ImVec2( r.x * v.x, r.y * v.y ) );
    drawList->PathStroke( color, ImDrawFlags_Closed, thickness );
}

void drawCenteredText( ImDrawList* drawList, ImVec2 center, const char* text, ImU32 color )
{
    const ImVec2 textSize = ImGui::CalcTextSize( text );

    // glyph corners are offsets from the draw position, so this is where the ink sits within the line box
    float inkTop = FLT_MAX, inkBottom = -FLT_MAX;
    if ( ImFontBaked* baked = ImGui::GetFontBaked() )
    {
        for ( const char* c = text; *c; ++c )
        {
            const ImFontGlyph* glyph = baked->FindGlyphNoFallback( ImWchar( (unsigned char)*c ) );
            if ( !glyph || !glyph->Visible )
                continue;
            inkTop = ImMin( inkTop, glyph->Y0 );
            inkBottom = ImMax( inkBottom, glyph->Y1 );
        }
    }
    // no glyphs measured - fall back to centering by the line box
    const float inkCenterY = inkTop <= inkBottom ? 0.5f * ( inkTop + inkBottom ) : 0.5f * textSize.y;

    drawList->AddText( ImVec2( center.x - 0.5f * textSize.x, center.y - inkCenterY ), color, text );
}

MR::ViewportRectangle viewportRectangle( const MR::Viewport& viewport )
{
    const ImGuiViewport* mainVp = ImGui::GetMainViewport();
    const MR::ViewportRectangle vpRect = viewport.getViewportRect();

    const float x0 = mainVp->WorkPos.x + vpRect.min.x;
    const float x1 = mainVp->WorkPos.x + vpRect.max.x;

    // Convert bottom-origin viewport rect to ImGui top-origin screen space.
    const float y0 = mainVp->WorkPos.y + ( mainVp->WorkSize.y - vpRect.max.y );
    const float y1 = mainVp->WorkPos.y + ( mainVp->WorkSize.y - vpRect.min.y );

    return MR::ViewportRectangle( { x0, y0 }, { x1, y1 } );
}

ImVec2 screenPointToNormalized( const MR::Viewport& viewport, ImVec2 pos )
{
    auto viewportRect = viewportRectangle( viewport );
    return {
        ( pos.x - viewportRect.min.x ) / float( viewportRect.max.x - viewportRect.min.x ),
        ( pos.y - viewportRect.min.y ) / float( viewportRect.max.y - viewportRect.min.y ) };
}

ImVec2 normalizedPointToScreen( const MR::Viewport& viewport, ImVec2 pos )
{
    auto viewportRect = viewportRectangle( viewport );
    return {
        viewportRect.min.x + pos.x * ( viewportRect.max.x - viewportRect.min.x ),
        viewportRect.min.y + pos.y * ( viewportRect.max.y - viewportRect.min.y ) };
}

float getTopToolbarIndentY()
{
    const float topOffset = MLHelpers::getConfig<float, "technical.QuickAccessWidget.topOffset">();
    return ( topOffset + MR::cQuickAccessBarHeight ) * MR::UI::scale();
}

ImGuiBoundigBox get2DBoundingBoxInScreenCoords( const MR::Viewport& viewport, const MR::Box3f& boundingBox )
{
    const auto& corners3D = MR::getCorners( boundingBox );
    float minX = std::numeric_limits<float>::max();
    float minY = std::numeric_limits<float>::max();
    float maxX = -std::numeric_limits<float>::max();
    float maxY = -std::numeric_limits<float>::max();
    for ( const auto& corner3D : corners3D )
    {
        ImVec2 screenPoint = transformToScreenCoords( viewport, corner3D );

        if ( screenPoint.x < minX )
            minX = screenPoint.x;
        if ( screenPoint.y < minY )
            minY = screenPoint.y;
        if ( screenPoint.x > maxX )
            maxX = screenPoint.x;
        if ( screenPoint.y > maxY )
            maxY = screenPoint.y;
    }

    ImGuiBoundigBox bbox2D;
    bbox2D.topRight = { maxX, maxY };
    bbox2D.bottomLeft = { minX, minY };

    return bbox2D;
}

ImGuiBoundigBox get2DBoundingBoxInScreenCoords(
    const MR::Viewport& viewport, const MR::Mesh& mesh, const MR::VertBitSet& region, MR::AffineXf3f worldXf )
{
    float minX = std::numeric_limits<float>::max();
    float minY = std::numeric_limits<float>::max();
    float maxX = -std::numeric_limits<float>::max();
    float maxY = -std::numeric_limits<float>::max();

    for ( const auto& v : region )
    {
        ImVec2 screenPoint = transformToScreenCoords( viewport, worldXf( mesh.points[v] ) );

        if ( screenPoint.x < minX )
            minX = screenPoint.x;
        if ( screenPoint.y < minY )
            minY = screenPoint.y;
        if ( screenPoint.x > maxX )
            maxX = screenPoint.x;
        if ( screenPoint.y > maxY )
            maxY = screenPoint.y;
    }

    ImGuiBoundigBox bbox2D;
    bbox2D.topRight = { maxX, maxY };
    bbox2D.bottomLeft = { minX, minY };

    return bbox2D;
}

std::optional<MeshUnderCursor> meshUnderCursor( const std::vector<const MR::ObjectMeshHolder*>& objects )
{
    // without mouse cursor stays where last touch left it: nothing hovers there; button held turns camera
    auto& viewer = MR::getViewerInstance();
    if ( ImGui::GetIO().WantCaptureMouse || !PlatformUI::hasMouse() || viewer.mouseController().isPressedAny() )
        return std::nullopt;
    const MR::ViewportId viewportId = viewer.getHoveredViewportIdOrInvalid();
    if ( !viewportId || !viewer.mouseController().isCursorInside() )
        return std::nullopt;

    const MR::Vector2i mouse = viewer.mouseController().getMousePos();
    const MR::Vector3f viewportPoint =
        viewer.screenToViewport( MR::Vector3f( float( mouse.x ), float( mouse.y ), 0.f ), viewportId );
    const MR::Line3f worldRay =
        viewer.viewport( viewportId ).unprojectPixelRay( MR::Vector2f( viewportPoint.x, viewportPoint.y ) );

    std::optional<MeshUnderCursor> nearest;
    float nearestDistance = FLT_MAX;
    for ( size_t i = 0; i < objects.size(); ++i )
    {
        const MR::ObjectMeshHolder* object = objects[i];
        if ( !object || !object->meshPtr() || !object->globalVisibility( viewportId ) )
            continue;
        // the ray in the mesh's own space; the distance compared in the world, the same for all of them
        const MR::AffineXf3f toWorld = object->worldXf( viewportId );
        const MR::AffineXf3f toLocal = toWorld.inverse();
        const MR::Line3f localRay( toLocal( worldRay.p ), toLocal.A * worldRay.d );
        const auto hit = MR::rayMeshIntersect( *object->meshPtr(), localRay );
        if ( !hit )
            continue;
        const float distance = ( toWorld( hit.proj.point ) - worldRay.p ).length();
        if ( distance < nearestDistance )
        {
            nearestDistance = distance;
            nearest = MeshUnderCursor{ .index = i, .point = hit.mtp( object->meshPtr()->topology ) };
        }
    }
    return nearest;
}

} // namespace HelpersUI::Gui2D
