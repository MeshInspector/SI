// BoundaryConcaveFaces.cpp

#include "BoundaryConcaveFaces.h"

#include "MeshGeometryUtils.h"

#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRMeshMath.h"
#include "MRMesh/MRMeshNormals.h"
#include "MRMesh/MRMeshTopology.h"
#include "MRMesh/MRTriMath.h"

namespace GeometryUtils
{

std::vector<int> computeFaceDepthFromBoundary( const MR::MeshTopology& topology, const MR::FaceBitSet& boundaryFaces )
{
    std::vector<int> depth( topology.faceSize(), -1 );
    std::queue<MR::FaceId> q;

    for ( auto f : boundaryFaces )
    {
        depth[int( f )] = 0;
        q.push( f );
    }

    while ( !q.empty() )
    {
        const auto f = q.front();
        q.pop();

        const int d = depth[int( f )];

        const MR::EdgeId e0 = topology.edgeWithLeft( f );
        if ( !e0 )
            continue;

        MR::EdgeId e = e0;
        do
        {
            const auto nb = topology.right( e );
            if ( nb && depth[int( nb )] < 0 )
            {
                depth[int( nb )] = d + 1;
                q.push( nb );
            }

            e = topology.next( e );
        }
        while ( e != e0 );
    }

    return depth;
}

MR::FaceBitSet getBoundaryConcaveFaces( const MR::Mesh& mesh, const BoundaryConcaveFacesParams& params )
{
    const auto& topology = mesh.topology;
    MR::FaceBitSet result( topology.faceSize() );

    if ( params.searchDepth <= 0 || topology.numValidFaces() == 0 )
        return result;

    const MR::FaceBitSet boundaryFaces = getFaceOnBoundary( topology, topology.getValidFaces() );
    if ( boundaryFaces.none() )
        return result;

    MR::FaceBitSet band = boundaryFaces;
    if ( params.searchDepth > 1 )
        MR::expand( topology, band, params.searchDepth - 1 );

    const std::vector<int> depth = computeFaceDepthFromBoundary( topology, boundaryFaces );
    const auto faceNormals = MR::computePerFaceNormals( mesh );

    MR::FaceBitSet seeds( topology.faceSize() );

    for ( auto f : band )
    {
        const int df = depth[int( f )];
        if ( df < 0 || df >= params.searchDepth )
            continue;

        float concaveScore = 0.0f;
        float worstAngle = 0.0f;

        const MR::EdgeId e0 = topology.edgeWithLeft( f );
        if ( !e0 )
            continue;

        MR::EdgeId e = e0;
        do
        {
            const auto nb = topology.right( e );
            if ( !nb || !band.test( nb ) )
            {
                e = topology.next( e );
                continue;
            }

            const int dn = depth[int( nb )];
            if ( dn != df + 1 )
            {
                e = topology.next( e );
                continue;
            }

            const auto org = topology.org( e );
            const auto dst = topology.dest( e );
            const MR::Vector3f edgeVec = mesh.points[dst] - mesh.points[org];

            const float angle = MR::dihedralAngle( faceNormals[f], faceNormals[nb], edgeVec );

            if ( angle < -params.minConcaveAngleRad )
            {
                concaveScore += -angle;
                worstAngle = std::min( worstAngle, angle );
            }

            e = topology.next( e );
        }
        while ( e != e0 );

        if ( concaveScore >= params.minSeedScoreRad || worstAngle < -2.0f * params.minConcaveAngleRad )
        {
            seeds.set( f, true );
        }
    }

    if ( seeds.none() )
        return result;

    result = seeds;

    if ( params.expandSeedsHops > 0 )
    {
        MR::expand( topology, result, params.expandSeedsHops );
        result &= band;
    }

    return result;
}

} // namespace GeometryUtils
