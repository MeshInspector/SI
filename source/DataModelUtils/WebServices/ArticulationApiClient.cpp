#include "ArticulationApiClient.h"

#include "ArticulationApiLegacy.h"
#include "ArticulationApiWorkflow.h"

namespace WebServices
{

std::unique_ptr<IArticulationApiClient> makeArticulationApiClient(
    const WebJobsParams& params, const WorkflowArticulationParams& workflowParams )
{
    if ( params.articulationApi == ArticulationApiType::workflowJobs )
        return std::make_unique<ArticulationApiWorkflow>( params, workflowParams );
    return std::make_unique<ArticulationApiLegacy>( params );
}

} // namespace WebServices
