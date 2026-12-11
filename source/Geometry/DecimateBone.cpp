#include "DecimateBone.h"

#include "MeshGeometryUtils.h"

#include "MRMesh/MRBuffer.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshDecimate.h"
#include "MRMesh/MRRegionBoundary.h"

#include <optional>

namespace CBCT
{

namespace
{

constexpr int cDecimationParts = 64;

int countRegionVerts( const MR::Mesh& mesh, const MR::FaceBitSet& region )
{
    return int( MR::getIncidentVerts( mesh.topology, region ).count() );
}

std::optional<int> decimateRegion(
    MR::Mesh& mesh, MR::FaceBitSet& region, int targetVertCount, const MR::ProgressCallback& progress )
{
    const int vertCount = countRegionVerts( mesh, region );
    if ( vertCount <= targetVertCount )
        return vertCount;

    MR::DecimateSettings settings;
    settings.strategy = MR::DecimateStrategy::MinimizeError;
    settings.maxError = FLT_MAX;
    settings.maxDeletedVertices = vertCount - targetVertCount;
    settings.region = &region;
    // the seam stays put, so the other pass meets exactly the same boundary
    settings.touchBdVerts = false;
    settings.subdivideParts = cDecimationParts;
    settings.progressCallback = progress;
    if ( MR::decimateMesh( mesh, settings ).cancelled )
        return std::nullopt;
    return countRegionVerts( mesh, region );
}

} // namespace

DecimateBoneResult decimateBone( MR::Mesh& boneMesh, const DecimateBoneParams& params )
{
    // parallel decimation is slow on a mesh that is not packed optimally
    boneMesh.packOptimally();

    const MR::Box3f importantBox = params.teethBox.expanded( MR::Vector3f::diagonal( params.importantMargin ) );

    // incident, not inner faces: a triangle that reaches into the box is detailed too
    MR::FaceBitSet importantFaces =
        MR::getIncidentFaces( boneMesh.topology, GeometryUtils::getVertsInsideBoundingBox( boneMesh, importantBox ) );
    MR::FaceBitSet unimportantFaces = boneMesh.topology.getValidFaces() - importantFaces;

    DecimateBoneResult vertCounts;
    vertCounts.importantVertsBefore = countRegionVerts( boneMesh, importantFaces );
    vertCounts.unimportantVertsBefore = countRegionVerts( boneMesh, unimportantFaces );

    const auto importantVertsAfter = decimateRegion(
        boneMesh, importantFaces, params.importantVertCount, MR::subprogress( params.progress, 0.f, 0.5f ) );
    if ( !importantVertsAfter )
    {
        vertCounts.cancelled = true;
        return vertCounts;
    }
    vertCounts.importantVertsAfter = *importantVertsAfter;

    unimportantFaces = boneMesh.topology.getValidFaces() - importantFaces;
    const auto unimportantVertsAfter = decimateRegion(
        boneMesh, unimportantFaces, params.unimportantVertCount, MR::subprogress( params.progress, 0.5f, 1.f ) );
    if ( !unimportantVertsAfter )
    {
        vertCounts.cancelled = true;
        return vertCounts;
    }
    vertCounts.unimportantVertsAfter = *unimportantVertsAfter;

    boneMesh.pack();
    return vertCounts;
}

} // namespace CBCT
