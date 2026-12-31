#pragma once
#include "exports.h"

#include "DataModel/Case.h"
#include "DataModel/JawType.h"
#include "DataModel/TreatmentPlanStrategy.h"

#include "Utils/CaseType.h"

#include <filesystem>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace CaseManagement
{

struct Scan
{
    std::filesystem::path filePath;
    std::shared_ptr<MR::Mesh> mesh;
    JawType jawType;
};

struct InitialScansCleanUpSettings
{
    bool applyByDefault = true;
    int siFixIterations = 10;
    float maxTunnelLength = 50.f;
    int expandTunnelArea = 1;
    int fixTunnelsIterations = 1;
    float MaximumTriangleAspectRatioIfDecimate = 5.f;
    std::map<Utils::CaseType, int> MaximumTrianglesNumberPerScanPerCaseType;
    MLHELPERS_REFLECTED((applyByDefault)(siFixIterations)(maxTunnelLength)(expandTunnelArea)(fixTunnelsIterations)(MaximumTrianglesNumberPerScanPerCaseType)(MaximumTriangleAspectRatioIfDecimate))
};

struct PrepareScansResult
{
    std::vector<CaseManagement::Scan> scans;
};

DATAMODELUTILS_API const InitialScansCleanUpSettings& getInitialScansCleanUpSettingsDefault();

DATAMODELUTILS_API MR::Expected<PrepareScansResult> prepareScans(
    const Utils::CaseType caseType, const std::filesystem::path& upperScan, const std::filesystem::path& lowerScan,
    const bool initialCleanUp, const InitialScansCleanUpSettings& cleanUpSettings,
    const MR::ProgressCallback progressCb = {} );

DATAMODELUTILS_API bool createCaseFromScans(
    const std::string& fileName, DataModel::CaseMetadata&& caseMetadata, const PrepareScansResult& scans,
    DataModel::ToothChart&& toothChart, const bool keepOriginalScansInCase, const std::string& treatmentPlanStrategy,
    const DentalContainer<DataModel::ClinicalRestriction>& treatmentRestrictions,
    const DentalContainer<DataModel::ClinicalRestriction>& stageRestrictions );

} // namespace CaseManagement
