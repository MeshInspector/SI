#pragma once
#include "../exports.h"

#include "WorkflowState.h"

namespace Workflow::Staging
{

// Staging of workflow: what walk over path asks about this step and, once questions are answered, what it
// tells to run
class Step : public WorkflowStateWithProgress
{
public:
    DATAMODELUTILS_API Step();

    // What step does when walk tells it to; left unset, step reports work and hands out nothing to do it with
    DATAMODELUTILS_API void setStartWork( std::function<void()> startWork );

    DATAMODELUTILS_API virtual Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) override;
    // Only what can be asked without a case; whether this case is ready for step is hasWork's to say
    DATAMODELUTILS_API virtual bool isAvailable() const override;
    DATAMODELUTILS_API virtual const std::string& stepName() const override;

    virtual bool runsHeadless() const override { return true; }
    // Stages pair on main thread of @p run, with no dialog
    DATAMODELUTILS_API virtual void runHeadless(
        const std::shared_ptr<DataModel::JawPair>& jawPair, const HeadlessRun& run,
        std::function<void( MR::Expected<void> )> onDone ) override;

    // Whole step in one call, for caller with no screen: Simple strategy on both jaws, as dialog stages pair not
    // staged yet, then teeth extracted on stage plan no longer has, then TeethStagingChanged. No undo recorded
    DATAMODELUTILS_API MR::Expected<void> stage( const std::shared_ptr<DataModel::JawPair>& jawPair ) const;
private:
    std::function<void()> startWork_;
};

// Whether teeth of @p jawPair are still to be staged: none has key point past stage 1, and some movable tooth needs
// more than one stage by stage restrictions of pair. Where one stage is enough, strategy leaves plan as it is
[[nodiscard]] DATAMODELUTILS_API bool isStagingRequired( const std::shared_ptr<DataModel::JawPair>& jawPair );

} // namespace Workflow::Staging
