#pragma once
#include "exports.h"

#include "DataModel/Filler.h"
#include "DataModel/FillerData.h"
#include "DataModel/PrintableModel.h"
#include "DataModel/StageAndJaw.h"
#include "DataModel/ToothId.h"

#include <optional>
#include <utility>
#include <vector>

namespace DataModel
{
class Fillers;
class JawPair;
} // namespace DataModel

namespace CaseExport
{

struct FillerParams;

struct FillerTransforms
{
    float verticalScale = FLT_MAX;
    float crownHorisontalScale = FLT_MAX;
    float marginHorisontalScale = FLT_MAX;
    float rootHorisontalScale = FLT_MAX;
    float lengthScale = FLT_MAX;

    bool operator==( const FillerTransforms& other ) const = default;

    MLHELPERS_REFLECTED(("VerticalScale", verticalScale)("CrownHorisontalScale", crownHorisontalScale)("MarginHorisontalScale", marginHorisontalScale)("RootHorisontalScale", rootHorisontalScale)("LengthScale", lengthScale))
};

// The fillers of stageAndJaw between the teeth asked; nullopt on failure, none with fewer than two teeth.
// DataModel::makeFillers makes the object from them.
DENTALGEOMETRY_API std::optional<std::vector<DataModel::FillerGeometry>> generateFillers(
    const std::shared_ptr<DataModel::PrintableModel> initPrintableModel,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const MR::ProgressCallback progressCallback, const FillerTransforms& fillerTransforms, const FillerParams& options,
    const std::vector<std::pair<ToothID, ToothID>>& requestedFillers );

// The fillers the user drew that stand at stageAndJaw; DataModel::makeFiller makes each object.
DENTALGEOMETRY_API std::vector<DataModel::FillerGeometry> generateManualFillers(
    const std::shared_ptr<DataModel::PrintableModel> initPrintableModel,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const MR::ProgressCallback progressCallback );

struct ManualFillerParams
{
    DataModel::FillerData::Data::SliceData sideA;
    DataModel::FillerData::Data::SliceData sideB;
    DataModel::FillerData::Data::SliceData sideI;
    std::pair<ToothID, ToothID> ids;

    bool operator==( const ManualFillerParams& other ) const = default;
};
using ManualFillersInfo = std::vector<ManualFillerParams>;

// Just collect data required to build meshes of manual fillers.
// Requires in export to check whether we need to rebuild export models due to any changes made by user.
DENTALGEOMETRY_API ManualFillersInfo
generateManualFillersInfo( const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw );

// The model, a printable model or a matrix, united with the fillers; nullopt on failure, or when it has them already.
// DataModel::makeExtendedPrintableModel makes the object from the extension.
DENTALGEOMETRY_API std::optional<DataModel::PrintableModelExtension> mergeFillersWithPrintableModel(
    const std::shared_ptr<DataModel::PrintableModel> initPrintableModel,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::shared_ptr<DataModel::Fillers> initFillers,
    const StageAndJaw& stageAndJaw, const MR::ProgressCallback progressCallback );

// The fillers asked between pairs of teeth, joined into chains of neighbours: every pair is an edge of exactly
// one chain, whatever order or direction the pairs come in; a tooth with three neighbours splits the chain.
DENTALGEOMETRY_API std::vector<std::vector<ToothID>> buildUniqueFillerPaths(
    const std::vector<std::pair<ToothID, ToothID>>& requestedFillers );

} // namespace CaseExport
