#include "Gingiva.h"

#include "Jaw.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectFactory.h"
#include "MRMesh/MRRegionBoundary.h"

namespace DataModel
{

void GingivaRegions::restoreBottomBoundary( const MR::MeshTopology& topology )
{
    bottomBoundary = MR::findRegionBoundaryUndirectedEdgesInsideMesh( topology, bottom );
}

void GingivaRegions::dropDeletedFaces( const MR::MeshTopology& topology )
{
    for ( MR::FaceBitSet* faces : { &crown, &interproximal, &wall, &bottom } )
        *faces &= topology.getValidFaces();
    restoreBottomBoundary( topology );
}

Gingiva::Gingiva()
{}

Gingiva::Gingiva( const Gingiva& other ) : DentalMeshObject( other )
{}

void Gingiva::setThreadSafeGingivaDeformer( GingivaMeshDeformerFunc deformer )
{
    threadSafeDeformer_ = deformer;
}

MR::Expected<GingivaResult> Gingiva::generatePerStageMesh( const int stage, const bool isRealTime ) const
{
    if ( !threadSafeDeformer_ )
        return MR::unexpected( "No thread-safe-deformer defined" );
    else
        return threadSafeDeformer_( getJawType(), stage, isRealTime );
}

const JawType Gingiva::getJawType() const
{
    if ( const auto jaw = dynamic_cast<const Jaw*>( parent() ) )
    {
        return jaw->getJawType();
    }
    return JawType::Unknown;
}

void Gingiva::setRegions( const GingivaRegions& regions )
{
    regions_ = regions;

    updateProtectedRegion_();
}

void Gingiva::setGeometry( MR::Mesh mesh, const GingivaRegions& regions )
{
    // off before swapping the mesh: the protected region is indexed by face id
    setMeshProtectedPropertyType( MeshProtectedPropertyType::None );
    setMesh( std::make_shared<MR::Mesh>( std::move( mesh ) ) );
    setCreases( regions.bottomBoundary );

    setMeshProtectedPropertyType( MeshProtectedPropertyType::Full );
    setRegions( regions );

    setDirtyFlags( MR::DIRTY_ALL );
}

void Gingiva::setPoints( MR::VertCoords points )
{
    assert( meshPtr() && meshPtr()->points.size() == points.size() );
    // varMesh refuses a fully protected mesh, and copies one another object shares
    setMeshProtectedPropertyType( MeshProtectedPropertyType::None );
    const std::shared_ptr<MR::Mesh>& mesh = varMesh();
    mesh->points = std::move( points );
    mesh->invalidateCaches();
    setMeshProtectedPropertyType( MeshProtectedPropertyType::Full );

    setDirtyFlags( MR::DIRTY_POSITION );
}

void Gingiva::updateProtectedRegion_()
{
    if ( getMeshProtectedPropertyType() != MeshProtectedPropertyType::Region )
        return;

    MR::FaceBitSet protectedRegion = regions_.bottom & meshPtr()->topology.getValidFaces(); // validation
    if ( getProtectedRegion() != protectedRegion )
    {
        DentalMeshObject::setProtectedRegion( protectedRegion );
        Logs::debug( "Update gingiva protected region." );
    }
}

} // namespace DataModel
