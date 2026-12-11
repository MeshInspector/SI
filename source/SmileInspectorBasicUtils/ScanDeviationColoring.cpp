#include "ScanDeviationColoring.h"

#include "ScansColoringComputer.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshProject.h"

namespace Coloring
{

MR::VertScalars computeDeviations(
    const MR::Mesh& mesh, const MR::AffineXf3f& meshXf, const std::vector<DeviationTarget>& targets )
{
    MR::VertScalars deviations( mesh.topology.vertSize(), 0.f );

    // into the space of each part: its tree is searched there, and the transforms are rigid
    std::vector<MR::AffineXf3f> toTarget;
    toTarget.reserve( targets.size() );
    for ( const auto& target : targets )
    {
        toTarget.push_back( target.xf.inverse() * meshXf );
        // built here: the first call builds the tree, and the loop below calls from many threads
        if ( target.mesh )
            target.mesh->getAABBTree();
    }

    MR::BitSetParallelFor(
        mesh.topology.getValidVerts(),
        [&]( const MR::VertId v )
        {
            float bestDistSq = FLT_MAX;
            for ( size_t i = 0; i < targets.size(); ++i )
            {
                const auto& targetMesh = targets[i].mesh;
                if ( !targetMesh )
                    continue;
                const auto point = toTarget[i]( mesh.points[v] );
                // a part further than the best found so far is cut off by the limit
                const auto projection = MR::findProjection( point, *targetMesh, bestDistSq );
                if ( !projection.proj.face.valid() || projection.distSq >= bestDistSq )
                    continue;
                bestDistSq = projection.distSq;
                deviations[v] = targetMesh->signedDistance( point, projection );
            }
        } );

    return deviations;
}

DeviationStatistics computeDeviationStatistics(
    const MR::Mesh& mesh, const MR::VertScalars& deviations, const float tolerance )
{
    DeviationStatistics statistics;
    double sumAbs = 0.;
    size_t within = 0;
    for ( const auto v : mesh.topology.getValidVerts() )
    {
        const float deviation = deviations[v];
        if ( statistics.vertices == 0 )
            statistics.min = statistics.max = deviation;
        statistics.min = std::min( statistics.min, deviation );
        statistics.max = std::max( statistics.max, deviation );
        sumAbs += std::abs( deviation );
        if ( std::abs( deviation ) <= tolerance )
            ++within;
        ++statistics.vertices;
    }
    if ( statistics.vertices > 0 )
    {
        statistics.meanAbs = float( sumAbs / double( statistics.vertices ) );
        statistics.withinTolerance = float( within ) / float( statistics.vertices );
    }
    return statistics;
}

MR::VertColors colorDeviations(
    const MR::Mesh& mesh, const MR::VertScalars& deviations, const DistanceColorMap& colorMap )
{
    MR::VertColors colors( mesh.topology.vertSize() );
    const auto& scale = colorMap.getDistanceMap();
    if ( scale.empty() )
        return colors;

    // the map gives no colour at its upper end and past it: held just below, the end keeps its colour
    const float upperEnd = std::nextafter( scale.rbegin()->first, scale.begin()->first );
    MR::BitSetParallelFor(
        mesh.topology.getValidVerts(),
        [&]( const MR::VertId v ) { colors[v] = colorMap( std::min( deviations[v], upperEnd ) ); } );
    return colors;
}

} // namespace Coloring
