#pragma once
#include "exports.h"

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "DataModelUtils/WebServices/ArticulationApiWorkflow.h"

#include "MRPch/MRTBB.h"

struct ArticulationDialogStyle;
class ExperimentalCompassPlugin;

class ArticulationPlugin : public SmileListenerPlugin<MR::KeyDownListener, MR::PreSetupViewListener>
{
public:
    struct JawControls
    {
    public:
        float rotationAroundX = 0.f;
        float rotationAroundY = 0.f;
        float rotationAroundZ = 0.f;
        float displacementAlongX = 0.f;
        float displacementAlongY = 0.f;
        float displacementAlongZ = 0.f;

        void reset()
        {
            rotationAroundX = 0.f;
            rotationAroundY = 0.f;
            rotationAroundZ = 0.f;
            displacementAlongX = 0.f;
            displacementAlongY = 0.f;
            displacementAlongZ = 0.f;
        }

        // UI parameters, not in config since plugin is for dev puprpose only
        const float rotationUiToXf = 0.01f; // 5 degrees -> MR::AffineXf rotates to 5*ratio
        const float translationUiToXf = 0.1f; // 5 mms -> MR::AffineXf translates to 5*ratio
        const float angleMagnitude = 5.f; // [-angleMagnitude, angleMagnitude] is a range for rotation controllers
        const float displacementMagnitude =
            15.f; // [-displacementMagnitude, displacementMagnitude] is a range for translation controllers
    };

    ArticulationPlugin();
    virtual ~ArticulationPlugin() noexcept override;

    SMILEINSPECTORPLUGINS_API static ArticulationPlugin* instance();

    virtual bool blocking() const override { return true; }
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void visibilityOnEnable_() override;
    // Asks on the way out when the jaws were never articulated: leaving takes their position as the answer
    virtual bool shouldRunModalDialog_() override;
    virtual ActiveJaw::Usage jawUsage_() const override { return ActiveJaw::Usage::Both; }
    // The step of the workflow is Workflow::Articulation::Step; this plugin is only its dialog
    virtual bool registersAsWorkflowStep() const override { return false; }
    virtual Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) override;

    void startAiArticulation_();
    void updateJawArticulation_(
        const JawType jawType, const MR::AffineXf3f& articulationXf,
        std::vector<std::shared_ptr<MR::HistoryAction>>* historyActions = nullptr );

    void setupMRS_();
    void resetMRS_();

    const std::string menuWindowName_ = "Transform scans";

    std::shared_ptr<DataModel::JawPair> activeJawPair_;

    JawControls upperControls_;
    JawControls lowerControls_;

    // Unknown: both jaws; none only from its own switcher, the shared choice always has a jaw
    std::optional<JawType> transformedJaw_;
    std::set<JawType> pushedJawTypes_;
    // Both of the above at once
    void setTransformedJaw_( const std::optional<JawType> jawType );
    // Lets go of a jaw the compass holds, its controls set up for the jaws chosen before
    void resetCompassJawPick_();

    tbb::task_group aiTaskExecutor_;

    bool downshiftModeOff_ = false;
    float downshiftMovementCoefficient_ = 1.f;
    float downshiftRotationCoefficient_ = 1.f;

    ExperimentalCompassPlugin* compassPlugin_ = nullptr;
    int registeredCompassObject_ = -1;
    boost::signals2::scoped_connection compassConnection_;

    MR::Vector3f mrsControlsCenter_;
    std::shared_ptr<MR::HistoryAction> moveObjectAction_;

    void initializeDownshiftedValues_();
    virtual bool onKeyDown_( int key, int modifier ) override;
    void preSetupView_() override;

    void drawDialogContent_( ImGuiContext* ) override;
    void drawInfoPanelContent_( ImGuiContext* ) const override;
    // The base then puts the toggle in the header; the short form of this dialog is its Simple tab
    bool hasSimpleInterface_() const override { return true; }

    // The whole dialog; the twelve movement and rotation controls only when asked for
    void drawContent_( const bool withMovementControls );
    void viewportOnEnable_() override;
    void createDialogStyle_() override;
    void connectDataOnEnable_() override;
    void disconnectDataOnDisable_() override;
    void connectListenersOnEnable_() override;
    void disconnectListenersOnDisable_() override;

    std::shared_ptr<ArticulationDialogStyle> style() const;

    boost::signals2::scoped_connection dataConnection_;

    struct AiServiceDevSettings
    {
        bool initialized = false;
        int serviceIdx = 0;
        bool postprocess = true;
        bool downloadDebugArtifacts = false;
        std::filesystem::path lastDebugArtifactsFolder;
        std::string articulationModelId;
        std::string occlusalModelId;
        std::vector<WebServices::ArticulationApiWorkflow::ModelInfo> models;
        std::string modelsStatus;
        bool modelsLoading = false;
    };
    AiServiceDevSettings aiServiceDev_;
    void drawAiServiceDevUi_();
    void loadWorkflowModels_();
    WebServices::WebJobsParams makeWebJobsParams_() const;
    WebServices::WorkflowArticulationParams makeWorkflowArticulationParams_() const;
};
