#pragma once

#include "exports.h"

#include "DataModel/Attachment.h"
#include "DataModel/StageAndJaw.h"
#include "DataModel/TeethTransforms.h"
#include "DataModel/ToothId.h"

#include <vector>

namespace DataModel
{
class Fillers;
class JawPair;
class PrintableModel;
class Tooth;
} // namespace DataModel

namespace CaseExport
{

// Single entry point for teeth-container selection in export. Always asks the data model for
// ExactToothType::Any so pontics participate in everything export-related (printable model,
// fillers, trimline, JSON tables, labels). Outside the export pipeline keep using
// DataModel::getTeeth* directly with the default ExactToothType::Tooth.
DENTALGEOMETRY_API DentalContainer<std::shared_ptr<DataModel::Tooth>> getTeethForExport(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType = JawType::Unknown );
DENTALGEOMETRY_API DentalContainer<std::shared_ptr<DataModel::Tooth>> getTeethPresentedForExport(
    const std::shared_ptr<DataModel::JawPair>& jawPair, int stageIndex, JawType jawType = JawType::Unknown );
DENTALGEOMETRY_API DentalBitset
getTeethIdsForExport( const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType = JawType::Unknown );
DENTALGEOMETRY_API DentalBitset getTeethIdsPresentedForExport(
    const std::shared_ptr<DataModel::JawPair>& jawPair, int stageIndex, JawType jawType = JawType::Unknown );

struct ModelDescription
{
    std::string fileName;
    int stageIndex;
    JawType jawType;
    MLHELPERS_REFLECTED(("StageIndex", stageIndex)("JawType", jawType)("FileName", fileName))
};

struct SplitUpModelsDescriptions
{
    struct ToothDescription
    {
        std::string fileName;
        int stageIndex;
        ToothID toothId;
        MLHELPERS_REFLECTED(("FileName", fileName)("StageIndex", stageIndex)("ToothID",toothId))
    };

    struct GingivaDescription
    {
        std::string fileName;
        int stageIndex;
        JawType jawType;
        MLHELPERS_REFLECTED(("FileName", fileName)("StageIndex", stageIndex)("JawType", jawType))
    };

    struct FillerDescription
    {
        std::string fileName;
        int stageIndex;
        JawType jawType;
        std::string name;
        MLHELPERS_REFLECTED(("FileName", fileName)("StageIndex", stageIndex)("JawType", jawType)("Name", name))
    };

    struct AttachmentDescription
    {
        std::string fileName;
        int stageIndex;
        ToothID toothId;
        std::string libraryName;
        std::string shapeName;
        DataModel::Attachment::VolumeModificationType volumeModificationType;
        MLHELPERS_REFLECTED(("FileName", fileName)("StageIndex", stageIndex)("ToothID",toothId)("LibraryName", libraryName)("ShapeName", shapeName)("VolumeModificationType", volumeModificationType))
    };

    std::vector<ToothDescription> teeth;
    std::vector<GingivaDescription> gingivas;
    std::vector<FillerDescription> fillers;
    std::vector<AttachmentDescription> attachments;
    MLHELPERS_REFLECTED(("Teeth", teeth)("Gingivas", gingivas)("Fillers", fillers)("Attachments", attachments))
};

struct ExportJsonContext
{
    TeethTransforms::ToothTransformDeltaMode toothTransformDeltaMode =
        TeethTransforms::ToothTransformDeltaMode::InitialToActive;
    std::vector<ModelDescription> modelDescriptions;
    SplitUpModelsDescriptions splitUpModelsDescriptions;
};

// saves a polyline - connected points, with .pts or .txt extension,
// but inside in PTS format - using MR::LinesSave::toPts()
DENTALGEOMETRY_API MR::Expected<void> exportTrimline(
    const std::shared_ptr<DataModel::PrintableModel>& jaw, const StageAndJaw& stageAndJaw,
    const std::filesystem::path& trimlinePath, const bool projectSplineTrimlineOntoMesh );
// saves a point cloud - non-connected points + normals, with .pts, .txt or .xyzn extension
// but inside in XYZN format - using MR::PointsSave::toXyzn()
DENTALGEOMETRY_API MR::Expected<void> exportTrimlinePointsWithNormals(
    const std::shared_ptr<DataModel::PrintableModel>& jaw, const StageAndJaw& stageAndJaw,
    const std::filesystem::path& trimlinePath, const int normalAveragingHops );

DENTALGEOMETRY_API MR::Expected<void> exportJson(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::filesystem::path& jsonPath,
    const ExportJsonContext& ctx );

} // namespace CaseExport
