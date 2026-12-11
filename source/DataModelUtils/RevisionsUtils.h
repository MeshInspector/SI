#pragma once
#include "exports.h"

#include "DataModel/JawPair.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRExpected.h"

#include <filesystem>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace CaseManagement
{
struct RevisionSummaryInfo;
}
namespace DataModel
{

struct RevisionInfo
{
    std::string name;
    std::string uid;
    DataModel::RevisionStatus status;
    bool main;
    MLHELPERS_REFLECTED(("Name", name)("Uid", uid)("Status", status)("Main", main))
};

// return revision name and jawPair after that insert cloned jaw pair
using GeneratedRevision = std::pair<std::string, std::shared_ptr<DataModel::JawPair>>;
DATAMODELUTILS_API GeneratedRevision
generateRevisionName( const std::vector<std::shared_ptr<DataModel::JawPair>>& jawPairs );

DATAMODELUTILS_API GeneratedRevision
generateRevisionNameByParent( const std::shared_ptr<DataModel::JawPair>& jawPairParent );

DATAMODELUTILS_API std::shared_ptr<DataModel::JawPair> getParentJawPair(
    const std::shared_ptr<DataModel::JawPair>& jawPair );

// Clones the revision of that uid and inserts it beside its kin. Without a name one is generated: after the
// parent in the doctor viewer ("Setup 1.1"), after the case elsewhere ("Setup 3"); a name already taken is
// refused rather than changed. The clone is locked the way the application wants it and stays invisible -
// showing it, switching to it and saving the case are the caller's
DATAMODELUTILS_API MR::Expected<std::shared_ptr<DataModel::JawPair>> cloneRevisionByParentUid(
    const std::string& parentUid, const std::string& newName = {}, const bool clearStaging = false );
DATAMODELUTILS_API MR::Expected<void> saveRevisionsInfoJson( const std::filesystem::path& filePath );
DATAMODELUTILS_API MR::Expected<void> loadRevisionsInfoJson(
    const CaseManagement::RevisionSummaryInfo& revisionsSummaryJson );

} // namespace DataModel
