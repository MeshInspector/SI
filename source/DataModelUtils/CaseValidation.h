#pragma once
#include "exports.h"

#include "Workflow/WorkflowState.h"

#include "DataModel/JawPair.h"

#include "Utils/CaseType.h"

#include "MRMesh/MRExpected.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshTriPoint.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace CaseValidation
{

DATAMODELUTILS_API MR::Expected<void> checkTrimline(
    const MR::Mesh& mesh, const std::vector<MR::MeshTriPoint>& trimline, const JawType jawType = JawType::Unknown );
DATAMODELUTILS_API MR::Expected<void> checkTrimline(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType );

// remove all generated objects on jaw ( crowns, teeth, gingiva, ...)
DATAMODELUTILS_API void deleteCrownsAndRelationObjectsForFacialOcclusalSetup(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType );

// remove all generated objects on jaw ( crowns, teeth, gingiva, ...)
DATAMODELUTILS_API void deleteCrownsAndRelationObjects(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType );

DATAMODELUTILS_API MR::Expected<void> addTrimLine(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, std::vector<MR::MeshTriPoint>&& trimLine,
    const bool checkTrimLine );
DATAMODELUTILS_API void deleteTrimLineAndRelationObjects(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType );

struct Checker
{
    enum class Severity
    {
        // The data is invalid: leaving the plugin runs reset() and discards it, saving is blocked.
        Blocking,
        // The user may accept it and go on working: nothing is reset, saving is not blocked.
        Warning,
    };

    Severity severity = Severity::Blocking;
    std::string name; // English, for the agent: "Upper jaw trim line"
    // check data in Data Model
    std::function<MR::Expected<void>( const std::shared_ptr<DataModel::JawPair>& jawPair )> check;
    // unused now (may be fix data in Data Model?)
    std::function<bool( const std::shared_ptr<DataModel::JawPair>& jawPair )> fix;
    // delete incorrect data form data model and it's relations
    std::function<void( const std::shared_ptr<DataModel::JawPair>& jawPair )> reset;
};

DATAMODELUTILS_API const std::vector<Checker>& getDataModelCheckers(
    const Utils::CaseType caseType, const WorkflowType workflowType );

struct CaseValidationResult
{
    WorkflowType workflowType = WorkflowType::None;
    Checker checker;
    std::string error;
    operator bool() { return error.empty(); }
};

// return error message and first checker that found incorrect data in Data Model or true and empty error if Data Model
// is correct
DATAMODELUTILS_API CaseValidationResult
validateCase( const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair );

// Every checker of steps of case type (Workflow::getWorkflowSteps) once, failing or not, in their order; empty error
// for passing one
DATAMODELUTILS_API std::vector<CaseValidationResult> runEveryChecker(
    const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair );

} // namespace CaseValidation
