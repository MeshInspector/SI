#pragma once
#include "../exports.h"
#include "../WebServices/ArticulationApiWorkflow.h"
#include "../WebServices/WebSettings.h"
#include "WorkflowState.h"

namespace Workflow::Articulation
{

// The articulation of the workflow: what a walk over the path asks about this step and, once the questions
// are answered, what it tells to run
class Step : public WorkflowStateWithProgress
{
public:
    DATAMODELUTILS_API Step();

    // What the step does when a walk tells it to. A dialog sets its own, which orders a progress bar and
    // shows the error on screen; left unset, the step reports work and hands out nothing to do it with
    DATAMODELUTILS_API void setStartWork( std::function<void()> startWork );

    DATAMODELUTILS_API virtual Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) override;
    // Only what can be asked without a case; whether this case is ready for the step is hasWork's to say
    DATAMODELUTILS_API virtual bool isAvailable() const override;
    DATAMODELUTILS_API virtual const std::string& stepName() const override;

    virtual bool runsHeadless() const override { return true; }
    // AI articulation of pair, as fast forward runs it: axes of pair go to legacy service only
    DATAMODELUTILS_API virtual void runHeadless(
        const std::shared_ptr<DataModel::JawPair>& jawPair, const HeadlessRun& run,
        std::function<void( MR::Expected<void> )> onDone ) override;
private:
    std::function<void()> startWork_;
};

struct AiArticulationRequest
{
    std::string jobReferenceId; // what the service calls this job by
    std::string meteredCaseId; // the case the run is billed to; empty when it is not billed
    WebServices::WebJobsParams webJobsParams;
    WebServices::WorkflowArticulationParams workflowParams;
    // Whether the service is given the occlusal axes of the pair, which describe jaws that face each other
    bool useGlobalOcclusalDirection = true;
};

struct AiArticulationResult
{
    std::optional<MR::AffineXf3f> upperJawWorldMotion; // what the upper jaw is to be moved by
    std::filesystem::path debugArtifactsFolder; // for the developer menu, fetched even when the run failed
    std::string error; // empty while all went well
    bool canceled = false;
};

// The request as @p theCase describes it: the job is named after the case, and only a caller that pays
// asks to be billed. The one place that knows these rules
DATAMODELUTILS_API AiArticulationRequest makeRequest( const DataModel::Case& theCase, const bool chargeMeteredAction );

// Asks the service to articulate the pair. The stage the service is at goes to @p onStage as it changes - a
// msgid, for a dialog to title its bar with - progress goes through @p progressCb, and a run it stops comes
// back canceled; no dialog and no progress bar of its own
DATAMODELUTILS_API AiArticulationResult runAiArticulation(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const AiArticulationRequest& request,
    const std::function<void( const std::string& stage )>& onStage = {}, const MR::ProgressCallback progressCb = {} );

// Puts the motion the service returned on the upper jaw, and bakes it into the scans while nothing has been
// made of them yet. Collects undo into @p historyActions when one is given
DATAMODELUTILS_API void applyAiArticulation(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const MR::AffineXf3f& upperJawWorldMotion,
    std::vector<std::shared_ptr<MR::HistoryAction>>* historyActions = nullptr );

// The two above in one call, for a caller with no screen: asks the service about @p theCase and puts the
// answer on the jaw. Nothing is collected for an undo; what went wrong, if anything, is in the result.
// It asks whatever state the case is in - whether the step is due at all is a question for hasWork
DATAMODELUTILS_API AiArticulationResult articulate(
    const DataModel::Case& theCase, const std::shared_ptr<DataModel::JawPair>& jawPair,
    const bool chargeMeteredAction = false, const MR::ProgressCallback progressCb = {} );

// The articulation goes in before the xf: an undo walks a combined action backwards, so the xf lands
// first and the listener it wakes writes the articulation the xf carries, which this one then corrects
DATAMODELUTILS_API void pushJawXfActions(
    std::vector<std::shared_ptr<MR::HistoryAction>>& historyActions, const std::shared_ptr<DataModel::Jaw>& jaw );

// Bakes the articulation into the scan and leaves the jaw at the identity; JawType::Unknown does both jaws.
// Writes into @p historyActions when one is given, so a run without an undo stack passes nothing
DATAMODELUTILS_API void bakeArticulationIntoScan(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    std::vector<std::shared_ptr<MR::HistoryAction>>* historyActions = nullptr );

} // namespace Workflow::Articulation
