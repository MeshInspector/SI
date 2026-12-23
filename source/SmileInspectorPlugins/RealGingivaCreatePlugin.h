#pragma once

#include "TrimlineKeyPointsEditor.h"

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "DentalGeometry/RealGingiva/GingivaDeformers.h"
#include "DentalGeometry/RealGingiva/ZeroStageBuilder.h"

#include "MRPch/MRTBB.h"

#include <map>
#include <set>

namespace DataModel
{
class RealGingiva;
} // namespace DataModel

// Lays the cutting line out on each jaw's scan, lets it be edited and builds the zero stage, by hand or Fast Forward.
class RealGingivaCreatePlugin : public SmileBasePlugin
{
public:
    RealGingivaCreatePlugin();
    virtual ~RealGingivaCreatePlugin() noexcept override;
private:
    struct ConfigParams;

    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void visibilityOnEnable_() override;
    virtual void visibilityOnDisable_() override;
    virtual void setCameraOnEnable_() override;
    virtual void drawDialogContent_( ImGuiContext* ) override;
    // Both jaws may be chosen while the gingiva is shown, one while the cutting line is edited.
    virtual ActiveJaw::Usage jawUsage_() const override;
    virtual std::optional<JawType> jawPreferred_() const override;
    // The short form, the doctor's, is the Simple tab alone.
    virtual bool hasSimpleInterface_() const override { return true; }
    virtual void connectDataOnEnable_() override;
    virtual void disconnectDataOnDisable_() override;

    // dialog of Workflow::RealGingivaGenerator::Step, step of path: what walk asks it asks step
    virtual bool registersAsWorkflowStep() const override { return false; }
    virtual Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) override;
    // Leaving with active jaw not built along its current line and settings asks first; run asks nothing
    virtual bool shouldRunModalDialog_() override;

    // Shows the jaw with the settings it was built with: its gingiva once built and unchanged, else its cutting line.
    void showJaw_( const JawType jawType );
    // The settings of the jaw's saved line and zero stage, the config's for what it has not.
    void loadJawParams_( const JawType jawType );
    void loadZeroStageParams_( const JawType jawType );
    // The active jaw's gingiva scan with the line in the editor.
    void showLine_();
    // The active jaw's gingiva as built, with its teeth.
    void showPreview_();
    void applyJawVisibility_();
    // The cutting line of the jaw in the editor, laid out first unless it already is.
    void openLine_( const JawType jawType );
    // Lays the line out on a worker, behind a progress bar.
    void layOutLine_( const JawType jawType, std::optional<DataModel::RealGingivaTrimline> savedTrimline );
    // saveAsStep puts the line on the scan as a step of the history.
    void onLineLaidOut_(
        const JawType jawType, MR::Expected<RealGingiva::InitialTrimline> trimline, const bool saveAsStep );
    void startEditing_( const JawType jawType );
    // Puts the line on the jaw's gingiva scan, as a step of the history when it is named one.
    void saveLine_(
        const JawType jawType, const RealGingiva::InitialTrimline& trimline,
        const std::optional<std::string>& historyName );
    // A change of the saved line the plugin makes itself, which its own signal handler then skips; nullopt drops it.
    void setSavedLine_(
        const JawType jawType, std::optional<DataModel::RealGingivaTrimline> savedTrimline,
        const std::optional<std::string>& historyName );
    // The saved line of the jaw changed by an undo or a redo: what the plugin held of it is dropped and read again.
    void onTrimlineChanged_( const JawType jawType );
    // The saved key points put on the line held for the jaw, when it was laid out with the same params.
    bool restoreHeldLine_( const JawType jawType );
    // Unknown for both jaws, which shows the gingiva of both.
    void onJawSelected_( const JawType jawType );
    void showBothJaws_();
    // Back to the active jaw's camera; whether both jaws were shown.
    bool leaveBothJaws_();
    // The cutting line of the jaw the application switched to, whoever switched it; the jaw left is applied first.
    void goToJaw_( const JawType jawType );
    // Active jaw is not built along its current line and settings, or its line is still being laid out
    bool activeJawNeedsBuild_() const;
    // Leaving asks only about this: no gingiva, or changed in this session and not built
    bool activeJawUnbuiltOrChanged_() const;
    // Jaw needs building and Next was not told to go on without it
    bool nextBuilds_( const JawType jawType ) const;
    void markChanged_( const JawType jawType );
    void passWithoutBuild_( const JawType jawType );
    // The jaw left has a line or settings it is not built with: build it, switch without building, or stay on it.
    void askToBuildLeftJaw_( const JawType nextJaw );
    void switchToJaw_( const JawType jawType, const bool buildLeftJaw );
    // Takes the application's choice back to the jaw the plugin stayed on.
    void stayOnActiveJaw_();
    // Next while some jaw needs building: active jaw built if it needs it, then next jaw that does
    void passActiveJaw_();
    // Jaw built and changed here: build it before going on, or stay
    void askToBuildPassedJaw_( const JawType jawType );
    void buildPassedJaw_( const JawType jawType );
    void onJawBuiltForNext_( const JawType jawType, const MR::Expected<void>& applied );
    // Work of step in run: every jaw that needs it built at once, its line laid out by build when none is ready
    void buildForRun_();
    void onBuiltForRun_( const MR::Expected<void>& applied );
    // Next jaw to build, or gingiva of both once none is left; Next after that leaves step
    void goOnFromPassedJaw_();
    // The gingiva of every jaw, both jaws chosen when there are two, before Next leaves the step.
    void showResultForReview_();
    // First jaw, upper before lower, that needs building; Unknown when none
    JawType nextJawToBuild_() const;
    // The active jaw, or every jaw with a gingiva scan while both are shown.
    std::vector<JawType> jawsToReset_() const;
    // Their real gingiva and saved lines dropped, the line laid out anew: one step of the history. After both jaws the
    // plugin goes on as it opens, upper jaw first.
    void onResetPressed_();
    // The jaw goes back to the fake gingiva first, so no listener sees it typed real with no real gingiva.
    void removeRealGingivaWithHistory_( const JawType jawType, const std::string& historyName );
    // The draw functions below return whether a setting the zero stage is built with changed.
    // Simple, then a tab for the rest of the line, the black triangles and the fill; the finest only in developer mode.
    bool drawTabs_();
    // What a doctor sets: how far the line keeps from the teeth, and how smooth the gingiva is.
    bool drawSimpleContent_();
    // The offset from the teeth and the terminal tooth.
    void drawLineBasics_();
    // The rest of the line's settings; always false, as the line is no setting of the zero stage.
    bool drawLineDetails_();
    // The black triangles between crowns that touch: the scan's cleanup, its spikes and the bridges across them.
    bool drawBlackTriangleSettings_();
    // How the holes under the crowns are filled on the zero stage.
    bool drawUnderToothSettings_();
    // Settings set closer together than the dialog's own: there are many of them.
    bool drawCompactly_( bool ( RealGingivaCreatePlugin::*drawContent )() );
    // How the points of the line are added, moved and deleted.
    void drawEditingHints_();
    // Rebuild Line while the line is edited, Reset and Apply: one row, each button as wide as the others.
    void drawButtons_();
    // Lays the line of the active jaw out again with the current settings, in the background; saveAsStep once it is.
    void requestLineLayout_( const bool saveAsStep );
    void startLineLayout_();
    // A line laid out on scans the jaw no longer has is dropped.
    void onLineLaidOutLive_(
        const JawType jawType, const uint64_t generation, const RealGingiva::TrimlineSources& sources,
        MR::Expected<RealGingiva::InitialTrimline> trimline );
    // Drops the layouts in flight: their line is of a jaw or a session left behind.
    void forgetLineLayouts_();
    bool isLineLayoutBusy_() const { return lineLayoutRunning_ || lineLayoutPending_; }
    // What the line of the jaw is laid out from, taken once while the plugin is open.
    std::shared_ptr<const RealGingiva::TrimlineSources> trimlineSourcesOf_( const JawType jawType );
    // Why the active jaw cannot be built now; empty when it can.
    std::string buildDisableReason_() const;
    // The line follows the setting edited by the control drawn last, and is saved once the control is released.
    void followLineSetting_( const bool changed );
    bool hasCuttingLine_( const JawType jawType ) const;

    // Builds each jaw on a worker along its edited or saved line, or one laid out anew; onApplied once it is applied.
    void buildZeroStages_(
        const std::vector<JawType>& jawTypes, const ConfigParams& params,
        std::function<void( const MR::Expected<void>& )> onApplied, const bool layOutLinesAnew = false );
    // Puts the jaws built into the case as one step of the history; the error names the jaws that failed.
    MR::Expected<void> applyZeroStages_(
        const std::shared_ptr<DataModel::JawPair>& jawPair, std::vector<RealGingiva::BuiltJaw>& builtJaws );
    // Replaces the jaw's real gingiva and sets the jaw to it, each change recorded for undo.
    bool putIntoCase_( const JawType jawType, const std::shared_ptr<DataModel::RealGingiva>& realGingiva );
    // The jaw has a gingiva scan and no zero stage, or its line or settings changed since it was built, in this plugin
    // or before.
    bool needsBuild_( const JawType jawType ) const;
    // Builds the active jaw if it needs it, then shows its gingiva.
    void applyActiveJaw_();
    void onAppliedByUser_( const JawType jawType, const MR::Expected<void>& applied );
    // A setting of the zero stage changed: the jaw is built again, at once when its gingiva is shown.
    void onZeroStageSettingChanged_();
    // The cutting line or the gingiva of the active jaw.
    void drawViewSwitcher_();
    void onRealGingivaChanged_( const EventDataRealGingivaChanged& changed );
    // After the application has shown the gingiva of the jaw's model, whatever showed it.
    void applyJawVisibilityAfterCommand_();
    void applyJawVisibilityIfActive_();

    struct ConfigParams
    {
        RealGingiva::InitialTrimlineParams initialTrimline;
        RealGingiva::ZeroStageParams zeroStage;
        RealGingiva::DeformationParams deformation;
        float lineWidth = 3.f;
        MR::Color lineColor = MR::Color::black();
        // gingiva of both jaws is shown once none is left to build, and Next leaves step from there
        bool reviewResultOnNext = true;

        MLHELPERS_REFLECTED(
            ( initialTrimline )( zeroStage )( deformation )( lineWidth )( lineColor )( reviewResultOnNext ) )
    };
    ConfigParams configParams_;
    // the config's, with the line and the zero stage of the active jaw as the case has them
    ConfigParams params_;
    // in the order of each enum, in the user's language
    std::vector<std::string> fillMetricNames_;
    std::vector<std::string> underToothSmoothingNames_;

    std::shared_ptr<DataModel::JawPair> jawPair_;

    std::map<JawType, RealGingiva::InitialTrimline> jawTrimlines_;
    TrimlineKeyPointsEditor keyPointsEditor_;
    boost::signals2::scoped_connection dataConnection_;
    JawType activeJaw_ = JawType::Upper;
    // the jaws whose line or zero-stage settings changed in the plugin since they were built
    std::set<JawType> changedJaws_;
    // the active jaw shows its gingiva, not its cutting line
    bool previewing_ = false;
    // both jaws are chosen and show their gingiva; the settings stay the active jaw's, and are not edited
    bool bothJawsShown_ = false;
    // both jaws could not be chosen to show result, so Next leaves without it
    bool reviewSkipped_ = false;
    // a zero-stage setting changed while the gingiva is shown, built again once no control is held
    bool rebuildPreviewOnRelease_ = false;
    // set while the plugin itself saves a line, whose change it already holds
    bool savingLine_ = false;
    // closing asked and answered: leave without building, ask no more
    bool leaveWithoutBuild_ = false;
    // jaws Next went on from without building, in this session
    std::set<JawType> jawsPassedByNext_;

    // one layout of the line at a time; a setting changed meanwhile lays it out again once that one ends
    tbb::task_group lineLayoutTasks_;
    std::map<JawType, std::shared_ptr<const RealGingiva::TrimlineSources>> trimlineSources_;
    uint64_t lineLayoutGeneration_ = 0;
    bool lineLayoutRunning_ = false;
    bool lineLayoutPending_ = false;
    bool saveLaidOutLine_ = false;
};
