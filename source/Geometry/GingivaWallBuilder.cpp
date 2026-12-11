#include "GingivaWallBuilder.h"

#include "CubicCurve.h"

#include "Utils/Logs.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshFillHole.h"
#include "MRMesh/MRMeshMetrics.h"
#include "MRMesh/MRPositionVertsSmoothly.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRingIterator.h"

namespace
{

MR::Expected<MR::EdgeId> findSingleHoleEdge( const MR::Mesh& mesh )
{
    const std::vector<MR::EdgeId> holeEdges = mesh.topology.findHoleRepresentiveEdges();
    if ( holeEdges.size() != 1 )
        return MR::unexpected( fmt::format( "Expected a single boundary loop, got {}", holeEdges.size() ) );
    return holeEdges.front();
}

std::vector<MR::VertId> loopVerts( const MR::MeshTopology& topology, const MR::EdgeId holeEdge )
{
    const MR::EdgeLoop loop = MR::trackRightBoundaryLoop( topology, holeEdge );
    std::vector<MR::VertId> verts( loop.size() );
    for ( size_t i = 0; i < loop.size(); ++i )
        verts[i] = topology.org( loop[i] );
    return verts;
}

MR::Expected<std::vector<MR::VertId>> orderedLoopVerts( const MR::MeshTopology& topology, const MR::EdgeId holeEdge )
{
    std::vector<MR::VertId> boundaryVerts = loopVerts( topology, holeEdge );
    if ( boundaryVerts.size() < 3 )
        return MR::unexpected( fmt::format( "Boundary loop of {} verts is too short", boundaryVerts.size() ) );

    // a loop through the same vertex twice is pinched, and a wall grown from it collapses there
    std::vector<MR::VertId> distinctVerts = boundaryVerts;
    std::ranges::sort( distinctVerts );
    if ( std::ranges::adjacent_find( distinctVerts ) != distinctVerts.end() )
        return MR::unexpected(
            fmt::format( "Boundary loop of {} edges passes through a vertex more than once", boundaryVerts.size() ) );

    return boundaryVerts;
}

struct ColumnPlace
{
    MR::VertId vert;
    size_t column = 0;
    float t = 0.f; // 0 at the boundary, 1 at the bottom ring
};

// along the rings only: an uneven trimline would otherwise run down the wall as streaks, and the height profile stays
void smoothAlongRings(
    MR::Mesh& mesh, const std::vector<MR::VertId>& boundaryVerts,
    const std::vector<std::vector<MR::VertId>>& interiorRings, const std::vector<MR::Vector3f>& bottomRing,
    const LayerRingsSmoothing::Params& params )
{
    std::vector<std::vector<MR::Vector3f>> layerRings;
    layerRings.reserve( interiorRings.size() + 2 );
    layerRings.emplace_back();
    for ( const MR::VertId v : boundaryVerts )
        layerRings.back().push_back( mesh.points[v] );
    for ( const std::vector<MR::VertId>& ring : interiorRings )
    {
        layerRings.emplace_back();
        for ( const MR::VertId v : ring )
            layerRings.back().push_back( mesh.points[v] );
    }
    layerRings.push_back( bottomRing );

    LayerRingsSmoothing::smoothLayerRings( layerRings, params );

    for ( size_t ringIndex = 0; ringIndex < interiorRings.size(); ++ringIndex )
        for ( size_t column = 0; column < interiorRings[ringIndex].size(); ++column )
            mesh.points[interiorRings[ringIndex][column]] = layerRings[ringIndex + 1][column];
}

} // namespace

namespace GingivaWallBuilder
{

MR::Expected<std::vector<MR::VertId>> getSingleBoundaryVertsOrdered( const MR::Mesh& mesh )
{
    auto maybeHoleEdge = findSingleHoleEdge( mesh );
    if ( !maybeHoleEdge )
        return MR::unexpected( maybeHoleEdge.error() );
    return orderedLoopVerts( mesh.topology, *maybeHoleEdge );
}

MR::Expected<WallResult> appendWallToBottomRing(
    MR::Mesh& mesh, const std::vector<MR::VertId>& boundaryVerts, const std::vector<MR::Vector3f>& bottomRing,
    const WallParams& params, const ColumnTangents& columnTangents )
{
    const size_t ringSize = boundaryVerts.size();
    if ( ringSize != bottomRing.size() )
        return MR::unexpected(
            fmt::format( "Boundary of {} verts against a bottom ring of {} points", ringSize, bottomRing.size() ) );
    if ( ringSize < 3 )
        return MR::unexpected( fmt::format( "Boundary of {} verts is too short", ringSize ) );
    if ( params.verticalResolution < 1 )
        return MR::unexpected( fmt::format( "Vertical resolution {} is not positive", params.verticalResolution ) );
    const bool curved = !columnTangents.top.empty();
    if ( curved && ( columnTangents.top.size() != ringSize || columnTangents.bottom.size() != ringSize ) )
        return MR::unexpected(
            fmt::format(
                "Boundary of {} verts against {} top and {} bottom tangents", ringSize, columnTangents.top.size(),
                columnTangents.bottom.size() ) );

    // two boundary verts landing on one bottom point can only make degenerate, overlapping triangles
    for ( size_t i = 0; i < ringSize; ++i )
        if ( bottomRing[i] == bottomRing[( i + 1 ) % ringSize] )
            return MR::unexpected( fmt::format( "Bottom ring points {} and {} coincide", i, ( i + 1 ) % ringSize ) );

    auto maybeHoleEdge = findSingleHoleEdge( mesh );
    if ( !maybeHoleEdge )
        return MR::unexpected( maybeHoleEdge.error() );
    MR::EdgeId ringEdge = *maybeHoleEdge;

    MR::HashMap<MR::VertId, size_t> columnOfBoundaryVert;
    for ( size_t column = 0; column < ringSize; ++column )
        columnOfBoundaryVert[boundaryVerts[column]] = column;
    if ( columnOfBoundaryVert.size() != ringSize )
        return MR::unexpected( fmt::format( "The {} boundary verts given repeat a vertex", ringSize ) );

    std::vector<MR::VertId> previousRingVerts = loopVerts( mesh.topology, ringEdge );
    if ( previousRingVerts.size() != ringSize )
        return MR::unexpected(
            fmt::format( "Boundary of {} verts against the {} given", previousRingVerts.size(), ringSize ) );
    std::vector<size_t> columnAtLoopPosition( ringSize );
    std::vector<bool> columnOnBoundary( ringSize, false );
    for ( size_t position = 0; position < ringSize; ++position )
    {
        const MR::VertId v = previousRingVerts[position];
        const auto columnIt = columnOfBoundaryVert.find( v );
        if ( columnIt == columnOfBoundaryVert.end() )
            return MR::unexpected( fmt::format( "Boundary vertex {} is not among the verts given", (int)v ) );
        if ( columnOnBoundary[columnIt->second] )
            return MR::unexpected( fmt::format( "Boundary loop passes through vertex {} more than once", (int)v ) );
        columnOnBoundary[columnIt->second] = true;
        columnAtLoopPosition[position] = columnIt->second;
    }

    WallResult wallResult;
    MR::VertBitSet wallInteriorVerts;
    // where along its column each interior vertex stands, for the curve laid over the straight wall at the end
    std::vector<ColumnPlace> columnPlaces;
    // the interior rings, each by column, for the smoothing along them at the end
    std::vector<std::vector<MR::VertId>> interiorRings;
    for ( int step = 0; step < params.verticalResolution; ++step )
    {
        MR::FaceBitSet stepFaces;
        ringEdge = MR::makeDegenerateBandAroundHole( mesh, ringEdge, &stepFaces );
        wallResult.wall |= stepFaces;

        // the band returns the edge opposite the given one, so the new loop starts above the old one's start
        std::vector<MR::VertId> newRingVerts = loopVerts( mesh.topology, ringEdge );
        assert( newRingVerts.size() == ringSize );

        const float t = float( step + 1 ) / float( params.verticalResolution );
        const bool interiorRing = step + 1 < params.verticalResolution;
        if ( interiorRing )
            interiorRings.emplace_back( ringSize );
        for ( size_t position = 0; position < ringSize; ++position )
        {
            const MR::VertId newVert = newRingVerts[position];
            assert( mesh.points[newVert] == mesh.points[previousRingVerts[position]] );
            const size_t column = columnAtLoopPosition[position];
            mesh.points[newVert] = MR::lerp( mesh.points[boundaryVerts[column]], bottomRing[column], t );
            if ( interiorRing )
            {
                wallInteriorVerts.autoResizeSet( newVert );
                columnPlaces.push_back( { newVert, column, t } );
                interiorRings.back()[column] = newVert;
            }
        }
        previousRingVerts = std::move( newRingVerts );
    }
    mesh.invalidateCaches();

    for ( const MR::EdgeId e : MR::trackRightBoundaryLoop( mesh.topology, ringEdge ) )
        wallResult.bottomBoundary.autoResizeSet( e.undirected() );

    // the default metric spans a saw-tooth planar ring with triangles poking out through the wall
    MR::FillHoleParams fillParams;
    fillParams.metric = MR::getPlaneFillMetric( mesh, ringEdge );
    fillParams.outNewFaces = &wallResult.bottom;
    MR::fillHole( mesh, ringEdge, fillParams );

    // the trimline and the base ring are both outside the region, so they hold the wall where it stands
    if ( params.smoothingPasses > 0 && wallInteriorVerts.any() )
    {
        wallInteriorVerts.resize( mesh.topology.vertSize() );
        MR::PositionVertsSmoothlyParams smoothParams;
        smoothParams.region = &wallInteriorVerts;
        for ( int pass = 0; pass < params.smoothingPasses; ++pass )
            MR::positionVertsSmoothlySharpBd( mesh.topology, mesh.points, smoothParams );
        mesh.invalidateCaches();
    }

    // after the smoothing, which would pull the curve flat again: only its departure from the chord is added
    if ( curved )
    {
        for ( const ColumnPlace& place : columnPlaces )
        {
            const MR::Vector3f& top = mesh.points[boundaryVerts[place.column]];
            const MR::Vector3f& bottom = bottomRing[place.column];
            mesh.points[place.vert] +=
                AnalyticalCurves::cubicCurveAt(
                    top, columnTangents.top[place.column], bottom, columnTangents.bottom[place.column], place.t ) -
                MR::lerp( top, bottom, place.t );
        }
        smoothAlongRings( mesh, boundaryVerts, interiorRings, bottomRing, params.ringSmoothing );
        mesh.invalidateCaches();
    }

    return wallResult;
}

} // namespace GingivaWallBuilder
