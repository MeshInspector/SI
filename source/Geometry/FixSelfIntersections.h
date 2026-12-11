#pragma once

#include "exports.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRConstants.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshEigen.h"
#include "MRMesh/MRVector3.h"

namespace FixSelfIntersections
{

struct RelaxSelfIntersectionsParams
{
    // In the process of treating self-intersections, their area will increase in the range
    // from <expandMinCount> to <expandMaxCount>
    size_t expandMinCount = 1;

    // In the process of treating self-intersections, their area will
    // increase in the range from <expandMinCount> to <expandMaxCount>
    size_t expandMaxCount = 5;

    // Each of the ranges will have <relaxMaxTimes> of attempts to make relax  <relaxMaxCount> number of times.
    // Self-intersection search will be  performed again between each attempt.
    size_t relaxMaxCount = 40;

    // Each of the ranges will have <relaxMaxTimes> of attempts to make relax <relaxMaxCount>
    // number of times. Self-intersection search will be performed again between each attempt.
    size_t relaxMaxTimes = 5;

    // Try to keep volume during relax
    bool keepVolume = false;

    // For MeshRelax move all region vertices with exactly three neighbor vertices in the center of the neighbors
    bool hardSmoothTetrahedrons = false;

    MLHELPERS_REFLECTED( (expandMinCount) 
                         (expandMaxCount)
                         (relaxMaxCount) 
                         (relaxMaxTimes)
                         (hardSmoothTetrahedrons)
                         (keepVolume) )
};

struct RelaxSpikesParams
{
    // In the process of treating spikes, their area will increase in the range
    // from <expandMinCount> to <expandMaxCount>
    size_t expandMinCount = 1;

    // In the process of treating spikes, their area will
    // increase in the range from <expandMinCount> to <expandMaxCount>
    size_t expandMaxCount = 3;

    // Each of the ranges will have <relaxMaxTimes> of attempts to make relax  <relaxMaxCount> number of times.
    // Spikes search will be  performed again between each attempt.
    size_t relaxMaxCount = 40;

    // Each of the ranges will have <relaxMaxTimes> of attempts to make relax <relaxMaxCount>
    // number of times. Spikes search will be performed again between each attempt.
    size_t relaxMaxTimes = 5;

    // minSumAngle for detect spikes
    float minSumAngle = 2.0f * MR::PI_F;

    // Try to keep volume during relax
    bool keepVolume = false;

    // For MeshRelax move all region vertices with exactly three neighbor vertices in the center of the neighbors
    bool hardSmoothTetrahedrons = false;

    MLHELPERS_REFLECTED( (expandMinCount) 
                         (expandMaxCount)
                         (relaxMaxCount) 
                         (relaxMaxTimes)
                         (keepVolume)
                         (hardSmoothTetrahedrons)
                         (minSumAngle)
    )
};

struct RelaxCreasesParams
{
    // In the process of treating creases, their area will increase in the range
    // from <expandMinCount> to <expandMaxCount>
    size_t expandMinCount = 1;

    // In the process of treating creases, their area will
    // increase in the range from <expandMinCount> to <expandMaxCount>
    size_t expandMaxCount = 3;

    // Each of the ranges will have <relaxMaxTimes> of attempts to make relax  <relaxMaxCount> number of times.
    // Crease edges search will be  performed again between each attempt.
    size_t relaxMaxCount = 40;

    // Each of the ranges will have <relaxMaxTimes> of attempts to make relax <relaxMaxCount>
    // number of times. Creases search will be performed again between each attempt.
    size_t relaxMaxTimes = 5;

    // angleFromPlanar for detect creases
    float angleFromPlanar = MR::PI_F;

    // Try to keep volume during relax
    bool keepVolume = false;

    // For MeshRelax move all region vertices with exactly three neighbor vertices in the center of the neighbors
    bool hardSmoothTetrahedrons = false;

    MLHELPERS_REFLECTED( (expandMinCount) 
                         (expandMaxCount)
                         (relaxMaxCount) 
                         (relaxMaxTimes)
                         (keepVolume)
                         (hardSmoothTetrahedrons)
                         (angleFromPlanar)
    )
};

// Relaxes the area around self-intersections; true when none remain, false when some do or the search failed.
GEOMETRY_API bool relaxSelfIntersections(
    MR::Mesh& mesh, const RelaxSelfIntersectionsParams& param, const MR::VertBitSet* regionVerts = nullptr );

// Relaxes the area around spikes; true when none remain, false when some do or the search failed.
GEOMETRY_API bool relaxSpikes( MR::Mesh* mesh, const RelaxSpikesParams& params, MR::VertBitSet* region = nullptr );

// Relaxes the area around the creases touching the region; true when none remain there.
GEOMETRY_API bool relaxCreases( MR::Mesh* mesh, const RelaxCreasesParams& params, MR::VertBitSet* region = nullptr );

} // namespace FixSelfIntersections
