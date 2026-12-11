#include "AlignerGeneration.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRContoursCut.h"
#include "MRMesh/MRIsNaN.h"
#include "MRMesh/MRPointsInBall.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRPolylineProject.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRTimer.h"
#include "MRVoxels/MRFloatGrid.h"
#include "MRVoxels/MROffset.h"
#include "MRVoxels/MRVDBConversions.h"
#include "MRVoxels/MRVDBFloatGrid.h"
#include "MRVoxels/MRVoxelsVolume.h"

#include <openvdb/tools/ValueTransformer.h>

namespace DentalGeneration
{

using namespace MR;

namespace
{

WeightedShell::meshToDistanceVolumeT getVolumeBuilder( const Polyline3& boundary, float interpolationDistance )
{
    return [&boundary,
            interpolationDistance]( const Mesh& mesh, const WeightedShell::DistanceVolumeCreationParams& params )
    {
        MR_NAMED_TIMER( "Build Functional Volume" );
        VertScalars modWeights( mesh.topology.getValidVerts().find_last() + 1, 0 );
        BitSetParallelFor(
            mesh.topology.getValidVerts(),
            [&]( VertId v )
            {
                const auto& pos = mesh.points[v];
                auto dist2cutline = std::sqrt( findProjectionOnPolyline( pos, boundary ).distSq );
                // if distance is less than interpolation distance, interpolate weight from initial value to 0
                float k = std::min( 1.f, dist2cutline / interpolationDistance );
                modWeights[v] = params.dist.pointWeight( v ) * k;
            } );
        auto paramsMod = params;
        paramsMod.dist.pointWeight = [modWeights = std::move( modWeights )]( VertId v )
        {
            return modWeights[v];
        };

        return FunctionVolume{
            .data = [paramsMod = std::move( paramsMod ), &mesh]( const Vector3i& pos ) -> float
            {
                assert( paramsMod.dist.bidirectionalMode );
                const auto coord = Vector3f( pos ) + Vector3f::diagonal( 0.5f );
                const auto voxelCenter = paramsMod.vol.origin + mult( paramsMod.vol.voxelSize, coord );
                auto pd = findClosestWeightedMeshPoint( voxelCenter, mesh, paramsMod.dist );
                const auto bdist = pd.bidirDist();
                assert( std::isfinite( bdist ) );
                if ( bdist >= paramsMod.dist.maxBidirDist )
                    return cQuietNan;
                if ( dot( mesh.pseudonormal( pd.mtp ), pd.loc - mesh.triPoint( pd.mtp ) ) < 0 && pd.w != 0 )
                {
                    // need to find the closest point again without taking weights into account
                    return std::sqrt( mesh.findClosestPoint( voxelCenter ).distSq );
                }
                return pd.dist();
            },
            .dims = paramsMod.vol.dimensions,
            .voxelSize = paramsMod.vol.voxelSize };
    };
}

FaceBitSet projectFaces( const Mesh& source, const FaceBitSet& fbs, const Mesh& target )
{
    MR_TIMER;
    const auto targetValidFaces = target.topology.getValidFaces();
    auto bitRange = BitSetParallel::bitRange( targetValidFaces );
    auto range = BitSetParallel::blockRange( bitRange );
    return tbb::parallel_reduce(
        range, FaceBitSet{},
        [&]( const tbb::blocked_range<size_t>& subRange, FaceBitSet s )
        {
            const auto bitSubRange = BitSetParallel::bitSubRange( bitRange, range, subRange );
            for ( auto f = bitSubRange.beg; f < bitSubRange.end; ++f )
            {
                if ( !targetValidFaces.test( f ) )
                    continue;
                auto pt = target.triCenter( f );
                PointOnFace proj;
                if ( source.projectPoint( pt, proj ) && fbs.test( proj.face ) )
                    s.autoResizeSet( f, true );
            }
            return s;
        },
        []( const auto& f1, const auto& f2 ) { return f1 | f2; } );
}

} // namespace

Expected<Mesh> generateAligner( const Mesh& mesh, const Polyline3& polyline, GenerateAlignerParams params )
{
    MR_TIMER;

    GeneralOffsetParameters offParams;
    offParams.voxelSize = params.voxelSize;
    offParams.signDetectionMode = SignDetectionMode::OpenVDB;
    offParams.callBack = subprogress( params.cb, 0.f, 0.3f );
    auto tMesh = doubleOffsetMesh( MeshPart{ mesh }, params.initialOffset, -params.initialOffset, offParams );
    if ( !tMesh )
        return tMesh;

    auto cut = cutMeshByContour( *tMesh, polyline.contours()[0] );
    if ( !cut )
        return unexpected( cut.error() );
    tMesh->deleteFaces( tMesh->topology.getValidFaces() - *cut );

    offParams.signDetectionMode = SignDetectionMode::Unsigned;
    offParams.callBack = subprogress( params.cb, 0.3f, 0.6f );
    tMesh = offsetOneDirection( MeshPart{ *tMesh }, params.offsetFromMesh + params.baseThickness / 2.f, offParams );
    if ( !tMesh )
        return tMesh;

    auto boundary = findLeftBoundary( tMesh->topology );
    assert( boundary.size() == 1 );
    if ( boundary.size() == 0 ) // do no crash
        return unexpected( "Expected only one boundary on the mesh after the offset" );

    std::vector<EdgePoint> boundaryPoints;
    boundaryPoints.reserve( boundary[0].size() );
    for ( EdgeId e : boundary[0] )
    {
        boundaryPoints.emplace_back( e, 0.f );
    }
    Polyline3 boundaryPolyline;
    boundaryPolyline.addFromSurfacePath( *tMesh, boundaryPoints );

    for ( auto& region : params.regions )
    {
        auto regionFaces = getIncidentFaces( mesh.topology, region.verts );
        const auto modMeshFaces = projectFaces( mesh, regionFaces, *tMesh );
        region.verts = getIncidentVerts( tMesh->topology, modMeshFaces );
    }

    WeightedShell::ParametersRegions offsetParams{
        { .offset = params.baseThickness / 2.f,
          .voxelSize = params.voxelSize,
          .progress = subprogress( params.cb, 0.6f, 1.f ) },
        params.regions,
        params.interpolationDist,
        true };

    return WeightedShell::meshShell(
        *tMesh, offsetParams, getVolumeBuilder( boundaryPolyline, params.interpolationDist ) );
}

} // namespace DentalGeneration
