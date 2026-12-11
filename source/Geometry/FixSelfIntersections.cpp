#include "FixSelfIntersections.h"

#include "Utils/GeneralMacros.h"
#include "Utils/Logs.h"

#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRFaceFace.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRMeshRelax.h"
#include "MRMesh/MRRegionBoundary.h"

namespace FixSelfIntersections
{

bool relaxSelfIntersections(
    MR::Mesh& mesh, const RelaxSelfIntersectionsParams& params, const MR::VertBitSet* regionVerts /*= nullptr*/ )
{
    MR::FaceBitSet regionFaces;
    MR::VertBitSet preservedVerts;
    if ( regionVerts )
    {
        regionFaces = MR::getIncidentFaces( mesh.topology, *regionVerts );
        MR::expand( mesh.topology, regionFaces, 2 );

        preservedVerts = mesh.topology.getValidVerts() - *regionVerts;
    }

    MR::MeshPart meshPart{ mesh, regionFaces.any() ? &regionFaces : nullptr }; // maybe the entire mesh
    auto maybeSelfis = MR::findSelfCollidingTrianglesBS( meshPart );
    if ( !maybeSelfis )
    {
        Logs::error( "Error while looking for self-colliding triangles." );
        return false;
    }

    MR::FaceBitSet selfis = std::move( *maybeSelfis );
    if ( selfis.none() )
        return true;
    const size_t initialSelfisCount = selfis.count();
    size_t fewestSelfisCount = initialSelfisCount;

    const MR::VertBitSet entireMeshBoundaryVerts = mesh.topology.findBdVerts();

    for ( size_t expandCount = params.expandMinCount; ( expandCount <= params.expandMaxCount && selfis.any() );
          ++expandCount )
    {
        MR::VertBitSet vertsToRelax = MR::getIncidentVerts( mesh.topology, selfis );
        MR::expand( mesh.topology, vertsToRelax, static_cast<int>( expandCount ) );

        vertsToRelax -= entireMeshBoundaryVerts;
        if ( preservedVerts.any() )
            vertsToRelax -= preservedVerts; // we don't want to relax vertices that are not in the initial region

        if ( vertsToRelax.none() )
            continue;

        int passesWithoutProgress = 0;
        for ( size_t i = 0; i < params.relaxMaxTimes; ++i )
        {
            MR::MeshRelaxParams relaxParams;
            relaxParams.iterations = static_cast<int>( params.relaxMaxCount );
            relaxParams.region = &vertsToRelax;
            relaxParams.hardSmoothTetrahedrons = params.hardSmoothTetrahedrons;
            relaxParams.updateCaches = true;

            if ( params.keepVolume )
                MR::relaxKeepVolume( mesh, relaxParams );
            else
                MR::relax( mesh, relaxParams );

            meshPart = MR::MeshPart{ mesh, regionFaces.any() ? &regionFaces : nullptr }; // update
            maybeSelfis = MR::findSelfCollidingTrianglesBS( meshPart );
            if ( !maybeSelfis )
            {
                Logs::error( "Error while looking for self-colliding triangles: {}", maybeSelfis.error() );
                return false;
            }

            selfis = std::move( *maybeSelfis );
            if ( selfis.none() )
                return true;
            if ( selfis.count() < fewestSelfisCount )
            {
                fewestSelfisCount = selfis.count();
                passesWithoutProgress = 0;
            }
            // two passes that beat no earlier count make a wider area the likelier help; the last ring gets them all
            else if ( ++passesWithoutProgress >= 2 && expandCount < params.expandMaxCount )
                break;
        }
    }

    // faces with no vertex the relax may move are not its to fix, however they cross
    if ( regionVerts )
        selfis &= MR::getIncidentFaces( mesh.topology, *regionVerts - entireMeshBoundaryVerts );
    if ( selfis.none() )
        return true;
    Logs::warn( "Self-intersecting faces left after the relax: {} of {}", selfis.count(), initialSelfisCount );
    return false;
}

bool relaxSpikes( MR::Mesh* mesh, const RelaxSpikesParams& params, MR::VertBitSet* region /*= nullptr*/ )
{
    auto vertsWithSpikes = mesh->findSpikeVertices( params.minSumAngle, region );
    if ( !vertsWithSpikes )
    {
        Logs::warn( "Unable to detect findSpikeVertices reason:{}", vertsWithSpikes.error() );
        return false;
    }

    if ( vertsWithSpikes.value().none() )
        return true;

    auto boundaryVerts = mesh->topology.findBdVerts();

    for ( auto expandCount = params.expandMinCount;
          ( expandCount < params.expandMaxCount && vertsWithSpikes.value().count() != 0 ); ++expandCount )
    {
        auto vbs = vertsWithSpikes.value();
        MR::expand( mesh->topology, vbs, static_cast<int>( expandCount ) );
        vbs -= boundaryVerts;
        if ( region )
            vbs &= *region;
        if ( vbs.none() )
            continue;
        for ( auto i = 0; i < params.relaxMaxTimes && vertsWithSpikes.value().any(); ++i )
        {
            MR::MeshRelaxParams relaxParams;
            relaxParams.iterations = int( params.relaxMaxCount );
            relaxParams.region = &vbs;
            relaxParams.hardSmoothTetrahedrons = params.hardSmoothTetrahedrons;

            if ( params.keepVolume )
                MR::relaxKeepVolume( *mesh, relaxParams );
            else
                MR::relax( *mesh, relaxParams );

            vertsWithSpikes = mesh->findSpikeVertices( params.minSumAngle, region );
            if ( !vertsWithSpikes )
            {
                Logs::warn( "Unable to detect findSpikeVertices reason:{}", vertsWithSpikes.error() );
                return false;
            }
        }
    }
    return vertsWithSpikes.value().none();
}

namespace
{

MR::UndirectedEdgeBitSet findCreaseEdgesInRegion(
    const MR::Mesh& mesh, const float angleFromPlanar, const MR::VertBitSet* region )
{
    MR::UndirectedEdgeBitSet creaseEdges = mesh.findCreaseEdges( angleFromPlanar );
    if ( !region )
        return creaseEdges;
    MR::UndirectedEdgeBitSet regionCreaseEdges( creaseEdges.size() );
    for ( const MR::UndirectedEdgeId ue : creaseEdges )
        if ( region->test( mesh.topology.org( ue ) ) || region->test( mesh.topology.dest( ue ) ) )
            regionCreaseEdges.set( ue );
    return regionCreaseEdges;
}

} // namespace

bool relaxCreases( MR::Mesh* mesh, const RelaxCreasesParams& params, MR::VertBitSet* region /*= nullptr*/ )
{
    auto creaseEdges = findCreaseEdgesInRegion( *mesh, params.angleFromPlanar, region );
    if ( creaseEdges.none() )
        return true;

    auto boundaryVerts = mesh->topology.findBdVerts();

    for ( auto expandCount = params.expandMinCount; ( expandCount < params.expandMaxCount && creaseEdges.count() != 0 );
          ++expandCount )
    {
        MR::VertBitSet vbs( mesh->topology.vertSize() );
        for ( auto e : creaseEdges )
        {
            vbs.set( mesh->topology.org( e ) );
            vbs.set( mesh->topology.dest( e ) );
        }

        MR::expand( mesh->topology, vbs, static_cast<int>( expandCount ) );
        vbs -= boundaryVerts;
        if ( region )
            vbs &= *region;
        if ( vbs.none() )
            continue;
        for ( auto i = 0; i < params.relaxMaxTimes && creaseEdges.any(); ++i )
        {
            MR::MeshRelaxParams relaxParams;
            relaxParams.iterations = int( params.relaxMaxCount );
            relaxParams.region = &vbs;
            relaxParams.hardSmoothTetrahedrons = params.hardSmoothTetrahedrons;

            if ( params.keepVolume )
                MR::relaxKeepVolume( *mesh, relaxParams );
            else
                MR::relax( *mesh, relaxParams );

            creaseEdges = findCreaseEdgesInRegion( *mesh, params.angleFromPlanar, region );
        }
    }
    return creaseEdges.none();
}

}; // namespace FixSelfIntersections
