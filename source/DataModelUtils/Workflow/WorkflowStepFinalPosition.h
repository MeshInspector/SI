#pragma once
#include "../exports.h"

#include "WorkflowState.h"

#include "DataModelUtils/FinalPos/FinalPosPredictor.h"

#include <functional>
#include <optional>
#include <string>

namespace Workflow::FinalPosition
{

// AI Final Position of the workflow: final stage of movable teeth predicted by the service and finished by tools of
// final position - with no dialog, or by the dialog while open
class Step : public WorkflowStateWithProgress
{
public:
    DATAMODELUTILS_API Step();

    // What the open dialog does when a walk tells it to; nullopt when none is open: the work then has no callback
    DATAMODELUTILS_API void setStartWork( std::optional<std::function<void()>> startWork );

    // Work while no tooth has final stage of its own
    DATAMODELUTILS_API virtual Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) override;
    DATAMODELUTILS_API virtual bool isAvailable() const override;
    DATAMODELUTILS_API virtual const std::string& stepName() const override;

    virtual bool runsHeadless() const override { return true; }
    // Prediction for all movable teeth by server's default model, as the dialog runs it on open
    DATAMODELUTILS_API virtual void runHeadless(
        const std::shared_ptr<DataModel::JawPair>& jawPair, const HeadlessRun& run,
        std::function<void( MR::Expected<void> )> onDone ) override;
private:
    std::optional<std::function<void()>> startWork_;
};

// Prediction for all teeth movable in final position: snapshot, request on worker, applied and finished by tools on
// main thread; @p onDone there, with error or cancel if any. No history, no progress bar
DATAMODELUTILS_API void predictAndApply(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const FinalPos::PredictionOptions& options,
    const Threading::MainThread& mainThread, std::function<void( MR::Expected<void> )> onDone );

} // namespace Workflow::FinalPosition
