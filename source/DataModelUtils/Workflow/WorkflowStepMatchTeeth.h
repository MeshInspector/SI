#pragma once
#include "../exports.h"

#include "WorkflowState.h"

#include <functional>
#include <optional>
#include <string>

namespace Workflow::MatchTeeth
{

// Matching of the workflow: library teeth fitted to the crowns of the segmented scans, their contacts fixed, the
// gingiva built around them, the roots cut by it and the arches drawn - with no dialog, or by the dialog while open
class Step : public WorkflowStateWithProgress
{
public:
    DATAMODELUTILS_API Step();

    // What the open dialog does when a walk tells it to; nullopt when none is open: the work then has no callback
    DATAMODELUTILS_API void setStartWork( std::optional<std::function<void()>> startWork );

    // What the application keeps still while the teeth change on a worker - followers of the scene that would rebuild
    // after each change - and lets go after; a console has none
    struct SceneHold
    {
        std::function<void()> hold;
        std::function<void()> release;
    };
    DATAMODELUTILS_API void setSceneHold( SceneHold sceneHold );

    DATAMODELUTILS_API virtual Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) override;
    // The right to the step and a teeth library for the case type
    DATAMODELUTILS_API virtual bool isAvailable() const override;
    DATAMODELUTILS_API virtual const std::string& stepName() const override;

    virtual bool runsHeadless() const override { return true; }
    // The whole matching of the pair, as the dialog runs it when it opens on a case with no teeth matched
    DATAMODELUTILS_API virtual void runHeadless(
        const std::shared_ptr<DataModel::JawPair>& jawPair, const HeadlessRun& run,
        std::function<void( MR::Expected<void> )> onDone ) override;
private:
    // an error, the step failed, unless each jaw has its arch
    MR::Expected<void> checkArches_( const std::shared_ptr<DataModel::JawPair>& jawPair );

    std::optional<std::function<void()>> startWork_;
    SceneHold sceneHold_;
};

} // namespace Workflow::MatchTeeth
