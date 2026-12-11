#pragma once
#include "exports.h"

#include "ToothPairId.h"

#include "MRMesh/MRMeshDistance.h"
#include "MRMesh/MRPointOnFace.h"
#include "MRPch/MRFmt.h"

namespace DataModel
{

struct TeethContact
{
    ToothPairId toothPair;

    bool meshDirty = false;
    bool xfDirty = false;

    // Common data structure for MR::MeshDistanceResult and MR::MeshSignedDistanceResult
    const MR::PointOnFace a;
    const MR::PointOnFace b;
    const float distance = 0.f;

    DATAMODEL_API std::string getDistance( const std::optional<int> precision ) const;
};

} // namespace DataModel
