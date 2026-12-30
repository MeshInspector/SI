#pragma once
#include "../exports.h"

#include "WorkflowState.h"

#include <json/forwards.h>

#include <map>
#include <vector>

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
// the order of getWorkflowPath: a run articulates after the segmentation that sets the axes it needs.
// Choice of user is laid over it
DATAMODELUTILS_API std::vector<WorkflowType> getFastForwardSteps( const Utils::CaseType caseType );

// Steps user switched for runs of case type: true - run takes it, false - walks past; absent - product decides
using FastForwardChoice = std::map<Utils::CaseType, std::map<WorkflowType, bool>>;
// Set by window for its user; run of console has none and goes by configuration. From any thread
DATAMODELUTILS_API void setFastForwardChoice( const FastForwardChoice& choice );
DATAMODELUTILS_API FastForwardChoice getFastForwardChoice();
// Switches one step; choice same as product's is dropped, not kept
DATAMODELUTILS_API void chooseFastForwardStep(
    const Utils::CaseType caseType, const WorkflowType workFlowType, const bool inRun );
// Choice as user config keeps it, by names: { "Orthodontical": { "Staging": true } }. Name nobody knows is skipped
DATAMODELUTILS_API Json::Value serializeFastForwardChoice( const FastForwardChoice& choice );
DATAMODELUTILS_API FastForwardChoice parseFastForwardChoice( const Json::Value& root );

// Steps user may switch, in order run takes them by configured list: those of cSwitchableSteps case has (canBeInRun),
// whatever technical.Workflow.Path says. Without pair - those of case with both jaws
DATAMODELUTILS_API std::vector<WorkflowType> getFastForwardOptions(
    const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair );
// Those of them run takes because of user's choice, or leaves because of it: configuration alone has it other way
DATAMODELUTILS_API std::vector<WorkflowType> getFastForwardChangedSteps(
    const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair );

// Libraries run up to @p stopAfter takes and service still fetches: default teeth library for segmentation (its
// auto-cleanup) and matching, every attachment library of case type for attachments. Steps take what is on disk when
// they come, so run waits for these
DATAMODELUTILS_API std::vector<std::string> librariesDownloadingForRun(
    const Utils::CaseType caseType, const WorkflowType stopAfter );

} // namespace Workflow
