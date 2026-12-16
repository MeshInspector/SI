#pragma once
#include "exports.h"

#include "SmileInspectorCommonPlugins/HistoryActions.h"
#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "DataModelUtils/LibrariesTeethManager.h"

#include "DentalGeometry/TeethMatching.h"

#include "MRMesh/MRMeshFwd.h"

class ExperimentalCompassPlugin;
struct MatchTeethDialogStyle;

namespace MatchingTools
{

void addHistoryCheckPoint(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID& selectedTid, const std::string& checkPointName );

// Table of buttons, one for IP contact of each pair of neighbours; no header of its own, caller places it
void drawFixIntersectionTable(
    const std::shared_ptr<DataModel::JawPair>& jawPair, std::function<void( ToothID tid1, ToothID tid2 )> apply );

} // namespace MatchingTools

class MatchTeethPlugin : public SmileListenerPlugin<MR::MouseDownListener>
{
public:
    MatchTeethPlugin();
    virtual ~MatchTeethPlugin();

    SMILEINSPECTORPLUGINS_API static MatchTeethPlugin* instance();

    boost::signals2::signal<void()> signalShowAllTeeth;
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual bool onMouseDown_( MR::MouseButton btn, int modifiers ) override;
    // the dialog of Workflow::MatchTeeth::Step, which is the step of the path: what a walk asks it asks the step
    virtual bool registersAsWorkflowStep() const override { return false; }
    virtual Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) override;
    // what the open dialog does when the step is told to work: match, then fix the contacts, then the arches
    void startWorkOfDialog_();
    // library teeth of the jaw into the case; false, with the reason shown, when the library cannot give them
    bool loadLibraryTeeth_( const JawType jawType );

    virtual void drawDialogContent_( ImGuiContext* ) override;
    virtual bool hasSimpleInterface_() const override { return true; }
    // short form and Simple tab: library, matching and reset
    void drawSimpleContent_();
    // full form only: every tool of matching, intersections table and developer tools
    void drawAdvancedContent_();
    // reset of matching, in both tabs
    void drawResetButton_();
    // how to set up tooth orientation baselines by hand
    virtual void drawInfoPanelContent_( ImGuiContext* ) const override;
    // Matching works on both jaws whatever is chosen
    virtual ActiveJaw::Usage jawUsage_() const override { return ActiveJaw::Usage::FixedBoth; }
    virtual void visibilityOnEnable_() override;
    virtual void visibilityOnDisable_() override;
    virtual void selectionOnEnable_() override;

    void switchToInitialStage_();
    void setupMRS_();
    void resetMRS_();

    void createRoots_();
    void setupVisibility_();

    // Creates an archForm in case;
    void createArchForm();

    std::mutex progressMutex_;
    std::atomic<size_t> currentStep_ = 0;
    std::atomic<size_t> stepsCount_ = 0;
    // process given action, based on selectedTid_, in case of it valid process, just particular tooth, overvise
    // process all teeth in case in parallel
    void processAction(
        Matching::Action action, bool parallel = true, bool drawNotification = true,
        const JawType jawType = JawType::Unknown, MR::ProgressCallback progressCb = {},
        bool runBeforeAfterCallbacks = true );

    ToothID selectedTid_ = ToothID();
    // What was shown before one tooth was isolated by click on it; click in empty space brings it back
    struct ShownBeforeIsolation
    {
        DentalBitset teeth;
        DentalBitset crowns;
    };
    std::optional<ShownBeforeIsolation> shownBeforeIsolation_;

    std::shared_ptr<DataModel::JawPair> jawPair_;
    std::function<void()> callbackActionBefore_;
    std::function<void()> callbackActionAfter_;
    std::vector<MR::RibbonMenuItem*> enabledPlugins_;

    // what matching does to the teeth of jawPair_, by the parameters of the configuration
    Matching::TeethMatcher matcher_;

    // Try automatically resolve all IP contacts
    bool autoFixIntersection();
    std::function<void()> autoFixIntersectionAction_( std::function<void()> mainThreadPostProcessing );

    // Main method. Reads the config, based on it, makes several successive steps for solid and non-solid transformation
    // of the tooth. In each of the steps, one of Matching::Action is run by matcher_
    bool matchTeeth();
    std::function<void()> matchAction_( std::function<void()> mainThreadPostProcessing );

    // Make to action by one call. Match teeth and fix Intersections
    bool matchAndFixIntersection_();

    //////////////////////////////////////
    // Supplementary workflow functions //
    //////////////////////////////////////

    void enableIPContacts_( const bool enabled );
    void enagleTeethBasisEditPlugins_( const bool enable ) const;
    void enableGingiva_( const bool enabled, const bool visible = false ) const;
    void resetMargins_() const;
    void colorizeObjectsCrown_( const bool selected ) const;
    void selectPickedTooth_();
    void selectPickedToothId_( const ToothID tid );
    void addHistoryCheckPoint_( const std::string& chechPointName ) const;
    void selectTeethCrownRegion_() const;
    void drawFixIntersectionTable_();
    // the common end of every whole matching run: teeth marked matched, helpers back, roots cut
    void finishMatchingRun_( bool fixIntersectionAttempted );
    void cutRootsByGingiva_();

    /////////////////////////////////////
    // workFlow
    bool fixIntersectionAttempt_ = false;
    // the statuses the teeth truly have are set instead of the Exist the dialog shows, while the roots are cut
    bool trueStatusesSet_ = false;
    void setTrueStatuses_( const bool on );
    /////////////////////////////////////

    // Library selector support
    struct UsedLibrary
    {
        int index = -1;
        int requestedIndex = -2; // default value must be negative and non equal to index
        std::shared_ptr<DataModel::Library> ptr = nullptr;
        void reset();
    } library_;

    // This is full list for combo box (provided with application and external libraries )
    std::vector<Libraries::LibrariesTeeth::LibraryFileInfo> availableLibrariesForCurrentCase_;

    // update UsedLibrary (library_) cache and return currently selected library
    void updateSelectedLibrary_();
    std::shared_ptr<DataModel::Library> getStoreLibrary_() const;
    std::shared_ptr<MatchTeethDialogStyle> style() const;
    void createDialogStyle_() override;

    // MRS
    ExperimentalCompassPlugin* compassPlugin_ = nullptr;
    int registeredCompassObject_ = -1;
    boost::signals2::scoped_connection compassConnection_;

    std::shared_ptr<SI::HistoryActions::TeethStatusChanged> teethStatusesBackup_;
};
