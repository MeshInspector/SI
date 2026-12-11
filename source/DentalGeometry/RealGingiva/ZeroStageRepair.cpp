#include "ZeroStageRepair.h"

#include "Geometry/MeshGeometryUtils.h"

#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRFillHoleNicely.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRTunnelDetector.h"

namespace
{

MR::FaceBitSet findTunnelFaces( const MR::Mesh& mesh, const float maxTunnelLength )
{
    if ( maxTunnelLength <= 0.f )
        return {};
    auto tunnelFaces = MR::detectTunnelFaces( mesh, { .maxTunnelLength = maxTunnelLength } );
    if ( !tunnelFaces )
    {
        Logs::info( "Zero stage gingiva: the tunnels of the scan were not found: {}", tunnelFaces.error() );
        return {};
    }
    return std::move( *tunnelFaces );
}

bool loopTouches( const MR::MeshTopology& topology, const MR::EdgeLoop& loop, const MR::VertBitSet& verts )
{
    return std::ranges::any_of( loop, [&]( const MR::EdgeId e ) { return verts.test( topology.org( e ) ); } );
}

MR::FillHoleNicelySettings makeScanFillSettings( const float edgeLength )
{
    MR::FillHoleNicelySettings fillSettings;
    fillSettings.smoothCurvature = true;
    fillSettings.subdivideSettings.maxEdgeLen = edgeLength;
    fillSettings.subdivideSettings.maxEdgeSplits = 10000;
    return fillSettings;
}

} // namespace

namespace RealGingiva
{

ScanRepair repairScan( MR::Mesh& mesh, const MR::VertBitSet& keptVerts, const DataModel::ScanRepairParams& params )
{
    ScanRepair repair;
    if ( !params.enabled )
        return repair;
    MR::FaceBitSet cutFaces = findTunnelFaces( mesh, params.maxTunnelLength );
    repair.tunnelFaceCount = cutFaces.count();
    if ( auto crossingFaces = MR::findSelfCollidingTrianglesBS( mesh ) )
    {
        repair.selfIntersectingFaceCount = crossingFaces->count();
        MR::expand( mesh.topology, *crossingFaces, params.expandHops );
        cutFaces |= *crossingFaces;
    }
    cutFaces &= mesh.topology.getValidFaces();
    cutFaces -= MR::getIncidentFaces( mesh.topology, keptVerts );
    if ( cutFaces.none() )
        return repair;

    const float edgeLength = GeometryUtils::getAverageEdgeLength( mesh );
    const MR::VertBitSet edgeVertsBefore = mesh.topology.findBdVerts();
    mesh.deleteFaces( cutFaces );
    repair.removedFaceCount = cutFaces.count();
    const MR::FillHoleNicelySettings fillSettings = makeScanFillSettings( edgeLength );
    for ( const MR::EdgeLoop& hole : MR::findRightBoundary( mesh.topology ) )
    {
        // a hole reaching the scan's edge or a crown hole is no hole inside the scan: the cut or the patch closes it
        if ( loopTouches( mesh.topology, hole, edgeVertsBefore ) )
        {
            ++repair.openHoleCount;
            continue;
        }
        (void)MR::fillHoleNicely( mesh, hole.front(), fillSettings );
        ++repair.filledHoleCount;
    }
    mesh.invalidateCaches();
    return repair;
}

} // namespace RealGingiva
