#pragma once
#include "../exports.h"

#include "WorkflowState.h"

namespace Workflow
{

DATAMODELUTILS_API MR::Expected<void> checkWorkflowTypeAvailable(
    const Utils::CaseType caseType, const WorkflowType workFlowType,
    const std::shared_ptr<DataModel::JawPair>& jawPair );

// Whether this user may set the automatic part of the step going: the permission its configuration names
// and, since a step that names one reaches a service, somebody signed in. A dialog asks it for the button
// that starts that part, which a user presses himself whatever an automatic run is allowed to do.
DATAMODELUTILS_API MR::Expected<void> checkStepPermission( const WorkflowType workFlowType );

// Whether the step has an automatic part at all - an entry of technical.Workflow.FastForward.Steps.
// A run carries out only such steps; any other one it lists is where it ends, opened for the user
[[nodiscard]] DATAMODELUTILS_API bool isAutomaticStep( const WorkflowType workFlowType );

// Whether an automatic run may take the step on: the product lists it among the ones it drives itself,
// and the user may set it going. Everything a walk over the path needs to know before it looks for work.
DATAMODELUTILS_API MR::Expected<void> checkFastForwardEnabled(
    const Utils::CaseType caseType, const WorkflowType workFlowType );

// The steps a run drives itself, in the order it takes them - which is the product's to choose and is not
// the order of getWorkflowPath: a run articulates after the segmentation that sets the axes it needs
DATAMODELUTILS_API const std::vector<WorkflowType>& getFastForwardSteps( const Utils::CaseType caseType );

// Libraries run up to @p stopAfter takes and service still fetches: default teeth library for segmentation (its
// auto-cleanup) and matching, every attachment library of case type for attachments. Steps take what is on disk when
// they come, so run waits for these
DATAMODELUTILS_API std::vector<std::string> librariesDownloadingForRun(
    const Utils::CaseType caseType, const WorkflowType stopAfter );

} // namespace Workflow
