#include "DentalUtils.h"

#include "FillerGeneration.h"

#include "Geometry/MeshGeometryUtils.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshNormals.h"
#include "MRMesh/MRRegionBoundary.h"

#include <algorithm>

namespace DentalUtils
{

struct MeshRegionWithCorrelatedNormalsParams
{
    int expandHops = 1;
    int expandShrinkHops = 3;
    MLHELPERS_REFLECTED((expandHops)(expandShrinkHops))
};

MR::FaceBitSet getMeshRegionWithCorrelatedNormals(
    const MR::Mesh& mesh, const MR::Vector3f& direction, float cosAngleLimit )
{
    MeshRegionWithCorrelatedNormalsParams params = MLHelpers::getConfig<
        MeshRegionWithCorrelatedNormalsParams, "technical.GeometryAlgorithms.MeshRegionWithCorrelatedNormalsParams">();

    auto faceNormals = MR::computePerFaceNormals( mesh );

    MR::FaceBitSet fbs;
    fbs.resize( mesh.topology.lastValidFace() + 1 );

    for ( auto f : mesh.topology.getValidFaces() )
    {
        const auto& normal = faceNormals[f];
        if ( MR::dot( normal, direction ) > cosAngleLimit )
        {
            fbs.set( f, true );
        }
    }

    MR::expand( mesh.topology, fbs, params.expandHops );
    GeometryUtils::expandShrink( mesh.topology, fbs, params.expandShrinkHops );
    return MR::MeshComponents::getLargestComponent( MR::MeshPart( mesh, &fbs ) );
}

MR::FaceBitSet getToothOcclusalRegion( const std::shared_ptr<DataModel::Tooth> tooth, float cosAngleLimit )
{
    if ( !tooth || !tooth->meshPtr() )
        return {};

    const MR::Vector3f& occlusal = tooth->getOcclusalDirection();
    const MR::Mesh& toothMesh = *tooth->meshPtr();
    return getMeshRegionWithCorrelatedNormals( toothMesh, occlusal, cosAngleLimit );
}

MR::FaceBitSet getToothOcclusalRegion(
    const DentalGeneration::ToothData& toothData, const MR::Vector3f& occlusal, float cosAngleLimit )
{
    if ( !toothData.mesh )
        return {};

    const MR::Mesh& toothMesh = *toothData.mesh;
    return getMeshRegionWithCorrelatedNormals( toothMesh, occlusal, cosAngleLimit );
}

MR::FaceBitSet getToothMesialRegion( const std::shared_ptr<DataModel::Tooth> tooth, float cosAngleLimit )
{
    if ( !tooth || !tooth->meshPtr() )
        return {};

    const MR::Vector3f& mesial = tooth->getMesialDirection();
    const MR::Mesh& toothMesh = *tooth->meshPtr();
    return getMeshRegionWithCorrelatedNormals( toothMesh, mesial, cosAngleLimit );
}

MR::FaceBitSet getToothDistalRegion( const std::shared_ptr<DataModel::Tooth> tooth, float cosAngleLimit )
{
    if ( !tooth || !tooth->meshPtr() )
        return {};

    const MR::Vector3f& distal = -tooth->getMesialDirection();
    const MR::Mesh& toothMesh = *tooth->meshPtr();
    return getMeshRegionWithCorrelatedNormals( toothMesh, distal, cosAngleLimit );
}

MR::FaceBitSet getToothBuccalRegion( const std::shared_ptr<DataModel::Tooth> tooth, float cosAngleLimit )
{
    if ( !tooth || !tooth->meshPtr() )
        return {};

    const MR::Vector3f& buccal = tooth->getBuccalDirection();
    const MR::Mesh& toothMesh = *tooth->meshPtr();
    return getMeshRegionWithCorrelatedNormals( toothMesh, buccal, cosAngleLimit );
}

} // namespace DentalUtils
