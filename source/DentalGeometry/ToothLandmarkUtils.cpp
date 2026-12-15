#include "ToothLandmarkUtils.h"

#include "Geometry/GeometryDumper.h"
#include "Geometry/MeshGeometryUtils.h"
#include "Geometry/PolylineUtils.h"

#include "MRMesh/MRDirMax.h"
#include "MRMesh/MRExtractIsolines.h"
#include "MRMesh/MRPolyline.h"

namespace ToothLandmarkUtils
{

std::pair<MR::Vector3f, MR::Vector3f> calculateMipAndDipLandmarks(
    const std::shared_ptr<DataModel::Tooth> tooth, const std::shared_ptr<DataModel::Crown> crown /*= nullptr*/ )
{
    if ( !tooth || !tooth->meshPtr() )
        return {};

    // EK: we need to think from where obtain directions, if no teeth exist
    const MR::Vector3f& buccal = tooth->getBuccalDirection();
    const MR::Vector3f& mesial = tooth->getMesialDirection();

    const MR::Mesh& toothMesh = *tooth->meshPtr();

    MR::Mesh crownMesh;
    if ( tooth->getCrownFaces() && tooth->getCrownFaces()->any() )
    {
        // EK: we cannot always rely on tooth->getCrownFaces(), sometimes it has to be validated
        const MR::FaceBitSet crownFaces = *tooth->getCrownFaces() & toothMesh.topology.getValidFaces();
        crownMesh.addMeshPart( { toothMesh, &crownFaces } );
    }
    else if ( crown && crown->meshPtr() )
    {
        crownMesh = *crown->meshPtr();
    }
    else
    {
        return {}; // weird
    }

    if ( GeometryUtils::isEmpty( crownMesh ) )
        return {}; // weird

    // EK: sometimes there are holes in the crown bitsets, so bbox is more reliable to calculate the center here
    const MR::Vector3f crownCenter = crownMesh.findCenterFromBBox();
    const MR::Plane3f sectionPlane = MR::Plane3f::fromDirAndPt( buccal, crownCenter );

    const MR::PlaneSections sections = MR::extractPlaneSections( crownMesh, sectionPlane );
    if ( sections.empty() )
        return {}; // weird

    MR::Polyline3 poly;
    for ( const MR::SurfacePath& section : sections )
        poly.addFromSurfacePath( crownMesh, section );
    if ( PolylineUtils::isEmpty( poly ) )
        return {}; // weird

    const MR::VertId mesialVert = MR::findDirMax( mesial, poly );
    const MR::VertId distalVert = MR::findDirMax( -mesial, poly );
    if ( !mesialVert.valid() || !distalVert.valid() )
        return {}; // weird

    // in tooth-local coordinates
    MR::Vector3f mip = toothMesh.projectPoint( poly.points[mesialVert] ).proj.point;
    MR::Vector3f dip = toothMesh.projectPoint( poly.points[distalVert] ).proj.point;

    return { std::move( mip ), std::move( dip ) };
}

MR::Vector3f calculateCmpLandmark( const MR::Vector3f& mip, const MR::Vector3f& dip )
{
    return 0.5f * ( mip + dip );
}

MR::Vector3f calculateMbcLandmark(
    const std::shared_ptr<DataModel::Tooth> tooth, const std::shared_ptr<DataModel::Crown> crown /*= nullptr*/ )
{
    if ( !tooth || !tooth->meshPtr() )
        return {};

    // EK: we need to think from where obtain directions, if no teeth exist
    const MR::Vector3f& buccal = tooth->getBuccalDirection();
    const MR::Vector3f& mesial = tooth->getMesialDirection();
    const MR::Vector3f& occlusal = tooth->getOcclusalDirection();
    const MR::Mesh& toothMesh = *tooth->meshPtr();

    MR::Mesh crownMesh;
    if ( tooth->getCrownFaces() && tooth->getCrownFaces()->any() )
    {
        crownMesh.addMeshPart( { toothMesh, &*tooth->getCrownFaces() } );
    }
    else if ( crown && crown->meshPtr() )
    {
        crownMesh = *crown->meshPtr();
    }
    else
    {
        return {}; // weird
    }

    if ( GeometryUtils::isEmpty( crownMesh ) )
        return {}; // weird

    const MR::Vector3f crownCenter = crownMesh.findCenterFromPoints();
    const MR::Plane3f mesialPlane = MR::Plane3f::fromDirAndPt( mesial, crownCenter );
    const MR::Plane3f buccalPlane = MR::Plane3f::fromDirAndPt( buccal, crownCenter );

    const MR::FaceBitSet facesToSearch = GeometryUtils::getFacesAbovePlane( crownMesh, mesialPlane ) |
        GeometryUtils::getFacesAbovePlane( crownMesh, buccalPlane );
    if ( facesToSearch.none() )
        return {}; // weird

    const MR::MeshPart meshToSearch( crownMesh, &facesToSearch );

    const MR::Vector3f topCrownPoint = GeometryUtils::getTopPoint( occlusal, meshToSearch );

    // in tooth-local coordinates
    MR::Vector3f mbc = toothMesh.projectPoint( topCrownPoint ).proj.point;

    return mbc;
}

} // namespace ToothLandmarkUtils
