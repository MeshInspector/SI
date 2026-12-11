#pragma once

#include "exports.h"

#include "Geometry/ArchFormApproximation.h"

namespace TeethArch
{

// Single source of truth for arch-curve preprocessing. Both the trimline pipeline and the
// editor / getArchForm path go through this. Replaces the old prepareDualAcrhParams,
// calculateCrownsCenter*, computeDualArchByOrderedPoints and computeDualArchForTrimline,
// each of which had its own (and mutually inconsistent) rules for picking the origin and
// the left / right partition.
DENTALGEOMETRY_API DualArchInputParams buildDualArchParams(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType, const DentalContainer<MR::Vector3f>& centers );

// What of a tooth the arch is laid through. The two are different curves and both are wanted: the
// gingiva and the matching go by the origins, the editor of the arch by the crowns - it stands the
// teeth face out on the arch, and their faces are what it has to pass through.
enum class ArchPointType
{
    Origin, // the origin of the tooth
    MostBuccalCrown, // the point of its crown that stands out the furthest
};

// The point of each tooth the arch is to pass through, in the space of the teeth - a transform is not
// applied here, the arch below does that
DENTALGEOMETRY_API DentalContainer<MR::Vector3f> teethArchPoints(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const ArchPointType archPointType );

// The arch of one jaw through the points given, which are already where the teeth put them; empty if it
// cannot be built. Which curve it is the caller says - the editor offers a spline among them.
DENTALGEOMETRY_API std::shared_ptr<IArchForm> computeArch(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<MR::Vector3f>& points, const ArchType archType );

// The same for teeth placed by teethTransforms: which point of a tooth the arch goes through, and which
// curve it is, are the caller's to say
DENTALGEOMETRY_API std::shared_ptr<IArchForm> computeTeethArch(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, const ArchPointType archPointType,
    const ArchType archType );

// And the two of them as a form: a form is a Bezier3 here and never a spline, which is why the arch the
// data model keeps is made by these and not by the ones above
DENTALGEOMETRY_API std::shared_ptr<IArchForm> computeArchForm(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<MR::Vector3f>& points );
DENTALGEOMETRY_API std::shared_ptr<IArchForm> computeTeethArchForm(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, const ArchPointType archPointType = ArchPointType::Origin );
// The same, with the teeth placed as they are on stageIndex.
DENTALGEOMETRY_API std::shared_ptr<IArchForm> getArchForm(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const int stageIndex );

// Which positions of the teeth the arch tools fit their curve through
enum class ArchToolsTeethStage
{
    Initial,
    Final
};

// technical.ArchTools: the curve the Shape / Rotate / Translate buttons put the teeth on, and the polynomial fit
struct ArchToolsProperties
{
    ArchType toolCurve = ArchType::Polynomial4Symmetric;
    ArchToolsTeethStage teethStage = ArchToolsTeethStage::Initial;
    int robustFitIterations = 3;
    float robustFitHuberDeltaMm = 1.f;
    MLHELPERS_REFLECTED(("ToolCurve", toolCurve) ("TeethStage", teethStage) ("RobustFitIterations", robustFitIterations) ("RobustFitHuberDeltaMm", robustFitHuberDeltaMm))
};
DENTALGEOMETRY_API const ArchToolsProperties& getArchToolsProperties();
// The fit parameters of a polynomial arch, as the config has them
DENTALGEOMETRY_API HuberFitParams polynomial4FitParams();

// The arch the arch tools put teeth on: toolCurve fitted through the points and holding the movable ones put on it
DENTALGEOMETRY_API std::shared_ptr<IArchForm> fitToolArch(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType, const DentalContainer<MR::Vector3f>& points,
    const DentalBitset& movable, ArchType toolCurve );

} // namespace TeethArch
