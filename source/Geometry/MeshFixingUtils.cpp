#include "MeshFixingUtils.h"

#include "MeshGeometryUtils.h"

#include "Utils/Logs.h"

#include "MRMesh/MRBox.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshDecimate.h"
#include "MRMesh/MRMeshFillHole.h"
#include "MRMesh/MRMeshFixer.h"
#include "MRMesh/MRMeshSubdivide.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRTunnelDetector.h"

namespace MeshFixingUtils
{

MR::FaceBitSet findSelfIntersections( const MR::MeshPart& mp )
{
    auto maybeSelfis = MR::findSelfCollidingTrianglesBS( mp );
    if ( !maybeSelfis )
    {
        Logs::error( "Some error while searching for self-intersections: {}", maybeSelfis.error() );
        return {};
    }

    return *maybeSelfis;
}

MR::FaceBitSet selfInterSectionsRemoveAndFill( MR::Mesh& mesh, const MR::FaceBitSet& faces, const int hops )
{
    MR::FaceBitSet result;
    MR::FaceBitSet collidingFaces = faces;
    MR::expand( mesh.topology, collidingFaces, hops );
    const auto boundaries = MR::findLeftBoundary( mesh.topology, collidingFaces );
    mesh.deleteFaces( collidingFaces );
    const auto holeRepEdges = mesh.topology.findHoleRepresentiveEdges();
    for ( const auto& bdComponent : boundaries )
    {
        for ( const MR::EdgeId e : holeRepEdges )
        {
            if ( std::find( bdComponent.begin(), bdComponent.end(), e ) != bdComponent.end() )
            {
                MR::FaceBitSet facesCreated;
                const MR::FillHoleParams params{ .outNewFaces = &facesCreated };
                MR::fillHole( mesh, bdComponent.front(), params );
                result |= facesCreated;
            }
        }
    }
    return result;
}

size_t healFaces( MR::Mesh& mesh, MR::FaceBitSet& faces, const int hops, const int steps )
{
    MR::MeshPart mp( mesh, &faces );
    MR::FaceBitSet collisions = MeshFixingUtils::findSelfIntersections( mp );
    if ( collisions.count() == 0 )
    {
        return 0;
    }

    size_t n1 = 0;
    for ( int step = 0; step < steps; ++step )
    {
        const MR::FaceBitSet filled = selfInterSectionsRemoveAndFill( mesh, collisions, hops );
        faces -= collisions;
        faces |= filled;
        mp = MR::MeshPart( mesh, &faces );
        collisions = MeshFixingUtils::findSelfIntersections( mp );
        n1 = collisions.count();
        if ( n1 == 0 )
        {
            return 0;
        }
    }
    return n1;
}

size_t removeComponentsExceptLargest( MR::Mesh& mesh )
{
    const MR::FaceBitSet largest = MR::MeshComponents::getLargestComponent( mesh );
    MR::FaceBitSet smallComponents = mesh.topology.getValidFaces() - largest;
    mesh.deleteFaces( smallComponents );
    return smallComponents.count();
}

bool removeSmallComponentsByArea( MR::Mesh& mesh, const float minAvailableArea )
{
    MR::FaceBitSet region = mesh.topology.getValidFaces();
    bool removed = removeSmallComponentsByArea( mesh, region, minAvailableArea );
    if ( !removed )
        return false;

    MR::Mesh res;
    res.addMeshPart( { mesh, &region } );
    mesh = std::move( res );

    return true;
}

bool removeSmallComponentsByArea( const MR::Mesh& mesh, MR::FaceBitSet& region, const float minAvailableArea )
{
    if ( region.none() )
        return false;

    std::vector<MR::FaceBitSet> components = MR::MeshComponents::getAllComponents( MR::MeshPart( mesh, &region ) );

    bool removed = false;
    for ( const MR::FaceBitSet& component : components )
    {
        if ( mesh.area( &component ) < minAvailableArea )
        {
            region -= component;
            removed = true;
        }
    }

    if ( region.none() )
    {
        Logs::warn( "Maybe unexpected empty region after removing all small components." );
    }

    return removed;
}

//  Fill pointed hole in the mesh using complex metrics and subdivide filled region down to precalculated average edge
//  length returns newarly created faces
std::shared_ptr<MR::FaceBitSet> fillHoleComplexWithAvgEdgeSize( MR::Mesh& m, MR::EdgeId e )
{
    float avgEdgeLength = GeometryUtils::getAverageEdgeLength( m );
    std::shared_ptr<MR::FaceBitSet> newFaces = std::make_shared<MR::FaceBitSet>();

    MR::FillHoleParams params;
    params.makeDegenerateBand = false;
    params.metric = MR::getComplexFillMetric( m, e );
    params.outNewFaces = newFaces.get();

    MR::fillHole( m, e, params );

    MR::SubdivideSettings subSettings;
    subSettings.maxEdgeLen = 2.f * avgEdgeLength;
    subSettings.maxEdgeSplits = 10000000;
    subSettings.region = newFaces.get();
    MR::subdivideMesh( m, subSettings );
    return newFaces;
}

std::vector<MR::FaceBitSet> fillAllHolesComplexWithAvgEdgeSize( MR::Mesh& m, bool exceptLargest )
{
    int idx = 0;
    std::vector<MR::EdgeLoop> cycles = MR::findLeftBoundary( m.topology );
    if ( exceptLargest )
    {
        std::sort( cycles.begin(), cycles.end(), []( const auto& a, const auto& b ) { return a.size() > b.size(); } );
        idx = 1;
    }

    std::vector<MR::FaceBitSet> res;
    for ( size_t i = idx; i < cycles.size(); i++ )
    {
        MR::EdgeId e = cycles[i].front();
        MR::EdgeId esym = e.sym();
        res.push_back( *fillHoleComplexWithAvgEdgeSize( m, esym ) );
    }
    return res;
}

bool decimate(
    MR::Mesh& mesh, int targetTrianglesNumber, float maxTriangleAspectRatio, MR::FaceBitSet* region,
    const MR::ProgressCallback& progressCallback )
{
    int validFacesNumber = mesh.topology.numValidFaces();
    if ( validFacesNumber > targetTrianglesNumber )
    {
        MR::DecimateSettings settings;
        settings.maxDeletedFaces = validFacesNumber - targetTrianglesNumber;
        settings.maxTriangleAspectRatio = maxTriangleAspectRatio;
        settings.progressCallback = progressCallback;
        if ( region )
            settings.region = region;
        auto res = MR::decimateMesh( mesh, settings );
        return res.facesDeleted > 0 || res.vertsDeleted > 0 || res.errorIntroduced > 0.f;
    }
    return false;
}
MR::Expected<bool> isClosedMeshInverted( MR::Mesh& mesh )
{
    if ( mesh.topology.numValidFaces() == 0 || mesh.points.empty() )
    {
        return MR::unexpected( "Mesh is empty" );
    }

    auto holes = mesh.topology.findHoleRepresentiveEdges();
    if ( holes.size() != 0 )
    {
        return MR::unexpected( "Mesh is not closed" );
    }

    // Heuristic. For closed non inverted mesh  volume must be greater than 0.
    const auto volume = mesh.volume();
    return volume < 0.0; // true if mesh inverted.
}
//  Removes all tunnels not greater then maxTunnelLength and expanded by expandTunnelAreaHops
//  Then fill all holes in the mesh using complex metrics and subdivide filled region down to precalculated average edge
//  length

std::vector<MR::FaceBitSet> fixTunnels(
    MR::Mesh& m, float maxTunnelLength, size_t expandTunnelAreaHops, bool exceptLargest )
{
    MR::DetectTunnelSettings detectSettings;
    detectSettings.maxTunnelLength = maxTunnelLength;
    auto res = MR::detectTunnelFaces( m, detectSettings );
    if ( !res )
    {
        Logs::error( "Tunnels were not looked for: {}", res.error() );
        return {};
    }
    MR::FaceBitSet faces = std::move( *res );
    MR::expand( m.topology, faces, (int)expandTunnelAreaHops );
    m.topology.deleteFaces( faces );
    return fillAllHolesComplexWithAvgEdgeSize( m, exceptLargest );
}

void checkTheHoleAndFillIfNotLarge( MR::Mesh& m )
{
    std::vector<MR::EdgeLoop> cycles = MR::findLeftBoundary( m.topology );
    if ( cycles.size() == 1 )
    {
        auto half_diagonal = m.computeBoundingBox().diagonal() / 2.f;
        auto boundaryFaces = m.topology.findBdFaces();
        auto boundary_diagonal = m.computeBoundingBox( &boundaryFaces ).diagonal();
        if ( boundary_diagonal < half_diagonal )
        {
            auto& he = cycles.front().front();
            MR::EdgeId esym = he.sym();
            fillHoleComplexWithAvgEdgeSize( m, esym );
        }
    }
    else if ( cycles.size() > 1 )
    {
        Logs::error( "Hole filling failed during initial scan cleanup" );
    }
}

void initialClean(
    MR::Mesh& gumMesh, size_t iterations, const float maxTunnelLength, const size_t expandTunnelAreaHops,
    size_t fixTunnelsIterations )
{
    MR::duplicateMultiHoleVertices( gumMesh );
    removeComponentsExceptLargest( gumMesh );

    for ( int i = 0; i < fixTunnelsIterations; i++ )
        fixTunnels( gumMesh, maxTunnelLength, expandTunnelAreaHops, true );
    gumMesh.pack();

    while ( iterations > 0 )
    {
        auto selfCollidingFaces = MR::findSelfCollidingTrianglesBS( gumMesh );
        if ( !selfCollidingFaces )
        {
            Logs::error( "Self-intersections of the scan were not looked for: {}", selfCollidingFaces.error() );
            break;
        }
        MR::FaceBitSet faces = std::move( *selfCollidingFaces );
        const bool selfCollisionsFound = faces.any();
        const int faceCountBefore = gumMesh.topology.numValidFaces();
        MR::expand( gumMesh.topology, faces );
        gumMesh.topology.deleteFaces( faces );
        iterations--;
        fillAllHolesComplexWithAvgEdgeSize( gumMesh, true );
        std::vector<MR::EdgeLoop> cycles = MR::findLeftBoundary( gumMesh.topology );
        if ( cycles.size() == 1 )
        {
            checkTheHoleAndFillIfNotLarge( gumMesh );
        }
        else if ( cycles.size() > 1 )
        {
            Logs::error( "Hole filling failed during initial scan cleanup" );
        }
        gumMesh.pack();
        // a pass that found nothing and filled nothing leaves the next one the very same scan
        if ( !selfCollisionsFound && gumMesh.topology.numValidFaces() == faceCountBefore )
            break;
    }
    removeComponentsExceptLargest( gumMesh );
    gumMesh.pack();
}

} // namespace MeshFixingUtils
