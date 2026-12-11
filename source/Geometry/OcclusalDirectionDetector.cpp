#include "OcclusalDirectionDetector.h"

#include "Utils/Logs.h"

#include "MRMesh/MRBestFit.h"
#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRBox.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshThickness.h"
#include "MRMesh/MRRegionBoundary.h"

namespace Geometry
{
namespace OcclusalDirectionDetector
{

const struct
{
    bool insideAndOutside = false;
    float maxRadius = 0;
    float maxAngleInSphere = MR::PI2_F;
} inSphereParams;

MR::VertBitSet selectByThickness( const MR::VertScalars& perVertDist, const MR::Mesh& m, float thicknessLimit )
{
    auto allVerts = m.topology.getValidVerts();
    MR::VertBitSet lowThicknessVerts( allVerts.size() );
    for ( const auto& v : allVerts )
    {
        float val = perVertDist[v];
        if ( val < thicknessLimit )
        {
            lowThicknessVerts.set( v );
        }
    }

    MR::expand( m.topology, lowThicknessVerts );
    MR::shrink( m.topology, lowThicknessVerts );

    auto largestComp = MR::MeshComponents::getLargestComponentVerts( m, &lowThicknessVerts );
    return largestComp;
}

MR::Plane3f calcPlane( const MR::VertBitSet& verts, const MR::Mesh& m, MR::Vector3f& center )
{
    if ( verts.count() == 0 )
    {
        return {};
    }
    MR::Vector3f n;
    MR::PointAccumulator accumulator;
    for ( const auto& v : verts )
    {
        const auto& point = m.points[v];
        accumulator.addPoint( point );
        center += point;
        n += m.normal( v );
    }
    if ( !accumulator.valid() )
    {
        Logs::info( "Failed to calc best fit plane" );
        return {};
    }
    center /= float( verts.count() );
    auto plane = accumulator.getBestPlanef();
    if ( MR::dot( plane.n, n ) < 0.f )
        plane = -plane;

    return plane;
}

MR::Plane3f calcPlane( const MR::VertBitSet& verts, const MR::Mesh& m )
{
    MR::Vector3f center;
    return calcPlane( verts, m, center );
}

std::optional<MR::VertScalars> calcThickness( const MR::Mesh& m )
{
    auto boxSize = m.computeBoundingBox().size();
    auto maxRadius = 0.5f * std::min( { boxSize.x, boxSize.y, boxSize.z } );
    auto res = MR::computeInSphereThicknessAtVertices(
        m,
        { .insideAndOutside = inSphereParams.insideAndOutside,
          .maxRadius = !inSphereParams.insideAndOutside ? maxRadius : std::min( { boxSize.x, boxSize.y, boxSize.z } ),
          .minAngleCos = std::cos( inSphereParams.maxAngleInSphere ) },
        {} );
    return res;
}

void detectFacial( const MR::Mesh& m, ThicknessOutput& o )
{
    MR::Vector3f summNorm;
    for ( const auto& v : o.verts )
    {
        auto& p = m.points[v];
        auto n = m.normal( v );
        MR::Vector3f b = p - o.center;
        if ( MR::dot( b, n ) > 0.f )
        {
            summNorm += n;
        }
    }
    auto facial = summNorm.normalized();
    auto occlusal = o.plane.n.normalized();
    float correctionVal = MR::dot( facial, occlusal );
    facial -= correctionVal * occlusal;

    o.facial = facial.normalized();
}

ThicknessOutput detectByThickness( const MR::VertScalars& thickness, const MR::Mesh& m, float thicknessLimit )
{
    auto verts = selectByThickness( thickness, m, thicknessLimit );
    if ( verts.count() )
    {
        MR::Vector3f center;
        auto plane = calcPlane( verts, m, center );
        ThicknessOutput o( thickness, verts, plane, {}, center, thicknessLimit );
        detectFacial( m, o );
        return o;
    }
    return ThicknessOutput();
}

ThicknessOutput detectByThickness( const MR::Mesh& m, float thicknessLimit )
{
    if ( auto th = calcThickness( m ) )
        return detectByThickness( *th, m, thicknessLimit );
    return ThicknessOutput();
}

MR::EdgePoint findNearestPoint(
    const std::vector<std::pair<MR::EdgePoint, MR::Vector3f>>& edgePoints, const MR::Vector3f& center,
    const MR::Vector3f& dir )
{
    MR::Line3f line( center, dir );
    float deadZoneAroundCenter = 1.f;
    float level = MR::dot( center, dir ) + deadZoneAroundCenter;

    MR::EdgePoint res;
    float minDistSq = FLT_MAX;
    for ( const auto& element : edgePoints )
    {
        auto& p = element.second;
        float current_level = MR::dot( dir, p );
        if ( current_level > level )
        {
            float distSq = line.distanceSq( p );
            if ( minDistSq > distSq )
            {
                minDistSq = distSq;
                res = element.first;
            }
        }
    }
    return res;
}

std::array<MR::MeshTriPoint, 3> findThreePoints( const MR::Mesh& mesh, const ThicknessOutput& thicknessOutput )
{
    auto vertSz = mesh.topology.vertSize();
    MR::VertBitSet positiveVerts( vertSz );
    MR::VertBitSet negativeVerts( vertSz );

    MR::BitSetParallelFor(
        thicknessOutput.verts,
        [&]( MR::VertId v )
        {
            const auto d = thicknessOutput.plane.distance( mesh.points[v] );
            if ( d > 0 )
                positiveVerts.set( v );
            else if ( d < 0 )
                negativeVerts.set( v );
        } );

    MR::UndirectedEdgeBitSet intersectionEdges( mesh.topology.undirectedEdgeSize() );
    MR::BitSetParallelForAll(
        intersectionEdges,
        [&]( MR::UndirectedEdgeId ue )
        {
            const MR::VertId o = mesh.topology.org( ue );
            if ( !o )
                return;
            const MR::VertId d = mesh.topology.dest( ue );
            if ( !d )
                return;
            if ( thicknessOutput.verts.test( o ) && thicknessOutput.verts.test( d ) )
            {
                if ( ( positiveVerts.test( o ) && negativeVerts.test( d ) ) ||
                     ( positiveVerts.test( d ) && negativeVerts.test( o ) ) )
                    intersectionEdges.set( ue );
            }
        } );

    std::vector<std::pair<MR::EdgePoint, MR::Vector3f>> intersectionEdgePoints;
    for ( const auto& ue : intersectionEdges )
    {
        const MR::VertId o = mesh.topology.org( ue );
        if ( !o )
            continue;
        const MR::VertId d = mesh.topology.dest( ue );
        if ( !d )
            continue;

        auto orgPoint = mesh.points[o];
        auto destPoint = mesh.points[d];

        auto o_dist = thicknessOutput.plane.distance( orgPoint );
        auto d_dist = thicknessOutput.plane.distance( destPoint );

        o_dist = std::fabs( o_dist );
        d_dist = std::fabs( d_dist );

        float dist = o_dist + d_dist;
        if ( dist > std::numeric_limits<float>::epsilon() )
        {
            float a = o_dist / dist;
            intersectionEdgePoints.push_back( { { ue, a }, a * orgPoint + ( 1.f - a ) * destPoint } );
        }
    }
    auto side = MR::cross( thicknessOutput.facial, thicknessOutput.plane.n );
    auto a = findNearestPoint( intersectionEdgePoints, thicknessOutput.center, thicknessOutput.facial );
    auto b = findNearestPoint( intersectionEdgePoints, thicknessOutput.center, -thicknessOutput.facial + 2.f * side );
    auto c = findNearestPoint( intersectionEdgePoints, thicknessOutput.center, -thicknessOutput.facial - 2.f * side );
    return { b, a, c };
}

std::array<MR::MeshTriPoint, 3> detectThreePointsByThickness( const MR::Mesh& m, float thicknessLimit )
{
    auto o = detectByThickness( m, thicknessLimit );
    return findThreePoints( m, o );
}
} // namespace OcclusalDirectionDetector
} // namespace Geometry
