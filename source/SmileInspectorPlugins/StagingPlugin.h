#pragma once

#include "TeethPathWidget.h"
#include "VelocityVectorsWidget.h"

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "DentalGeometry/StagingCollisionResolve.h"

#include "DataModel/StagingStrategies.h"

namespace MR
{
class CombinedHistoryAction;
}

class ExperimentalCompassPlugin;
struct StagingDialogStyle;
class StagingWidget;

class StagingPlugin : public SmileListenerPlugin<MR::MouseMoveListener, MR::PreDrawListener>
{
public:
    StagingPlugin();
    virtual ~StagingPlugin() = default;
    static StagingPlugin* instance();

    void setActiveJaw( const JawType activeJawType );

    bool isReadOnly() const;
private:
    virtual bool ignoresRectAllocator_() const override { return true; }
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual ActiveJaw::Usage jawUsage_() const override { return ActiveJaw::Usage::Single; }
    // the short form is the doctor mode of SI-4401: the plan is built and checked, its fine tuning stays in the full
    // one
    virtual bool hasSimpleInterface_() const override { return true; }
    virtual void connectDataOnEnable_() override;
    virtual void disconnectDataOnDisable_() override;
    virtual void createDialogStyle_() override;
    virtual void drawDialogContent_( ImGuiContext* ) override;

    virtual void preDraw_() override;
    virtual bool onMouseMove_( int x, int y ) override;

    void loadConfigParameters_();
    void drawSeparatorWithTooltip_();
    void updateDialogSize_( const float heightAbove );
    void updateDialogSizeConstraints_( const float heightAbove );
    void drawStrategySelectButtons_();
    void drawStagingWidget_( const float heightAbove );
    void drawResetButton_();
    void drawPonticsVisibilityButton_();
    void drawIprAdjustButton_();
    void drawResolveCollisionsButton_();
    void resolveCollisions_( const StagingCollisionResolve::IPRReliefPlan* reliefPlan = nullptr );
    void finishResolveCollisions_(
        const StagingCollisionResolve::ResolveReport& report, const DentalBitset& changedIds,
        const std::shared_ptr<MR::CombinedHistoryAction>& history );
    void askToKeepPartialResolve_(
        const StagingCollisionResolve::ResolveReport& report, const DentalBitset& changedIds,
        const std::shared_ptr<MR::CombinedHistoryAction>& history );
    void keepResolveCollisions_( const std::shared_ptr<MR::CombinedHistoryAction>& history );
    void addIPRAndResolveAgain_(
        const StagingCollisionResolve::IPRReliefPlan& reliefPlan, const DentalBitset& changedIds,
        const std::shared_ptr<MR::CombinedHistoryAction>& history );
    void revertResolveCollisions_(
        const std::shared_ptr<MR::CombinedHistoryAction>& history, const DentalBitset& changedIds );
    void moveIprToIntersectionStages_();
    void drawTableVisibilitySwitches_();
    void drawMovementVisualisationButtons_();
    void drawStagingResetWarning_();

    float calcUIHeightExceptScrollableTable_( const StagingWidget* stagingWidget, const float heightAbove );

    std::shared_ptr<StagingDialogStyle> style();

    void applySimpleStagingToBothJaws_( const bool writeHistory );

    void update3dPathWidgets_();

    // IWorkflowState
    // Step is Workflow::Staging::Step, below plugins: dialog only hands it what to run while it is open
    virtual bool registersAsWorkflowStep() const override { return false; }
    // what step answers, for whoever asks dialog itself
    virtual Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) override;

    void setIprAndToothPathVisible_();

    void setupMRS_();
    void resetMRS_();

    // whether this run was given IPR: one press of Add IPR is the whole of it, and it is not offered twice
    StagingCollisionResolve::IPRReliefPlan appliedReliefPlan_;

    StagingStrategies::Strategy stagingStrategy_{ StagingStrategies::Strategy::Simple };
    StagingStrategies::CommonStrategyParams simpleStrategyParam_;
    StagingStrategies::DistalizationStrategyParams distalizationStrategyParams_;
    StagingStrategies::FrogDistalizationStrategyParams frogDistalizationStrategyParams_;

    JawType activeJawType_ = JawType::Upper;
    boost::signals2::scoped_connection dataConnectionPersistent_;
    boost::signals2::scoped_connection dataConnection_;

    bool readOnly_ = false;
    // the form drawn this frame, taken once at its start: the height of the dialog is worked out from what it draws
    bool fullInterface_ = true;

    bool stagingMaybeNeeded_ = false;
    bool updateDialogSizeNeeded_ = true;
    bool updateDialogSizeConstraintsNeeded_ = true;
    bool toothPathsVisible_ = true;
    bool iprVisible_ = true;
    bool ponticKeyframesVisible_ = true;
    TeethPathWidget teethPathWidget_;
    VelocityVectorsWidget velocityVectorsWidget_;
    bool teethPathVisualEnabled_ = false;
    bool velocityVectorsEnabled_ = false;
    bool checkBoxEraseExportData_ = true;

    std::string disableCompassTooltip_;

    ExperimentalCompassPlugin* compassPlugin_ = nullptr;
    int registeredCompassObject_ = -1;
    boost::signals2::scoped_connection compassConnection_;
};
