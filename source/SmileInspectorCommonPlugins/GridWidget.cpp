#include "GridWidget.h"

#include "Gui2D.h"
#include "SmileInspectorPluginsUtils.h"

#include "DataModelUtils/DataModelCheckers.h"

#include "MRViewer/MRRibbonMenu.h"

namespace
{
GridWidget* sInstance{ nullptr };
}

struct GridStyle
{
    float baseWidth = 1.f;
    float largeWidth = 2.f;

    MR::Vector4i baseColor = { 70, 110, 110, 115 };
    MR::Vector4i largeColor = { 60, 100, 100, 135 };

    MLHELPERS_REFLECTED( ("BaseWidth", baseWidth) ("LargeWidth", largeWidth) ("BaseColor", baseColor) ("LargeColor", largeColor) )
};

GridWidget::GridWidget() : PluginParent( "Grid" )
{
    sInstance = this;

    gridStyle_ = std::make_shared<GridStyle>();
}

GridWidget::~GridWidget()
{
    sInstance = nullptr;
}

GridWidget* GridWidget::instance()
{
    return sInstance;
}

std::string GridWidget::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();

    return {};
}

bool GridWidget::onSmilePluginEnable_()
{
    gridStyle_ = std::make_shared<GridStyle>( MLHelpers::getConfig<GridStyle, "technical.GridStyle">() );
    return true;
}

void GridWidget::connectListenersOnEnable_()
{
    MR::MultiListener<MR::PreDrawListener>::connect( viewer );
}

void GridWidget::disconnectListenersOnDisable_()
{
    MR::MultiListener<MR::PreDrawListener>::disconnect();
}

void GridWidget::preDraw_()
{
    const unsigned int baseCellsInLarge = 5;

    auto drawList = ImGui::GetBackgroundDrawList();

    for ( const auto& viewport : viewer->viewport_list )
    {
        MR::ViewportRectangle gridRect = HelpersUI::Gui2D::viewportRectangle( viewport );
        drawList->PushClipRect( { gridRect.min.x, gridRect.min.y }, { gridRect.max.x, gridRect.max.y } );

        float gridRectX = gridRect.min.x;
        float gridRectY = gridRect.min.y;
        float gridWidth = gridRect.max.x - gridRect.min.x;
        float gridHeight = gridRect.max.y - gridRect.min.y;

        const float pixelSizeMM = viewport.getPixelSize();

        std::vector<float> scaleSteps = { 0.125f, 0.25f, 0.5f, 1.f, 2.f, 5.f, 10.f, 15.f };
        float maxCellSize = 20.f; // pix

        float cellSizeMM = scaleSteps.front();
        for ( auto step : scaleSteps )
        {
            float scale = step / pixelSizeMM;
            if ( scale > maxCellSize )
                break;
            cellSizeMM = step;
        }

        const float cellSize = cellSizeMM / pixelSizeMM;

        const unsigned int verticalLinesCount = int( ( gridWidth ) / cellSize ) / 2 + 1;
        const unsigned int horisontalLinesCount = int( ( gridHeight ) / cellSize ) / 2 + 1;

        float startY = gridRect.center().y - horisontalLinesCount * cellSize;
        float startX = gridRect.center().x - verticalLinesCount * cellSize;

        const float y1 = gridRectY;
        const float y2 = gridRectY + gridHeight;

        const float x1 = gridRectX;
        const float x2 = gridRectX + gridWidth;

        // draw base cells
        for ( unsigned int i = 0; i < verticalLinesCount * 2; ++i )
        {
            const float x = startX + i * cellSize;
            drawList->AddLine(
                { x, y1 }, { x, y2 }, MR::Color( gridStyle_->baseColor ).getUInt32(), gridStyle_->baseWidth );
        }

        for ( unsigned int i = 0; i < horisontalLinesCount * 2; ++i )
        {
            const float y = startY + i * cellSize;
            drawList->AddLine(
                { x1, y }, { x2, y }, MR::Color( gridStyle_->baseColor ).getUInt32(), gridStyle_->baseWidth );
        }

        // draw large cells
        for ( unsigned int i = 0; i < verticalLinesCount * 2; ++i )
        {
            const float x = startX + i * cellSize;

            if ( std::abs( (int)verticalLinesCount - (int)i ) % baseCellsInLarge == 0 )
            {
                drawList->AddLine(
                    { x, y1 }, { x, y2 }, MR::Color( gridStyle_->largeColor ).getUInt32(), gridStyle_->largeWidth );
            }
        }

        for ( unsigned int i = 0; i < horisontalLinesCount * 2; ++i )
        {
            const float y = startY + i * cellSize;

            if ( std::abs( (int)horisontalLinesCount - (int)i ) % baseCellsInLarge == 0 )
            {
                drawList->AddLine(
                    { x1, y }, { x2, y }, MR::Color( gridStyle_->largeColor ).getUInt32(), gridStyle_->largeWidth );
            }
        }

        drawList->PopClipRect();
    }
}

MR_REGISTER_RIBBON_ITEM( GridWidget )
