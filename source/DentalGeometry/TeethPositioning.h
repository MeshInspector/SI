#pragma once

#include "exports.h"

#include "DataModel/DentalBitset.h"
#include "DataModel/DentalContainer.h"
#include "DataModel/Tooth.h"
#include "DataModel/ToothId.h"
#include "DataModel/TreatmentPlanStrategy.h"

#include "Geometry/ArchFormApproximation.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRVector3.h"

#include <map>
#include <memory>
#include <utility>

// The geometry of the final position tools: teeth, the transforms they stand in, and the teeth allowed to move
namespace TeethPositioning
{

// The pair of teeth around the midline: the mesial-most tooth of each side, in the arch order
DENTALGEOMETRY_API std::pair<ToothID, ToothID> midlineTeeth( const DentalBitset& presented );

// The presented teeth without the pair around the midline, which a fixed midline keeps in place
DENTALGEOMETRY_API DentalBitset withoutMidlineTeeth( const DentalBitset& presented );

// The levels of the teeth relative to each other, from "clinical.automationTools.leveling.teethLevels" of the config
DENTALGEOMETRY_API const std::map<ToothID, float>& configuredTeethLevels();

// Moves and/or rotates every movable tooth onto the arch, rewriting its entry of transforms, which must hold them all
DENTALGEOMETRY_API void placeOnArch(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalBitset& movable,
    DentalContainer<MR::AffineXf3f>& transforms, const std::shared_ptr<IArchForm>& archForm,
    ArchUtils::MovementType movementType );

// How the arch expansion shares the distance between the teeth
enum class ArchExpansionMode
{
    Simple, // every tooth moves the whole distance
    Smart // every tooth uses the same share of the room its restriction leaves, the roomiest one the whole distance
};

// The unit buccal direction of the tooth laid into the plane orthogonal to occlusalDir; zero if it has none there
DENTALGEOMETRY_API MR::Vector3f archExpansionDirection(
    const DataModel::Tooth& tooth, const MR::AffineXf3f& transform, const MR::Vector3f& occlusalDir );

// How far the tooth may move along direction before its buccal movement from the initial xf leaves the restriction
DENTALGEOMETRY_API float allowedTranslation(
    const DataModel::Tooth& tooth, const MR::AffineXf3f& transform, const MR::Vector3f& direction,
    const DataModel::ClinicalRestriction& restriction );

// Nonzero distances the movable teeth move along their expansion direction; a negative distance shrinks the arch
DENTALGEOMETRY_API DentalContainer<float> archExpansionDistances(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalBitset& movable,
    const DentalContainer<MR::AffineXf3f>& transforms, const MR::Vector3f& occlusalDir, float distance,
    ArchExpansionMode mode, const DentalContainer<DataModel::ClinicalRestriction>& restrictions );

// Moves every tooth of distances by its distance along its expansion direction, rewriting its entry of transforms
DENTALGEOMETRY_API void expandArch(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalContainer<float>& distances,
    DentalContainer<MR::AffineXf3f>& transforms, const MR::Vector3f& occlusalDir );

// Transforms lifting every movable tooth with a level to its level relative to the reference tooth; empty if none
DENTALGEOMETRY_API DentalContainer<MR::AffineXf3f> level(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalBitset& movable,
    const DentalContainer<MR::AffineXf3f>& transforms, ToothID referenceTooth,
    const std::map<ToothID, float>& teethLevels, const MR::Vector3f& occlusalDir );

} // namespace TeethPositioning
