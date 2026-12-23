#pragma once
#include "../exports.h"

#include "WorkflowState.h"

#include "DentalGeometry/RealGingiva/GingivaDeformers.h"
#include "DentalGeometry/RealGingiva/ZeroStageBuilder.h"

#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace Workflow::RealGingivaGenerator
{

// Real gingiva of workflow: zero stage of each jaw built along its cutting line - with no dialog, or by dialog while
// open
class Step : public WorkflowStateWithProgress
{
public:
    DATAMODELUTILS_API Step();

    // What open dialog does when walk tells it to; nullopt when none is open: work then has no callback
    DATAMODELUTILS_API void setStartWork( std::optional<std::function<void()>> startWork );

    // Work while some jaw needs its zero stage built
    DATAMODELUTILS_API virtual Work hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair ) override;
    DATAMODELUTILS_API virtual bool isAvailable() const override;
    DATAMODELUTILS_API virtual const std::string& stepName() const override;

    virtual bool runsHeadless() const override { return true; }
    // Every jaw that needs it built by config's settings, along its saved line or one laid out anew
    DATAMODELUTILS_API virtual void runHeadless(
        const std::shared_ptr<DataModel::JawPair>& jawPair, const HeadlessRun& run,
        std::function<void( MR::Expected<void> )> onDone ) override;
private:
    std::mutex startWorkMutex_;
    std::optional<std::function<void()>> startWork_;
};

// Settings of build, technical.Plugins.RealGingiva
struct BuildParams
{
    RealGingiva::InitialTrimlineParams initialTrimline;
    RealGingiva::ZeroStageParams zeroStage;
    RealGingiva::DeformationParams deformation;
};
DATAMODELUTILS_API BuildParams loadBuildParams();

// Zero stages built put into case with their lines, with no history; jaw case did not take goes back to fake gingiva.
// Error names jaws that failed, or is cancel when one was canceled
DATAMODELUTILS_API MR::Expected<void> applyBuiltJaws(
    const std::shared_ptr<DataModel::JawPair>& jawPair, std::vector<RealGingiva::BuiltJaw> builtJaws,
    const DataModel::GingivaDeformerType deformerType );

} // namespace Workflow::RealGingivaGenerator
