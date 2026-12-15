#pragma once
#include "exports.h"

#include "DataModel/DentalContainer.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRVector3.h"

#include <map>
#include <memory>
#include <string>
#include <vector>

// Alveolar discrepancy of a setup: arch length the teeth need (sum of their mesio-distal widths) against what the
// alveolar ridge offers (polyline through contact points), per jaw, classified by the limits of the config
namespace AlveolarDiscrepancy
{

struct LandmarksPair
{
    MR::Vector3f mesialPoint; // MIP landmark
    MR::Vector3f distalPoint; // DIP landmark
};

struct AlveolarData
{
    DentalContainer<LandmarksPair> landmarksMapNoXf; // in tooth's own frame
    // in jaw's frame: jaw->worldXf() puts them on the scene
    std::map<ToothID, std::shared_ptr<LandmarksPair>> landmarksMap;
    std::vector<MR::Vector3f> pointsToCompareWith;

    float requiredLength = 0.f;
    float availableLength = 0.f;
    float delta = 0.f; // available - required
    std::string diagnosis;
    bool measured = false; // false for a jaw with too few teeth to measure: delta and diagnosis mean nothing then
};

using Data = std::map<JawType, AlveolarData>;

// MIP and DIP of every tooth of @p jawPair in tooth's own frame: slow part, teeth in parallel
DENTALGEOMETRY_API Data collectLandmarks( const std::shared_ptr<DataModel::JawPair>& jawPair );

// Lengths and diagnosis of each jaw from landmarks of collectLandmarks: teeth presented at @p stage, each at its
// transform in its jaw from @p teethXfs (DataModel::calcTeethStageOrCurrentTransforms: keyframe of stage, or where
// object stands now, drag included); jaw's own place changes no length
DENTALGEOMETRY_API void calculate(
    const std::shared_ptr<DataModel::JawPair>& jawPair, int stage, const DentalContainer<MR::AffineXf3f>& teethXfs,
    Data& data );

// Both of the above, teeth at keyframes of @p stage
DENTALGEOMETRY_API Data calculate( const std::shared_ptr<DataModel::JawPair>& jawPair, int stage );

} // namespace AlveolarDiscrepancy
