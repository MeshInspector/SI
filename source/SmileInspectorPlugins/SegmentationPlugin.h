#pragma once
#include "exports.h"

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"
#include "SmileInspectorCommonPlugins/TeethNumerationLabelsPlugin.h"

#include "DataModelUtils/WebServices/SegmentationApiWorkflow.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRColorMapAggregator.h"
#include "MRPch/MRTBB.h"
#include "MRViewer/MRPickPointManager.h"
#include "MRViewer/MRStatePlugin.h"

class TeethNumerationLabelsPlugin;
class ToothChartPlugin;
struct SegmentationDialogStyle;

class SegmentationPlugin : public SmileListenerPlugin<MR::PostDrawListener, MR::MouseDownListener>
{
public:
    enum class ActionType
    {
        Add,
        Remove,
        Change,
        Insert
    };

    SegmentationPlugin();
    virtual ~SegmentationPlugin() noexcept override;

    SMILEINSPECTORPLUGINS_API static SegmentationPlugin* instance();

    virtual std::string disableReason_() const override;

    struct Selection
    {
        // Selection() = default;
        ~Selection() { clear(); }
        // Selection( const Selection& l ) { *this = l; }
        Selection& operator=( const Selection& l )
        {
            pickedPoints = l.pickedPoints;
            markedBitSet = l.markedBitSet;

            tid = l.tid;
            isOrderedCountour = l.isOrderedCountour;
            aiSegmented_ = l.aiSegmented_;
            clear();
            return *this;
        }
        void clear()
        {
            clearPath();
            clearPickpointManager();
        }
        void clearPath();
        void clearPickpointManager();

        std::vector<MR::MeshTriPoint> pickedPoints;
        MR::FaceBitSet markedBitSet;
        ToothID tid;
        // used for support "Adjust contour". Indicates that order of points in pickedPoints are already correct and
        // have a circle like metric ( with no loops ).
        bool isOrderedCountour = false;
        bool aiSegmented_ = false;
        std::shared_ptr<MR::PickPointManager> pickPointManager = nullptr;
        std::shared_ptr<MR::ObjectLines> objPath = nullptr;
    };
private:
    using AnglesEnumerator = std::vector<std::pair<float, int>>;
    struct SegmentationParams
    {
        float finalCameraFitDataScale;
        float minimumValidTeethCountForGoNext;
        float rotationAngleInDegree;
        float contourControlPointRadius;
        float initialCameraAngleDegree;
        float initialCameraFitDataScale;
        float initialCameraMove;
        bool jawScanAutoCleanup;
        bool removeLastSegmentOnToothChartErase;
        std::vector<std::vector<int>> segmentColors;
        MR::Vector3i selectedSegmentColour;
        size_t adjustContourPointsCount;
        bool blockPickIfAllAllowedSegmentsDone;
        bool allowManualTeethNumerationForNonFullArch;
        bool drawDeleteButtonsIn3D;
        ToothNumberLabelMode toothNumberLabelMode;
        bool allowDisabledTeethForManualNumeration;
        bool fineTuneModeAfterAISegmentation;
        MR::Vector3i alternateFineTunePointsAndPathColor;
        MR::Vector3i activePointColorFineTune;
        std::optional<std::vector<Utils::CaseType>> autoAiSegmentationForCaseTypes;
        MLHELPERS_REFLECTED((finalCameraFitDataScale) (rotationAngleInDegree) (contourControlPointRadius) 
                             (initialCameraAngleDegree)(initialCameraFitDataScale)(initialCameraMove) 
                             (jawScanAutoCleanup)(removeLastSegmentOnToothChartErase)(segmentColors)
                             (adjustContourPointsCount)(blockPickIfAllAllowedSegmentsDone)(allowManualTeethNumerationForNonFullArch)
                             (drawDeleteButtonsIn3D)(selectedSegmentColour)(minimumValidTeethCountForGoNext)
                             (toothNumberLabelMode)(allowDisabledTeethForManualNumeration)(fineTuneModeAfterAISegmentation)
                             (alternateFineTunePointsAndPathColor)(activePointColorFineTune)(autoAiSegmentationForCaseTypes)
        )
    } params_;

    enum class SegmentationDeleteMarkPositionType
    {
        Boundin_Box_Corner,
        Bounding_Box_Center,
        All_Verts_Projection_To_Screen,
        Occlusial_Top_Point,
        Ray_From_Center
    } segmentationDeleteMarkPositionType_ = SegmentationDeleteMarkPositionType::Ray_From_Center;
    float distanceForRayFromCenterDEBUG_ = 6.0f;

    virtual bool ignoresRectAllocator_() const override { return true; }
    void startAiSegmentation_();

    virtual void drawDialogContent_( ImGuiContext* ) override;
    virtual void drawInfoPanelContent_( ImGuiContext* ) const override;
    // short form and Simple tab: AI segmentation, fine tune and reset; the tab adds the hints of keys
    void drawSimpleContent_( ImGuiContext* ctx, const bool withHints );
    // full form only: what to do with the picture of it, the fine-tune switch, the hints of keys and developer tools
    void drawAdvancedContent_();
    virtual bool hasSimpleInterface_() const override { return true; }
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual bool shouldRunModalDialog_() override;
    // One jaw at a time, but which one is the user's to choose - the plugin only offers the next one
    // that still needs segmenting.
    virtual ActiveJaw::Usage jawUsage_() const override { return ActiveJaw::Usage::Single; }
    virtual std::optional<JawType> jawPreferred_() const override;
    virtual void connectDataOnEnable_() override;
    virtual void disconnectDataOnDisable_() override;
    virtual void clearHistoryOnDisable_() override;
    // drops history of this dialog only
    static void clearSegmentationHistory_();

    // History of dialog, defined in cpp
    class ChangePickedPointsActionSegmentation;
    class SwitchJawActionSegmentation;
    class ResegmentJawActionSegmentation;
    class SeparateTeethActionSegmentation;
    class ToothChartActionSegmentation;
    class ToothChartLastSegmentActionSegmentation;
    class SetToothIdActionSegmentation;
    virtual void visibilityOnEnable_() override {}
    virtual void viewportOnEnable_() override {}

    virtual void postDraw_() override;
    virtual bool onMouseDown_( MR::MouseButton btn, int modifiers ) override;

    void createDialogStyle_() override;
    std::shared_ptr<SegmentationDialogStyle> style() const;

    bool isSegmentedAndHasCrown_( const JawType& jawType ) const;
    int testSelection_( const MR::FaceId& face ) const;

    // Check are all jaw in case already segmented or not
    bool isCaseFullySegmented_() const;
    // Step of workflow is Workflow::Segmentation::Step; this plugin is only its dialog
    virtual bool registersAsWorkflowStep() const override { return false; }
    // Passes questions on to step, after telling it what dialog can do right now
    virtual Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) override;
    void publishStartWork_();

    // returns true in case of number ( count ) of manually segmented region equat to number of available teeth in
    // ToothChart
    bool isFullySegmented_() const;

    // delete contour with index
    void deleteContour_( const int index );
    // draw in 3D scene cross sign for all segmented contours which is allow to delete it ( segments ).
    void drawGui2D_DeleteButtons_();

    void updateContour_(
        ActionType type, bool saveHistory = true, int pointIndex = -1 ); // update contour after point picked
    void updatePathPolyline_(
        const bool forceUpdateMarkedBitSet, int selectionIndex = -1,
        int pointIndex = -1 ); // update after changing contour point
    void removePoint_(); // update after remove point
    void clearPath_();

    std::vector<MR::Vector3f> getPath_(
        const bool forceUpdateMarkedBitSet, int selectionIndex = -1,
        int pointIndex = -1 ); // create path by contour points
    void visualizeSelection_(); // show selected segments
    void saveSelectedContour_(); // save selected segments
    void checkAndEnumerateTeeth_(); // check if all teeth segmented and match with teeth
    void enumerateTeeth_(); // match segments with teeth

    // match some segments with teeth for cases where jaw if not full
    // For smart enumeration we must manually segment First and Last ToothId in a range.All teeth inside this range
    // will be enumerate automatically
    std::optional<ToothID> smartEnumerator_(
        const int index, const AnglesEnumerator& anglesWithIndexes, const DentalBitset& freeToothIds );

    void changeCameraOrientation_(); // change camera orientation for helping segmentation
    void updateLabels_(); // update labels with teeth numbers
    void showLabels_(); // show labels for segments
    void removeLabels_(); // remove labels
    void drawGui2D_TeethNumeration_(); // for right click teeth numeration selection every frame redraw 2D GUI.

    void separateTeeth_( bool switchJawAfterwards ); // separate segmented teeth
    void commitSegmentation_( bool switchJawAfterwards );
    bool trySetupToothNumerationMenu_( MR::FaceId face );
    bool setupToothNumerationMenu_( ToothID tid );

    void swapTeeth_( const ToothID& toothA, const ToothID& toothB ); // swap labels on teeth
    void loadJawPair_(); // get jaw pair from loaded case
    void switchJawOrShowCrowns_(); // depends from jaw segmentation status, choose another jaw automatically or preview
                                   // crowns
    void switchJaw_( const JawType type, const bool needReset = true ); // switch jaw
    // Goes to the jaw, committing the segments of the one left behind when they are ready. The work in
    // progress on it, if any, is lost, so this one asks first and gives the choice back when refused.
    void goToJaw_( const JawType jawType );
    // A jaw whose segmentation is begun but not far enough to be applied
    bool hasUnappliedSegmentation_() const;
    void unknownView_();
    void reset_(); // cleanup
    void addSelection_(); // adds new selection record
    void updateToothStatus_(
        ToothID toothId, ToothChartStatus status,
        ToothChartStatus oldStatus ); // update status in tooth chart
    void removeLastSegment_(); // remove last segment
    void updateSelection_( bool createNewFineTuneSelections = false ); // update selection
    void updatePickedPoints_(); // update points without segment
    void showCrowns_(); // show only crowns
    void showSegmentedJaw_();
    void setSelectionFromJaw_(); // set marked teeth from saved data
    void resegment_( JawType jaw ); // remove crowns for the given jaw
    std::string disableAISegmentationReason_();
    void adjustSelectedContour_(); // create many ordered points over the contour and block adding new points to is
    void adjustAllContours_(); // create many ordered points over the all contours
    bool drawCautionDialog_();
    void enablePicking_();
    void setFineTuneMode_( bool mode );
    bool noOcclusialFacialAxis_();
    void updateTeethFaces_();

    std::function<void()> getAssignCallback_();

    std::shared_ptr<DataModel::JawScan> jawScan_;
    std::shared_ptr<MR::ObjectLines> objPath_;
    std::shared_ptr<MR::PickPointManager> pickPointManager_;
    MR::Vector3f occlusalDir_ = { 0, 0, 1 };
    MR::Vector3f facialDir_ = { 0, -1, 0 };
    float angle_ = -MR::PI_F / 6.f;

    MR::EdgeLoop selectedContour_;
    MR::Color selectedColor_;
    MR::FaceColorMapAggregator colorMapAggregator_;

    MR::FaceColors oldColorMap_;
    MR::ColoringType oldColoringType_ = {};

    int currentSelectionIndex_ = 0;

    // Segmented contours
    std::vector<Selection> selections_;
    DentalBitset getAvaliableIdsForSelection_( bool toothChartAvailableNumbersOnly = false );
    void setIdForSelection_( const size_t selectionIndex, const ToothID& tid );

    bool allJawAIsegmented_() const;
    void autoAiSegmentation_();

    JawType jawType_ = JawType::Upper; // 0 - upper, 1 - lower
    bool updateInProgress_ = false;

    DentalContainer<MR::FaceBitSet> mappedBitSets_;
    DentalContainer<size_t> mappedSelections_;
    std::vector<ToothID> toothOrder_;

    bool segmentsReady_ = false;
    bool segmentationCloseHandled_ = false;
    bool showToothMenu_ = false;
    bool handlePickPoint_ = false;
    bool handleSegmentModeOn_ = false;
    ToothID selectedTooth_;
    int frameCount_ = 0;
    bool cautionDialogOpened_ = false;
    bool labelsActive_ = false;
    JawType jawToResegment_ = JawType::Unknown;
    std::shared_ptr<DataModel::JawPair> jawPair_;
    boost::signals2::scoped_connection dataConnection_;

    TeethNumerationLabelsPlugin* labelsPlugin_ = nullptr;
    tbb::task_group aiTaskExecutor_;

    struct AiServiceDevSettings
    {
        bool initialized = false;
        int serviceIdx = 0;
        int methodIdx = 0;
        bool downloadDebugArtifacts = false;
        std::filesystem::path lastDebugArtifactsFolder;
        std::string occlusalModelId;
        std::string cylindricalModelId;
        std::vector<WebServices::SegmentationApiWorkflow::ModelInfo> models;
        std::string modelsStatus;
        bool modelsLoading = false;
    };
    AiServiceDevSettings aiServiceDev_;
    void drawAiServiceDevUi_();
    void loadWorkflowModels_();
    WebServices::WebJobsParams makeWebJobsParams_() const;
    WebServices::WorkflowSegmentationParams makeWorkflowSegmentationParams_() const;

    bool fineTuneMode_ = false;
    MR::VertId fineTuneMovedContourPoint_;
    // Save initial mesh for updating faces after remeshing
    std::shared_ptr<const MR::Mesh> oldMeshPtr_;
    MR::Mesh oldMesh_;
};
