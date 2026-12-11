#include "GuidelinesPlugin.h"

#include "Gui2D.h"
#include "SIUIElements.h"
#include "ToothChartPlugin.h"
#include "UIUtils.h"

#include "MRViewer/MRRibbonRegisterItem.h"

namespace
{

GuidelinesPlugin* sInstance{ nullptr };

// the marker of a guideline, drawn onto the scene's own draw list: the style is read, not pushed
constexpr char cMarkerStyle[] = "GuidelineMarker";

void addCircleWithBorder( ImDrawList* drawList, const ImVec2& center, float radius, ImU32 color, ImU32 borderColor )
{
    drawList->AddCircleFilled( center, radius, color );
    drawList->AddCircle( center, radius, borderColor );
}

void addTriangleWithBorder(
    ImDrawList* drawList, const ImVec2& p1, const ImVec2& p2, const ImVec2& p3, ImU32 color, ImU32 borderColor )
{
    drawList->AddTriangleFilled( p1, p2, p3, color );
    drawList->AddTriangle( p1, p2, p3, borderColor );
}

} // namespace

GuidelinesPlugin::GuidelinesPlugin() : PluginParent( "Guidelines" )
{
    sInstance = this;
}

GuidelinesPlugin::~GuidelinesPlugin()
{
    sInstance = nullptr;
}

GuidelinesPlugin* GuidelinesPlugin::instance()
{
    return sInstance;
}

bool GuidelinesPlugin::onSmilePluginEnable_()
{
    if ( horizontalYPosNormalized_ == InvalidCoord || verticalXPosNormalized_ == InvalidCoord )
    {
        auto viewportRect = HelpersUI::Gui2D::viewportRectangle( viewer->viewport() );
        auto ws = HelpersUI::Gui2D::screenPointToNormalized( viewer->viewport(), viewportRect.center() );

        horizontalYPosNormalized_ = ws.y;
        verticalXPosNormalized_ = ws.x;
    }

    style_ = MLHelpers::getConfig<GuidelinesPlugin::GuidelinesStyle, "technical.GuidelinesStyle">();
    params_ = MLHelpers::getConfig<GuidelinesPlugin::GuidelinesParams, "technical.Guidelines">();

    return true;
}

void GuidelinesPlugin::preDraw_()
{
    if ( postClearOtherHighlights_ && !clearOtherHighlightsCalled_ )
    {
        viewer->mouseMove( -1, -1 );
        clearOtherHighlightsCalled_ = true;
    }

    auto drawList = ImGui::GetBackgroundDrawList();

    for ( const auto& viewport : viewer->viewport_list )
    {
        auto viewportRect = HelpersUI::Gui2D::viewportRectangle( viewport );
        drawList->PushClipRect(
            { viewportRect.min.x, viewportRect.min.y }, { viewportRect.max.x, viewportRect.max.y } );

        float startX = viewportRect.min.x;
        float startY = viewportRect.min.y;
        float endX = viewportRect.max.x;
        float endY = viewportRect.max.y;

        auto linePos = HelpersUI::Gui2D::normalizedPointToScreen(
            viewport, { verticalXPosNormalized_, horizontalYPosNormalized_ } );

        drawList->AddLine(
            { startX, linePos.y }, { endX, linePos.y }, MR::Color( style_.lineColor ).getUInt32(), style_.lineWidth );
        drawList->AddLine(
            { linePos.x, startY }, { linePos.x, endY }, MR::Color( style_.lineColor ).getUInt32(), style_.lineWidth );

        if ( !params_.dragByLine )
        {
            const float buttonHeight = MLHelpers::getConfig<float, "technical.BottomPanelStyle.controlButtonHeight">();
            horizontalWidgetIndentX_ = style_.widgetIndentX;
            if ( const auto toothChartPlugin = ToothChartPlugin::instance();
                 toothChartPlugin && toothChartPlugin->isActive() )
            {
                float toothChartHeight = toothChartPlugin->desiredHeight();
                // if toothchart is shown and we have horizontal line over it - draw widget on the right
                if ( linePos.y > viewportRect.max.y - toothChartHeight - buttonHeight )
                {
                    horizontalWidgetIndentX_ = toothChartPlugin->desiredWidth() + style_.widgetIndentX / 2;
                }
            }
            else if ( linePos.y > viewportRect.max.y - buttonHeight )
            {
                const float buttonWidth =
                    MLHelpers::getConfig<float, "technical.BottomPanelStyle.controlButtonWidth">();
                const float interOffset = MLHelpers::getConfig<float, "technical.BottomPanelStyle.interOffset">();
                horizontalWidgetIndentX_ += buttonWidth * 2 + interOffset;
            }

            drawMoveWidgets_( { startX + horizontalWidgetIndentX_, linePos.y }, LineType::Horizontal );
            drawMoveWidgets_(
                { linePos.x, startY + HelpersUI::Gui2D::getTopToolbarIndentY() + style_.widgetIndentY },
                LineType::Vertical );
        }

        drawList->PopClipRect();
    }
}

bool GuidelinesPlugin::onMouseMove_( int x, int y )
{
    if ( x == -1 && y == -1 )
    {
        postClearOtherHighlights_ = false;
        return false;
    }
    const MR::Vector2f p = MR::ImGuiMV::Window2ScreenSpaceVector2f( MR::Vector2f( (float)x, (float)y ) );

    auto viewportRect = HelpersUI::Gui2D::viewportRectangle( hoveredViewport_() );
    float viewportX = std::clamp( p.x, viewportRect.min.x + 10.f, viewportRect.max.x - 10.f );
    float viewportY = std::clamp( p.y, viewportRect.min.y + 10.f, viewportRect.max.y - 10.f );

    if ( moveLineType_ == LineType::None )
    {
        if ( mousePressed_ )
            return false;

        auto lineUnderCursor = findUnderCursor_();
        setCursorByLineType_( lineUnderCursor );
        if ( lineUnderCursor != LineType::None )
        {
            if ( !postClearOtherHighlights_ )
            {
                postClearOtherHighlights_ = true;
            }
            return true;
        }

        postClearOtherHighlights_ = false;
        clearOtherHighlightsCalled_ = false;
        return false;
    }

    postClearOtherHighlights_ = false;
    clearOtherHighlightsCalled_ = false;

    auto pointNormalized = HelpersUI::Gui2D::screenPointToNormalized( hoveredViewport_(), { viewportX, viewportY } );
    setCursorByLineType_( moveLineType_ );
    if ( moveLineType_ == LineType::Horizontal )
    {
        horizontalYPosNormalized_ = pointNormalized.y;
    }
    if ( moveLineType_ == LineType::Vertical )
    {
        verticalXPosNormalized_ = pointNormalized.x;
    }

    return true;
}

bool GuidelinesPlugin::onMouseUp_( MR::MouseButton /*btn*/, int /*modifiers*/ )
{
    mousePressed_ = false;
    if ( moveLineType_ != LineType::None )
    {
        moveLineType_ = LineType::None;
        return true;
    }
    return false;
}

bool GuidelinesPlugin::onMouseDown_( MR::MouseButton /*btn*/, int /*modifiers*/ )
{
    mousePressed_ = true;
    auto lineUnderCursor = findUnderCursor_();

    if ( lineUnderCursor != LineType::None )
    {
        moveLineType_ = lineUnderCursor;
        return true;
    }

    return false;
}

void GuidelinesPlugin::connectListenersOnEnable_()
{
    connect( viewer );
}

void GuidelinesPlugin::disconnectListenersOnDisable_()
{
    disconnect();
}

const MR::Viewport& GuidelinesPlugin::hoveredViewport_() const
{
    return viewer->viewport( viewer->getHoveredViewportId() );
}

GuidelinesPlugin::LineType GuidelinesPlugin::findUnderCursor_() const
{
    if ( !params_.dragByLine )
    {
        auto boxH = widgetBox_( LineType::Horizontal );
        auto boxV = widgetBox_( LineType::Vertical );
        if ( boxH.valid() && boxH.contains( { ImGui::GetMousePos().x, ImGui::GetMousePos().y } ) )
            return LineType::Horizontal;
        if ( boxV.valid() && boxV.contains( { ImGui::GetMousePos().x, ImGui::GetMousePos().y } ) )
            return LineType::Vertical;
    }
    else
    {
        auto linesPos = HelpersUI::Gui2D::normalizedPointToScreen(
            hoveredViewport_(), { verticalXPosNormalized_, horizontalYPosNormalized_ } );
        if ( std::abs( linesPos.y - ImGui::GetMousePos().y ) < params_.dragByLineSensitivity )
            return LineType::Horizontal;
        if ( std::abs( linesPos.x - ImGui::GetMousePos().x ) < params_.dragByLineSensitivity )
            return LineType::Vertical;
    }
    return LineType::None;
}

void GuidelinesPlugin::drawMoveWidgets_( ImVec2 pos, LineType type ) const
{
    auto drawList = ImGui::GetBackgroundDrawList();

    float radius = style_.widgetRadius;
    float arrowSize = style_.widgetRadius;
    float gap = style_.widgetArrowGap;
    // the marker of a guideline stands on the scene, so it carries the ground of the interface itself
    ImColor color{ SI::UI::styleColor( cMarkerStyle, ImGuiCol_FrameBg ).getUInt32() };
    ImColor borderColor{ SI::UI::styleColor( cMarkerStyle, ImGuiCol_Border ).getUInt32() };

    // circle
    addCircleWithBorder( drawList, pos, radius, color, borderColor );

    if ( type == LineType::Vertical )
    {
        // left arrow
        addTriangleWithBorder(
            drawList, { pos.x - radius - arrowSize - gap, pos.y }, { pos.x - radius - gap, pos.y - arrowSize },
            { pos.x - radius - gap, pos.y + arrowSize }, color, borderColor );
        // right arrow
        addTriangleWithBorder(
            drawList, { pos.x + radius + arrowSize + gap, pos.y }, { pos.x + radius + gap, pos.y - arrowSize },
            { pos.x + radius + gap, pos.y + arrowSize }, color, borderColor );
    }
    else if ( type == LineType::Horizontal )
    {
        // up arrow
        addTriangleWithBorder(
            drawList, { pos.x, pos.y - radius - arrowSize - gap }, { pos.x - arrowSize, pos.y - radius - gap },
            { pos.x + arrowSize, pos.y - radius - gap }, color, borderColor );
        // down arrow
        addTriangleWithBorder(
            drawList, { pos.x, pos.y + radius + arrowSize + gap }, { pos.x - arrowSize, pos.y + radius + gap },
            { pos.x + arrowSize, pos.y + radius + gap }, color, borderColor );
    }
}

ImVec2 GuidelinesPlugin::widgetPosition_( LineType type ) const
{
    auto viewportRect = HelpersUI::Gui2D::viewportRectangle( hoveredViewport_() );

    auto linePos = HelpersUI::Gui2D::normalizedPointToScreen(
        hoveredViewport_(), { verticalXPosNormalized_, horizontalYPosNormalized_ } );
    if ( type == LineType::Horizontal )
        return ImVec2{ viewportRect.min.x + horizontalWidgetIndentX_, linePos.y };
    if ( type == LineType::Vertical )
        return ImVec2{
            linePos.x, viewportRect.min.y + HelpersUI::Gui2D::getTopToolbarIndentY() + style_.widgetIndentY };
    return ImVec2{};
}

MR::Box2f GuidelinesPlugin::widgetBox_( LineType type ) const
{
    float radius = style_.widgetRadius;
    float arrowSize = style_.widgetRadius;
    float gap = style_.widgetArrowGap;

    auto pos = widgetPosition_( type );
    if ( type == LineType::Horizontal )
        return MR::Box2f{
            { pos.x - radius - gap, pos.y - radius - arrowSize - gap },
            { pos.x + radius + gap, pos.y + radius + arrowSize + gap } };
    if ( type == LineType::Vertical )
        return MR::Box2f{
            { pos.x - radius - arrowSize - gap, pos.y - radius - gap },
            { pos.x + radius + arrowSize + gap, pos.y + radius + gap } };
    return MR::Box2f{};
}

void GuidelinesPlugin::setCursorByLineType_( LineType lineType ) const
{
    if ( !params_.dragByLine )
    {
        return;
    }
    if ( lineType == LineType::Horizontal )
    {
        ImGui::SetMouseCursor( ImGuiMouseCursor_ResizeNS );
    }
    if ( lineType == LineType::Vertical )
    {
        ImGui::SetMouseCursor( ImGuiMouseCursor_ResizeEW );
    }
}

MR_REGISTER_RIBBON_ITEM( GuidelinesPlugin )
