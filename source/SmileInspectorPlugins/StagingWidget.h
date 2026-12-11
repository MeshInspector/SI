#pragma once

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include <functional>
#include <optional>

class StagingWidget : public SmileListenerPlugin<MR::PreDrawListener>
{
public:
    struct StagingWidgetStyle;

    static StagingWidget* instance();
    StagingWidget();
    virtual ~StagingWidget();

    float desiredCanvasHeight() const;
    float minimalCanvasHeight() const;
    float calcHeightOfNonCanvasUI() const;
    void setViewportSize( const MR::Vector2f& viewportSize );
    void drawWidgetContent( bool readOnly );
    void setActiveJaw( JawType jawType );

    void setToothPathsVisible_( bool enabled );
    bool getToothPathsVisible_() const;
    void setIprVisible_( bool enabled );
    bool getIprVisible_() const;
    void setPonticKeyframesVisible_( bool enabled );
    bool getPonticKeyframesVisible_() const;
private:
    virtual bool blocking() const override { return false; }

    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    void rebuildCache_( const std::shared_ptr<DataModel::JawPair>& activeJawPair );
    virtual bool onSmilePluginDisable_() override;
    virtual void connectListenersOnEnable_() override;
    virtual void connectDataOnEnable_() override;
    virtual void disconnectListenersOnDisable_() override;
    virtual void disconnectDataOnDisable_() override;
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    virtual void preDraw_() override {};

    // disable showing dialog from base class
    virtual void drawDialog( ImGuiContext* ) override {}

    struct DrawContext;
    struct DrawCanvasContext;

    struct ToothPathSection
    {
        ToothID toothId;
        int stage1 = INT_MAX;
        int stage2 = INT_MAX;
        MR::Vector2f pointOnCanvas1;
        MR::Vector2f pointOnCanvas2;
        unsigned int color = INT_MAX;
        int colorPriority = INT_MAX;
        std::string combinedDeltaText;
        std::string translationDeltaText;
        std::string rotationDeltaText;
        bool filterOn = false;
    };

    // draw functions
    void drawTeethId_( const DrawContext& ctx );
    void drawSplitButtons_( const DrawContext& ctx );
    // scrolable canvas
    void drawStageIndexes_( const DrawCanvasContext& ctx );
    // table
    void drawTableBackground_( const DrawCanvasContext& ctx );
    void drawCellsBackground_( const DrawCanvasContext& ctx );
    void drawActiveStageCells_( const DrawCanvasContext& ctx );
    // the number of this stage is under the mouse, and a right click on it opens the menu of the stage
    bool isStageNumberUnderMouse_( const int stageIndex ) const;
    // the cell under the mouse, filled where a right click opens the menu of the cell rather than the key point window
    void drawHoveredCellFill_( const DrawCanvasContext& ctx );
    void drawCellsBorders_( const DrawCanvasContext& ctx );
    void drawHoveredCellsBorder_( const DrawCanvasContext& ctx );
    void drawTeethPaths_( const DrawCanvasContext& ctx );
    void drawCellsTooltips_( const DrawCanvasContext& ctx );
    void drawToothPath_(
        const DrawCanvasContext& ctx, const std::vector<ToothPathSection>& toothPath,
        DataModel::ToothMotionType motionType, std::optional<int> highligtedSectionIndex );
    void drawKeyPoints_(
        const DrawCanvasContext& ctx, const std::vector<ToothPathSection>& toothPath,
        DataModel::ToothMotionType motionType, bool isOuter, std::optional<int> highligtedSectionIndex );
    void drawToothPathCaption_(
        const DrawCanvasContext& ctx, const std::vector<ToothPathSection>& toothPath, const ToothID& toothId,
        DataModel::ToothMotionType motionType );
    void drawIprIndicators_( const DrawCanvasContext& ctx );
    void drawTable_( const DrawCanvasContext& ctx );
    void drawScrollableCanvas_( const DrawContext& ctx );
    // mouse actions
    void processStagePointCapture_( const DrawContext& ctx );
    // Modify selectedStages according to selected and target stage indices.
    // Moves final stages for all teeth in datamodel if needed (when targetStageIndex is above final stage)
    void handleStageMove_(
        DataModel::ToothStages& selectedStages, int selectedStageIndex, int targetStageIndex,
        const StagingWidget::DrawContext& ctx );
    void writeModifiedStagesToDatamodel_(
        const std::shared_ptr<DataModel::Tooth>& tooth, const DataModel::ToothStages& stagesToWrite,
        const DataModel::ToothStages& rotationStages, const DataModel::ToothStages& translationStages );
    void processStagePointRelease_( const DrawContext& ctx );
    void moveIpr_();
    void moveGroupOfStagePoints_( const StagingWidget::DrawContext& ctx );
    void moveSingleStagePoint_( const StagingWidget::DrawContext& ctx );
    void processRightClickMenu_( const DrawContext& ctx );
    bool updatePopupContent_( const char* popupMenuName, const StagingWidget::DrawContext& ctx );
    void drawOffsetValuesPopup_( const char* popupMenuName, const StagingWidget::DrawContext& ctx );
    void writeSelectedSectionChangesToDM_( const std::shared_ptr<DataModel::Tooth>& tooth, int stage1, int stage2 );
    void drawViolationTriangle_( const StagingWidget::DrawContext& ctx );
    bool drawFilterCheckbox_( ToothID toothId, std::string disableReason, const std::string name, bool& flag );
    bool drawEditValue_(
        const float editValueWidth, const MR::Vector2f setFinalButtonSize, const MR::Vector2f fitButtonSize,
        const MR::Vector2f averageButtonSize, const ToothID toothId, std::string disableReason,
        const StagingWidget::DrawContext& ctx, float& value, const std::string& parameterName,
        const std::string& cellFormat, const float finalValue, bool restrictionViolated, const float minRestrictedValue,
        const float maxRestrictedValue, const std::optional<float> averageValue );
    bool drawOffsetValuesForSection_(
        std::shared_ptr<DataModel::Tooth> tooth, const ToothPathSection& section, const StagingWidget::DrawContext& ctx,
        std::string disableReason = "" );
    void drawCellContextMenu_( const char* popupMenuName, const StagingWidget::DrawContext& ctx );
    // the menu of a stage number in the column left of the table
    void drawStageContextMenu_( const char* popupMenuName, const StagingWidget::DrawContext& ctx );
    // inserts @p count stages before @p stageIndex into every movable tooth of the jaw, moving the IPR with them
    void addStages_( const StagingWidget::DrawContext& ctx, const int stageIndex, const int count );
    // inserts a stage after @p stageIndex on which no tooth moves, breaking the movement between the two stages
    void addEmptyStage_( const StagingWidget::DrawContext& ctx, const int stageIndex );
    // removes @p stageIndex from every tooth of the jaw, moving the IPR with it
    void deleteStage_( const StagingWidget::DrawContext& ctx, const int stageIndex );
    void processStageSwitching_( const DrawContext& ctx );
    void processMouseClicks_( const DrawContext& ctx );

    JawType activeJawType_ = JawType::Upper;

    bool readOnly_ = true;

    MR::Vector2f viewportSize_ = { 0.0f, 0.0f };
    MR::Vector2f canvasSize_ = { 0.0f, 0.0f };
    bool updateCanvasSize_( const StagingWidgetStyle& style, const DataModel::StageController& stageController );

    enum class PopupType
    {
        ContextMenu,
        StageMenu, // on a stage number, left of the table
        OffsetValues,
        None
    };

    enum class CellVerticalPart
    {
        Upper,
        Lower,
        None
    };

    enum class CellHorizontalPart
    {
        Left,
        Right,
        None
    };

    struct ControlsProperties
    {
        int hoveredToothIndex = -1;
        bool isToothHovered = false;
        int hoveredStageIndex = -1;
        int targetStageIndex = -1; // target of keypoints movement, may be more than stages count
        // when user wants to move keypoint out of the table to
        // increase stages count
        bool isStageHovered = false;
        bool isStageNumberHovered = false; // the column of stage numbers left of the table
        DataModel::ToothMotionType hoveredMotionType = DataModel::ToothMotionType::Invalid;
        bool isToothPathHovered = false;
        bool isMotionTypeHovered = false;
        bool isIprHovered = false;
        int hoveredIprToothIndex = -1; // index of a tooth left to IPR indicator
        CellVerticalPart cellVerticalPartHovered = CellVerticalPart::None;
        CellHorizontalPart cellHorizontalPartHovered = CellHorizontalPart::None;

        int selectedStageIndex = -1;
        int selectedToothIndex = -1;
        DataModel::ToothMotionType selectedMotionType = DataModel::ToothMotionType::Invalid;
        int selectedIprToothIndex = -1;

        bool isSelected = false;
        bool isGroupShiftActivated_ = false;
        bool isIprSelected = false;

        int popupStageIndex = -1;
        int popupToothIndex = -1;
        DataModel::ToothMotionType popupMotionType = DataModel::ToothMotionType::Invalid;
        CellVerticalPart popupCellVerticalPartHovered = CellVerticalPart::None;
        PopupType popupType = PopupType::None;
    } controls_;

    XfUtils::TransformValues selectedDeltas_; // xf delta values between two selected keypoints
    XfUtils::TransformValues selectedToFinalDeltas_; // xf delta values between first of two keypoints
    // and final position
    bool deltasUpdateNeeded_ = false; // to update popup contents when traversing history
    DataModel::MovementFilter selectedFilter_;

    void updateHoveredToothAndStage_( const DrawContext& ctx );
    void updateCellHoveredParts_(
        const MR::Vector2f& relativeTarget, const float fullCellWidth, const float fullCellHeight );
    bool checkIfInsideIprIndicator(
        const CellHorizontalPart cellSideSelected, const MR::Vector2f& relativeTarget, float fullCellWidth,
        const StagingWidget::DrawContext& ctx );
    void updateToothPathHover_(
        const MR::Vector2f& relativeTarget, float fullCellWidth, const StagingWidget::DrawContext& ctx );
    void updateMotionTypeHover_( const CellHorizontalPart cellSideHovered );
    void updateIprHover_( const CellHorizontalPart cellSideHovered, bool isInsideIprIndicator );

    struct CaseCache
    {
        std::vector<ToothID> tids;
        std::vector<std::map<ToothID, bool>> stageIntersections;

        std::vector<std::vector<ToothPathSection>> teethPaths;
        // split paths
        std::vector<std::vector<ToothPathSection>> teethTranslatePaths;
        std::vector<std::vector<ToothPathSection>> teethRotatePaths;

        std::vector<std::vector<ToothPathSection>>& getTeethPathsForMotionType( DataModel::ToothMotionType motionType )
        {
            switch ( motionType )
            {
            case DataModel::ToothMotionType::Translation:
                return teethTranslatePaths;
                break;
            case DataModel::ToothMotionType::Rotation:
                return teethRotatePaths;
                break;
            case DataModel::ToothMotionType::All:
            default:
                return teethPaths;
                break;
            }
        }
    };

    std::map<JawType, StagingWidget::CaseCache> caseCache_;

    int hoveredSplitButtonId_ = -1;

    bool toothPathsVisible_ = true;
    bool iprVisible_ = true;
    // when false, pontic teeth rows (and their keyframes) are excluded from the table
    bool ponticKeyframesVisible_ = true;

    void calcStageIntersections_( JawType jawType );
    // calc only intersections for specified teeth and stages
    std::vector<ToothPathSection> calcToothPath_(
        const DrawContext& ctx, const int toothIndex, DataModel::ToothMotionType motionType );
    void calcTeethPaths_( const DrawContext& ctx );
    void fillCacheWithTeethIndexes_( const std::shared_ptr<DataModel::JawPair>& activeJawPair, JawType jawType );

    boost::signals2::scoped_connection dataConnection_;
};
