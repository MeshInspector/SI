#include "SegmentationApiClient.h"

#include "SegmentationApiLegacy.h"
#include "SegmentationApiWorkflow.h"

namespace WebServices
{

std::unique_ptr<ISegmentationApiClient> makeSegmentationApiClient(
    const WebJobsParams& params, const WorkflowSegmentationParams& workflowParams )
{
    if ( params.segmentationApi == SegmentationApiType::workflowJobs )
        return std::make_unique<SegmentationApiWorkflow>( params, workflowParams );
    return std::make_unique<SegmentationApiLegacy>( params );
}

} // namespace WebServices
