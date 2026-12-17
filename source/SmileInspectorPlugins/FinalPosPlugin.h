#pragma once

#include "exports.h"

#include "FinalPosAiModelsService.h"
#include "FinalPosTools.h"
#include "TeethRangeSelector.h"

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "DataModel/TreatmentPlanStrategy.h"

#include "Geometry/ArchFormApproximation.h"

class ArchShapeActionFinePos;
class ArchDesignActionFinePos;
class TeethArchShapeWidget;
class ExperimentalCompassPlugin;
struct ArchShapeWidgetMenuData;

namespace RedesignArch
{
struct UnfittedTeeth;
}

// Which part of the arch the tools of Final Position work on, as the design names it. A preset is the
// pool: the chart takes teeth out of it and puts them back, but never reaches past it
enum class ToolsRegionPreset
{
    All,
    Front,
    Left,
    Right,
};

class FinalPosPlugin : public SmileListenerPlugin<MR::PreDrawListener>, public FinalPosTools::User
{
public:
    FinalPosPlugin();
    virtual ~FinalPosPlugin();

    SMILEINSPECTORPLUGINS_API static FinalPosPlugin* instance();

    virtual void updateAfterHistory( const DentalBitset* tids = nullptr ) override;

    void switchToInitialStage() const;
    void switchToFinalStage() const;

    void setActiveJaw( const JawType activeJawType );
    JawType getActiveJaw();
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual ActiveJaw::Usage jawUsage_() const override { return ActiveJaw::Usage::Both; }
    virtual void connectDataOnEnable_() override;
    virtual void disconnectDataOnDisable_() override;
    virtual void visibilityOnEnable_() override;
    virtual void setCameraOnEnable_() override;
    virtual void preDraw_() override;

    void createDialogStyle_() override;

    // the dialog of Workflow::FinalPosition::Step, which is the step of the path: what a walk asks it asks the step
    virtual bool registersAsWorkflowStep() const override { return false; }
    virtual Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) override;

    void initParamsFromConfig_();
    void setupMRS_();
    void resetMRS_();

    // return true if xf tooth modification is allowed
    bool isFinalPosModifiable_() const;

    // we want to update dialog width if the plan is locked and there are a lot less UI-elements
    void drawDialogContent_( ImGuiContext* ) override;
    // The base then puts the hand and eye in the header; in the short form this dialog is Simple alone
    bool hasSimpleInterface_() const override { return true; }

    void drawSimpleTabContent_( ImGuiContext* );
    void drawAdvancedTab_();
    void drawSettingsTab_();
    void articulateForMakeToothInCenter( const ToothID& tid, bool fiPos );
    // Arch Shrink / Arch Expand: the mode, the distance slider, the buttons and the quick distance presets
    // The grid of the design: the tools of the arch, two to a row
    void drawToolsGrid_();
    // How far Expand arch and Shrink arch move the teeth, and what bounds them - the Settings tab
    void drawArchExpansionSettings_();
    // a shrink and an expand button for every quick distance of the config, the shrinking ones first
    void drawQuickArchExpansionButtons_();
    // moves the teeth of the active jaw across the arch; a negative distance shrinks it
    void expandActiveArch_( float distance );
    // IPR on every overlapping contact of the active jaws; warns of the contacts the limits leave short
    void applyAutoIPR_();
    // Auto IPR over the jaws, with the redistributions around it when that is chosen; writes no history scope itself
    FinalPosTools::AutoIPRSummary runAutoIPR_( const std::vector<JawType>& jawTypes, const DentalBitset& region );
    // Auto IPR on both jaws over the region the AI prediction moved, in its history scope; only with the dialog open
    void applyAutoIPRAfterAi_( const DentalBitset& region );
    // Names each contact left short and the limit that kept it so
    void showAutoIPRShortWarning_( const FinalPosTools::AutoIPRSummary& summary ) const;
    std::string autoIPRShortText_( const AutoIPR::ShortContact& shortContact ) const;
    // Removes every planned IPR of the active jaws, as one step to undo
    void resetIPR_();
    // The Auto IPR block of the Settings tab: two checkboxes and two limits, in two columns
    void drawAutoIPRSettings_( bool allowAiFinalPos );
    // Dev-mode tooth chart of the active jaw that picks the teeth the tools are allowed to move
    // Section of design: chart of picked teeth, count with reset, four presets
    void drawToolsRegionRow_();
    void drawToolsRegionChart_();
    void setToolsRegionPreset_( const ToolsRegionPreset preset );
    // The jaws the chosen design of the arch has gaps for, among the ones being worked on
    std::vector<JawType> presetDesignJaws_( const int presetIndex ) const;
    // The jaws of the list the chosen design of the arch has gaps for
    std::vector<JawType> presetDesignJaws_( const int presetIndex, const std::vector<JawType>& jawTypes ) const;
    // The note under the design: the jaws it shapes, else the jaw of the case it is written for, if any
    std::string presetDesignNote_( const int presetIndex, const std::vector<JawType>& designJaws ) const;
    // What this preset comes to on the jaws being worked on: the teeth of it a tool may actually move
    DentalBitset presetMovableTeeth_( const ToolsRegionPreset preset ) const;
    // The preset the pick answers to, if any - the one whose teeth are exactly the ones picked
    std::optional<ToolsRegionPreset> matchedToolsRegionPreset_() const;
    // The teeth of a preset, before anything is asked of the case
    // and the ones of them this case lets a tool move: the jaws that are active, and nothing locked,
    // missing or pontic. This is what the row counts and what the tools are given
    DentalBitset selectedMovableTeeth_() const;
    // The teeth of the jaws being worked on whose movement goes past the restrictions of the plan
    DentalBitset teethPastLimits_() const;
    // and every tooth of those jaws a tool may move at all
    DentalBitset movableTeethOfActiveJaws_() const;

    void onFixupParameters_();
    // UI entry: wraps the core with the current model selection and a modal error reporter.
    void startAiFinalPositionPrediction_();
    // Core prediction: model id (empty = server default), predict-from-current flag, and result callbacks.
    // chargeMeteredAction bills the case for AI_FINAL_POSITION; only the UI entry point pays, headless
    // batch runs do not, so it must stay an explicit decision of the caller.
    // `region` is the teeth the prediction may move: a dialog narrows it to its pick, a headless run has none to ask.
    void runAiFinalPositionPrediction_(
        const std::string& modelId, const DentalBitset& region, const bool predictFromCurrent,
        const bool chargeMeteredAction, std::function<void()> onDone,
        std::function<void( const std::string& )> onError );

#ifndef __EMSCRIPTEN__
    // Dev-mode "Export for ML": pick an output folder, then export the open case's ML dataset (normalised into the
    // ML-model basis) for either the active ("actual") revision or the case's stored main revision. Shows a modal.
    void exportCurrentCaseForMl_( bool useActiveRevision );
#endif

    FinalPosAiModelsService aiModelsService_;

    void redesignArchForm_();
    // Tells the user which teeth the gaps could not be laid out for, and why
    static void showUnfittedTeethWarning_( const RedesignArch::UnfittedTeeth& unfittedTeeth );

    // Selected teeth back to initial xf, each with two stages of its own; then switches to final stage
    void resetTeethToInitialState_() const;
    void onPressResetButton_();

    void toggleJawVisibilityWithCamera_( const JawType activeJawType );
    void setVisibilityOnJawTypeSwitch_( const JawType activeJawType );

    // we don't want to update anything after pressing "Reset" button
    mutable bool isUpdateEnabled_ = true;

    void autoLeveling_( ToothID id, bool writeHistory );

    ExperimentalCompassPlugin* compassPlugin_ = nullptr;
    int registeredCompassObject_ = -1;
    boost::signals2::scoped_connection compassConnection_;

    IPContactsRedistribution::DirectionType directionType_;
    std::vector<DataModel::PresettedGaps> presetGaps_;
    int presetGapsIndex_ = 0;
    // Which design of a case the Advanced tab shows, counted in that list alone. Kept apart from
    // presetGapsIndex_ because showing a design is not applying it - and it has to outlive the frame it
    // was chosen in, or the combo forgets the choice before Apply is pressed
    int specialPresetIndex_ = 0;
    bool readConfigOnce_ = false;

    bool alignCBCT_ = false;
    bool autoLevelingCheckBoxOn_ = false;

    bool checkBoxEraseExportData_ = true;

    bool predictFromCurrentToothPosition_ = true;

    AutoIPR::Limits
        autoIPRLimits_; // the config's, with the jaw limit and the overlap left as the Settings tab sets them
    bool autoIPRWithAIFinalPos_ = false;
    bool redistributeAroundAutoIPR_ = false;

    friend class ArchShapeActionFinePos;
    friend class ArchDesignActionFinePos;

    int archExpansionModeIndex_ = 0; // TeethPositioning::ArchExpansionMode, an int for the mode switcher
    float archExpansionDistance_ = 0.f; // mm, of the Arch Shrink / Arch Expand buttons
    // The case this dialog works on, taken when it opens and let go when it closes: a plugin asks the
    // data model for the pair once, not at every call
    std::shared_ptr<DataModel::JawPair> jawPair_;

    // The set of picked teeth and nothing else: the modes of the selector pick runs of teeth, and this
    // dialog takes them one at a time, so its clicks are answered here rather than by the selector
    SI::UI::TeethRangeSelector toolsRegionSelector_;

    std::unique_ptr<ArchShapeWidgetMenuData> makeArchShapeWidgetMenuData_();
    std::unordered_map<JawType, std::shared_ptr<TeethArchShapeWidget>> archShapeWidgets_;
    boost::signals2::scoped_connection dataConnection_;
    float equalPresetValue_ = 0.f;

    void startMoveUnitWithHistoryPoint_(
        const std::shared_ptr<DataModel::Tooth>& toothObj, std::shared_ptr<MR::HistoryAction> widgetHistoryState );
    void saveHistoryPoint_();
    std::vector<std::shared_ptr<MR::HistoryAction>> historySaveVector_;
    ToothID pickedToothId_;

    ArchType archType_ = ArchType::BSpline;

    bool movingToothInProgress_ = false;
    bool fixMidLine_ = true;
    ToothID levelingByToothId_;
    JawType activeJawType_ = JawType::Unknown;
    // The jaws a tool is to work on: the one that is active, or both of them where both are chosen -
    // which is what the data model means by an unknown jaw, and what activeJawType_ holds then
    std::vector<JawType> activeJawTypes_() const;
    // Arch may be changed outside TeethArchShapeWidget, so the widget should be recreated for an updated arch
    void recreateActiveArchShapeWidget_();

    // The teeth of the tools region on the active jaw glow; the gingiva is InactiveJawHighlight's
    void updateGlowHighlight_();
    void clearGlowHighlight_();
    struct GlowInputs
    {
        std::optional<DentalBitset> region;
        JawType jaw = JawType::Unknown;
        unsigned paramsRevision = 0;
        bool operator==( const GlowInputs& ) const = default;
    };
    GlowInputs glowInputs_; // what the glow was last computed for
    bool glowDirty_ = true; // the movable set may have changed under the same inputs

    // Debug variables, fake articulation for FDA approval. Articulate jaw for move tooth at the global 0, and orientate
    // tooth anatomical basis across XYZ basis
    int toothFDI_debugFDA_ = 11;
    bool fiPos_debugFDA_ = true;
#ifndef __EMSCRIPTEN__
    int exportForMlTargetMode_ = 0; // dev "Export for ML" radio: 0 = actual (active) revision, 1 = main revision
#endif

    // `region` is the one the prediction was given, so what it tidies up is what it moved
    void applyAiPostProcessing_(
        const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalBitset& region,
        const bool writeHistory = true );
};
