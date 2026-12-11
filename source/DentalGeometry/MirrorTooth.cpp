#include "MirrorTooth.h"

#include "Geometry/MeshFixingUtils.h"

MR::Vector3f mirrorPoint( const MR::Vector3f& point, const MR::Plane3f& plane )
{
    return 2.0f * plane.project( point ) - point;
}

void mirrorTooth(
    const std::shared_ptr<DataModel::Tooth> from, std::shared_ptr<DataModel::Tooth> to, const MR::Plane3f& plane,
    const MR::AffineXf3f* fromXf )
{
    auto newMesh = std::make_shared<MR::Mesh>( *from->meshPtr() );
    if ( fromXf )
    {
        newMesh->transform( *fromXf );
    }
    for ( auto v : newMesh->topology.getValidVerts() )
    {
        auto& p = newMesh->points[v];
        p = mirrorPoint( p, plane );
    }

    auto isMeshInverted = MeshFixingUtils::isClosedMeshInverted( *newMesh );
    if ( isMeshInverted ) // check error, looks like object not closed
    {
        if ( isMeshInverted.value() ) // check that closed object has flipped normals
        {
            newMesh->topology.flipOrientation();
        }
    }
    else
    {
        // flip normals in case of we have no correct information about non closed object.
        newMesh->topology.flipOrientation();
    }
    MR::AffineXf3f xf;
    if ( fromXf )
    {
        xf = *fromXf;
    }

    // mirror center and basis
    to->setMesh( newMesh );
    to->setOrigin( mirrorPoint( xf( from->getOrigin() ), plane ) );
    to->setOcclusalDirection( mirrorPoint( xf.linearOnly( from->getOcclusalDirection() ), plane ) );
    to->setBuccalDirection( mirrorPoint( xf.linearOnly( from->getBuccalDirection() ), plane ) );
    if ( const auto& maybeCrownFaces = from->getCrownFaces() )
        to->setCrownFaces( *maybeCrownFaces );
    to->setXf( {} );

    to->setDirtyFlags( MR::DIRTY_ALL );
}

void mirrorTooth(
    const std::shared_ptr<DataModel::Tooth> from, std::shared_ptr<DataModel::Tooth> to, const MR::AffineXf3f* fromXf )
{
    auto pair = DataModel::getActiveJawPair();
    MR::Plane3f OFPlane;

    if ( pair && pair->getGlobalOcclusalDirection() && pair->getGlobalFacialDirection() )
        OFPlane = MR::Plane3f(
            MR::cross( pair->getGlobalOcclusalDirection().value(), pair->getGlobalFacialDirection().value() ), 0.0f );

    mirrorTooth( from, to, OFPlane, fromXf );
}
