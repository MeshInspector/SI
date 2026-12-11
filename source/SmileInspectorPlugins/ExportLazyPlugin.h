#pragma once
#include "exports.h"

#include "ExportCheckers.h"
#include "ExportDataSupplier.h"
#include "ExportLazyPluginSubmenu.h"
#include "PrintableModelRegionsView.h"

#include "SmileInspectorCommonPlugins/GingivaBaseEditor.h"
#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "DentalGeometry/CaseExport.h"
#include "DentalGeometry/TrimlineDentalUtils.h"

#include "DataModel/ScallopedTrimlineParams.h"
#include "DataModel/StageAndJaw.h"
#include "DataModel/ToothId.h"

#include "Utils/MergeType.h"

#include "MRMesh/MRMeshFwd.h"

#include <map>
#include <vector>

namespace DataModel
{
class Aligner;
class JawPair;
class PrintableModel;
} // namespace DataModel

namespace MR
{
class UniqueTemporaryFolder;
}

namespace CaseExport
{
struct PrintingMeshHealersEnablement;
}

namespace Libraries
{
struct LoadedFixtureBase;
}

class IPointInterpolationWidget;

class ExportLazyPlugin : public SmileListenerPlugin<MR::PreDrawListener>
{
public:
    ExportLazyPlugin();
    virtual ~ExportLazyPlugin();

    SMILEINSPECTORPLUGINS_API static ExportLazyPlugin* instance();

    virtual void drawDialog( ImGuiContext* ) override;

    SMILEINSPECTORPLUGINS_API void deleteData();

    virtual MR::Expected<void> checkPluginReadyForSave( const bool ) override
    {
        return isActive() ? MR::unexpected( s_tr( "Export is in progress" ) ) : MR::Expected<void>{};
    }
private:
    virtual bool action() override;
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void preDraw_() override;

    virtual void createDialogStyle_() override;
    virtual void drawDialogContent_( ImGuiContext* ) override;
    // the short form is the doctor mode of SI-4403: a preset, the engraving and where the export goes; the tabs are
    // the full one
    virtual bool hasSimpleInterface_() const override { return true; }
    // the export works on both jaws, choosing them by the buttons over its table: the Active Jaw button of the panel
    // says both and is locked while the dialog is open
    virtual ActiveJaw::Usage jawUsage_() const override { return ActiveJaw::Usage::FixedBoth; }
    virtual void switchStageOnEnable_() override;
    virtual void switchStageOnDisable_() override;

    virtual void visibilityOnEnable_() override;
    virtual void connectDataOnEnable_() override;
    virtual void disconnectDataOnDisable_() override;
    virtual void visibilityOnDisable_() override;

    virtual void drawInfoPanelContent_( ImGuiContext* ) const override;

    // IWorkflowState
    // for Next workflow step
    // return Work with hasWork false if no work for plugin and true if has work to do and callback for next step (task)
    // if exists
    virtual IWorkflowState::Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) override;

    // Draw and calculate critical case Violations.
    // Return are case have Critical Violations.
    bool drawDialogAndCalculateCriticalViolations( float systemScale );

    std::vector<iExportChecker::Violation> violations_;
    // What a pending data sync came from: only a stage switch leaves the manual fillers editor open.
    enum class PendingSync
    {
        None,
        EnterExport,
        StageSwitch
    } pendingSync_ = PendingSync::None;

    // Every stage of the jaw in the export table on or off, from the button over its columns
    void includeJawInExport_( const JawType jawType, const bool include );
    // Whether any stage of the jaw is ticked in the export table: the state its button over the table shows
    bool jawInExport_( const JawType jawType ) const;

    bool exportAllowed_() const;

    // return true if export was enabled immediately without saving
    bool enableExportAfterSaveCase_();

    // Export Veneer

    void exportVeneer_() const;
    void setupVisibility_( bool useDefault = false );
    void syncExportDataVisibility_();

    // Drops the already generated models of the passive stages, so they neither stay on screen nor get exported
    void removePassiveStagesData_();

    // stageIndex = -1 means all stages, stageIndex >= 0 means only this stage
    std::vector<StageAndJaw> listStagesAndJaws_(
        const std::shared_ptr<DataModel::JawPair>& jawPair, const int stageIndex = -1,
        JawType jawType = JawType::Unknown ) const;

    void trimlineRebuild_(
        const std::shared_ptr<DataModel::JawPair>& jawPair, const TRIMLINE_USER_POINTS_TYPE trimlineType );

    // Properly stop and destroy trimline widgets since objects holding trimline are often changed or substituted
    void resetTrimlineWidgets_();
    void updateTrimline_( const DataModel::DentalMeshObject* dentalMeshObject );

    // Build a trimline widget (ContourWidget or fully configured SplineTrimlineWidget) for the given
    // printable model, using the current preset settings and showTrimlineNormals_ state. Used by both
    // the regular load path (syncExportDataVisibility_) and the post-rebuild widget recreation path
    // (trimlineRebuild_) to avoid duplicating the configuration block.
    std::shared_ptr<IPointInterpolationWidget> createTrimlineWidget_(
        const std::shared_ptr<DataModel::PrintableModel>& printableModel ) const;

    // All settings that are part of a preset live here.
    // UI edits this struct directly; switchToPreset_() replaces it in one shot.
    ExportSettings currentPreset_;

    // Helpers for toggling entries in currentPreset_.steps (per-stage steps
    // GeneratePrintableModel/Matrix/Aligner and GenerateManualFillers are handled separately in
    // getAppliedExportSteps_).
    bool hasStep_( ExportStepType step ) const;
    void setStep_( ExportStepType step, bool enabled );

    // Mesh-mutating export steps (Heal Meshes / Expand / Expand and Shrink) that, once Apply All
    // has run, leave the on-screen printable model in a state where computeAndSetPrintableModelTrimline
    // can fail (regions.inner covers most faces -> empty allowedRegion -> all projections fail).
    // Returns the human-readable names of those steps that are currently enabled in currentPreset_.
    // Empty result means rebuild trimline can proceed without warning the user.
    std::vector<std::string> hasTrimLineProblemStates_() const;

    std::unordered_map<StageAndJaw, std::shared_ptr<IPointInterpolationWidget>> trimlineWidgetsMap_;
    bool useSplinesTrimlineInterpolation_ = true;

    bool savedModels_ = false;

    // UI index of the scalloped-trimline preset shown in the combobox.
    // The resolved parameters themselves live in currentPreset_.scallopedTrimlineParams.
    int selectedScallopedTrimlinePreset_ = 0;

    // Resolves the index of the configured default scalloped-trimline preset
    // (clinical.Export.DefaultTrimLinePreset) inside `presets`. Returns 0 and logs an
    // error if the configured name is not found. Caller must ensure presets is non-empty.
    int getDefaultTrimlinePresetIndex_( const std::vector<DataModel::ScallopedTrimlineParams>& presets ) const;

    boost::signals2::scoped_connection dataConnection_;

    bool isApplied_ = false;
    // the text of the engraving is not on the models yet; kept apart from isApplied_, whose drop also drops the preset
    bool engravingTextApplied_ = true;
    // the doctor mode changed what is engraved while the list was open; the models are built again once it closes
    bool engravingTextChanged_ = false;

    bool saveCaseSummaryHtml_ = false; // not part of a preset, default comes from the app config on every enable

    // Viewport-only state: whether trimline normals are displayed (not part of a preset,
    // but persists across enable/disable of the plugin).
    bool showTrimlineNormals_ = false;

    // Developer-mode coloring of the printable model bitsets, drawn under /si.
    PrintableModelRegionsView modelRegionsView_;

    // Per-jaw trimline visibility, persistent for the session (generation is independent).
    bool showTrimlineUpper_ = true;
    bool showTrimlineLower_ = true;
    bool trimlineShownForJaw_( JawType jaw ) const
    {
        return jaw == JawType::Upper ? showTrimlineUpper_ : showTrimlineLower_;
    }
    void applyTrimlineVisibilityForJaw_( JawType jaw );

    std::unique_ptr<ExportDataSupplier> exportDataSupplier_;

    // The Export button was pressed by the UI test engine, not by the user: the folder dialog of the export,
    // which opens frames later, is then answered from MR::UI::TestEngine::stageFileDialogPaths
    bool exportOrderedByTestEngine_ = false;

    // Prepare export data

    int maxStageIndex_ = 0;
    std::map<JawType, std::vector<bool>> printableModelsToExportStagesMap_;
    bool addPrintableMatricesColumnToExportTable_ = true; // for each jaw
    std::map<JawType, std::vector<bool>> printableMatricesToExportStagesMap_;
    bool selectMatrixStagesWithNewAdditiveAttachmentsOnEnable_ = false; // do it without waiting for the button
    bool addAlignersColumnToExportTable_ = true; // for each jaw
    std::map<JawType, std::vector<bool>> alignersToExportStagesMap_;

    // Check the Matrix column for every stage a new additive attachment shows up on, keeping the checked ones
    void selectMatrixStagesWithNewAdditiveAttachments_();

    void pipelineChanged_(
        std::function<void( std::shared_ptr<ExportContext> context )> callback = nullptr,
        const bool toExportTargetStorage = false, const bool keepManualFillersOpen = false );
    void pipelineChangedForFinalExport_();
    // Runs the whole export pipeline and resets the trimline and fixture base states, as Apply All does.
    void applyAll_();
    // Whether the roots cut is going to run at all: the option is on and the case type reaches it.
    bool isRootsCutEnabled_() const;
    // Asks whether the roots may be cut when the option is on, and runs onConfirmed if they may.
    void confirmRootsCutIfNeeded_( std::function<void()> onConfirmed );
    static void applyAllWithRootsCut_();
    // Cuts teeth roots by the gingiva when the option is on, the confirmation is asked before, then runs onReady.
    // onReady does not run if the cut fails or is canceled: the teeth are then not the ones the user confirmed.
    static void cutRootsIfNeededThen_( const std::function<void()>& onReady );
    static void startRootsCut_( const std::function<void()>& onReady );
    static void rebuildAfterRootsCut_( const std::function<void()>& onReady );

    // Runs the export itself; called only after the export has been charged on CMS.
    void startExport_();

    ExportSettings getExportSettings_( const StageAndJaw stageAndJaw );
    bool switchToPreset_( const int presetIndex );
    int exportSettingsPresetIndex_ = std::numeric_limits<int>::min();
    std::vector<ExportStepType> getAppliedExportSteps_( const StageAndJaw stageAndJaw ) const;

    // Set all per-stage aligner flags (for every existing jaw) to `enabled`. No-op for jaws whose
    // map entry is not yet created (early enable path).
    void setAlignerStagesForAllJaws_( bool enabled );

    std::vector<JawType> existingJawTypes_;
    // where the columns of the jaws of the export table stood the frame before, min and max x from the left edge of its
    // plate: the buttons and the captions over the table are put exactly over them
    std::vector<std::pair<float, float>> exportTableColumnsX_;

    void maybeDrawAddLabelOnGingivaUI_();
    void maybeDrawAddLabelOnToothUI_();
    // Font of an engraving, by file name; one the config names but nobody has is still shown
    bool drawFontCombo_( const char* id, std::filesystem::path& fontPath );
    std::vector<std::string> fontNames_; // read when the dialog opens

    // --------------------------------------------------------------------------------------------
    // fixture base data
    std::map<std::string, CaseExport::FillerTransforms> fillerTransformPredefines_;

    bool doShowFixtureBase_ = false;

    std::unordered_map<StageAndJaw, std::unordered_map<std::pair<ToothID, ToothID>, FillerSetup>> fillersSetup_;
    FillersRangeUIState drawFillerRangeEditorState_;

    std::unordered_map<StageAndJaw, bool> changedTrimlinesMap_; // to regenerate aligners only for specific StageAndJaws

    void createFixtureBaseObjs_( const std::shared_ptr<DataModel::JawPair>& jawPair );
    void resetFixtureBaseObjs_();
    void resetFixtureBaseObj_( const MergeType mergeType, const JawType jawType );
    void changeFixtureBaseObjsVisibility_();
    void updateFixtureBaseObjsXf_( const std::shared_ptr<DataModel::JawPair>& jawPair );
    MR::AffineXf3f getFixtureBaseObjXf_( const DataModel::PrintableModel& printableModel, const JawType jawType ) const;

    std::map<MergeType, std::map<JawType, std::shared_ptr<MR::ObjectMesh>>> fixtureObjsMap_;

    // A fixture base read from disk or from the service becomes the one of the preset; what went wrong or
    // was taken by default is shown
    void applyLoadedFixtureBase_(
        const MR::Expected<Libraries::LoadedFixtureBase>& loaded, const std::shared_ptr<DataModel::JawPair>& jawPair );
    void resetFixtureBaseData_();

    // Fixture bases of the service and from disk, one picked from them
    void drawFixtureBaseCombo_( const std::shared_ptr<DataModel::JawPair>& jawPair );
    // Adds file picked from disk to the list and picks it
    void addFixtureBaseFromDisk_(
        const std::filesystem::path& path, const std::shared_ptr<DataModel::JawPair>& jawPair );
    // the base the preset holds, by name: the list is read anew every time the dialog opens, and an
    // index into it would not survive that
    std::string fixtureBaseName_;
    // The default is picked by itself once per opening of the dialog, so a reset is not undone at once
    bool fixtureBaseDefaultTried_ = false;

    void drawFixtureBaseUploadArchiveButton_(
        const std::shared_ptr<DataModel::JawPair>& jawPair, const MR::Vector2f& uploadButtonSize );
    void drawFixtureBaseUploadJsonButton_(
        const std::shared_ptr<DataModel::JawPair>& jawPair, const MR::Vector2f& uploadButtonSize );
    void drawFixtureBaseUI_( const std::shared_ptr<DataModel::JawPair>& jawPair );
    void maybeDrawFixtureBaseUI_( const std::shared_ptr<DataModel::JawPair>& jawPair );
    void maybeDrawFixtureBaseResetSettingsUI_( const std::shared_ptr<DataModel::JawPair>& jawPair );
    void drawFixtureBasePlacementOffsetsUI_( const std::shared_ptr<DataModel::JawPair>& jawPair );
    // returns whether the offset of the jaw was changed
    bool drawFixtureBasePlacementOffsetRow_(
        const JawType jawType, const std::string& shiftXFormat, const std::string& shiftYFormat,
        const std::string& angleFormat );
    void resetFixtureBasePlacementOffsets_( const std::shared_ptr<DataModel::JawPair>& jawPair );

    // --------------------------------------------------------------------------------------------
    // The short form of the dialog, the doctor mode: the presets as buttons, then the export options
    void drawDoctorForm_( const bool webStorageAvailable, const bool localStorageAvailable );
    // The label on the gingiva of the doctor mode: its text ticked together from the placeholders, and a button that
    // turns it on and off
    void drawDoctorEngraving_();
    // Where the export goes and what follows it; the full form adds closing the case and the summary
    void drawExportOptions_( const bool webStorageAvailable, const bool localStorageAvailable, const bool full );

    // The tabs of the dialog: the preset, the printing steps and the export options
    void drawSimpleTab_( const ImVec2& buttonSize, const bool webStorageAvailable, const bool localStorageAvailable );
    // The fillers buttons and the manual fillers, then the profile and the per-stage request as tabs of their own
    // Heal Meshes and what it heals; was a block of Options on Simple
    void drawHealTab_( const ImVec2& buttonSize );
    void drawFillersTab_( const ImVec2& buttonSize );
    // The labels on the gingiva and on a tooth, and the fixture base
    void drawEngravingTab_( const std::shared_ptr<DataModel::JawPair>& jawPair );
    // The trimline type and rebuild; an orthodontical case has the settings, the scalloped and the crowding as tabs
    void drawTrimlineTab_( ImGuiContext* ctx );
    // The widget and normals settings, the file format and the developer sliders of the trimline
    void drawTrimlineSettings_();
    // The preset of the scalloped trimline, its per-tooth tables in a scroll of one height, and the preset files
    void drawScallopedTrimlineParameters_();
    // The export table and the aligners
    void drawStagesTab_( const ImVec2& buttonSize );
    // The advanced customization, and the developer controls after it
    void drawAdvancedTab_( const ImVec2& buttonSize );
    // Make Hollow, Heal Meshes and, for an orthodontical case, the two expand buttons
    void drawModelsForPrintingSection_( const ImVec2& buttonSize, const bool withExpand );
    // Aligner generation controls (ortho and retainer only)
    void drawAlignersSection_( const ImVec2& buttonSize );
    // Reset All, Apply All and Export, under the tabs
    // the doctor mode (@p full false) has Reset All and Export on one row and no Apply All
    void drawActionButtons_( const bool webStorageAvailable, const bool localStorageAvailable, const bool full );
    // Exported model format picker: the application default until the user picks one, then the user config.
    void drawExportModelFormatSelector_();
    // The height of the base the jaw's gingiva stands on; a release rebuilds its real gingiva.
    void drawGingivaHeight_( JawType jawType );
    GingivaBaseEditor gingivaBaseEdits_;
    void drawTrimlineParametersTable_( const std::string& parameterName, DentalContainer<float>& parameterByTeeth );
    void drawTrimlineInterproximalParametersTable_(
        const std::string& parameterName, DentalContainer<std::optional<float>>& parameterByTeeth );
    void drawLastToothOffsetsTable_();
    void drawSaveLoadPresetControls_( const float buttonWidth );

    bool checkExportPermissions_();
    // The export goes to the local storage: the user chose it or the case is not in the cloud.
    bool useLocalTargetStorage_() const;
};
