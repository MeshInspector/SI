#pragma once
#include "exports.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRMeshFwd.h"

namespace GeometryUtils
{

struct BoundaryConcaveFacesParams
{
    //  Search depth from the boundary in number of triangle hops.
    //     Defines the width of the boundary band where concave regions are detected.
    //     1  - only boundary faces
    //     2+ - includes inner layers
    //     Increasing this value allows detecting deeper artifacts,
    //     but may include more false positives.
    int searchDepth = 3;

    //  Minimum negative dihedral angle (in radians) to treat an edge as concave.
    //     Larger values require stronger concavity to be considered.
    //     Increasing -> less noise, but may miss weak defects.
    //     Decreasing -> more sensitive to small surface variations.
    float minConcaveAngleRad = 0.20f;

    //  Threshold for accumulated concavity score per face.
    //     Sum of negative dihedral angles (absolute value) toward inner neighbors.
    //     Helps suppress isolated noise.
    //     Increasing -> keeps only strong and large concave regions.
    //     Decreasing -> allows smaller and noisier regions.
    float minSeedScoreRad = 0.35f;

    //  Number of expansion hops for detected seed faces.
    //     Grows detected regions inside the boundary band.
    //     0  - no expansion (only seed faces)
    //     1+ - expands regions around detected defects
    //     Increasing -> better coverage of defects,
    //     but may include extra geometry.
    int expandSeedsHops = 1;

    MLHELPERS_REFLECTED((searchDepth)(minConcaveAngleRad)(minSeedScoreRad)(expandSeedsHops))
};

GEOMETRY_API MR::FaceBitSet getBoundaryConcaveFaces(
    const MR::Mesh& mesh, const GeometryUtils::BoundaryConcaveFacesParams& params );

} // namespace GeometryUtils
