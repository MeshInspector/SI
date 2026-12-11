#include "StagingWidget.h"

#include "SmileInspectorCommonPlugins/DeveloperModePlugin.h"
#include "SmileInspectorCommonPlugins/Gui2D.h"
#include "SmileInspectorCommonPlugins/HistoryActions.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/ToothStatusLabels.h"
#include "SmileInspectorCommonPlugins/UIStyleGuards.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "DentalGeometry/StagingCollisions.h"
#include "DentalGeometry/TeethContacts.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "DataModel/TeethContact.h"
#include "DataModel/TeethIPRUtils.h"
#include "DataModel/TeethTransforms.h"
#include "DataModel/ToothStages.h"
#include "DataModel/ToothStagesUtils.h"

#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRImGuiImage.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRViewerInstance.h"

namespace
{

// the per-tooth toggle of split translation / rotation, as the png pair it replaces: the chain while split is on
constexpr char cSplitMovementOffIcon[] = "staging_split.svg";
constexpr char cSplitMovementOnIcon[] = "staging_chain.svg";
// the first item of the menu of a stage number
constexpr char cAddStageIcon[] = "staging_add_stage.svg";

// The colours of the table and its stage numbers; read every frame, as a theme may change
constexpr const char* cTableStyle = SI::UI::cStageTableStyle;

ImU32 sTableColor( const ImGuiCol_ key )
{
    return SI::UI::styleColor( cTableStyle, key ).getUInt32();
}

// The menus the table drops down, with the corners the design gives them. The rounding is taken when the popup
// window begins, so the style is pushed around that call alone. Esc closes a menu, as it closes the key point window
bool sBeginMenuPopup( const char* popupMenuName )
{
    bool opened = false;
    {
        const HelpersUI::WithStyle menuStyle( "StagingPopupMenu" );
        opened = ImGui::BeginPopup( popupMenuName );
    }
    if ( opened && ImGui::IsKeyPressed( ImGuiKey_Escape ) && !ImGui::IsAnyItemActive() )
        ImGui::CloseCurrentPopup();
    return opened;
}

// What Add stage does in the menu of a stage number, said for one stage and for several
std::string sAddStagesTooltip( const int count )
{
    return count == 1
        ? s_tr( "Insert an intermediate stage for all teeth: their movement is spread over one stage more" )
        : fmt::format(
              f_tr( "Insert intermediate stages for all teeth: their movement is spread over {} stages more" ), count );
}

// This very specific for this widget where ids for lower jaw are stored in reverse order.
DataModel::ToothPairId sMakeOrderedPair( ToothID id1, ToothID id2 )
{
    // ADA ordering works here
    return id1 < id2 ? DataModel::ToothPairId{ id1, id2 } : DataModel::ToothPairId{ id2, id1 };
};

float getEpsilonForMotionType( const DataModel::ToothMotionType motionType )
{
    switch ( motionType )
    {
    case DataModel::ToothMotionType::Translation:
        return DataModel::ToothStages::TRANSLATION_XF_EPSILON;
    case DataModel::ToothMotionType::Rotation:
        return DataModel::ToothStages::ROTATION_XF_EPSILON;
    case DataModel::ToothMotionType::All:
    default:
        return DataModel::ToothStages::COMBINED_XF_EPSILON;
    }
}

int sGetLimitMoveStageIndex( const ToothID tid )
{
    return tid.isPontic() ? DataModel::StageController::instance().getFinal( tid.jawType() ).index : INT_MAX;
}

int sCorrectLimitMoveStageIndex( const ToothID tid, const int toIndex )
{
    return std::min( toIndex, sGetLimitMoveStageIndex( tid ) );
}

int sCorrectSingleMovedStageIndex(
    const ToothID tid, const DataModel::ToothStages& stages, const int fromIndex, const int toIndex,
    DataModel::ToothMotionType motionType )
{
    if ( fromIndex == toIndex )
    {
        return toIndex;
    }
    if ( fromIndex == stages.getFinalStageIndex() && toIndex <= 0 )
    {
        return 1;
    }

    const float xfCompareEpsilon = getEpsilonForMotionType( motionType );
    auto it = stages.find( fromIndex );
    if ( toIndex < fromIndex )
    {
        if ( it == stages.begin() && toIndex < 0 )
        {
            return 0;
        }

        auto prevIt = it;
        --prevIt;
        if ( prevIt == stages.begin() && XfUtils::closeEnough( it->second.xf, prevIt->second.xf, xfCompareEpsilon ) )
        {
            return std::max( prevIt->first, toIndex );
        }
        return std::max( prevIt->first + 1, toIndex );
    }
    else if ( it != --stages.end() )
    {
        auto nextIt = it;
        ++nextIt;

        if ( nextIt != --stages.end() || !XfUtils::closeEnough( it->second.xf, nextIt->second.xf, xfCompareEpsilon ) )
        {
            return std::min( nextIt->first - 1, toIndex );
        }
    }
    return sCorrectLimitMoveStageIndex( tid, toIndex );
}

DentalBitset sGetTeethIdsReadyToAddEmptyStage(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const int currentStageIndex )
{
    DentalBitset ids;
    for ( const auto tid : DataModel::getTeethIdsMovable( jawPair, jawType ) )
    {
        if ( const auto tooth = DataModel::getTooth( jawPair, tid ) )
        {
            const auto& stages = tooth->getStages();
            const auto initialStage = stages.getInitialStageIndex();
            const auto finalStage = stages.getFinalStageIndex();
            if ( currentStageIndex < initialStage || currentStageIndex >= finalStage )
                continue;

            MR::AffineXf3f keyPointXf;
            if ( stages.hasKeyPoint( currentStageIndex ) )
                keyPointXf = stages.getKeyPoint( currentStageIndex ).xf;
            else
            {
                const auto& [prev, _] = stages.getClosestKeyPoints( currentStageIndex );
                keyPointXf = prev.value()->second.xf;
            }

            MR::AffineXf3f keyNextPointXf;
            if ( stages.hasKeyPoint( currentStageIndex + 1 ) )
                keyNextPointXf = stages.getKeyPoint( currentStageIndex + 1 ).xf;
            else
            {
                const auto& [_, next] = stages.getClosestKeyPoints( currentStageIndex + 1 );
                keyNextPointXf = next.value()->second.xf;
            }

            // if previous key point transform equal inserted transform we will insert empty stage without keypoints
            if ( XfUtils::closeEnough( keyPointXf, keyNextPointXf, DataModel::ToothStages::COMBINED_XF_EPSILON ) )
                continue;

            ids.insert( tid );
        }
    }
    return ids;
}

} // namespace

struct StagingWidget::StagingWidgetStyle
{
    MR::Vector4i splitButtonHoverColor;
    float splitButtonHeight = FLT_MAX;
    float splitButtonWidth = FLT_MAX;

    float tableLeftIndent = FLT_MAX;

    float cellHeight = FLT_MAX;
    float cellBorderWidth = FLT_MAX;
    MR::Color cellTeethCollisionColor;
    MR::Color cellTeethLockedColor;
    MR::Color cellTeethExtractedColor;
    MR::Color ponticColumnColor;
    // Deprecated and read by nothing: the colour of the active stage is the StageTable style. Kept so that
    // the account diffs which still override it load
    MR::Vector4i cellActiveStageColorDeprecated;
    float activeStageIndexCellIndent = FLT_MAX;

    // do not allow to resize widget vertically to less than this number of cells
    int minimalWidgetHeightInCells = INT_MAX;

    MR::Vector4i toothPathColor;
    MR::Vector4i translateToothPathColor;
    MR::Vector4i rotateToothPathColor;
    MR::Vector4i overRestrictedToothPathColor;
    MR::Vector4i overRestrictedTranslateToothPathColor;
    MR::Vector4i overRestrictedRotateToothPathColor;
    MR::Vector4i highlightedToothPathColor;
    MR::Vector4i grayedOutToothPathColor;
    MR::Vector4i noMotionToothPathColor;
    MR::Vector4i popupViolationTriangleColor;
    float toothAxisCenter = FLT_MAX;
    float translationToothAxisCenter = FLT_MAX;
    float rotationToothAxisCenter = FLT_MAX;
    float keyPointInnerRadius = FLT_MAX;
    float keyPointOuterRadius = FLT_MAX;
    float iprHexagonRadius = FLT_MAX;
    // horizontal stretch of the IPR hexagon, so that values of 1 mm and more fit inside
    float iprHexagonWidthQuotient = FLT_MAX;
    float iprFontSize = FLT_MAX;
    MR::Vector4i keyPointStrokeColor;
    MR::Vector4i translateKeyPointInnerColor;
    MR::Vector4i translateKeyPointLetterColor;
    MR::Vector4i rotateKeyPointInnerColor;
    MR::Vector4i rotateKeyPointLetterColor;
    MR::Vector4i iprHexagonColor;
    float pathWidth = FLT_MAX;
    float dashLength = FLT_MAX; // for dashed lines
    float dashGapLength = FLT_MAX; // for dashed lines

    float xfViewHeight = FLT_MAX;
    float xfViewRadius = FLT_MAX;
    MR::Vector4i translationXfViewColor;
    MR::Vector4i rotationXfViewColor;
    MR::Vector4i xfViewTextColor;

    float popupMenuHeaderHeight = FLT_MAX;
    float editValueWidth = FLT_MAX;
    MR::Vector2f setFinalButtonSize;
    MR::Vector2f fitButtonSize;
    MR::Vector2f averageButtonSize;
    float popupViolationTriangleSize = FLT_MAX;

    MLHELPERS_REFLECTED (
        ( "SplitButtonHoverColor", splitButtonHoverColor) ( "SplitButtonWidth", splitButtonWidth) ( "SplitButtonHeight", splitButtonHeight)
        ("TableLeftIndent", tableLeftIndent) ("CellHeight", cellHeight)
        ("CellBorderWidth", cellBorderWidth) ("CellTeethCollisionColor", cellTeethCollisionColor) ("CellTeethLockedColor", cellTeethLockedColor)
        ("CellTeethExtractedColor", cellTeethExtractedColor)
        ("PonticColumnColor", ponticColumnColor)
        ("CellActiveStageColor", cellActiveStageColorDeprecated)
        ("ActiveStageIndexCellIndent", activeStageIndexCellIndent)
        ("MinimalWidgetHeightInCells", minimalWidgetHeightInCells)
        ("ToothPathColor", toothPathColor) ("TranslateToothPathColor", translateToothPathColor) 
        ("RotateToothPathColor", rotateToothPathColor) ("OverRestrictedToothPathColor", overRestrictedToothPathColor)
        ("OverRestrictedTranslateToothPathColor", overRestrictedTranslateToothPathColor) ("OverRestrictedRotateToothPathColor", overRestrictedRotateToothPathColor)
        ("HighlightedToothPathColor", highlightedToothPathColor) ("GrayedOutToothPathColor", grayedOutToothPathColor) ("NoMotionToothPathColor", noMotionToothPathColor)
        ("PopupViolationTriangleColor", popupViolationTriangleColor)
        ("ToothAxisCenter", toothAxisCenter) ("TranslationToothAxisCenter", translationToothAxisCenter) ("RotationToothAxisCenter", rotationToothAxisCenter)
        ("KeyPointInnerRadius", keyPointInnerRadius) ("KeyPointOuterRadius", keyPointOuterRadius) ("IPRHexagonRadius", iprHexagonRadius)
        ("IPRHexagonWidthQuotient", iprHexagonWidthQuotient) ("IPRFontSize", iprFontSize)
        ("KeyPointStrokeColor", keyPointStrokeColor) ("TranslateKeyPointInnerColor", translateKeyPointInnerColor) ("RotateKeyPointInnerColor", rotateKeyPointInnerColor)
        ("TranslateKeyPointLetterColor", translateKeyPointLetterColor) ("RotateKeyPointLetterColor", rotateKeyPointLetterColor)
        ("IPRHexagonColor", iprHexagonColor)
        ("PathWidth", pathWidth) ("DashLength", dashLength) ("DashGapLength", dashGapLength) ("XfViewHeight", xfViewHeight)
        ("XfViewRadius", xfViewRadius) ("TranslationXfViewColor", translationXfViewColor) ("RotationXfViewColor", rotationXfViewColor) ("XfViewTextColor", xfViewTextColor)
        ("PopupMenuHeaderHeight", popupMenuHeaderHeight ) 
        ("EditValueWidth", editValueWidth) ("SetFinalButtonSize", setFinalButtonSize) ("FitButtonSize", fitButtonSize) ("AverageButtonSize", averageButtonSize) ("PopupViolationTriangleSize", popupViolationTriangleSize))
};

StagingWidget::StagingWidgetStyle getStagingWidgetStyle()
{
    const float systemScale = MR::UI::scale();

    auto style = MLHelpers::getConfig<StagingWidget::StagingWidgetStyle, "technical.StagingWidgetStyle">();
    style.tableLeftIndent *= systemScale;
    style.cellHeight *= systemScale;
    style.cellBorderWidth *= systemScale;
    style.keyPointOuterRadius *= systemScale;
    style.keyPointInnerRadius *= systemScale;
    style.iprHexagonRadius *= systemScale;
    // style.iprFontSize should not be scaled!
    // style.iprHexagonWidthQuotient is a ratio, it should not be scaled either
    style.pathWidth *= systemScale;
    style.dashLength *= systemScale;
    style.dashGapLength *= systemScale;
    style.xfViewHeight *= systemScale;
    style.xfViewRadius *= systemScale;
    style.popupMenuHeaderHeight *= systemScale;
    style.setFinalButtonSize *= systemScale;
    style.fitButtonSize *= systemScale;
    style.averageButtonSize *= systemScale;
    style.activeStageIndexCellIndent *= systemScale;
    style.editValueWidth *= systemScale;
    style.popupViolationTriangleSize *= systemScale;
    // the toggle's svg is rasterized at the size it is drawn, and cached per size
    style.splitButtonWidth *= systemScale;
    style.splitButtonHeight *= systemScale;

    return style;
}

struct StagingWidget::DrawContext
{
    const StagingWidgetStyle& style;
    const DataModel::StageController& stageController;
    const std::shared_ptr<DataModel::JawPair>& activeJawPair;
    const JawType activeJawType;
    const MR::Vector2f tablePositionOnCanvas;
    const MR::Vector2f tableSize;
    const MR::Vector2f cellSize;
    const MR::Vector2f scrolledZeroPoint;

    DrawContext(
        const StagingWidgetStyle& style_, const DataModel::StageController& stageController_,
        const std::shared_ptr<DataModel::JawPair>& activeJawPair_, const JawType activeJawType_,
        const MR::Vector2f& tablePositionOnCanvas_, const int teethCount, const MR::Vector2f& canvasSize,
        const MR::Vector2f& canvasScroll = { 0.0f, 0.0f } )
      : style( style_ ), stageController( stageController_ ), activeJawPair( activeJawPair_ ),
        activeJawType( activeJawType_ ), tablePositionOnCanvas( tablePositionOnCanvas_ ),
        tableSize( calcTableSize( canvasSize, style_ ) ),
        cellSize( calcCellSize( canvasSize, style_, teethCount, stageController_.count( activeJawType_ ) ) ),
        scrolledZeroPoint( canvasScroll )
    {}

    const MR::Vector2f calcTableSize( const MR::Vector2f& canvasSize, const StagingWidgetStyle& widgetStyle ) const
    {
        constexpr float cSystemScaleRoundingFix = 2.0f;
        return canvasSize -
            MR::Vector2f{
                widgetStyle.tableLeftIndent + widgetStyle.cellBorderWidth + cSystemScaleRoundingFix,
                widgetStyle.cellBorderWidth + 2.0f };
    }

    const MR::Vector2f calcCellSize(
        const MR::Vector2f& canvasSize, const StagingWidgetStyle& widgetStyle, const int teethCount,
        const int stageCount ) const
    {
        MR::Vector2f result;
        constexpr float cSystemScaleRoundingFix = 2.0f;
        const float cellBorder = widgetStyle.cellBorderWidth;
        const float leftIndent = widgetStyle.tableLeftIndent;
        result.x =
            ( canvasSize.x - ( leftIndent + ( teethCount + 1 ) * cellBorder + cSystemScaleRoundingFix ) ) / teethCount;
        result.y = ( canvasSize.y - ( ( stageCount + 1 ) * cellBorder + cSystemScaleRoundingFix ) ) / stageCount;

        return result;
    }

    MR::Vector2f fromScreentoCanvas( const MR::Vector2f& globalPos ) const
    {
        MR::Vector2f windowPosition = ImGui::GetCurrentWindowRead()->Pos;
        return globalPos - windowPosition - scrolledZeroPoint;
    }

    MR::Vector2f fromCanvasToScreen( const MR::Vector2f& canvasPos ) const
    {
        MR::Vector2f windowPosition = ImGui::GetCurrentWindowRead()->Pos;
        return canvasPos + windowPosition + scrolledZeroPoint;
    }

    float MotionTypeToAxisCenter( const DataModel::ToothMotionType motionType ) const
    {
        float toothAxisCenter = 0.5f;
        switch ( motionType )
        {
        case DataModel::ToothMotionType::All:
            toothAxisCenter = style.toothAxisCenter;
            break;
        case DataModel::ToothMotionType::Translation:
            toothAxisCenter = style.translationToothAxisCenter;
            break;
        case DataModel::ToothMotionType::Rotation:
            toothAxisCenter = style.rotationToothAxisCenter;
            break;
        default:
            break;
        }

        return toothAxisCenter;
    }

    MR::Vector2f calcCellCenterOnCanvas(
        const int toothIndex, const int stageIndex,
        const DataModel::ToothMotionType motionType = DataModel::ToothMotionType::All ) const
    {
        const float toothAxisCenter = MotionTypeToAxisCenter( motionType );
        return tablePositionOnCanvas +
            MR::Vector2f(
                   ( float( toothIndex ) + toothAxisCenter ) * ( cellSize.x + style.cellBorderWidth ),
                   ( float( stageIndex ) + 0.5f ) * ( cellSize.y + style.cellBorderWidth ) );
    }

    MR::Vector2f lineCrossPointOnCanvas( const int toothIndex, const int stageIndex ) const
    {
        return tablePositionOnCanvas +
            MR::Vector2f(
                   ( style.cellBorderWidth + cellSize.x ) * ( float( toothIndex ) ),
                   ( style.cellBorderWidth + cellSize.y ) * stageIndex );
    }

    MR::Vector2f lineBetweenCellsCenterOnCanvas( const int toothIndex, const int stageIndex ) const
    {
        return tablePositionOnCanvas +
            MR::Vector2f(
                   ( style.cellBorderWidth + cellSize.x ) * ( float( toothIndex + 1 ) ),
                   ( float( stageIndex ) + 0.5f ) * ( cellSize.y + style.cellBorderWidth ) );
    }

    unsigned int getLineColor( const DataModel::ToothMotionType motionType, bool overRestricted, bool noMotion ) const
    {
        if ( noMotion )
        {
            return MR::Color( style.noMotionToothPathColor ).getUInt32();
        }

        if ( overRestricted )
        {
            switch ( motionType )
            {
            case DataModel::ToothMotionType::Translation:
                return MR::Color( style.overRestrictedTranslateToothPathColor ).getUInt32();
                break;
            case DataModel::ToothMotionType::Rotation:
                return MR::Color( style.overRestrictedRotateToothPathColor ).getUInt32();
                break;
            case DataModel::ToothMotionType::All:
            default:
                return MR::Color( style.overRestrictedToothPathColor ).getUInt32();
                break;
            }
        }
        else
        {
            switch ( motionType )
            {
            case DataModel::ToothMotionType::Translation:
                return MR::Color( style.translateToothPathColor ).getUInt32();
                break;
            case DataModel::ToothMotionType::Rotation:
                return MR::Color( style.rotateToothPathColor ).getUInt32();
                break;
            case DataModel::ToothMotionType::All:
            default:
                return MR::Color( style.toothPathColor ).getUInt32();
                break;
            }
        }
    }

    int getLineColorPriority( bool overRestricted, bool noMotion ) const
    {
        if ( noMotion )
        {
            return 0;
        }

        if ( overRestricted )
        {
            return 2;
        }

        return 1;
    }

    bool isSectionHovered(
        const ToothPathSection section, std::optional<int> hoveredSectionIndex,
        const CellVerticalPart cellVerticalPartHovered ) const
    {
        bool isSectionHovered = false;
        if ( hoveredSectionIndex.has_value() )
        {
            isSectionHovered =
                section.stage1 < hoveredSectionIndex.value() && hoveredSectionIndex.value() < section.stage2;

            if ( !isSectionHovered )
            {
                isSectionHovered =
                    cellVerticalPartHovered == CellVerticalPart::Lower && section.stage1 == hoveredSectionIndex.value();
            }

            if ( !isSectionHovered )
            {
                isSectionHovered =
                    cellVerticalPartHovered == CellVerticalPart::Upper && section.stage2 == hoveredSectionIndex.value();
            }

            if ( !isSectionHovered )
            {
                isSectionHovered = cellVerticalPartHovered == CellVerticalPart::Upper &&
                    hoveredSectionIndex.value() == 0 && section.stage1 == hoveredSectionIndex.value();
            }
        }

        return isSectionHovered;
    }

    std::string getCaptionText(
        const DataModel::ToothTransformDelta delta, const DataModel::ToothMotionType motionType ) const
    {
        switch ( motionType )
        {
        case DataModel::ToothMotionType::Translation:
            return fmt::format( " {:.1f} mm ", XfUtils::loadXf( delta.transforms ).b.length() );
        case DataModel::ToothMotionType::Rotation:
            return fmt::format( " {:.1f}", delta.minRotationAngle.degrees() ) + "\u00B0 ";
        case DataModel::ToothMotionType::All:
        default:
            return fmt::format(
                       " {:.1f} mm, {:.1f}", XfUtils::loadXf( delta.transforms ).b.length(),
                       delta.minRotationAngle.degrees() ) +
                "\u00B0 ";
        }
    }
};

struct StagingWidget::DrawCanvasContext : public StagingWidget::DrawContext
{
    ImDrawList* canvasDrawList;

    DrawCanvasContext(
        const StagingWidgetStyle& style_, const DataModel::StageController& stageController_,
        const std::shared_ptr<DataModel::JawPair>& activeJawPair_, const JawType activeJawType_,
        const MR::Vector2f& tablePositionOnCanvas_, const int teethCount, const MR::Vector2f& canvasSize,
        const MR::Vector2f& canvasScroll, ImDrawList* canvasDrawList_ )
      : DrawContext(
            style_, stageController_, activeJawPair_, activeJawType_, tablePositionOnCanvas_, teethCount, canvasSize,
            canvasScroll ),
        canvasDrawList( canvasDrawList_ )
    {}
};

namespace
{
StagingWidget* sInstance{ nullptr };
}

StagingWidget* StagingWidget::instance()
{
    return sInstance;
}

StagingWidget::StagingWidget() : PluginParent( "Staging Widget" )
{
    assert( sInstance == nullptr );
    sInstance = this;
}

StagingWidget::~StagingWidget()
{
    sInstance = nullptr;
}

std::string StagingWidget::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkTeethExists = DataModel::checkTeethExists( DataModel::getActiveJawPair() ); !checkTeethExists )
        return checkTeethExists.error();
    return {};
}

float StagingWidget::desiredCanvasHeight() const
{
    const StagingWidget::StagingWidgetStyle style = getStagingWidgetStyle();
    const auto& stageController = DataModel::StageController::instance();
    float desiredHeight = stageController.count( activeJawType_ ) * style.cellHeight +
        ( stageController.count( activeJawType_ ) + 1 ) * style.cellBorderWidth;

    return desiredHeight;
}

float StagingWidget::minimalCanvasHeight() const
{
    const StagingWidget::StagingWidgetStyle style = getStagingWidgetStyle();
    const auto& stageController = DataModel::StageController::instance();

    const int minimalCellsCount = std::min( style.minimalWidgetHeightInCells, stageController.count( activeJawType_ ) );
    const float minimalCanvasHeight =
        minimalCellsCount * style.cellHeight + ( stageController.count( activeJawType_ ) + 1 ) * style.cellBorderWidth;

    return minimalCanvasHeight;
}

float StagingWidget::calcHeightOfNonCanvasUI() const
{
    const StagingWidget::StagingWidgetStyle style = getStagingWidgetStyle();

    // measured under the style the numbers and the toggles are drawn with: its font and its spacing
    const HelpersUI::WithStyle tableStyle( cTableStyle );
    const float spacing = ImGui::GetStyle().ItemSpacing.y;
    const float teethIdsHeight = ImGui::GetFontSize() + spacing;

    const float splitButtonsHeight = style.splitButtonHeight + spacing;

    const float desiredWidgetHeight = teethIdsHeight + splitButtonsHeight;

    return desiredWidgetHeight;
}

void StagingWidget::setViewportSize( const MR::Vector2f& viewportSize )
{
    viewportSize_ = viewportSize;
}

void StagingWidget::connectListenersOnEnable_()
{
    connect( MR::Viewer::instance() );
}

void StagingWidget::disconnectListenersOnDisable_()
{
    disconnect();
}

void StagingWidget::connectDataOnEnable_()
{
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            const auto& activeJawPair = DataModel::getActiveJawPair();

            switch ( event.type() )
            {
            case Event::Type::JawPairChanged:
                {
                    rebuildCache_( activeJawPair );
                }
                break;
            case Event::Type::ObjectAdded:
                {
                    if ( const auto data = reinterpret_cast<EventDataObjectAdded*>( event.data() ) )
                        if ( std::dynamic_pointer_cast<DataModel::Tooth>( data->object ) )
                            rebuildCache_( activeJawPair );
                }
                break;
            case Event::Type::ObjectRemoved:
                {
                    if ( const auto data = reinterpret_cast<EventDataObjectRemoved*>( event.data() ) )
                        if ( std::dynamic_pointer_cast<DataModel::Tooth>( data->object ) )
                            rebuildCache_( activeJawPair );
                }
                break;
            case Event::Type::TeethStatusChanged:
                {
                    calcStageIntersections_( JawType::Upper );
                    calcStageIntersections_( JawType::Lower );
                    caseCache_[JawType::Upper].teethPaths.clear();
                    caseCache_[JawType::Lower].teethPaths.clear();
                    break;
                }
            case Event::Type::TeethMeshChanged:
            case Event::Type::TeethStagingChanged:
            case Event::Type::PonticsStagingChanged:
            case Event::Type::IPR_Changed:
                {
                    calcStageIntersections_( JawType::Upper );
                    calcStageIntersections_( JawType::Lower );

                    // TODO: here we can optimise by clearing and recomputing cache only
                    // for teeth which stages changed. Although, for now it works fast
                    // enough without it.
                    caseCache_[JawType::Upper].teethPaths.clear();
                    caseCache_[JawType::Lower].teethPaths.clear();

                    deltasUpdateNeeded_ = true;
                    MR::incrementForceRedrawFrames( 2 );
                    break;
                }
            default:
                break;
            }
        } );
}

void StagingWidget::disconnectDataOnDisable_()
{
    dataConnection_.disconnect();
}

bool StagingWidget::onSmilePluginEnable_()
{
    const auto& activeJawPair = DataModel::getActiveJawPair();
    const auto teeth = DataModel::getTeeth( activeJawPair );
    for ( const auto& tooth : teeth )
    {
        if ( ( *tooth )->getStages().empty() )
        {
            ( *tooth )->getStages().initStages();
        }
    }

    rebuildCache_( activeJawPair );

    return true;
}

void StagingWidget::rebuildCache_( const std::shared_ptr<DataModel::JawPair>& activeJawPair )
{
    fillCacheWithTeethIndexes_( activeJawPair, JawType::Upper );
    fillCacheWithTeethIndexes_( activeJawPair, JawType::Lower );
    calcStageIntersections_( JawType::Upper );
    calcStageIntersections_( JawType::Lower );
    caseCache_[JawType::Upper].teethPaths.clear();
    caseCache_[JawType::Lower].teethPaths.clear();
}

bool StagingWidget::onSmilePluginDisable_()
{
    hoveredSplitButtonId_ = -1;
    return true;
}

void StagingWidget::drawTeethId_( const DrawContext& ctx )
{
    // The font and the colour of the numbers are the style's, and its spacing puts the row right over the split
    // toggles: the gap is taken when the last number is submitted
    const HelpersUI::WithStyle tableStyle( cTableStyle );

    for ( int i = 0; i < caseCache_[activeJawType_].tids.size(); ++i )
    {
        const auto& tid = caseCache_[activeJawType_].tids[i];
        const std::string tidStr = toString( tid );
        const float xShift = 0.5f * ( ImGui ::CalcTextSize( tidStr.c_str() ).x );

        ImGui::SetCursorPosX(
            ImGui::GetCurrentWindowRead()->WindowPadding.x + ctx.calcCellCenterOnCanvas( i, 0 ).x - xShift );
        ImGui::Text( "%s", tidStr.c_str() );

        if ( tid != caseCache_[activeJawType_].tids.back() )
        {
            ImGui::SameLine();
        }
    }
}

void StagingWidget::drawSplitButtons_( const DrawContext& ctx )
{
    // the table starts the same gap under the toggles as the toggles stand under the numbers: the spacing of the style
    const HelpersUI::WithStyle tableStyle( cTableStyle );

    for ( int i = 0; i < caseCache_[activeJawType_].tids.size(); ++i )
    {
        const auto& tid = caseCache_[activeJawType_].tids[i];

        std::shared_ptr<DataModel::Tooth> tooth = DataModel::getTooth( DataModel::getActiveJawPair(), tid );
        if ( !tooth )
            continue;
        bool doSplitMovement = tooth->getStagesSplitFlag();

        MR::Vector2f iconSize = MR::Vector2f( ctx.style.splitButtonWidth, ctx.style.splitButtonHeight );
        std::string splitControlText = std::string( "##StagingWidgetSplitCheckbox_" ) + std::to_string( i );
        const float xShift = 0.5f * iconSize.x;

        ImGui::SetCursorPosX(
            ImGui::GetCurrentWindowRead()->WindowPadding.x + ctx.calcCellCenterOnCanvas( i, 0 ).x - xShift );

        bool hovered = false;
        if ( i == hoveredSplitButtonId_ )
        {
            hovered = true;
            hoveredSplitButtonId_ = -1;
        }

        ImVec4 hoverColor = MR::Color( ctx.style.splitButtonHoverColor );
        ImGui::BeginDisabled( tooth->allowsScalingXf() );
        if ( ImGuiHelpers::imagePushButton(
                 splitControlText.c_str(), iconSize, doSplitMovement, hovered, cSplitMovementOffIcon,
                 cSplitMovementOnIcon, hoverColor ) )
        {
            doSplitMovement = !doSplitMovement;

            Logs::info(
                "Split Translation/Rotation {} for tooth {}", doSplitMovement ? "on" : "off", ::toString( tid ) );

            tooth->setStagesSplitFlag( doSplitMovement );
            calcTeethPaths_( ctx );
        }
        ImGui::EndDisabled();

        if ( ImGui::IsItemHovered() )
        {
            hoveredSplitButtonId_ = i;
        }

        if ( tid != caseCache_[activeJawType_].tids.back() )
        {
            ImGui::SameLine();
        }
    }
}

void StagingWidget::drawStageIndexes_( const DrawCanvasContext& ctx )
{
    // AddText without a font of its own draws with the current one, the font of the style included; the look of the
    // numbers is taken from the style once a frame rather than once a stage
    const HelpersUI::WithStyle tableStyle( cTableStyle );
    const auto& imguiStyle = ImGui::GetStyle();
    const ImU32 activeFill = ImGui::GetColorU32( ImGuiCol_TableRowBg );
    const ImU32 hoveredFill = ImGui::GetColorU32( ImGuiCol_HeaderHovered );
    const ImU32 outlineColor = ImGui::GetColorU32( ImGuiCol_Border );
    const float outlineThickness = imguiStyle.FrameBorderSize;
    const float rounding = imguiStyle.FrameRounding;
    const ImU32 numberColor = ImGui::GetColorU32( ImGuiCol_Text );
    const float indent = ctx.style.activeStageIndexCellIndent;
    const int activeIndex = ctx.stageController.getActive().index;

    for ( int stageIndex = 0; stageIndex < ctx.stageController.count( ctx.activeJawType ); ++stageIndex )
    {
        const std::string stageStr = std::to_string( stageIndex );
        const auto crossPoint1 = ctx.calcCellCenterOnCanvas( 0, stageIndex );
        const auto textSize = ImGui::CalcTextSize( stageStr.c_str() );
        const float xShift = ( ctx.style.tableLeftIndent - textSize.x ) * 0.5f;
        const float yShift = textSize.y * 0.5f;

        const auto canvasPos = MR::Vector2f( xShift, crossPoint1.y - yShift );
        const auto screenPos = ctx.fromCanvasToScreen( canvasPos );

        // The cell of the number: the column left of the table, from the edge of the canvas to the first grid line.
        // Not a cell width to the left of that line, which ran past the edge once the column became narrower
        const ImVec2 numberCellMin =
            convertToIm( ctx.fromCanvasToScreen( { 0.f, ctx.lineCrossPointOnCanvas( 0, stageIndex ).y } ) ) +
            ImVec2{ indent, indent };
        const ImVec2 numberCellMax =
            convertToIm( ctx.fromCanvasToScreen( ctx.lineCrossPointOnCanvas( 0, stageIndex + 1 ) ) ) +
            ImVec2{ -indent, -indent };

        // The active number is filled and outlined. Every number whose menu opens by a right click is outlined at
        // all times, so it reads as clickable; the one under the mouse is filled as a cell is whose menu opens
        const bool active = stageIndex == activeIndex;
        const bool hovered = isStageNumberUnderMouse_( stageIndex );
        // as isStageNumberUnderMouse_: not the initial model, not read only
        const bool menuOpens = !readOnly_ && 0 < stageIndex;
        if ( active )
            ctx.canvasDrawList->AddRectFilled( numberCellMin, numberCellMax, activeFill, rounding );
        if ( hovered )
            ctx.canvasDrawList->AddRectFilled( numberCellMin, numberCellMax, hoveredFill, rounding );
        if ( active || menuOpens )
            ctx.canvasDrawList->AddRect(
                numberCellMin, numberCellMax, outlineColor, rounding, ImDrawFlags_None, outlineThickness );

        ctx.canvasDrawList->AddText( convertToIm( screenPos ), numberColor, stageStr.c_str() );
    }
}

void StagingWidget::drawTableBackground_( const DrawCanvasContext& ctx )
{
    ctx.canvasDrawList->AddRectFilled(
        convertToIm( ctx.fromCanvasToScreen( ctx.tablePositionOnCanvas ) ),
        convertToIm( ctx.fromCanvasToScreen( ctx.tablePositionOnCanvas + ctx.tableSize ) ),
        sTableColor( ImGuiCol_FrameBg ) );
}

void StagingWidget::drawCellsBackground_( const DrawCanvasContext& ctx )
{
    const int stageCount = ctx.stageController.count( ctx.activeJawType );
    for ( int i = 0; i < caseCache_[activeJawType_].tids.size(); ++i )
    {
        if ( !caseCache_[activeJawType_].tids[i].isPontic() )
            continue;
        ctx.canvasDrawList->AddRectFilled(
            convertToIm( ctx.fromCanvasToScreen( ctx.lineCrossPointOnCanvas( i, 0 ) ) ),
            convertToIm( ctx.fromCanvasToScreen( ctx.lineCrossPointOnCanvas( i + 1, stageCount ) ) ),
            ctx.style.ponticColumnColor.getUInt32() );
    }

    const unsigned int lockedColor = ctx.style.cellTeethLockedColor.getUInt32();
    const unsigned int extractedColor = ctx.style.cellTeethExtractedColor.getUInt32();
    auto fillColumnRange = [&]( int i, int fromStage, int toStage, unsigned int color )
    {
        ctx.canvasDrawList->AddRectFilled(
            convertToIm( ctx.fromCanvasToScreen( ctx.lineCrossPointOnCanvas( i, fromStage ) ) ),
            convertToIm( ctx.fromCanvasToScreen( ctx.lineCrossPointOnCanvas( i + 1, toStage ) ) ), color );
    };
    for ( int i = 0; i < caseCache_[activeJawType_].tids.size(); ++i )
    {
        const auto& tid = caseCache_[activeJawType_].tids[i];

        // locked layer: whole column when the tooth is locked for editing
        if ( !DataModel::isToothMovable( ctx.activeJawPair, tid ) )
            fillColumnRange( i, 0, stageCount, lockedColor );

        // extracted/absent layer: stages where the tooth is not present (overlays the locked layer)
        const auto presence = DataModel::getToothPresenceStageRange( ctx.activeJawPair, tid );
        if ( !presence )
        {
            fillColumnRange( i, 0, stageCount, extractedColor );
        }
        else
        {
            if ( presence->first > 0 )
                fillColumnRange( i, 0, presence->first, extractedColor );
            if ( presence->second + 1 < stageCount )
                fillColumnRange( i, presence->second + 1, stageCount, extractedColor );
        }
    }

    for ( int stageIndex = 0; stageIndex < ctx.stageController.count( ctx.activeJawType ) &&
          stageIndex < caseCache_[activeJawType_].stageIntersections.size();
          ++stageIndex )
    {
        const auto& teethContacts = caseCache_[activeJawType_].stageIntersections[stageIndex];

        for ( int i = 0; i + 1 < caseCache_[activeJawType_].tids.size(); ++i )
        {
            const auto& tid = caseCache_[activeJawType_].tids[i];
            bool intersects = teethContacts.contains( tid ) ? teethContacts.at( tid ) : false;

            if ( intersects )
            {
                ctx.canvasDrawList->AddRectFilled(
                    convertToIm( ctx.fromCanvasToScreen( ctx.lineCrossPointOnCanvas( i, stageIndex ) ) ),
                    convertToIm( ctx.fromCanvasToScreen( ctx.lineCrossPointOnCanvas( i + 1, stageIndex + 1 ) ) ),
                    ctx.style.cellTeethCollisionColor.getUInt32() );

                ctx.canvasDrawList->AddRectFilled(
                    convertToIm( ctx.fromCanvasToScreen( ctx.lineCrossPointOnCanvas( i + 1, stageIndex ) ) ),
                    convertToIm( ctx.fromCanvasToScreen( ctx.lineCrossPointOnCanvas( i + 2, stageIndex + 1 ) ) ),
                    ctx.style.cellTeethCollisionColor.getUInt32() );
            }
        }
    }
}

void StagingWidget::drawActiveStageCells_( const DrawCanvasContext& ctx )
{
    ctx.canvasDrawList->AddRectFilled(
        convertToIm( ctx.fromCanvasToScreen( ctx.lineCrossPointOnCanvas( 0, ctx.stageController.getActive().index ) ) ),
        convertToIm( ctx.fromCanvasToScreen( ctx.lineCrossPointOnCanvas(
            static_cast<int>( caseCache_[activeJawType_].tids.size() ), ctx.stageController.getActive().index + 1 ) ) ),
        sTableColor( ImGuiCol_TableRowBg ) );
}

void StagingWidget::drawHoveredCellFill_( const DrawCanvasContext& ctx )
{
    // Only where a right click opens the menu of the cell: off the path of the tooth, which opens the key point window
    // instead, past the initial model and not in a read-only table
    if ( readOnly_ || controls_.popupType != PopupType::None || !controls_.isToothHovered ||
         !controls_.isStageHovered || controls_.hoveredStageIndex <= 0 ||
         ( toothPathsVisible_ && controls_.isToothPathHovered ) )
        return;
    const int tooth = controls_.hoveredToothIndex;
    const int stage = controls_.hoveredStageIndex;
    ctx.canvasDrawList->AddRectFilled(
        convertToIm( ctx.fromCanvasToScreen( ctx.lineCrossPointOnCanvas( tooth, stage ) ) ),
        convertToIm( ctx.fromCanvasToScreen( ctx.lineCrossPointOnCanvas( tooth + 1, stage + 1 ) ) ),
        sTableColor( ImGuiCol_HeaderHovered ) );
}

bool StagingWidget::isStageNumberUnderMouse_( const int stageIndex ) const
{
    // only where the menu opens: not on the initial model, not read only, and not while a menu is up
    return !readOnly_ && 0 < stageIndex && stageIndex == controls_.hoveredStageIndex &&
        controls_.isStageNumberHovered && controls_.isStageHovered && controls_.popupType == PopupType::None;
}

void StagingWidget::drawCellsBorders_( const DrawCanvasContext& ctx )
{
    const ImU32 gridColor = sTableColor( ImGuiCol_TableBorderLight );
    for ( int stageIndex = 0; stageIndex <= ctx.stageController.count( ctx.activeJawType ); ++stageIndex )
    {
        const auto crossPoint1 = ctx.lineCrossPointOnCanvas( 0, stageIndex );
        const auto crossPoint2 =
            ctx.lineCrossPointOnCanvas( static_cast<int>( caseCache_[activeJawType_].tids.size() ), stageIndex );
        // TODO Pavel Pestov: do not draw not visible lines
        ctx.canvasDrawList->AddLine(
            convertToIm( ctx.fromCanvasToScreen( crossPoint1 ) ), convertToIm( ctx.fromCanvasToScreen( crossPoint2 ) ),
            gridColor, ctx.style.cellBorderWidth );
    }

    for ( int toothIndex = 0; toothIndex <= caseCache_[activeJawType_].tids.size(); ++toothIndex )
    {
        const auto crossPoint1 = ctx.lineCrossPointOnCanvas( toothIndex, 0 );
        const auto crossPoint2 =
            ctx.lineCrossPointOnCanvas( toothIndex, ctx.stageController.count( ctx.activeJawType ) );

        // TODO Pavel Pestov: simple lines in visible area
        ctx.canvasDrawList->AddLine(
            convertToIm( ctx.fromCanvasToScreen( crossPoint1 ) ), convertToIm( ctx.fromCanvasToScreen( crossPoint2 ) ),
            gridColor, ctx.style.cellBorderWidth );
    }
}

void StagingWidget::drawHoveredCellsBorder_( const DrawCanvasContext& ctx )
{
    if ( controls_.isStageHovered && controls_.isToothHovered )
    {
        const auto crossPoint1 = ctx.lineCrossPointOnCanvas( 0, controls_.hoveredStageIndex );
        const auto crossPoint2 = ctx.lineCrossPointOnCanvas(
            static_cast<int>( caseCache_[activeJawType_].tids.size() ), controls_.hoveredStageIndex + 1 );
        ctx.canvasDrawList->AddRect(
            convertToIm( ctx.fromCanvasToScreen( crossPoint1 ) ),
            convertToIm( ctx.fromCanvasToScreen( crossPoint2 + MR::Vector2f( 1.0f, 1.0f ) ) ),
            sTableColor( ImGuiCol_TableBorderStrong ), 0.0f, ImDrawFlags_None, ctx.style.cellBorderWidth );
    }
}

void StagingWidget::drawTeethPaths_( const DrawCanvasContext& ctx )
{
    if ( !toothPathsVisible_ )
    {
        return;
    }

    if ( caseCache_[activeJawType_].teethPaths.size() != caseCache_[activeJawType_].tids.size() )
    {
        calcTeethPaths_( ctx );
    }
    else if ( controls_.isSelected || controls_.isGroupShiftActivated_ )
    {
        // recalculate teethpaths while user drags the selected keyframe
        // or the group of keyframes

        // TODO: add IPR indicators to cache to show them during movement

        std::shared_ptr<DataModel::Tooth> tooth = DataModel::getTooth(
            DataModel::getActiveJawPair(), caseCache_[activeJawType_].tids[controls_.selectedToothIndex] );
        bool doSplitMovement = tooth->getStagesSplitFlag();

        if ( doSplitMovement )
        {
            if ( controls_.selectedMotionType == DataModel::ToothMotionType::Translation )
            {
                caseCache_[activeJawType_].teethTranslatePaths[controls_.selectedToothIndex] =
                    calcToothPath_( ctx, controls_.selectedToothIndex, DataModel::ToothMotionType::Translation );
            }
            else if ( controls_.selectedMotionType == DataModel::ToothMotionType::Rotation )
            {
                caseCache_[activeJawType_].teethRotatePaths[controls_.selectedToothIndex] =
                    calcToothPath_( ctx, controls_.selectedToothIndex, DataModel::ToothMotionType::Rotation );
            }
        }
        else
        {
            caseCache_[activeJawType_].teethPaths[controls_.selectedToothIndex] =
                calcToothPath_( ctx, controls_.selectedToothIndex, DataModel::ToothMotionType::All );
        }
    }

    for ( int i = 0; i < caseCache_[activeJawType_].tids.size(); ++i )
    {
        const ToothID toothId = caseCache_[activeJawType_].tids[i];

        std::optional<int> highligtedSectionIndex;
        if ( controls_.isToothPathHovered && controls_.hoveredToothIndex == i )
        {
            highligtedSectionIndex = controls_.hoveredStageIndex;
        }

        const auto tooth = DataModel::getTooth( DataModel::getActiveJawPair(), toothId );
        bool doSplit = tooth->getStagesSplitFlag();

        if ( doSplit )
        {
            bool isTranslation = ( controls_.hoveredMotionType == DataModel::ToothMotionType::Translation );
            std::optional<int> highlightedTranslationIndex = isTranslation ? highligtedSectionIndex : std::nullopt;
            drawToothPath_(
                ctx, caseCache_[activeJawType_].teethTranslatePaths[i], DataModel::ToothMotionType::Translation,
                highlightedTranslationIndex );

            bool isRotation = ( controls_.hoveredMotionType == DataModel::ToothMotionType::Rotation );
            std::optional<int> highlightedRotationIndex = isRotation ? highligtedSectionIndex : std::nullopt;
            drawToothPath_(
                ctx, caseCache_[activeJawType_].teethRotatePaths[i], DataModel::ToothMotionType::Rotation,
                highlightedRotationIndex );
        }
        else
        {
            drawToothPath_(
                ctx, caseCache_[activeJawType_].teethPaths[i], DataModel::ToothMotionType::All,
                highligtedSectionIndex );
        }
    }

    for ( int i = 0; i < caseCache_[activeJawType_].tids.size(); ++i )
    {
        const ToothID toothId = caseCache_[activeJawType_].tids[i];
        const auto tooth = DataModel::getTooth( DataModel::getActiveJawPair(), toothId );
        bool doSplit = tooth->getStagesSplitFlag();

        if ( doSplit )
        {
            if ( controls_.hoveredMotionType == DataModel::ToothMotionType::Translation )
            {
                drawToothPathCaption_(
                    ctx, caseCache_[activeJawType_].teethTranslatePaths[i], toothId,
                    DataModel::ToothMotionType::Translation );
            }
            else if ( controls_.hoveredMotionType == DataModel::ToothMotionType::Rotation )
            {
                drawToothPathCaption_(
                    ctx, caseCache_[activeJawType_].teethRotatePaths[i], toothId,
                    DataModel::ToothMotionType::Rotation );
            }
        }
        else
        {
            drawToothPathCaption_(
                ctx, caseCache_[activeJawType_].teethPaths[i], toothId, DataModel::ToothMotionType::All );
        }
    }
}

void StagingWidget::drawCellsTooltips_( const DrawCanvasContext& )
{
    if ( controls_.popupType == PopupType::None && controls_.isToothHovered && controls_.isStageHovered )
    {
        ToothID hoveredToothId = caseCache_[activeJawType_].tids[controls_.hoveredToothIndex];
        if ( !DataModel::isToothMovable( DataModel::getActiveJawPair(), hoveredToothId ) )
        {
            const auto extractionStage =
                DataModel::getToothExtractionStage( DataModel::getActiveJawPair(), hoveredToothId );
            const std::string tooltip = ToothStatusLabels::name(
                DataModel::getToothStatus( DataModel::getActiveJawPair(), hoveredToothId ), extractionStage );

            ToothStatusLabels::name( ToothChartStatus::Extracted, extractionStage );
            ImVec2 mousePosition = ImGui::GetMousePos();
            ImGui::SetCursorScreenPos( mousePosition );
            ImGui::Dummy( { 1.f, 1.f } );
            SI::UI::setInfoTooltipIfHovered( tooltip.c_str() );
        }
    }
}

void StagingWidget::drawIprIndicators_( const DrawCanvasContext& ctx )
{
    if ( !iprVisible_ )
    {
        return;
    }

    const auto jawPair = DataModel::getActiveJawPair();
    const float menuScaling = MR::UI::scale();

    for ( int i = 0; i + 1 < caseCache_[activeJawType_].tids.size(); ++i )
    {
        const auto& toothId = caseCache_[activeJawType_].tids[i];
        const auto& nextToothId = caseCache_[activeJawType_].tids[i + 1];

        const DataModel::ToothPairId pairId = sMakeOrderedPair( toothId, nextToothId );

        const int numStages = DataModel::StageController::instance().count();
        for ( int stage = 0; stage < numStages; ++stage )
        {
            auto maybeIpr = TeethIPRUtils::getIPRForStage( *jawPair, pairId, stage );
            if ( maybeIpr.has_value() )
            {
                int stageNumber = maybeIpr.value().stageNumber;
                assert( stage == stageNumber );

                if ( controls_.isIprSelected )
                {
                    if ( stageNumber == controls_.selectedStageIndex && controls_.selectedIprToothIndex == i )
                    {
                        stageNumber = controls_.hoveredStageIndex;
                    }
                }

                MR::Vector2f canvasPoint = ctx.lineBetweenCellsCenterOnCanvas( i, stageNumber );
                auto position = convertToIm( ctx.fromCanvasToScreen( canvasPoint ) );
                position.x = std::round( position.x );
                position.y = std::round( position.y );

                // draw hexagon
                const auto hexagonColor = MR::Color( ctx.style.iprHexagonColor ).getUInt32();
                const ImVec2 hexagonRadius(
                    ctx.style.iprHexagonWidthQuotient * ctx.style.iprHexagonRadius, ctx.style.iprHexagonRadius );

                // This looks better than svg
                HelpersUI::Gui2D::drawHexagon(
                    ImGui::GetWindowDrawList(), position, hexagonRadius, hexagonColor, 1.f * menuScaling );

                // draw value
                const float iprValue = maybeIpr.value().iprValue;
                std::string textValue = std::format( "{:.1f}", iprValue ); // ipr value is always positive
                if ( iprValue < 1.f )
                    textValue = textValue.substr( 1 ); // remove leading 0

                ImGui::PushFont( NULL, ctx.style.iprFontSize );
                HelpersUI::Gui2D::drawCenteredText(
                    ctx.canvasDrawList, position, textValue.c_str(), MR::Color::black().getUInt32() );

                ImGui::PopFont();
            }
        }
    }
}

void StagingWidget::drawToothPath_(
    const DrawCanvasContext& ctx, const std::vector<ToothPathSection>& toothPath, DataModel::ToothMotionType motionType,
    std::optional<int> highligtedSectionIndex )
{
    if ( toothPath.empty() )
    {
        return;
    }

    // draw outer circles in key frames
    drawKeyPoints_( ctx, toothPath, motionType, true, highligtedSectionIndex );

    // draw lines
    for ( const auto& section : toothPath )
    {
        const bool isSectionHighlighted =
            ctx.isSectionHovered( section, highligtedSectionIndex, controls_.cellVerticalPartHovered );

        auto sectionColor = section.color;
        if ( isSectionHighlighted )
            sectionColor = MR::Color( ctx.style.highlightedToothPathColor ).getUInt32();
        else if ( controls_.popupType == PopupType::OffsetValues )
            sectionColor = MR::Color( ctx.style.grayedOutToothPathColor ).getUInt32();

        if ( section.filterOn )
        {
            HelpersUI::Gui2D::drawDashedLine(
                ctx.canvasDrawList, ctx.fromCanvasToScreen( section.pointOnCanvas1 ),
                ctx.fromCanvasToScreen( section.pointOnCanvas2 ), sectionColor, ctx.style.pathWidth,
                ctx.style.dashLength, ctx.style.dashGapLength );
        }
        else
        {
            ctx.canvasDrawList->AddLine(
                convertToIm( ctx.fromCanvasToScreen( section.pointOnCanvas1 ) ),
                convertToIm( ctx.fromCanvasToScreen( section.pointOnCanvas2 ) ), sectionColor, ctx.style.pathWidth );
        }
    }

    // draw inner circles in key frames
    drawKeyPoints_( ctx, toothPath, motionType, false, highligtedSectionIndex );
}

void StagingWidget::drawKeyPoints_(
    const DrawCanvasContext& ctx, const std::vector<ToothPathSection>& toothPath, DataModel::ToothMotionType motionType,
    bool isOuter, std::optional<int> highligtedSectionIndex )
{
    float keyPointRadius = isOuter ? ctx.style.keyPointOuterRadius : ctx.style.keyPointInnerRadius;
    unsigned int highlightColor = MR::Color( ctx.style.highlightedToothPathColor ).getUInt32();
    unsigned int grayedOutColor = MR::Color( ctx.style.grayedOutToothPathColor ).getUInt32();

    bool offsetValuesPopupOpened = ( controls_.popupType == PopupType::OffsetValues );

    if ( motionType == DataModel::ToothMotionType::All )
    {
        unsigned int outerColor = MR::Color( ctx.style.keyPointStrokeColor ).getUInt32();

        // first keypoint
        {
            bool isFirstKeyPointHighlighted =
                ctx.isSectionHovered( *toothPath.begin(), highligtedSectionIndex, controls_.cellVerticalPartHovered );
            unsigned int innerColor = offsetValuesPopupOpened ? grayedOutColor : toothPath.begin()->color;
            innerColor = isFirstKeyPointHighlighted ? highlightColor : innerColor;
            ctx.canvasDrawList->AddCircleFilled(
                convertToIm( ctx.fromCanvasToScreen( toothPath.begin()->pointOnCanvas1 ) ), keyPointRadius,
                isOuter ? outerColor : innerColor );
        }

        // intermediate keypoints
        for ( auto it = toothPath.begin(); it != toothPath.end() - 1; ++it )
        {
            auto nextIt = it + 1;

            bool isThisSectionHighlighted =
                ctx.isSectionHovered( *it, highligtedSectionIndex, controls_.cellVerticalPartHovered );
            bool isNextSectionHighlighted =
                ctx.isSectionHovered( *nextIt, highligtedSectionIndex, controls_.cellVerticalPartHovered );
            bool isKeyPointHighlighted = isThisSectionHighlighted || isNextSectionHighlighted;

            unsigned int prioritisedInnerColor = it->colorPriority < nextIt->colorPriority ? nextIt->color : it->color;
            prioritisedInnerColor = offsetValuesPopupOpened ? grayedOutColor : prioritisedInnerColor;
            prioritisedInnerColor = isKeyPointHighlighted ? highlightColor : prioritisedInnerColor;

            unsigned int keyPointColor = isOuter ? outerColor : prioritisedInnerColor;

            ctx.canvasDrawList->AddCircleFilled(
                convertToIm( ctx.fromCanvasToScreen( it->pointOnCanvas2 ) ), keyPointRadius, keyPointColor );
        }

        // last keypoint
        {
            bool isLastKeyPointHighlighted =
                ctx.isSectionHovered( *toothPath.rbegin(), highligtedSectionIndex, controls_.cellVerticalPartHovered );
            unsigned int innerColor = offsetValuesPopupOpened ? grayedOutColor : toothPath.rbegin()->color;
            innerColor = isLastKeyPointHighlighted ? highlightColor : innerColor;
            ctx.canvasDrawList->AddCircleFilled(
                convertToIm( ctx.fromCanvasToScreen( toothPath.rbegin()->pointOnCanvas2 ) ), keyPointRadius,
                isOuter ? outerColor : innerColor );
        }
    }
    else
    {
        unsigned int fillColor = ( motionType == DataModel::ToothMotionType::Translation )
            ? MR::Color( ctx.style.translateKeyPointInnerColor ).getUInt32()
            : MR::Color( ctx.style.rotateKeyPointInnerColor ).getUInt32();
        unsigned int letterColor = ( motionType == DataModel::ToothMotionType::Translation )
            ? MR::Color( ctx.style.translateKeyPointLetterColor ).getUInt32()
            : MR::Color( ctx.style.rotateKeyPointLetterColor ).getUInt32();

        auto drawLetter = [isOuter, motionType, letterColor, &ctx]( const ImVec2& center )
        {
            if ( !isOuter )
            {
                const std::string letter = ( motionType == DataModel::ToothMotionType::Translation ) ? "M" : "R";
                ImGui::PushFont( NULL, 0.4f * ImGui::GetFontSize() );
                const auto textSize = ImGui::CalcTextSize( letter.c_str() );
                ctx.canvasDrawList->AddText( center - 0.5f * textSize + ImVec2( 1, 1 ), letterColor, letter.c_str() );
                ImGui::PopFont();
            }
        };

        // first keypoint
        {
            const ImVec2 keyPointCenter = convertToIm( ctx.fromCanvasToScreen( toothPath.begin()->pointOnCanvas1 ) );
            bool isFirstKeyPointHighlighted =
                ctx.isSectionHovered( *toothPath.begin(), highligtedSectionIndex, controls_.cellVerticalPartHovered );
            unsigned int outerColor = offsetValuesPopupOpened ? grayedOutColor : toothPath.rbegin()->color;
            outerColor = isFirstKeyPointHighlighted ? highlightColor : outerColor;

            ctx.canvasDrawList->AddCircleFilled( keyPointCenter, keyPointRadius, isOuter ? outerColor : fillColor );
            drawLetter( keyPointCenter );
        }

        // intermediate keypoints
        for ( auto it = toothPath.begin(); it != toothPath.end() - 1; ++it )
        {
            auto nextIt = it + 1;

            bool isThisHighlighted =
                ctx.isSectionHovered( *it, highligtedSectionIndex, controls_.cellVerticalPartHovered );
            bool isNextHighlighted =
                ctx.isSectionHovered( *nextIt, highligtedSectionIndex, controls_.cellVerticalPartHovered );

            bool isHighlighted = isThisHighlighted || isNextHighlighted;

            unsigned int prioritisedInnerColor = it->colorPriority < nextIt->colorPriority ? nextIt->color : it->color;
            prioritisedInnerColor = offsetValuesPopupOpened ? grayedOutColor : prioritisedInnerColor;
            prioritisedInnerColor = isHighlighted ? highlightColor : prioritisedInnerColor;
            unsigned int keyPointColor = isOuter ? prioritisedInnerColor : fillColor;

            const ImVec2 keyPointCenter = convertToIm( ctx.fromCanvasToScreen( it->pointOnCanvas2 ) );

            ctx.canvasDrawList->AddCircleFilled( keyPointCenter, keyPointRadius, keyPointColor );
            drawLetter( keyPointCenter );
        }

        // last keypoint
        {
            bool isLastKeyPointHighlighted =
                ctx.isSectionHovered( *toothPath.rbegin(), highligtedSectionIndex, controls_.cellVerticalPartHovered );
            unsigned int innerColor = offsetValuesPopupOpened ? grayedOutColor : toothPath.rbegin()->color;
            innerColor = isLastKeyPointHighlighted ? highlightColor : innerColor;

            const ImVec2 keyPointCenter = convertToIm( ctx.fromCanvasToScreen( toothPath.rbegin()->pointOnCanvas2 ) );
            ctx.canvasDrawList->AddCircleFilled( keyPointCenter, keyPointRadius, isOuter ? innerColor : fillColor );
            drawLetter( keyPointCenter );
        }
    }
}

void StagingWidget::drawToothPathCaption_(
    const DrawCanvasContext& ctx, const std::vector<ToothPathSection>& toothPath, const ToothID& toothId,
    DataModel::ToothMotionType motionType )
{
    if ( toothPath.empty() )
    {
        return;
    }

    // draw captions when hovered
    if ( controls_.isToothHovered && controls_.isStageHovered )
    {
        ToothID hoveredToothId = caseCache_[activeJawType_].tids[controls_.hoveredToothIndex];

        if ( toothId == hoveredToothId )
        {
            for ( const auto& section : toothPath )
            {
                bool isSectionHovered =
                    ctx.isSectionHovered( section, controls_.hoveredStageIndex, controls_.cellVerticalPartHovered );

                if ( isSectionHovered && controls_.isToothPathHovered )
                {
                    ImVec2 center = convertToIm(
                        ctx.fromCanvasToScreen( ( section.pointOnCanvas1 + section.pointOnCanvas2 ) * 0.5f ) );
                    const float rectHeight = ctx.style.xfViewHeight;
                    ImVec2 textSize = ImGui::CalcTextSize( section.combinedDeltaText.c_str() );
                    ImVec2 rectMin = ImVec2( center.x - textSize.x * 0.5f, center.y - rectHeight * 0.5f );
                    ImVec2 rectMax = ImVec2( center.x + textSize.x * 0.5f, center.y + rectHeight * 0.5f );

                    ctx.canvasDrawList->AddRectFilled(
                        { rectMin.x - 2, rectMin.y - 2 }, { rectMax.x + 2, rectMax.y + 2 }, section.color,
                        ctx.style.xfViewRadius );

                    unsigned int captionColor = ( motionType == DataModel::ToothMotionType::Rotation )
                        ? MR::Color( ctx.style.rotationXfViewColor ).getUInt32()
                        : MR::Color( ctx.style.translationXfViewColor ).getUInt32();
                    ctx.canvasDrawList->AddRectFilled( rectMin, rectMax, captionColor, ctx.style.xfViewRadius );

                    ImVec2 textPos = ImVec2( center.x - textSize.x * 0.5f, center.y - textSize.y * 0.5f );
                    ctx.canvasDrawList->AddText(
                        textPos, MR::Color( ctx.style.xfViewTextColor ).getUInt32(),
                        section.combinedDeltaText.c_str() );

                    break;
                }
            }
        }
    }
}

void StagingWidget::drawTable_( const DrawCanvasContext& ctx )
{
    drawTableBackground_( ctx );
    drawCellsBackground_( ctx );
    drawActiveStageCells_( ctx );
    drawHoveredCellFill_( ctx );
    drawCellsBorders_( ctx );
    drawHoveredCellsBorder_( ctx );
    drawIprIndicators_( ctx );
    drawTeethPaths_( ctx );
    drawCellsTooltips_( ctx );
}

void StagingWidget::drawScrollableCanvas_( const DrawContext& ctx )
{
    float availableHeight = std::min( viewportSize_.y, desiredCanvasHeight() );

    // The design draws the scrollbar in the margin the frame keeps on its right, so the canvas reaches
    // into that margin and the bar is made exactly as wide as it. A child is clipped by the inner rect of
    // its parent and not by the content region, so the margin is open to it
    const float margin = ImGui::GetCurrentWindowRead()->WindowPadding.x;
    {
        // Begin is what draws the bar, so the look of it is pushed around this call alone
        HelpersUI::WithStyle scrollbarStyle( SI::UI::cDialogScrollbarStyle );
        ImGui::PushStyleVar( ImGuiStyleVar_ScrollbarSize, margin );
        ImGui::BeginChild(
            "##StagingWidgetSubmenuTable", ImVec2( ImGui::GetContentRegionAvail().x + margin, availableHeight ), false,
            ImGuiWindowFlags_NoMove );
        ImGui::PopStyleVar();
    }

    updateCanvasSize_( ctx.style, ctx.stageController );

    const int teethCount = static_cast<int>( caseCache_[activeJawType_].tids.size() );
    const MR::Vector2f canvasScroll = { 0.0f, -ImGui::GetScrollY() };
    const DrawCanvasContext canvasCtx(
        ctx.style, ctx.stageController, ctx.activeJawPair, ctx.activeJawType, ctx.tablePositionOnCanvas, teethCount,
        canvasSize_, canvasScroll, ImGui::GetWindowDrawList() );

    // To make scroll work correctly we need a dummy object
    // Should be placed after DrawCanvasContext was created!
    ImGui::Dummy( { 0.0f, canvasSize_.y - 0.1f } ); // small value is subtracted to hide scrollbar when
                                                    // just whole table is visible

    updateHoveredToothAndStage_( canvasCtx );

    drawStageIndexes_( canvasCtx );
    drawTable_( canvasCtx );

    ImGui::EndChild();
}

void StagingWidget::processStagePointCapture_( const DrawContext& ctx )
{
    if ( controls_.popupType != PopupType::None )
    {
        return;
    }

    if ( ImGui::IsMouseClicked( ImGuiMouseButton_Left ) && controls_.isToothHovered && controls_.isStageHovered )
    {
        if ( readOnly_ )
        {
            return;
        }

        controls_.isSelected = true;
        if ( ImGui::IsKeyDown( ImGuiKey::ImGuiMod_Shift ) )
        {
            controls_.isGroupShiftActivated_ = true;
        }
        controls_.isIprSelected = false;

        controls_.selectedStageIndex = controls_.hoveredStageIndex;
        controls_.selectedToothIndex = controls_.hoveredToothIndex;
        controls_.selectedMotionType = controls_.hoveredMotionType;
        controls_.selectedIprToothIndex = controls_.hoveredIprToothIndex;

        const float xfCompareEpsilon = getEpsilonForMotionType( controls_.selectedMotionType );

        const auto& tooth =
            DataModel::getTooth( ctx.activeJawPair, caseCache_[activeJawType_].tids[controls_.selectedToothIndex] );
        assert( tooth );

        const auto& toothStages = DataModel::getToothStagesForMotionType( tooth, controls_.selectedMotionType );
        if ( controls_.isIprHovered )
        {
            controls_.isSelected = false;
            controls_.isGroupShiftActivated_ = false;

            controls_.isIprSelected = true;
        }
        else if ( !tooth || !toothStages.hasKeyPoint( controls_.selectedStageIndex ) )
        {
            controls_.isSelected = false;

            const auto& [prev, next] = toothStages.getClosestKeyPoints( controls_.selectedStageIndex );
            if ( prev.has_value() && next.has_value() )
                controls_.isGroupShiftActivated_ = true;
        }
        else if ( controls_.selectedStageIndex == toothStages.getInitialStageIndex() )
        {
            controls_.isSelected = true;
            auto initialStageKeyPointAndNext = toothStages.getClosestKeyPoints( controls_.selectedStageIndex );

            bool pairIsValid =
                initialStageKeyPointAndNext.second.has_value() && initialStageKeyPointAndNext.first.has_value();

            if ( !pairIsValid ||
                 XfUtils::closeEnough(
                     initialStageKeyPointAndNext.first.value()->second.xf,
                     initialStageKeyPointAndNext.second.value()->second.xf, xfCompareEpsilon ) )
            {
                controls_.isSelected = false;
                controls_.isGroupShiftActivated_ = false;
            }
        }
    }
}

void StagingWidget::handleStageMove_(
    DataModel::ToothStages& selectedStages, int selectedStageIndex, int targetStageIndex,
    const StagingWidget::DrawContext& )
{
    if ( targetStageIndex == selectedStages.getInitialStageIndex() )
    { // fake initial point move to real initial point position
        Logs::trace( "Cleared fake initial point for stage {}", selectedStageIndex );
        selectedStages.removeKeyPoint( selectedStageIndex );
    }
    else if ( targetStageIndex >= selectedStages.getFinalStageIndex() )
    { // final or fake final point moved to final or overfinal position.
        Logs::trace( "Final point moved to stage {}", targetStageIndex );
        // move for all other teeth:
        //        DataModel::moveFinalStage(
        //            ctx.activeJawPair, DataModel::getTeethIdsMovable( ctx.activeJawPair, ctx.activeJawType ),
        //            targetStageIndex );
        // move for this tooth:
        selectedStages.moveKeyPoint( selectedStages.getFinalStageIndex(), targetStageIndex );
        selectedStages.removeKeyPoint( selectedStageIndex );
    }
    else if ( selectedStageIndex == 0 )
    { // initial point moved forward and fake initial point should be created
        Logs::trace( "Initial point moved forward to {}", targetStageIndex );
        selectedStages.setKeyPoint(
            targetStageIndex,
            DataModel::StagingKeyPoint::withOrigin(
                selectedStages.getInitialXf(), DataModel::StagingKeyPointOrigin::Doctor ) );
    }
    else if ( selectedStageIndex == selectedStages.getFinalStageIndex() && targetStageIndex < selectedStageIndex )
    { // final point moved back and fake final point should be created
        Logs::trace( "Final point moved back to {}", targetStageIndex );
        selectedStages.moveKeyPoint( selectedStages.getFinalStageIndex(), targetStageIndex );
        //        selectedStages.setKeyPoint(
        //            targetStageIndex,
        //            { selectedStages.getFinalXf(), DataModel::StagingKeyPointType::Manual, DataModel::MovementFilter{}
        //            } );
    }
    else
    {
        Logs::trace( "Stage {} moved to {}", selectedStageIndex, targetStageIndex );
        selectedStages.moveKeyPoint( selectedStageIndex, targetStageIndex );
    }
}

void StagingWidget::writeModifiedStagesToDatamodel_(
    const std::shared_ptr<DataModel::Tooth>& tooth, const DataModel::ToothStages& stagesToWrite,
    const DataModel::ToothStages& rotationStages, const DataModel::ToothStages& translationStages )
{
    if ( controls_.selectedMotionType == DataModel::ToothMotionType::Translation )
    {
        auto mergedStages = DataModel::mergeToothStages( tooth, stagesToWrite, rotationStages );
        tooth->getStages() = mergedStages;
    }
    else if ( controls_.selectedMotionType == DataModel::ToothMotionType::Rotation )
    {
        auto mergedStages = DataModel::mergeToothStages( tooth, translationStages, stagesToWrite );
        tooth->getStages() = mergedStages;
    }
    else // if ( controls_.selectedMotionType == DataModel::ToothMotionType::Combined )
    {
        tooth->getStages() = stagesToWrite;
    }
}

void StagingWidget::processStagePointRelease_( const DrawContext& ctx )
{
    if ( controls_.popupType != PopupType::None )
    {
        return;
    }

    if ( ImGui::IsMouseReleased( ImGuiMouseButton_Left ) )
    {
        if ( controls_.isIprSelected )
        {
            moveIpr_();
        }
        if ( controls_.isSelected && !controls_.isGroupShiftActivated_ )
        {
            moveSingleStagePoint_( ctx );
        }
        else if ( controls_.isGroupShiftActivated_ )
        {
            moveGroupOfStagePoints_( ctx );
        }
    }
}

void StagingWidget::moveIpr_()
{
    controls_.isIprSelected = false;

    if ( controls_.hoveredStageIndex == controls_.selectedStageIndex )
    {
        return;
    }

    const auto jawPair = DataModel::getActiveJawPair();
    bool hoveredToothInRange =
        ( 0 <= controls_.hoveredIprToothIndex &&
          controls_.hoveredIprToothIndex + 1 < caseCache_[activeJawType_].tids.size() );
    bool hoveredStageInRange = ( 0 <= controls_.hoveredStageIndex );
    if ( hoveredToothInRange && hoveredStageInRange )
    {
        const ToothID hoveredToothId = caseCache_[activeJawType_].tids[controls_.hoveredIprToothIndex];
        const ToothID nextToothId = caseCache_[activeJawType_].tids[controls_.hoveredIprToothIndex + 1];
        const DataModel::ToothPairId toothPair = sMakeOrderedPair( hoveredToothId, nextToothId );

        Logs::info(
            "Moved IPR between teeth {} and {} from stage {} to {}", hoveredToothId.fdi(), nextToothId.fdi(),
            controls_.selectedStageIndex, controls_.hoveredStageIndex );

        auto maybeIpr = TeethIPRUtils::getIPRForStage( *jawPair, toothPair, controls_.selectedStageIndex );
        if ( maybeIpr.has_value() && maybeIpr.value().stageNumber == controls_.selectedStageIndex )
        {
            MR::AppendHistory<SI::HistoryActions::IPRChanged>();
            TeethIPRUtils::removeTeethIPR( *jawPair, toothPair, controls_.selectedStageIndex );
            const float maxIprValue =
                MLHelpers::getConfig<float, "technical.Plugins.IPRValuesPlugin.IPRValuesPluginParams.maxIprValue">();
            TeethIPRUtils::addTeethIPR(
                maybeIpr.value().iprValue, maxIprValue, *jawPair, toothPair, controls_.hoveredStageIndex );
        }
    }
}

void StagingWidget::moveGroupOfStagePoints_( const StagingWidget::DrawContext& ctx )
{
    controls_.isGroupShiftActivated_ = false;
    controls_.isSelected = false;

    const auto& tooth =
        DataModel::getTooth( ctx.activeJawPair, caseCache_[activeJawType_].tids[controls_.selectedToothIndex] );
    assert( tooth );
    if ( !tooth )
    {
        return;
    }

    // all stages will be shifted by this value
    int stagesShift = controls_.targetStageIndex - controls_.selectedStageIndex;
    if ( tooth->getStages().getFinalStageIndex() + stagesShift > sGetLimitMoveStageIndex( tooth->getToothID() ) )
    {
        stagesShift = sGetLimitMoveStageIndex( tooth->getToothID() ) - tooth->getStages().getFinalStageIndex();
    }

    if ( stagesShift == 0 )
    {
        return;
    }

    DentalBitset changedIds;
    changedIds.insert( tooth->getToothID() );
    MR::AppendHistory<SI::HistoryActions::StagesAndTeethStagesChanged>( changedIds );

    DataModel::ToothStages translationStages;
    DataModel::ToothStages rotationStages;
    if ( controls_.selectedMotionType == DataModel::ToothMotionType::Translation ||
         controls_.selectedMotionType == DataModel::ToothMotionType::Rotation )
    {
        const auto [trStages, rotStages] = splitStages( tooth );
        translationStages = trStages;
        rotationStages = rotStages;
    }

    DataModel::ToothStages selectedStages = tooth->getStages();
    if ( controls_.selectedMotionType == DataModel::ToothMotionType::Translation )
    {
        selectedStages = translationStages;
    }
    else if ( controls_.selectedMotionType == DataModel::ToothMotionType::Rotation )
    {
        selectedStages = rotationStages;
    }

    std::map<int, DataModel::StagingKeyPoint> stagesToMove;
    for ( auto stageIt = selectedStages.begin(); stageIt != selectedStages.end(); ++stageIt )
    {
        stagesToMove.insert( *stageIt );
    }

    if ( stagesToMove.size() < 2 )
    {
        return; // should not be possible, but just in case
        // check the size here to avoid multiple rend()/rbegin() iterator checks later
    }

    const float xfCompareEpsilon = getEpsilonForMotionType( controls_.selectedMotionType );

    if ( stagesShift > 0 ) // Move stages forward
    {
        // Move stages starting from last ones
        for ( auto stageIt = stagesToMove.rbegin(); stageIt != stagesToMove.rend(); ++stageIt )
        {
            int selectedStageIndex = stageIt->first;
            int targetStageIndex = selectedStageIndex + stagesShift;

            if ( stageIt->first == tooth->getStages().getInitialStageIndex() ) // check for initial stage
            {
                const DataModel::StagingKeyPoint& stageData = stageIt->second;
                const DataModel::StagingKeyPoint& prevStageData = std::prev( stageIt )->second;
                if ( XfUtils::closeEnough( stageData.xf, prevStageData.xf, xfCompareEpsilon ) )
                    continue;
            }

            handleStageMove_( selectedStages, selectedStageIndex, targetStageIndex, ctx );
            writeModifiedStagesToDatamodel_( tooth, selectedStages, rotationStages, translationStages );
            DataModel::initStageController( ctx.activeJawPair, true );
        }
    }
    else // Move stages backward
    {
        // Move stages starting from first ones
        // When we move back the first stage is always initial
        for ( auto stageIt = stagesToMove.begin(); stageIt != stagesToMove.end(); stageIt++ )
        {
            int selectedStageIndex = stageIt->first;
            int targetStageIndex = selectedStageIndex + stagesShift;
            const DataModel::StagingKeyPoint& stageData = stageIt->second;

            const DataModel::StagingKeyPoint& nextStageData = std::next( stageIt )->second;
            if ( stageIt == stagesToMove.begin() &&
                 XfUtils::closeEnough( stageData.xf, nextStageData.xf, xfCompareEpsilon ) )
            {
                continue; // in case of fake initial position we proceed to move all other stages
            }
            else if ( stageIt == stagesToMove.begin() ) // otherwise it means that we try to move true initial position
            { // backward, in that case all stages should stay where they are
                break;
            }

            if ( targetStageIndex < 0 )
            {
                // It means user tries to shift group so that at least its first stage is
                // below zero. In that case we want to allow only to shift the group in
                // such a way that its first stage lands on stage 0

                targetStageIndex = 0;
                stagesShift = -selectedStageIndex;
                if ( stagesShift == 0 )
                {
                    return;
                }
            }

            if ( selectedStageIndex == targetStageIndex )
            {
                return;
            }

            handleStageMove_( selectedStages, selectedStageIndex, targetStageIndex, ctx );
            writeModifiedStagesToDatamodel_( tooth, selectedStages, rotationStages, translationStages );
            DataModel::initStageController( ctx.activeJawPair, true );
        }
    }

    EventDataTeethChanged eventData{ changedIds };
    DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );
}

void StagingWidget::moveSingleStagePoint_( const StagingWidget::DrawContext& ctx )
{
    controls_.isSelected = false;

    const auto& tooth =
        DataModel::getTooth( ctx.activeJawPair, caseCache_[activeJawType_].tids[controls_.selectedToothIndex] );
    assert( tooth );
    if ( !tooth )
    {
        return;
    }

    DentalBitset changedIds;
    changedIds.insert( tooth->getToothID() );
    MR::AppendHistory<SI::HistoryActions::StagesAndTeethStagesChanged>( changedIds );

    int selectedStageIndex = controls_.selectedStageIndex;

    bool translationSelected = ( controls_.selectedMotionType == DataModel::ToothMotionType::Translation );
    bool rotationSelected = ( controls_.selectedMotionType == DataModel::ToothMotionType::Rotation );

    DataModel::ToothStages translationStages;
    DataModel::ToothStages rotationStages;
    if ( translationSelected || rotationSelected )
    {
        const auto [trStages, rotStages] = splitStages( tooth );
        translationStages = trStages;
        rotationStages = rotStages;
    }

    DataModel::ToothStages selectedStages = tooth->getStages();
    if ( translationSelected )
    {
        selectedStages = translationStages;
    }
    else if ( rotationSelected )
    {
        selectedStages = rotationStages;
    }

    const int targetStageIndex = sCorrectSingleMovedStageIndex(
        tooth->getToothID(), selectedStages, selectedStageIndex, controls_.targetStageIndex,
        controls_.selectedMotionType );

    if ( selectedStageIndex == targetStageIndex ||
         ( selectedStageIndex == tooth->getStages().getFinalStageIndex() && targetStageIndex == 0 ) )
    {
        return;
    }

    handleStageMove_( selectedStages, selectedStageIndex, targetStageIndex, ctx );

    if ( translationSelected )
    {
        auto mergedStages = DataModel::mergeToothStages( tooth, selectedStages, rotationStages );
        tooth->getStages() = mergedStages;
    }
    else if ( rotationSelected )
    {
        auto mergedStages = DataModel::mergeToothStages( tooth, translationStages, selectedStages );
        tooth->getStages() = mergedStages;
    }
    else
    {
        tooth->getStages() = selectedStages;
    }
    DataModel::initStageController( ctx.activeJawPair, true );

    EventDataTeethChanged eventData{ changedIds };
    DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );
}

void StagingWidget::processRightClickMenu_( const DrawContext& ctx )
{
    static const char* popupMenuName = "ToothPathPopupMenu";

    bool popupShouldBeClosed = updatePopupContent_( popupMenuName, ctx );

    if ( ImGui::IsMouseReleased( ImGuiMouseButton_Right ) && controls_.isStageHovered && controls_.isToothHovered )
    {
        if ( 0 <= controls_.hoveredStageIndex &&
             controls_.hoveredStageIndex < ctx.stageController.count( ctx.activeJawType ) )
        {
            controls_.isSelected = false;
            controls_.popupToothIndex = controls_.hoveredToothIndex;
            controls_.popupStageIndex = controls_.hoveredStageIndex;
            controls_.popupMotionType = controls_.hoveredMotionType;
            controls_.popupCellVerticalPartHovered = controls_.cellVerticalPartHovered;

            std::optional<std::pair<int, int>> selectedStages;
            if ( toothPathsVisible_ && controls_.isToothPathHovered )
            {
                // Check if user clicked on a visible toothpath segment (not from "fake" stage)
                const auto& teethPath =
                    caseCache_[activeJawType_].getTeethPathsForMotionType( controls_.popupMotionType );
                for ( const auto& section : teethPath[controls_.popupToothIndex] )
                {
                    if ( ctx.isSectionHovered(
                             section, controls_.popupStageIndex, controls_.popupCellVerticalPartHovered ) )
                    {
                        selectedStages = std::make_pair( section.stage1, section.stage2 );
                        break;
                    }
                }
            }

            if ( selectedStages.has_value() )
            {
                const auto tid = caseCache_[activeJawType_].tids[controls_.popupToothIndex];
                const auto& tooth = DataModel::getTooth( ctx.activeJawPair, tid );
                if ( tooth && !tooth->allowsScalingXf() && DataModel::isToothMovable( ctx.activeJawPair, tid ) )
                {
                    controls_.popupType = PopupType::OffsetValues;

                    const auto [stage1, stage2] = selectedStages.value();

                    selectedDeltas_ = TeethTransforms::getToothDeltaTransformBetweenKeypoints( tooth, stage1, stage2 );
                    selectedToFinalDeltas_ =
                        TeethTransforms::getToothDeltaTransformFromKeypointToFinal( tooth, stage1 );
                    selectedFilter_ = tooth->getStages().getMovementFilter( stage2 );

                    ImGui::OpenPopup( popupMenuName );
                }
            }
            else if ( 0 < controls_.hoveredStageIndex )
            {
                if ( !readOnly_ )
                {
                    controls_.popupType = PopupType::ContextMenu;
                    ImGui::OpenPopup( popupMenuName );
                }
            }
        }
    }

    // a stage number opens the menu of the whole stage; the first one is the initial model, nothing goes before it
    if ( ImGui::IsMouseReleased( ImGuiMouseButton_Right ) && controls_.isStageHovered &&
         controls_.isStageNumberHovered && 0 < controls_.hoveredStageIndex && !readOnly_ )
    {
        controls_.isSelected = false;
        controls_.popupStageIndex = controls_.hoveredStageIndex;
        controls_.popupType = PopupType::StageMenu;
        ImGui::OpenPopup( popupMenuName );
    }

    if ( ImGui::IsPopupOpen( popupMenuName ) )
    {
        if ( controls_.popupType == PopupType::OffsetValues )
        {
            if ( !popupShouldBeClosed )
            {
                drawOffsetValuesPopup_( popupMenuName, ctx );
            }
        }
        else if ( controls_.popupType == PopupType::ContextMenu )
        {
            drawCellContextMenu_( popupMenuName, ctx );
        }
        else if ( controls_.popupType == PopupType::StageMenu )
        {
            drawStageContextMenu_( popupMenuName, ctx );
        }
    }
    else
    {
        controls_.popupType = PopupType::None;
    }
}

bool StagingWidget::updatePopupContent_( const char* popupMenuName, const StagingWidget::DrawContext& ctx )
{
    bool popupShouldBeClosed = false;

    if ( ImGui::IsPopupOpen( popupMenuName ) && controls_.popupType == PopupType::OffsetValues && deltasUpdateNeeded_ )
    {
        std::optional<std::pair<int, int>> selectedStages;

        const auto& teethPath = caseCache_[activeJawType_].getTeethPathsForMotionType( controls_.popupMotionType );
        for ( const auto& section : teethPath[controls_.popupToothIndex] )
        {
            if ( ctx.isSectionHovered( section, controls_.popupStageIndex, controls_.popupCellVerticalPartHovered ) )
            {
                selectedStages = std::make_pair( section.stage1, section.stage2 );
                break;
            }
        }

        if ( selectedStages.has_value() && controls_.popupToothIndex < caseCache_[activeJawType_].tids.size() )
        {
            const auto [stage1, stage2] = selectedStages.value();
            const auto& tooth =
                DataModel::getTooth( ctx.activeJawPair, caseCache_[activeJawType_].tids[controls_.popupToothIndex] );
            selectedDeltas_ = TeethTransforms::getToothDeltaTransformBetweenKeypoints( tooth, stage1, stage2 );
            selectedToFinalDeltas_ = TeethTransforms::getToothDeltaTransformFromKeypointToFinal( tooth, stage1 );
            selectedFilter_ = tooth->getStages().getMovementFilter( stage2 );
        }
        else
        {
            popupShouldBeClosed = true;
        }
    }
    deltasUpdateNeeded_ = false;

    return popupShouldBeClosed;
}

void StagingWidget::drawOffsetValuesPopup_( const char* popupMenuName, const StagingWidget::DrawContext& ctx )
{
    ImGui::PushStyleColor( ImGuiCol_MenuBarBg, style_->headerBackroundColor() );

    float oldFrameRoundingStyle = ImGui::GetStyle().PopupRounding;
    ImGui::GetStyle().PopupRounding = style_->windowRoundingRadius();
    ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, ImVec2( 0.f, ctx.style.popupMenuHeaderHeight ) );

    if ( ImGui::BeginPopup( popupMenuName, ImGuiWindowFlags_MenuBar ) )
    {
        // Esc closes the window, as it closes a dialog; not while a value is typed in, where it drops the typing
        if ( ImGui::IsKeyPressed( ImGuiKey_Escape ) && !ImGui::IsAnyItemActive() )
            ImGui::CloseCurrentPopup();

        if ( ImGui::BeginMenuBar() )
        {
            ImFont* titleFont = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::SemiBold );
            if ( titleFont )
            {
                ImGui::PushFont( titleFont, 0.f /*keep current size*/ );
            }

            ImGui::Text( "%s", readOnly_ ? _tr( "Inspect Key Point" ) : _tr( "Manage Key Point" ) );

            if ( titleFont )
            {
                ImGui::PopFont();
            }

            ImGui::SameLine();
            const float menuBarHeight = ImGui::GetFrameHeight();
            const float menuScaling = MR::UI::scale();
            ImGui::SetCursorPosY( ( menuBarHeight - SI::UI::infoImageSize() * menuScaling ) / 2.f );
            const std::string infoTooltip = readOnly_
                ? s_tr( "This window shows deltas between two keypoints." )
                : s_tr(
                      "Change or filter deltas between two keypoints.<br>Press Set Final to make second keypoint "
                      "position equal to final position." );
            SI::UI::infoImageWithTooltip( infoTooltip.c_str() );

            ImGui::EndMenuBar();
        }
        ImGui::PopStyleVar(); // ImGuiStyleVar_FramePadding
        // we revert it back for normal drawing of other elements of UI, like editboxes inside of the popup

        if ( controls_.popupToothIndex < caseCache_[activeJawType_].tids.size() )
        {
            const auto tooth =
                DataModel::getTooth( ctx.activeJawPair, caseCache_[activeJawType_].tids[controls_.popupToothIndex] );
            if ( tooth )
            {
                const std::vector<std::vector<ToothPathSection>>& teethPaths =
                    caseCache_[activeJawType_].getTeethPathsForMotionType( controls_.popupMotionType );

                if ( teethPaths.size() > controls_.popupToothIndex )
                {
                    bool modelUpdateNeeded = false;
                    for ( const ToothPathSection& section : teethPaths[controls_.popupToothIndex] )
                    {
                        bool isThisSectionHovered = ctx.isSectionHovered(
                            section, controls_.popupStageIndex, controls_.cellVerticalPartHovered );
                        if ( isThisSectionHovered )
                        {
                            ImGui::Text(
                                "%s",
                                fmt::format(
                                    f_tr( "Tooth {}. Stages {} - {}" ), toString( tooth->getToothID() ), section.stage1,
                                    section.stage2 )
                                    .c_str() );

                            if ( tooth->getStagesSplitFlag() )
                            {
                                modelUpdateNeeded = drawOffsetValuesForSection_(
                                    tooth, section, ctx, s_tr( "Values editing is blocked in split mode" ) );
                            }
                            else if ( tooth->getStages().getFinalStageIndex() == section.stage2 )
                            {
                                modelUpdateNeeded = drawOffsetValuesForSection_(
                                    tooth, section, ctx,
                                    s_tr( "Final position locked\nAdd new keypoints to edit stages." ) );
                            }
                            else
                            {
                                modelUpdateNeeded = drawOffsetValuesForSection_( tooth, section, ctx );
                            }

                            if ( modelUpdateNeeded )
                            {
                                // NOTE: model update nullifies caseCache_
                                writeSelectedSectionChangesToDM_( tooth, section.stage1, section.stage2 );
                            }

                            break;
                        }
                    }
                }
            }
        }

        ImGui::EndPopup();
    }
    else
    {
        ImGui::PopStyleVar(); // ImGuiStyleVar_FramePadding
    }

    ImGui::GetStyle().PopupRounding = oldFrameRoundingStyle;
    ImGui::PopStyleColor();
}

void StagingWidget::writeSelectedSectionChangesToDM_(
    const std::shared_ptr<DataModel::Tooth>& tooth, int stage1, int stage2 )
{
    DentalBitset changedIds;
    changedIds.insert( tooth->getToothID() );
    MR::AppendHistory<SI::HistoryActions::TeethStagesChanged>( changedIds );

    TeethTransforms::setToothDeltaTransformBetweenKeypoints( tooth, stage1, stage2, selectedDeltas_ );
    tooth->getStages().setMovementFilter( stage2, selectedFilter_ );

    DataModel::reapplyMovementFiltersForAllFollowingStages( tooth, stage2 );

    Logs::info(
        "For tooth {} xf delta is changed between keypoints around stage {} ", tooth->getToothID().fdi(),
        controls_.popupStageIndex );

    EventDataTeethChanged eventData{ changedIds };
    DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );
}

void StagingWidget::drawViolationTriangle_( const StagingWidget::DrawContext& ctx )
{
    // Get the position and size of the input widget
    const ImVec2 cursorPos = ImGui::GetItemRectMin();
    const ImVec2 itemSize = ImGui::GetItemRectSize();

    // Set up triangle properties
    const float triangleSize = ctx.style.popupViolationTriangleSize;

    // Position in top-right corner
    const ImVec2 cornerPos = ImVec2( cursorPos.x + itemSize.x - triangleSize, cursorPos.y );

    // Draw red triangle pointing right-up (fits in top-right corner)
    ImGui::GetWindowDrawList()->AddTriangleFilled(
        cornerPos, // Top-left point (tip of the triangle)
        ImVec2( cornerPos.x + triangleSize, cornerPos.y ), // Top-right point
        ImVec2( cornerPos.x + triangleSize, cornerPos.y + triangleSize ), // Bottom-right point
        MR::Color( ctx.style.popupViolationTriangleColor ).getUInt32() );
}

bool StagingWidget::drawFilterCheckbox_(
    ToothID toothId, std::string disableReason, const std::string name, bool& flag )
{
    bool changed = false;

    bool readOnly = disableReason != "" || readOnly_;
    if ( !readOnly )
    {
        changed = SI::UI::checkbox( name.c_str(), &flag );
        if ( changed )
        {
            Logs::info( "For tooth {} {} turned {}", toothId.fdi(), name, flag ? "on" : "off" );
        }
    }
    else
    {
        ImGui::Text( "%s", name.c_str() );
    }

    return changed;
}

bool StagingWidget::drawEditValue_(
    const float editValueWidth, const MR::Vector2f setFinalButtonSize, const MR::Vector2f fitButtonSize,
    const MR::Vector2f averageButtonSize, const ToothID toothId, std::string disableReason,
    const StagingWidget::DrawContext& ctx, float& value, const std::string& parameterName,
    const std::string& cellFormat, const float finalValue, bool restrictionViolated, const float minRestrictedValue,
    const float maxRestrictedValue, const std::optional<float> averageValue )
{
    bool changed = false;

    bool readOnly = disableReason != "" || readOnly_;
    if ( !readOnly )
    {
        ImGui::PushItemWidth( editValueWidth );
        ImGui::PushStyleColor( ImGuiCol_FrameBg, MR::Color::white().getUInt32() );
        const std::string label = "##" + parameterName + "Delta";
        ImGui::InputFloat( label.c_str(), &value, 0, 0, cellFormat.c_str() );
        if ( ImGui::IsItemDeactivatedAfterEdit() )
        {
            changed = true;
            Logs::info( "For tooth {} {} is set to {}", toothId.fdi(), parameterName, value );
        }
        ImGui::PopStyleColor();
        ImGui::PopItemWidth();

        if ( restrictionViolated )
        {
            drawViolationTriangle_( ctx );
        }

        // A button keeps the width of the style, its caption broken into lines for it, and grows only when a line is
        // still too wide. Every row has the same captions, so the buttons of the rows still stand in columns
        const auto fitCaption = []( const std::string& label, const MR::Vector2f& size )
        {
            return MR::Vector2f{ SI::UI::buttonWidthToFit( SI::UI::ButtonType::Main, label, size.x ), size.y };
        };

        ImGui::SameLine();
        const std::string finalButtonLabel = s_tr( "Set Final" ) + "##StagingWidget_" + parameterName;
        if ( SI::UI::button(
                 SI::UI::ButtonType::Main, finalButtonLabel.c_str(), fitCaption( finalButtonLabel, setFinalButtonSize ),
                 _tr( "Set the value so that the tooth reaches its final position at this key point" ) ) )
        {
            value = finalValue;
            changed = true;
            Logs::info( "For tooth {} {} is fixed to remove restriction violation", toothId.fdi(), parameterName );
        }

        ImGui::SameLine();
        const std::string fixRestrictionButtonLabel = s_tr( "Fit" ) + "##StagingWidget_" + parameterName;
        const std::string fixButtonDisableReasonStr = restrictionViolated
            ? std::string{}
            : s_tr(
                  "Restriction is not violated: the value already fits the available number of stages, "
                  "nothing to clamp" );
        const char* fixButtonDisableReason = fixButtonDisableReasonStr.c_str();
        if ( SI::UI::button(
                 SI::UI::ButtonType::Main, fixRestrictionButtonLabel.c_str(),
                 fitCaption( fixRestrictionButtonLabel, fitButtonSize ),
                 _tr( "Set the maximum value that fits into the available number of stages" ),
                 fixButtonDisableReason ) )
        {
            value = std::clamp( value, minRestrictedValue, maxRestrictedValue );

            changed = true;
            Logs::info(
                "For tooth {} {} is set to final position value: {}", toothId.fdi(), parameterName, finalValue );
        }

        ImGui::SameLine();
        const std::string averageButtonLabel = s_tr( "Average" ) + "##StagingWidget_" + parameterName;
        const std::string averageButtonDisableReasonStr = averageValue.has_value()
            ? std::string{}
            : s_tr( "No adjacent key point to average between (initial and final key points cannot be edited)" );
        const char* averageButtonDisableReason = averageButtonDisableReasonStr.c_str();
        if ( SI::UI::button(
                 SI::UI::ButtonType::Main, averageButtonLabel.c_str(),
                 fitCaption( averageButtonLabel, averageButtonSize ),
                 _tr( "Set the value interpolated between the neighboring key points, as if this parameter was not "
                      "changed at this key point" ),
                 averageButtonDisableReason ) )
        {
            value = averageValue.value();
            changed = true;
            Logs::info(
                "For tooth {} {} is set to the value averaged between neighboring key points: {}", toothId.fdi(),
                parameterName, value );
        }
    }
    else
    {
        ImGui::Text( cellFormat.c_str(), value );
    }

    return changed;
}

bool StagingWidget::drawOffsetValuesForSection_(
    std::shared_ptr<DataModel::Tooth> tooth, const ToothPathSection& section, const StagingWidget::DrawContext& ctx,
    std::string disableReason /* = "" */ )
{
    bool changed = false;

    if ( !readOnly_ && disableReason != "" )
    {
        ImGui::TextColored( ImVec4( 1.0f, 0.0f, 0.0f, 1.0f ), "%s", disableReason.c_str() );
    }

    const ToothID toothId = tooth->getToothID();

    std::string cellFormatTranslation = "%.1f";
    std::string cellFormatRotation = "%.2f";
    const float editValueWidth = ctx.style.editValueWidth;
    const MR::Vector2f setFinalButtonSize = ctx.style.setFinalButtonSize;
    const MR::Vector2f fitButtonSize = ctx.style.fitButtonSize;
    const MR::Vector2f averageButtonSize = ctx.style.averageButtonSize;

    // Delta to the next key point, used by the "Average" button to place this key point on the line between neighbors.
    const auto nextKeyPointIndex = tooth->getStages().getClosestKeyPointIndices( section.stage2 ).second;
    std::optional<XfUtils::TransformValues> deltaToNextKeyPoint;
    float averageFraction = 0.f;
    if ( nextKeyPointIndex.has_value() && *nextKeyPointIndex > section.stage1 )
    {
        deltaToNextKeyPoint =
            TeethTransforms::getToothDeltaTransformBetweenKeypoints( tooth, section.stage1, *nextKeyPointIndex );
        averageFraction = float( section.stage2 - section.stage1 ) / float( *nextKeyPointIndex - section.stage1 );
    }

    auto getRestrictionMaxValue = []( std::optional<DataModel::ClinicalRestriction> restrictionsForRange,
                                      TeethTransforms::ElementaryMovementType type )
    {
        if ( restrictionsForRange.has_value() )
        {
            switch ( type )
            {
            case TeethTransforms::ElementaryMovementType::OcclusalTranslation:
                return restrictionsForRange.value().positiveLimits.occlusal.mm();
                break;
            case TeethTransforms::ElementaryMovementType::MesialTranslation:
                return restrictionsForRange.value().positiveLimits.mesial.mm();
                break;
            case TeethTransforms::ElementaryMovementType::BuccalTranslation:
                return restrictionsForRange.value().positiveLimits.buccal.mm();
                break;
            case TeethTransforms::ElementaryMovementType::OwnRotation:
                return restrictionsForRange.value().positiveLimits.rotation.degrees();
                break;
            case TeethTransforms::ElementaryMovementType::InclinationRotation:
                return restrictionsForRange.value().positiveLimits.inclination.degrees();
                break;
            case TeethTransforms::ElementaryMovementType::AngulationRotation:
                return restrictionsForRange.value().positiveLimits.angulation.degrees();
                break;
            default:
                return FLT_MAX;
            }
        }
        else
        {
            return FLT_MAX;
        }
    };

    auto getRestrictionMinValue = []( std::optional<DataModel::ClinicalRestriction> restrictionsForRange,
                                      TeethTransforms::ElementaryMovementType type )
    {
        if ( restrictionsForRange.has_value() )
        {
            switch ( type )
            {
            case TeethTransforms::ElementaryMovementType::OcclusalTranslation:
                return restrictionsForRange.value().negativeLimits.occlusal.mm();
                break;
            case TeethTransforms::ElementaryMovementType::MesialTranslation:
                return restrictionsForRange.value().negativeLimits.mesial.mm();
                break;
            case TeethTransforms::ElementaryMovementType::BuccalTranslation:
                return restrictionsForRange.value().negativeLimits.buccal.mm();
                break;
            case TeethTransforms::ElementaryMovementType::OwnRotation:
                return restrictionsForRange.value().negativeLimits.rotation.degrees();
                break;
            case TeethTransforms::ElementaryMovementType::InclinationRotation:
                return restrictionsForRange.value().negativeLimits.inclination.degrees();
                break;
            case TeethTransforms::ElementaryMovementType::AngulationRotation:
                return restrictionsForRange.value().negativeLimits.angulation.degrees();
                break;
            default:
                return FLT_MAX;
            }
        }
        else
        {
            return FLT_MAX;
        }
    };

    if ( ImGui::BeginTable( "Table_Offset_Values", 2 ) ) // 2 columns
    {
        std::vector<TeethTransforms::ElementaryMovementType> stageCheckResult;
        std::optional<DataModel::ClinicalRestriction> restrictionsForRange;
        DataModel::StageNumberRequirements requirements;
        if ( ctx.activeJawPair->getStageRestrictions().index()[toothId] )
        {
            const DataModel::ClinicalRestriction& restrictions = ctx.activeJawPair->getStageRestrictions()[toothId];
            restrictionsForRange =
                TeethTransforms::calcRestrictionsForRange( restrictions, section.stage2 - section.stage1 );
            stageCheckResult =
                TeethTransforms::checkTreatmentRestrictions( selectedDeltas_, restrictionsForRange.value() );

            // NOTE: for now we do not care about min rotation angle here, so we set it to 0
            requirements =
                DataModel::findStageNumberRequirementsForTransforms( { selectedDeltas_, 0.f }, restrictions );
        }

        const float stagesNumber = float( section.stage2 - section.stage1 );

        if ( controls_.popupMotionType == DataModel::ToothMotionType::Translation ||
             controls_.popupMotionType == DataModel::ToothMotionType::All )
        {
            // First row
            ImGui::TableNextColumn();
            if ( drawFilterCheckbox_(
                     toothId, disableReason, s_tr( "Translation" ), selectedFilter_.showAllTranslation ) )
            {
                selectedFilter_.showOcclusal = selectedFilter_.showAllTranslation;
                selectedFilter_.showMesial = selectedFilter_.showAllTranslation;
                selectedFilter_.showBuccal = selectedFilter_.showAllTranslation;

                selectedDeltas_.occlusal = 0.f;
                selectedDeltas_.mesial = 0.f;
                selectedDeltas_.buccal = 0.f;
                changed = true;
            }

            ImGui::TableNextColumn();
            ImGui::Text( "%s", section.translationDeltaText.c_str() );

            // Second row
            ImGui::TableNextColumn();
            ImGui::Indent();
            if ( drawFilterCheckbox_( toothId, disableReason, s_tr( "Occl. (mm)" ), selectedFilter_.showOcclusal ) )
            {
                selectedDeltas_.occlusal = 0.f;
                changed = true;
            }
            ImGui::Unindent();

            ImGui::TableNextColumn();
            float occlusalDelta = selectedDeltas_.occlusal.mm();

            bool restrictionViolated = ( stagesNumber < requirements[5] );
            float minValue = getRestrictionMinValue(
                restrictionsForRange, TeethTransforms::ElementaryMovementType::OcclusalTranslation );
            float maxValue = getRestrictionMaxValue(
                restrictionsForRange, TeethTransforms::ElementaryMovementType::OcclusalTranslation );
            std::optional<float> averageValue;
            if ( deltaToNextKeyPoint.has_value() )
                averageValue = deltaToNextKeyPoint->occlusal.mm() * averageFraction;

            if ( drawEditValue_(
                     editValueWidth, setFinalButtonSize, fitButtonSize, averageButtonSize, toothId, disableReason, ctx,
                     occlusalDelta, "Occlusal", cellFormatTranslation, selectedToFinalDeltas_.occlusal.mm(),
                     restrictionViolated, minValue, maxValue, averageValue ) )
            {
                selectedDeltas_.occlusal = occlusalDelta;
                selectedFilter_.showOcclusal = true;
                selectedFilter_.showAllTranslation = true;
                changed = true;
            }

            // Third row
            ImGui::TableNextColumn();
            ImGui::Indent();
            if ( drawFilterCheckbox_( toothId, disableReason, s_tr( "Mes. (mm)" ), selectedFilter_.showMesial ) )
            {
                selectedDeltas_.mesial = 0.f;
                changed = true;
            }
            ImGui::Unindent();

            ImGui::TableNextColumn();
            float mesialDelta = selectedDeltas_.mesial.mm();

            restrictionViolated = ( stagesNumber < requirements[3] );
            minValue = getRestrictionMinValue(
                restrictionsForRange, TeethTransforms::ElementaryMovementType::MesialTranslation );
            maxValue = getRestrictionMaxValue(
                restrictionsForRange, TeethTransforms::ElementaryMovementType::MesialTranslation );
            averageValue.reset();
            if ( deltaToNextKeyPoint.has_value() )
                averageValue = deltaToNextKeyPoint->mesial.mm() * averageFraction;

            if ( drawEditValue_(
                     editValueWidth, setFinalButtonSize, fitButtonSize, averageButtonSize, toothId, disableReason, ctx,
                     mesialDelta, "Mesial", cellFormatTranslation, selectedToFinalDeltas_.mesial.mm(),
                     restrictionViolated, minValue, maxValue, averageValue ) )
            {
                selectedDeltas_.mesial = mesialDelta;
                selectedFilter_.showMesial = true;
                selectedFilter_.showAllTranslation = true;
                changed = true;
            }

            // Fourth row
            ImGui::TableNextColumn();
            ImGui::Indent();
            if ( drawFilterCheckbox_( toothId, disableReason, s_tr( "Buc. (mm)" ), selectedFilter_.showBuccal ) )
            {
                selectedDeltas_.buccal = 0.f;
                changed = true;
            }
            ImGui::Unindent();

            ImGui::TableNextColumn();
            float buccalDelta = selectedDeltas_.buccal.mm();

            restrictionViolated = ( stagesNumber < requirements[4] );
            minValue = getRestrictionMinValue(
                restrictionsForRange, TeethTransforms::ElementaryMovementType::BuccalTranslation );
            maxValue = getRestrictionMaxValue(
                restrictionsForRange, TeethTransforms::ElementaryMovementType::BuccalTranslation );
            averageValue.reset();
            if ( deltaToNextKeyPoint.has_value() )
                averageValue = deltaToNextKeyPoint->buccal.mm() * averageFraction;

            if ( drawEditValue_(
                     editValueWidth, setFinalButtonSize, fitButtonSize, averageButtonSize, toothId, disableReason, ctx,
                     buccalDelta, "Buccal", cellFormatTranslation, selectedToFinalDeltas_.buccal.mm(),
                     restrictionViolated, minValue, maxValue, averageValue ) )
            {
                selectedDeltas_.buccal = buccalDelta;
                selectedFilter_.showBuccal = true;
                selectedFilter_.showAllTranslation = true;
                changed = true;
            }
        }

        if ( controls_.popupMotionType == DataModel::ToothMotionType::Rotation ||
             controls_.popupMotionType == DataModel::ToothMotionType::All )
        {
            // Fifth row
            ImGui::TableNextColumn();
            if ( drawFilterCheckbox_( toothId, disableReason, s_tr( "Rotation" ), selectedFilter_.showAllRotation ) )
            {
                selectedFilter_.showRotation = selectedFilter_.showAllRotation;
                selectedFilter_.showInclination = selectedFilter_.showAllRotation;
                selectedFilter_.showAngulation = selectedFilter_.showAllRotation;

                selectedDeltas_.rotation = 0.f;
                selectedDeltas_.inclination = 0.f;
                selectedDeltas_.angulation = 0.f;
                changed = true;
            }

            ImGui::TableNextColumn();
            ImGui::SameLine();
            ImGui::Text( "%s", section.rotationDeltaText.c_str() );

            // Sixth row
            ImGui::TableNextColumn();
            ImGui::Indent();
            if ( drawFilterCheckbox_( toothId, disableReason, s_tr( "Rot. (\u00B0)" ), selectedFilter_.showRotation ) )
            {
                selectedDeltas_.rotation = 0.f;
                changed = true;
            }
            ImGui::Unindent();

            ImGui::TableNextColumn();
            float rotationDelta = selectedDeltas_.rotation.degrees();

            bool restrictionViolated = ( stagesNumber < requirements[2] );
            float minValue =
                getRestrictionMinValue( restrictionsForRange, TeethTransforms::ElementaryMovementType::OwnRotation );
            float maxValue =
                getRestrictionMaxValue( restrictionsForRange, TeethTransforms::ElementaryMovementType::OwnRotation );
            std::optional<float> averageValue;
            if ( deltaToNextKeyPoint.has_value() )
                averageValue = deltaToNextKeyPoint->rotation.degrees() * averageFraction;

            if ( drawEditValue_(
                     editValueWidth, setFinalButtonSize, fitButtonSize, averageButtonSize, toothId, disableReason, ctx,
                     rotationDelta, "Rotation", cellFormatRotation, selectedToFinalDeltas_.rotation.degrees(),
                     restrictionViolated, minValue, maxValue, averageValue ) )
            {
                selectedDeltas_.rotation = degToRad( rotationDelta );
                selectedFilter_.showRotation = true;
                selectedFilter_.showAllRotation = true;
                changed = true;
            }

            // Seventh row
            ImGui::TableNextColumn();
            ImGui::Indent();
            if ( drawFilterCheckbox_(
                     toothId, disableReason, s_tr( "Incl. (\u00B0) " ), selectedFilter_.showInclination ) )
            {
                selectedDeltas_.inclination = 0.f;
                changed = true;
            }
            ImGui::Unindent();

            ImGui::TableNextColumn();
            float inclinationDelta = selectedDeltas_.inclination.degrees();

            restrictionViolated = ( stagesNumber < requirements[0] );
            minValue = getRestrictionMinValue(
                restrictionsForRange, TeethTransforms::ElementaryMovementType::InclinationRotation );
            maxValue = getRestrictionMaxValue(
                restrictionsForRange, TeethTransforms::ElementaryMovementType::InclinationRotation );
            averageValue.reset();
            if ( deltaToNextKeyPoint.has_value() )
                averageValue = deltaToNextKeyPoint->inclination.degrees() * averageFraction;

            if ( drawEditValue_(
                     editValueWidth, setFinalButtonSize, fitButtonSize, averageButtonSize, toothId, disableReason, ctx,
                     inclinationDelta, "Inclination", cellFormatRotation, selectedToFinalDeltas_.inclination.degrees(),
                     restrictionViolated, minValue, maxValue, averageValue ) )
            {
                selectedDeltas_.inclination = degToRad( inclinationDelta );
                selectedFilter_.showInclination = true;
                selectedFilter_.showAllRotation = true;
                changed = true;
            }

            // Eighth row
            ImGui::TableNextColumn();
            ImGui::Indent();
            if ( drawFilterCheckbox_(
                     toothId, disableReason, s_tr( "Ang. (\u00B0)" ), selectedFilter_.showAngulation ) )
            {
                selectedDeltas_.angulation = 0.f;
                changed = true;
            }
            ImGui::Unindent();

            ImGui::TableNextColumn();
            float angulationDelta = selectedDeltas_.angulation.degrees();

            restrictionViolated = ( stagesNumber < requirements[1] );
            minValue = getRestrictionMinValue(
                restrictionsForRange, TeethTransforms::ElementaryMovementType::AngulationRotation );
            maxValue = getRestrictionMaxValue(
                restrictionsForRange, TeethTransforms::ElementaryMovementType::AngulationRotation );
            averageValue.reset();
            if ( deltaToNextKeyPoint.has_value() )
                averageValue = deltaToNextKeyPoint->angulation.degrees() * averageFraction;

            if ( drawEditValue_(
                     editValueWidth, setFinalButtonSize, fitButtonSize, averageButtonSize, toothId, disableReason, ctx,
                     angulationDelta, "Angulation", cellFormatRotation, selectedToFinalDeltas_.angulation.degrees(),
                     restrictionViolated, minValue, maxValue, averageValue ) )
            {
                selectedDeltas_.angulation = degToRad( angulationDelta );
                selectedFilter_.showAngulation = true;
                selectedFilter_.showAllRotation = true;
                changed = true;
            }
        }

        ImGui::EndTable();
    }

    return changed;
}

void StagingWidget::drawCellContextMenu_( const char* popupMenuName, const StagingWidget::DrawContext& ctx )
{
    if ( sBeginMenuPopup( popupMenuName ) )
    {
        const auto tooth =
            DataModel::getTooth( ctx.activeJawPair, caseCache_[activeJawType_].tids[controls_.popupToothIndex] );
        assert( tooth );

        const auto& jawPair = DataModel::getActiveJawPair();

        if ( tooth && controls_.popupStageIndex != tooth->getStages().getInitialStageIndex() &&
             controls_.popupStageIndex != tooth->getStages().getFinalStageIndex() &&
             controls_.popupStageIndex > ctx.stageController.getInitial().index &&
             controls_.popupStageIndex < ctx.stageController.getFinal( activeJawType_ ).index &&
             DataModel::isToothMovable( jawPair, tooth->getToothID() ) )
        {
            if ( tooth->getStages().hasKeyPoint( controls_.popupStageIndex ) )
            {
                const auto deletePointMenuId = s_tr( "Delete keyframe" ) + "##ToothPathPopupMenu";
                if ( ImGui::MenuItem( deletePointMenuId.c_str() ) )
                {
                    DentalBitset changedIds;
                    changedIds.insert( tooth->getToothID() );
                    MR::AppendHistory<SI::HistoryActions::TeethStagesChanged>( changedIds );

                    tooth->getStages().removeKeyPoint( controls_.popupStageIndex );

                    EventDataTeethChanged eventData{ changedIds };
                    DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );
                    ImGui::CloseCurrentPopup();
                }
            }
            else
            {
                const auto addKeyPointMenuId = s_tr( "Add keyframe" ) + "##ToothPathPopupMenu";
                if ( ImGui::MenuItem( addKeyPointMenuId.c_str() ) )
                {
                    DentalBitset changedIds;
                    changedIds.insert( tooth->getToothID() );
                    MR::AppendHistory<SI::HistoryActions::TeethStagesChanged>( changedIds );

                    bool success = true;
                    if ( controls_.popupStageIndex > tooth->getStages().getFinalStageIndex() )
                    {
                        success = DataModel::moveToothFinalStage( tooth, controls_.popupStageIndex + 1 );
                    }
                    if ( success )
                    {
                        const MR::AffineXf3f newStageXf = DataModel::calcToothStageTransform(
                            ctx.activeJawPair, tooth->getToothID(), controls_.popupStageIndex );
                        DataModel::addToothStage(
                            tooth, controls_.popupStageIndex, newStageXf, DataModel::StagingKeyPointType::Manual,
                            DataModel::MovementFilter{}, DataModel::ToothMotionType::All,
                            DataModel::StagingKeyPointOrigin::Doctor );

                        EventDataTeethChanged eventData{ changedIds };
                        DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );
                    }
                    ImGui::CloseCurrentPopup();
                }
            }
        }

        // Add Stage for one tooth: its movement from this stage on is a stage later, the other teeth keep theirs.
        // Not on the initial model, which would shift off it, nor past the tooth's final position, where it stands
        const auto addToothStageMenuId = s_tr( "Add stage for this tooth" ) + "##ToothPathPopupMenu";
        if ( tooth && controls_.popupStageIndex > tooth->getStages().getInitialStageIndex() &&
             controls_.popupStageIndex <= tooth->getStages().getFinalStageIndex() &&
             DataModel::isToothMovable( jawPair, tooth->getToothID() ) &&
             ImGui::MenuItem( addToothStageMenuId.c_str() ) )
        {
            SCOPED_HISTORY( _t( "Add stage for tooth" ) );

            DentalBitset changedIds;
            changedIds.insert( tooth->getToothID() );
            // the plan grows by a stage when this tooth was the last to reach its final position
            MR::AppendHistory<SI::HistoryActions::StagesAndTeethStagesChanged>( changedIds );
            DataModel::insertEmptyStage( ctx.activeJawPair, changedIds, controls_.popupStageIndex );

            DataModel::initStageController( ctx.activeJawPair, true );

            SI::HistoryActions::correctExtractedOnStageTeethStatusWithHistory(
                ctx.activeJawPair, DataModel::StageController::instance().getFinal().index );

            EventDataTeethChanged eventData{ changedIds };
            DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );
            ImGui::CloseCurrentPopup();
        }

        // Delete Stage for one tooth: its movement after this stage comes a stage earlier, a key point here goes
        // with the stage. Strictly between its initial and final positions, which ToothStages::remove keeps
        const auto deleteToothStageMenuId = s_tr( "Delete stage for this tooth" ) + "##ToothPathPopupMenu";
        if ( tooth && controls_.popupStageIndex > tooth->getStages().getInitialStageIndex() &&
             controls_.popupStageIndex < tooth->getStages().getFinalStageIndex() &&
             DataModel::isToothMovable( jawPair, tooth->getToothID() ) &&
             ImGui::MenuItem( deleteToothStageMenuId.c_str() ) )
        {
            SCOPED_HISTORY( _t( "Delete stage for tooth" ) );

            DentalBitset changedIds;
            changedIds.insert( tooth->getToothID() );
            // the plan gets a stage shorter when this tooth was the last to reach its final position
            MR::AppendHistory<SI::HistoryActions::StagesAndTeethStagesChanged>( changedIds );
            tooth->getStages().remove( controls_.popupStageIndex );

            DataModel::initStageController( ctx.activeJawPair, true );

            SI::HistoryActions::correctExtractedOnStageTeethStatusWithHistory(
                ctx.activeJawPair, DataModel::StageController::instance().getFinal().index );

            EventDataTeethChanged eventData{ changedIds };
            DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );
            ImGui::CloseCurrentPopup();
        }

        ImGui::EndPopup();
    }
}

void StagingWidget::drawStageContextMenu_( const char* popupMenuName, const StagingWidget::DrawContext& ctx )
{
    if ( !sBeginMenuPopup( popupMenuName ) )
        return;
    MLHELPERS_FINALLY( ImGui::EndPopup(); );

    // MenuItem takes no icon, so the items are drawn by hand over a Selectable: an icon, where there is one, in a
    // column of its own and every caption after that column, so that the items line up as the design draws them
    const float iconSide = ImGui::GetTextLineHeight();
    const float iconColumn = iconSide + ImGui::GetStyle().ItemInnerSpacing.x;
    const ImVec4& textColor = ImGui::GetStyleColorVec4( ImGuiCol_Text );
    const auto item = [&]( const std::string& caption, const std::string& id, const char* icon, const char* tooltip )
    {
        const ImVec2 pos = ImGui::GetCursorScreenPos();
        const bool clicked = ImGui::Selectable(
            id.c_str(), false, ImGuiSelectableFlags_None,
            { iconColumn + ImGui::CalcTextSize( caption.c_str() ).x, iconSide } );
        ImGuiHelpers::setEnabledTooltipIfHovered( tooltip );

        ImDrawList* drawList = ImGui::GetWindowDrawList();
        if ( icon )
        {
            const MR::Color iconColor( textColor.x, textColor.y, textColor.z, textColor.w );
            if ( const auto image = ImGuiHelpers::loadIconSVG( icon, { iconSide, iconSide }, iconColor ) )
                drawList->AddImage(
                    image->getImTextureId(), pos, ImVec2( pos.x + iconSide, pos.y + iconSide ), ImVec2( 0, 1 ),
                    ImVec2( 1, 0 ) );
        }
        drawList->AddText( ImVec2( pos.x + iconColumn, pos.y ), ImGui::GetColorU32( textColor ), caption.c_str() );
        if ( clicked )
            ImGui::CloseCurrentPopup();
        return clicked;
    };

    // The tools of the whole stage first, the batches of stages under a line at the end; the final stage keeps its
    // place, so it is neither emptied after nor deleted
    const int stageIndex = controls_.popupStageIndex;
    if ( item( s_tr( "Add stage" ), "##StageNumberPopupMenu1", cAddStageIcon, sAddStagesTooltip( 1 ).c_str() ) )
        addStages_( ctx, stageIndex, 1 );
    if ( stageIndex < ctx.stageController.getFinal( activeJawType_ ).index )
    {
        if ( item(
                 s_tr( "Add empty stage" ), "##StageNumberPopupMenuEmpty", nullptr,
                 _tr( "Break the movement between two stages: the teeth stand still on the stage added" ) ) )
            addEmptyStage_( ctx, stageIndex );
        if ( item( s_tr( "Delete stage" ), "##StageNumberPopupMenuDelete", nullptr, nullptr ) )
            deleteStage_( ctx, stageIndex );
    }

    ImGui::Separator();
    constexpr int cMaxStagesAtOnce = 5;
    for ( int count = 2; count <= cMaxStagesAtOnce; ++count )
        if ( item(
                 fmt::format( f_tr( "Add {} stages" ), count ), "##StageNumberPopupMenu" + std::to_string( count ),
                 nullptr, sAddStagesTooltip( count ).c_str() ) )
            addStages_( ctx, stageIndex, count );
}

void StagingWidget::addEmptyStage_( const StagingWidget::DrawContext& ctx, const int stageIndex )
{
    SCOPED_HISTORY( _t( "Add empty stage" ) );

    const DentalBitset changedIds = DataModel::getTeethIds( ctx.activeJawPair );
    MR::AppendHistory<SI::HistoryActions::StagesAndTeethStagesChanged>( changedIds );

    const auto idsForAddEmptyStageWithKeyPoint =
        sGetTeethIdsReadyToAddEmptyStage( ctx.activeJawPair, activeJawType_, stageIndex );
    const auto idsForAddEmptyStageWithoutKeyPoint =
        DataModel::getTeethIdsMovable( ctx.activeJawPair, activeJawType_ ) - idsForAddEmptyStageWithKeyPoint;

    if ( !idsForAddEmptyStageWithKeyPoint.empty() )
        DataModel::insertKeyPointsWithNoMovement( ctx.activeJawPair, idsForAddEmptyStageWithKeyPoint, stageIndex );
    if ( !idsForAddEmptyStageWithoutKeyPoint.empty() )
        DataModel::insertEmptyStage( ctx.activeJawPair, idsForAddEmptyStageWithoutKeyPoint, stageIndex + 1 );

    MR::AppendHistory<SI::HistoryActions::IPRChanged>();
    constexpr bool notShiftOnEqualStage = true;
    TeethIPRUtils::shiftTeethIPR( *DataModel::getActiveJawPair(), activeJawType_, stageIndex, 1, notShiftOnEqualStage );

    DataModel::initStageController( ctx.activeJawPair, true );
    (void)DataModel::StageController::instance().switchTo(
        { stageIndex <= ctx.stageController.getActive().index ? ctx.stageController.getActive().index + 1
                                                              : ctx.stageController.getActive().index } );

    SI::HistoryActions::correctExtractedOnStageTeethStatusWithHistory(
        ctx.activeJawPair, DataModel::StageController::instance().getFinal().index );

    EventDataTeethChanged eventData{ changedIds };
    DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );
}

void StagingWidget::deleteStage_( const StagingWidget::DrawContext& ctx, const int stageIndex )
{
    SCOPED_HISTORY( _t( "Delete stage" ) );

    const DentalBitset changedIds = DataModel::getTeethIds( ctx.activeJawPair );

    MR::AppendHistory<SI::HistoryActions::StagesAndTeethStagesChanged>( changedIds );
    DataModel::removeStage( ctx.activeJawPair, stageIndex, activeJawType_ );

    MR::AppendHistory<SI::HistoryActions::IPRChanged>();
    TeethIPRUtils::shiftTeethIPR( *DataModel::getActiveJawPair(), activeJawType_, stageIndex, -1 );

    DataModel::initStageController( ctx.activeJawPair, true );
    (void)DataModel::StageController::instance().switchTo(
        { stageIndex < ctx.stageController.getActive().index ? ctx.stageController.getActive().index - 1
                                                             : ctx.stageController.getActive().index } );
    // TODO: process potential error

    SI::HistoryActions::correctExtractedOnStageTeethStatusWithHistory(
        ctx.activeJawPair, DataModel::StageController::instance().getFinal().index );

    EventDataTeethChanged eventData{ changedIds };
    DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );
}

void StagingWidget::addStages_( const StagingWidget::DrawContext& ctx, const int stageIndex, const int count )
{
    SCOPED_HISTORY( count == 1 ? _t( "Add stage" ) : _t( "Add stages" ) );

    const DentalBitset changedIds = DataModel::getTeethIds( ctx.activeJawPair );
    MR::AppendHistory<SI::HistoryActions::StagesAndTeethStagesChanged>( changedIds );
    const DentalBitset movableIds = DataModel::getTeethIdsMovable( ctx.activeJawPair, activeJawType_ );
    for ( int i = 0; i < count; ++i )
        DataModel::insertEmptyStage( ctx.activeJawPair, movableIds, stageIndex );

    MR::AppendHistory<SI::HistoryActions::IPRChanged>();
    TeethIPRUtils::shiftTeethIPR( *DataModel::getActiveJawPair(), activeJawType_, stageIndex, count );

    DataModel::initStageController( ctx.activeJawPair, true );
    (void)DataModel::StageController::instance().switchTo(
        { stageIndex <= ctx.stageController.getActive().index ? ctx.stageController.getActive().index + count
                                                              : ctx.stageController.getActive().index } );
    // TODO: process potential error

    SI::HistoryActions::correctExtractedOnStageTeethStatusWithHistory(
        ctx.activeJawPair, DataModel::StageController::instance().getFinal().index );

    EventDataTeethChanged eventData{ changedIds };
    DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );
}

void StagingWidget::processStageSwitching_( const DrawContext& ctx )
{
    if ( controls_.popupType != PopupType::None )
    {
        return;
    }

    if ( ImGui::IsMouseDoubleClicked( ImGuiMouseButton_Left ) && controls_.isStageHovered && controls_.isToothHovered &&
         !ctx.stageController.isBlocked() )
    {
        controls_.isSelected = false;
        (void)DataModel::StageController::instance().switchTo(
            { controls_.hoveredStageIndex } ); // TODO: process potential error
    }
}

void StagingWidget::processMouseClicks_( const DrawContext& ctx )
{
    processStagePointCapture_( ctx );
    processStagePointRelease_( ctx );
    processRightClickMenu_( ctx );
    processStageSwitching_( ctx );
}

void StagingWidget::drawWidgetContent( bool readOnly )
{
    readOnly_ = readOnly;

    const StagingWidget::StagingWidgetStyle style = getStagingWidgetStyle();

    if ( viewportSize_.x * viewportSize_.y < 1.f )
        return; // do not draw on a collapsed view

    // a long operation rewrites the stages from a worker thread, and reading them here would race with it
    if ( MR::ProgressBar::isOrdered() )
        return;

    const auto& activeJawPair = DataModel::getActiveJawPair();
    const auto& stageController = DataModel::StageController::instance();

    if ( canvasSize_.x < 1.0f )
    { // fake canvas size for first frame
        updateCanvasSize_( style, stageController );
    }

    const MR::Vector2f tablePosOnCanvas = MR::Vector2f{
        style.tableLeftIndent + style.cellBorderWidth * 0.5f + 1.0f, style.cellBorderWidth * 0.5f + 1.0f };
    const int teethCount = static_cast<int>( caseCache_[activeJawType_].tids.size() );

    DrawContext ctx{ style, stageController, activeJawPair, activeJawType_, tablePosOnCanvas, teethCount, canvasSize_ };

    drawTeethId_( ctx );

    drawSplitButtons_( ctx );
    drawScrollableCanvas_( ctx );
    processMouseClicks_( ctx );
}

bool StagingWidget::updateCanvasSize_(
    const StagingWidgetStyle& style, const DataModel::StageController& stageController )
{
    const float tableHeight = stageController.count( activeJawType_ ) * style.cellHeight +
        ( stageController.count( activeJawType_ ) + 1 ) * style.cellBorderWidth;
    MR::Vector2f canvasSize = { viewportSize_.x, tableHeight };
    if ( canvasSize == canvasSize_ )
    {
        return false;
    }
    caseCache_[activeJawType_].teethPaths.clear();
    canvasSize_ = canvasSize;
    return true;
}

void StagingWidget::updateHoveredToothAndStage_( const DrawContext& ctx )
{
    if ( controls_.popupType != PopupType::None )
    {
        return;
    }

    const MR::Vector2f mousePos = MR::Vector2f( ImGui::GetMousePos().x, ImGui::GetMousePos().y );
    const MR::Vector2f& target = ctx.fromScreentoCanvas( mousePos );

    MR::Vector2f relativeTarget = target - ctx.tablePositionOnCanvas;
    float fullCellWidth = ctx.cellSize.x + ctx.style.cellBorderWidth;
    float fullCellHeight = ctx.cellSize.y + ctx.style.cellBorderWidth;

    controls_.hoveredToothIndex = static_cast<int>( std::floor( relativeTarget.x / fullCellWidth ) );
    controls_.isToothHovered =
        controls_.hoveredToothIndex >= 0 && controls_.hoveredToothIndex < caseCache_[activeJawType_].tids.size();
    // left of the first column and still on the canvas: the indent the stage numbers are drawn in
    controls_.isStageNumberHovered = relativeTarget.x < 0.f && target.x >= 0.f;

    controls_.targetStageIndex = static_cast<int>( std::floor( relativeTarget.y / fullCellHeight ) );
    controls_.hoveredStageIndex = ImGui::IsWindowHovered() ? controls_.targetStageIndex : -1;

    updateCellHoveredParts_( relativeTarget, fullCellWidth, fullCellHeight );

    if ( iprVisible_ )
    {
        bool isInsideIprIndicator =
            checkIfInsideIprIndicator( controls_.cellHorizontalPartHovered, relativeTarget, fullCellWidth, ctx );
        updateIprHover_( controls_.cellHorizontalPartHovered, isInsideIprIndicator );
    }

    // only part of table visible when scrolling should be taken into account
    float availableHeight = std::min( viewportSize_.y, desiredCanvasHeight() );
    float scrolledY = target.y - ImGui::GetScrollY();
    bool isInsideVisiblePartOfTable = ctx.tablePositionOnCanvas.y < scrolledY && scrolledY <= availableHeight;

    controls_.isStageHovered = controls_.hoveredStageIndex >= 0 &&
        controls_.hoveredStageIndex < ctx.stageController.count( ctx.activeJawType ) && isInsideVisiblePartOfTable;

    updateMotionTypeHover_( controls_.cellHorizontalPartHovered );

    if ( controls_.isToothHovered )
    {
        updateToothPathHover_( relativeTarget, fullCellWidth, ctx );
    }
}

void StagingWidget::updateCellHoveredParts_(
    const MR::Vector2f& relativeTarget, const float fullCellWidth, const float fullCellHeight )
{
    if ( controls_.isToothHovered )
    {
        if ( relativeTarget.y / fullCellHeight - controls_.hoveredStageIndex < 0.5f )
        {
            controls_.cellVerticalPartHovered = CellVerticalPart::Upper;
        }
        else
        {
            controls_.cellVerticalPartHovered = CellVerticalPart::Lower;
        }

        if ( relativeTarget.x / fullCellWidth - controls_.hoveredToothIndex < 0.5f )
        {
            controls_.cellHorizontalPartHovered = CellHorizontalPart::Left;
        }
        else
        {
            controls_.cellHorizontalPartHovered = CellHorizontalPart::Right;
        }
    }
    else
    {
        controls_.cellVerticalPartHovered = CellVerticalPart::None;
        controls_.cellHorizontalPartHovered = CellHorizontalPart::None;
    }
}

bool StagingWidget::checkIfInsideIprIndicator(
    const CellHorizontalPart cellSideSelected, const MR::Vector2f& relativeTarget, float fullCellWidth,
    const StagingWidget::DrawContext& ctx )
{
    const int hoverIndex = controls_.hoveredToothIndex;
    bool isLeftCellHalfHovered = ( cellSideSelected == CellHorizontalPart::Left );
    const float distFromLine = isLeftCellHalfHovered ? relativeTarget.x - hoverIndex * fullCellWidth
                                                     : ( hoverIndex + 1 ) * fullCellWidth - relativeTarget.x;

    return ( distFromLine < ctx.style.iprHexagonWidthQuotient * ctx.style.iprHexagonRadius );
}

void StagingWidget::updateToothPathHover_(
    const MR::Vector2f& relativeTarget, float fullCellWidth, const StagingWidget::DrawContext& ctx )
{
    const int hoverIndex = controls_.hoveredToothIndex;
    const ToothID hoveredToothId = caseCache_[activeJawType_].tids[hoverIndex];
    if ( DataModel::isToothMovable( ctx.activeJawPair, hoveredToothId ) )
    {
        const float toothAxisCenter = ctx.MotionTypeToAxisCenter( controls_.hoveredMotionType );
        const float distFromCellCenter =
            std::abs( relativeTarget.x - ( hoverIndex + toothAxisCenter ) * fullCellWidth );
        controls_.isToothPathHovered = ( distFromCellCenter < ctx.style.keyPointOuterRadius );
    }
    else
        controls_.isToothPathHovered = false;
}

void StagingWidget::updateMotionTypeHover_( const CellHorizontalPart cellSideHovered )
{
    if ( controls_.isToothHovered && controls_.isStageHovered )
    {
        ToothID hoveredToothId = caseCache_[activeJawType_].tids[controls_.hoveredToothIndex];
        std::shared_ptr<DataModel::Tooth> tooth = DataModel::getTooth( DataModel::getActiveJawPair(), hoveredToothId );

        bool doSplitMovement = tooth->getStagesSplitFlag();
        if ( doSplitMovement )
        {
            if ( cellSideHovered == CellHorizontalPart::Left )
            {
                controls_.hoveredMotionType = DataModel::ToothMotionType::Translation;
            }
            else
            {
                controls_.hoveredMotionType = DataModel::ToothMotionType::Rotation;
            }
        }
        else
        {
            controls_.hoveredMotionType = DataModel::ToothMotionType::All;
        }

        controls_.isMotionTypeHovered = true;
    }
    else
    {
        controls_.isMotionTypeHovered = false;
        controls_.hoveredMotionType = DataModel::ToothMotionType::Invalid;
    }
}

void StagingWidget::updateIprHover_( const CellHorizontalPart cellSideHovered, bool isInsideIprIndicator )
{
    controls_.isIprHovered = false;

    if ( !isInsideIprIndicator )
    {
        return;
    }

    const auto jawPair = DataModel::getActiveJawPair();
    if ( cellSideHovered == CellHorizontalPart::Left )
    {
        if ( 0 < controls_.hoveredToothIndex && controls_.hoveredToothIndex < caseCache_[activeJawType_].tids.size() )
        {
            ToothID hoveredToothId = caseCache_[activeJawType_].tids[controls_.hoveredToothIndex];
            ToothID prevToothId = caseCache_[activeJawType_].tids[controls_.hoveredToothIndex - 1];
            auto maybeIpr = TeethIPRUtils::getIPRForStage(
                *jawPair, sMakeOrderedPair( prevToothId, hoveredToothId ), controls_.hoveredStageIndex );
            if ( maybeIpr.has_value() /* && maybeIpr.value().stageNumber == controls_.hoveredStageIndex*/ )
            {
                assert( maybeIpr.value().stageNumber == controls_.hoveredStageIndex );
                controls_.isIprHovered = true;
                controls_.hoveredIprToothIndex = controls_.hoveredToothIndex - 1;
            }
        }
    }
    else
    {
        if ( 0 <= controls_.hoveredToothIndex &&
             controls_.hoveredToothIndex + 1 < caseCache_[activeJawType_].tids.size() )
        {
            ToothID hoveredToothId = caseCache_[activeJawType_].tids[controls_.hoveredToothIndex];
            ToothID nextToothId = caseCache_[activeJawType_].tids[controls_.hoveredToothIndex + 1];
            auto maybeIpr = TeethIPRUtils::getIPRForStage(
                *jawPair, sMakeOrderedPair( hoveredToothId, nextToothId ), controls_.hoveredStageIndex );
            if ( maybeIpr.has_value() /* && maybeIpr.value().stageNumber == controls_.hoveredStageIndex */ )
            {
                assert( maybeIpr.value().stageNumber == controls_.hoveredStageIndex );
                controls_.isIprHovered = true;
                controls_.hoveredIprToothIndex = controls_.hoveredToothIndex;
            }
        }
    }
}

void StagingWidget::setActiveJaw( JawType jawType )
{
    if ( activeJawType_ != jawType )
    {
        activeJawType_ = jawType;
        caseCache_[activeJawType_].teethPaths.clear();
    }
}

void StagingWidget::setToothPathsVisible_( bool enabled )
{
    toothPathsVisible_ = enabled;
}

bool StagingWidget::getToothPathsVisible_() const
{
    return toothPathsVisible_;
}

void StagingWidget::setIprVisible_( bool enabled )
{
    iprVisible_ = enabled;
}

bool StagingWidget::getIprVisible_() const
{
    return iprVisible_;
}

void StagingWidget::setPonticKeyframesVisible_( bool enabled )
{
    if ( ponticKeyframesVisible_ == enabled )
        return;

    ponticKeyframesVisible_ = enabled;

    // rebuild the table cache so pontic rows are added/removed; indices into tids change,
    // so drop any active selection/hover to avoid referencing stale rows
    controls_ = {};
    if ( const auto activeJawPair = DataModel::getActiveJawPair() )
        rebuildCache_( activeJawPair );
}

bool StagingWidget::getPonticKeyframesVisible_() const
{
    return ponticKeyframesVisible_;
}

void StagingWidget::calcStageIntersections_( JawType jawType )
{
    StagingCollisions::DetectParams detectParams;
    detectParams.jawType = jawType;
    caseCache_[jawType].stageIntersections =
        StagingCollisions::collisionFlagsByStage( DataModel::getActiveJawPair(), detectParams );
}

std::vector<StagingWidget::ToothPathSection> StagingWidget::calcToothPath_(
    const DrawContext& ctx, const int toothIndex, DataModel::ToothMotionType motionType )
{
    const ToothID& tid = caseCache_[activeJawType_].tids[toothIndex];
    const auto& tooth = DataModel::getTooth( ctx.activeJawPair, tid );
    std::vector<StagingWidget::ToothPathSection> toothPath;

    if ( !tooth )
    {
        return toothPath;
    }

    const auto& stages = DataModel::getToothStagesForMotionType( tooth, motionType );

    if ( stages.count() < 2 )
    {
        return toothPath;
    }

    const float xfCompareEpsilon = getEpsilonForMotionType( motionType );
    if ( !DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        if ( stages.count() == 2 &&
             XfUtils::closeEnough( stages.getInitialXf(), stages.getFinalXf(), xfCompareEpsilon ) )
            return toothPath;
    }

    auto nextStageIt = stages.begin();
    auto thisStageIt = nextStageIt++;

    MR::Vector2f canvasPoint = ctx.calcCellCenterOnCanvas( toothIndex, thisStageIt->first, motionType );
    MR::Vector2f nextCanvasPoint = ctx.calcCellCenterOnCanvas( toothIndex, nextStageIt->first, motionType );

    if ( !DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        // do not render first line if xf not changed between initial and first stage
        if ( nextStageIt->second.type != DataModel::StagingKeyPointType::Final &&
             XfUtils::closeEnough( thisStageIt->second.xf, nextStageIt->second.xf, xfCompareEpsilon ) )
        {
            thisStageIt = nextStageIt;
            ++nextStageIt;

            if ( nextStageIt == stages.end() )
            {
                return toothPath;
            }
            canvasPoint = nextCanvasPoint;
        }
    }

    while ( nextStageIt != stages.end() )
    {
        nextCanvasPoint = ctx.calcCellCenterOnCanvas( toothIndex, nextStageIt->first, motionType );
        /*
        if ( !DeveloperModePlugin::isDeveloperModeEnabled() )
        {
            // do not render last line if xf not changet between pre-final and final stage
            if ( nextStageIt->second.type == DataModel::StagingKeyPointType::Final &&
                 XfUtils::closeEnough( thisStageIt->second.xf, nextStageIt->second.xf, xfCompareEpsilon ) )
            {
                break;
            }
        }
        */
        const DataModel::ToothTransformDelta delta =
            DataModel::getToothTransformDelta( tooth, thisStageIt->second.xf, nextStageIt->second.xf );

        // TODO: make unified comparison with used in XfUtils::closeEnough
        bool noMotion = XfUtils::closeEnough( thisStageIt->second.xf, nextStageIt->second.xf, xfCompareEpsilon );
        //( XfUtils::loadXf( delta.transforms ).b.length() < 0.05f && delta.minRotationAngle.degrees() < 0.05f );

        int thisStageIndex = thisStageIt->first;
        int nextStageIndex = nextStageIt->first;

        if ( controls_.isSelected && !controls_.isGroupShiftActivated_ )
        {
            if ( controls_.selectedToothIndex == toothIndex )
            {
                if ( controls_.selectedStageIndex == thisStageIndex )
                {
                    thisStageIndex = sCorrectSingleMovedStageIndex(
                        tooth->getToothID(), stages, controls_.selectedStageIndex, controls_.targetStageIndex,
                        motionType );
                    canvasPoint = ctx.calcCellCenterOnCanvas( toothIndex, thisStageIndex, motionType );
                }
                if ( controls_.selectedStageIndex == nextStageIndex )
                {
                    nextStageIndex = sCorrectSingleMovedStageIndex(
                        tooth->getToothID(), stages, controls_.selectedStageIndex, controls_.targetStageIndex,
                        motionType );
                    nextCanvasPoint = ctx.calcCellCenterOnCanvas( toothIndex, nextStageIndex, motionType );
                }
            }
        }
        else if ( controls_.isGroupShiftActivated_ )
        {
            if ( controls_.selectedToothIndex == toothIndex )
            {
                int stagesShift = controls_.targetStageIndex - controls_.selectedStageIndex;

                if ( stagesShift < 0 )
                {
                    int firstVisibleStageIndex = 0;

                    auto initialStageeyPointAndNext = stages.getClosestKeyPoints( stages.getInitialStageIndex() );
                    bool pairIsValid =
                        initialStageeyPointAndNext.second.has_value() && initialStageeyPointAndNext.first.has_value();

                    if ( pairIsValid &&
                         XfUtils::closeEnough(
                             initialStageeyPointAndNext.first.value()->second.xf,
                             initialStageeyPointAndNext.second.value()->second.xf, xfCompareEpsilon ) )
                    {
                        firstVisibleStageIndex = initialStageeyPointAndNext.second.value()->first;
                    }

                    if ( firstVisibleStageIndex + stagesShift < 0 )
                    {
                        stagesShift -= firstVisibleStageIndex + stagesShift;
                    }
                }
                if ( stages.getFinalStageIndex() + stagesShift > sGetLimitMoveStageIndex( tooth->getToothID() ) )
                {
                    stagesShift = sGetLimitMoveStageIndex( tooth->getToothID() ) - stages.getFinalStageIndex();
                }
                canvasPoint = ctx.calcCellCenterOnCanvas( toothIndex, thisStageIndex + stagesShift, motionType );
                nextCanvasPoint = ctx.calcCellCenterOnCanvas( toothIndex, nextStageIndex + stagesShift, motionType );
            }
        }

        bool isOverRestricted = false;
        if ( ctx.activeJawPair->getStageRestrictions().index()[tid] )
        {
            const DataModel::ClinicalRestriction& restrictions = ctx.activeJawPair->getStageRestrictions()[tid];
            const auto requirements = DataModel::findStageNumberRequirementsForTransforms( delta, restrictions );
            const float requiredStagesNumber =
                DataModel::findRequiredStageNumberForMotionType( requirements, motionType );

            if ( float( nextStageIndex - thisStageIndex ) < requiredStagesNumber )
            {
                isOverRestricted = true;
            }
        }

        ToothPathSection pathSection;
        pathSection.toothId = tid;
        pathSection.stage1 = thisStageIt->first;
        pathSection.stage2 = nextStageIt->first;
        pathSection.combinedDeltaText = ctx.getCaptionText( delta, motionType );
        pathSection.translationDeltaText = ctx.getCaptionText( delta, DataModel::ToothMotionType::Translation );
        pathSection.rotationDeltaText = ctx.getCaptionText( delta, DataModel::ToothMotionType::Rotation );
        pathSection.color = ctx.getLineColor( motionType, isOverRestricted, noMotion );
        pathSection.colorPriority = ctx.getLineColorPriority( isOverRestricted, noMotion );
        pathSection.pointOnCanvas1 = canvasPoint;
        pathSection.pointOnCanvas2 = nextCanvasPoint;

        if ( motionType == DataModel::ToothMotionType::All )
        {
            pathSection.filterOn = nextStageIt->second.movementFilter.isFilterOn();
        }
        else if ( motionType == DataModel::ToothMotionType::Translation )
        {
            pathSection.filterOn = nextStageIt->second.movementFilter.isTranslationFiltered();
        }
        else if ( motionType == DataModel::ToothMotionType::Rotation )
        {
            pathSection.filterOn = nextStageIt->second.movementFilter.isRotationFiltered();
        }

        toothPath.push_back( pathSection );

        thisStageIt = nextStageIt;
        ++nextStageIt;
        canvasPoint = nextCanvasPoint;
    }
    return toothPath;
}

void StagingWidget::calcTeethPaths_( const DrawContext& ctx )
{
    caseCache_[activeJawType_].teethPaths.clear();
    caseCache_[activeJawType_].teethTranslatePaths.clear();
    caseCache_[activeJawType_].teethRotatePaths.clear();

    for ( int i = 0; i < caseCache_[activeJawType_].tids.size(); ++i )
    {
        caseCache_[activeJawType_].teethPaths.push_back( calcToothPath_( ctx, i, DataModel::ToothMotionType::All ) );
        caseCache_[activeJawType_].teethTranslatePaths.push_back(
            calcToothPath_( ctx, i, DataModel::ToothMotionType::Translation ) );
        caseCache_[activeJawType_].teethRotatePaths.push_back(
            calcToothPath_( ctx, i, DataModel::ToothMotionType::Rotation ) );
    }
}

void StagingWidget::fillCacheWithTeethIndexes_(
    const std::shared_ptr<DataModel::JawPair>& activeJawPair, JawType jawType )
{
    const auto teethIds = DataModel::getTeethIds( activeJawPair, jawType, DataModel::ExactToothType::Any );
    const auto rangeIds = jawType == JawType::Upper ? teethIds.range() : teethIds.rangeReversed();
    caseCache_[jawType] = {};
    for ( const auto toothId : rangeIds )
    {
        if ( !ponticKeyframesVisible_ && toothId.isPontic() )
            continue;
        caseCache_[jawType].tids.push_back( toothId );
    }
}

MR_REGISTER_RIBBON_ITEM( StagingWidget );
