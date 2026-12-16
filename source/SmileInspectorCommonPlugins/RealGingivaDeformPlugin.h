#pragma once
#include "exports.h"

#include "RealGingivaRegionsView.h"
#include "SmileBasePlugin.h"

#include "DentalGeometry/ColorizeGum.h"
#include "DentalGeometry/RealGingiva/GingivaDeformers.h"

#include "MRPch/MRTBB.h"

#include <optional>

struct RealGingivaDataSource;

// Keeps the shown real gingiva of each jaw in step with the active stage; the counterpart of FakeGingivaDeformPlugin.
class RealGingivaDeformPlugin : public SmileListenerNoBlockingPlugin<MR::PreDrawListener>
{
public:
    RealGingivaDeformPlugin();
    virtual ~RealGingivaDeformPlugin() noexcept override;

    COREPLUGINS_API static RealGingivaDeformPlugin* instance();

    // No dialog of its own: the plugin only keeps the shown gingiva up to date.
    virtual void drawDialog( ImGuiContext* ) override {}

    // Drains the pending-rebuild queue right now, for callers needing the mesh outside the render loop; a deformer not
    // prepared yet is prepared in place, a remesh running in the background is waited for. Main thread.
    COREPLUGINS_API void flushPendingUpdatesNow();

    // The deformers prepared for the shown stages, for another viewer of the stages to share.
    const std::shared_ptr<RealGingiva::PreparedDeformers>& getPreparedDeformers() const { return preparedDeformers_; }

    // The fields edited differs from shown in go into the tuning of each jaw of the active case, with a history step.
    COREPLUGINS_API void setEditedDeformerParams(
        const RealGingiva::DeformerParams& shown, const RealGingiva::DeformerParams& edited );
    // The tuning Settings shows: the upper jaw's real gingiva, else the lower one's, else the config's.
    COREPLUGINS_API RealGingiva::DeformerParams getDeformerParams() const;

    // The deformation settings, for Settings; applied to every stage once a control is released.
    void drawDeformationParams();
    // The post-processing settings, for Settings; applied the same way.
    void drawPostProcessingParams();
    // What the cleanup cuts out of a stage and how it fills the cuts, for Settings; applied the same way.
    void drawCleanupParams();
private:
    // one jaw's gingiva as deformed, with the transforms of the teeth it was deformed for
    struct JawGingiva;
    // a full remesh run in the background, and what it gave
    struct SettleTask;

    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void preDraw_() override;
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}

    // the pair is the one the plugin was enabled on, copied there: a worker never reads jawPair_
    void onDataModelEvent_( const Event& event, const std::shared_ptr<DataModel::JawPair>& jawPair );
    // main thread only
    void queueUpdate_( const DentalBitset& changedTeeth, const bool teethReshaped );
    // the fields the settings changed, into the tuning of each jaw
    void applyEditedDeformerParams_();
    // the settings show the case's tuning, an undo included, while no edit is held
    void syncEditedDeformerParams_();
    // the regions follow the shown gingiva while developer mode is on, whether Settings is open or not
    void refreshRegionsView_();
    // the jaws of these teeth whose deformers are not prepared yet
    std::vector<RealGingiva::DeformerRequest> collectUnpreparedDeformers_( const DentalBitset& changedTeeth ) const;
    // prepares under a progress bar that holds the UI, then lets preDraw_ show the gingiva
    void prepareDeformersWithProgress_( std::vector<RealGingiva::DeformerRequest> requests );
    // the queued teeth on the zero-stage topology, fast enough for a drag, once their deformers are prepared
    void updateQueued_();
    // the full gingiva, remeshed, once nothing has changed for a moment
    void settleWhenQuiet_();
    // remeshes the jaws of these teeth in the background; the result is shown only if nothing changed meanwhile
    void startSettleTask_( const DentalBitset& teethToSettle );
    // the worker's part: deforms, then hands the task to finishSettleTask_
    static void runSettleTask_( const std::shared_ptr<SettleTask>& task );
    // main thread, once the task has ended; by value, as the caller may pass settleTaskInFlight_, which it resets
    void finishSettleTask_( std::shared_ptr<SettleTask> task );
    // every change that deforms anew goes through here; a task in flight is cancelled, its result being outdated
    void raiseDeformGeneration_();
    // nothing its result depends on has changed since it began
    bool isSettleTaskCurrent_( const SettleTask& task ) const;
    // shown if nothing has changed since it began, else its teeth are queued to settle again
    void showSettleTaskResult_( SettleTask& task );
    // a task in flight is waited for and finished at once
    void waitSettleTask_();
    // waits for the group without running any other task meanwhile; main thread
    void waitSettleTaskGroup_();
    // an empty set rebuilds every jaw, otherwise the jaws of these teeth; main thread only. Returns the teeth of the
    // jaws shown without the remeshing their deformers do
    DentalBitset updateGingiva_( const DentalBitset& changedTeeth, const bool remeshAllowed );
    // what the update of these teeth reads from the data model, one per jaw; main thread only
    std::vector<RealGingivaDataSource> collectGingivaSources_(
        const DentalBitset& changedTeeth, const std::optional<ColorGumParams>& colorGumParams );
    // reads nothing but its arguments, so a worker may call it; shownTeethTransforms recolours what moved
    static std::vector<JawGingiva> generateJawGingivas_(
        const std::vector<RealGingivaDataSource>& sources, const bool remeshAllowed,
        const std::unordered_map<JawType, DentalContainer<MR::AffineXf3f>>* shownTeethTransforms );
    // shows the deformed jaws; main thread only. Returns the teeth of the jaws shown without their remeshing
    DentalBitset showJawGingivas_( std::vector<JawGingiva>& jawGingivas, const bool colorize );

    // what the settings showed when the edit began, and what they show now; applied once no control is held
    RealGingiva::DeformerParams shownDeformerParams_;
    RealGingiva::DeformerParams editedDeformerParams_;
    bool deformerParamsEdited_ = false;
    // shared with the stage gingiva builders installed on the jaw pair, which outlive a disable
    std::shared_ptr<RealGingiva::PreparedDeformers> preparedDeformers_ =
        std::make_shared<RealGingiva::PreparedDeformers>();
    std::shared_ptr<DataModel::JawPair> jawPair_;
    DentalBitset teethToUpdate_;
    // shown on the zero-stage topology during the changes, to be remeshed once they stop
    DentalBitset teethToSettle_;
    std::chrono::steady_clock::time_point lastUpdateTime_;
    // the progress bar preparing deformers is ordered, the update waits for it
    bool preparingDeformers_ = false;
    // the tooth transforms each jaw's shown colours were made with, so a drag recolours only around what moved
    std::unordered_map<JawType, DentalContainer<MR::AffineXf3f>> shownTeethTransforms_;

    // raised by every change that deforms anew; a settle task begun under an older one is not shown
    uint64_t deformGeneration_ = 0;
    // the task whose result is awaited; one at a time, so stepping through stages does not pile up remeshes
    std::shared_ptr<SettleTask> settleTaskInFlight_;
    // own arena: the main thread waiting in a parallel loop never runs a remesh; low priority: a drag gets the workers
    tbb::task_arena settleTaskArena_{ tbb::task_arena::automatic, 1, tbb::task_arena::priority::low };
    tbb::task_group settleTaskGroup_;

    RealGingivaRegionsView regionsView_;

    boost::signals2::scoped_connection dataConnection_;
};
