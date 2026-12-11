#include "GeometryDataUpdater.h"

#include "Utils/Logs.h"

#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRRegionBoundary.h"

namespace GeometryDataUpdater
{

void detectDeleted( GeometryUpdaterData& data )
{
    const MR::FaceBitSet& oldValidFaces = data.oldMesh.topology.getValidFaces();
    const MR::FaceBitSet& newValidFaces = data.newMesh.topology.getValidFaces();
    data.deletedFacesOnOldMesh = std::make_shared<MR::FaceBitSet>( oldValidFaces - newValidFaces );
}

void detectCreated( GeometryUpdaterData& data )
{
    const MR::FaceBitSet& oldValidFaces = data.oldMesh.topology.getValidFaces();
    const MR::FaceBitSet& newValidFaces = data.newMesh.topology.getValidFaces();
    data.createdFacesOnNewMesh = std::make_shared<MR::FaceBitSet>( newValidFaces - oldValidFaces );
}

void checkDeletedCreated( GeometryUpdaterData& data )
{
    if ( !data.deletedFacesOnOldMesh )
        detectDeleted( data );
    if ( !data.createdFacesOnNewMesh )
        detectCreated( data );
}

void updateCheckNormals( GeometryUpdaterData& data, MR::FaceBitSet& faces, float maxDist /*= 1.0*/ )
{
    float maxDistSq = maxDist * maxDist;
    MR::FaceBitSet newFaces( data.newMesh.topology.faceSize() );
    for ( const auto& f : faces )
    {
        MR::Vector3f p = data.oldMesh.triCenter( f );
        if ( auto projectionResult = MR::findProjection( p, data.newMesh ) )
        {
            MR::FaceId faceId = projectionResult.proj.face;
            if ( projectionResult.distSq < maxDistSq )
            {
                MR::Vector3f oldN = data.oldMesh.normal( f );
                MR::Vector3f newN = data.newMesh.normal( faceId );
                if ( dot( oldN, newN ) > 0 )
                    newFaces.set( faceId );
            }
        }
    }
    MR::expand( data.newMesh.topology, newFaces );
    MR::shrink( data.newMesh.topology, newFaces );
    faces = newFaces;
}

void update( GeometryUpdaterData& data, MR::FaceBitSet& faces )
{
    const MR::FaceBitSet& oldValidFaces = data.oldMesh.topology.getValidFaces();

    checkDeletedCreated( data );

    size_t count0 = faces.count();
    faces &= oldValidFaces;
    size_t count1 = faces.count();
    assert( count0 == count1 );
    if ( count0 != count1 )
        Logs::warn( "Not all faces to update was valid before mesh modification (count0 != count1). " );
    bool nothingCreated = false;
    bool nothingDeleted = false;
    if ( !data.createdFacesOnNewMesh->count() )
    {
        Logs::debug( "Nothing created" );
        nothingCreated = true;
    }

    if ( !data.deletedFacesOnOldMesh->count() )
    {
        Logs::debug( "Nothing deleted" );
        nothingDeleted = true;
    }
    if ( nothingCreated && nothingDeleted )
    {
        Logs::warn( "FaceBitSet update was called without topology change. Nothing to update." );
        return;
    }
    MR::VertBitSet newVerts = MR::getIncidentVerts( data.newMesh.topology, *data.createdFacesOnNewMesh );
    MR::VertBitSet newVertsToSelect( newVerts.size() );
    for ( const auto& newVert : newVerts )
    {
        auto p = data.newMesh.points[newVert];
        if ( auto projectionResult = MR::findProjection( p, data.oldMesh ) )
        {
            MR::FaceId faceId = projectionResult.proj.face;
            if ( faces.test( faceId ) )
                newVertsToSelect.set( newVert );
        }
    }
    faces -= *data.deletedFacesOnOldMesh;
    auto newFacesToSelect = MR::getIncidentFaces( data.newMesh.topology, newVertsToSelect );
    MR::expand( data.newMesh.topology, newFacesToSelect );
    newFacesToSelect |= faces;
    MR::shrink( data.newMesh.topology, newFacesToSelect );
    newFacesToSelect |= faces;
    faces = newFacesToSelect;
}

void update( GeometryUpdaterData& data, std::vector<MR::MeshTriPoint>& contour )
{
    MR::FaceBitSet newValidFaces = data.newMesh.topology.getValidFaces();

    checkDeletedCreated( data );
    bool nothingCreated = false;
    bool nothingDeleted = false;
    if ( !data.createdFacesOnNewMesh->count() )
    {
        Logs::debug( "Nothing created" );
        nothingCreated = true;
    }

    if ( !data.deletedFacesOnOldMesh->count() )
    {
        Logs::debug( "Nothing deleted" );
        nothingDeleted = true;
    }
    if ( nothingCreated && nothingDeleted )
    {
        Logs::warn( "MeshTriPoint update was called without topology change. Nothing to update." );
        return;
    }
    newValidFaces -= *data.createdFacesOnNewMesh;
    for ( auto& mtp : contour )
    {
        auto face = data.oldMesh.topology.left( mtp.e );
        if ( !newValidFaces.test( face ) )
        {
            auto p = data.oldMesh.triPoint( mtp );
            if ( auto projectionResult = MR::findProjection( p, data.newMesh ) )
            {
                mtp = projectionResult.mtp( data.newMesh.topology );
            }
        }
    }
}

void update( GeometryUpdaterData& data, std::vector<MR::Vector3f>& points )
{
    for ( auto& p : points )
    {
        if ( auto projectionResult = MR::findProjection( p, data.newMesh ) )
        {
            p = projectionResult.proj.point;
        }
    }
}

template <typename BitSetT>
std::optional<BitSetT> bitSetSerializeValidation(
    const BitSetT& oldBs, const BitSetT& valid, const std::string& errorMsg )
{
    auto newBs = oldBs & valid;

    if ( oldBs != newBs )
    {
        Logs::error( "SerializeValidation bitSet validation failed '{}'", errorMsg );
        return newBs;
    }
    return std::nullopt;
};

std::optional<MemberFixFaceBitSet> faceBitSetSerializeValidation(
    const MR::FaceBitSet& fbs, const MR::MeshTopology& topology, const std::string& errorMsg )
{
    auto valdBitset = bitSetSerializeValidation( fbs, topology.getValidFaces(), errorMsg );
    if ( valdBitset )
        return MemberFixFaceBitSet( fbs, std::move( *valdBitset ) );
    else
        return std::nullopt;
}

std::optional<MemberFixVertBitSet> vertBitSetSerializeValidation(
    const MR::VertBitSet& vbs, const MR::MeshTopology& topology, const std::string& errorMsg )
{
    auto valdBitset = bitSetSerializeValidation( vbs, topology.getValidVerts(), errorMsg );
    if ( valdBitset )
        return MemberFixVertBitSet( vbs, std::move( *valdBitset ) );
    else
        return std::nullopt;
}

void applyValidationFixes( GeometryDataUpdater::ValidationResult&& validations )
{
    for ( auto& validation : validations )
    {
        std::visit(
            [&]( auto& v )
            {
                Logs::warn( "DataModel Validation update some data during load for object" );
                using FieldT = std::remove_reference_t<decltype( v.newValue )>;
                // We collect data in const method for be able to check on serialization. So we must use const_cast here
                // for not duplicate code for data collection.
                auto& dst = const_cast<FieldT&>( v.member );
                dst = v.newValue;
            },
            validation );
    }
}

} // namespace GeometryDataUpdater
