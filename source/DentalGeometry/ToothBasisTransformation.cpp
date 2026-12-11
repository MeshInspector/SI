#include "ToothBasisTransformation.h"

const std::shared_ptr<MR::Mesh>& getWorldBasisMeshTransform( DataModel::Tooth* tooth )
{
    if ( !Geometry::isTrivialTransformation( tooth->worldXf() ) )
    {
        tooth->updateAnatomicalBasis( tooth->worldXf() );
    }
    MR::ObjectMesh* objectMesh = tooth;
    return Geometry::getWorldBasisMeshTransform( objectMesh );
}

const std::shared_ptr<MR::Mesh>& getParentBasisMeshTransform( DataModel::Tooth* tooth )
{
    if ( !Geometry::isTrivialTransformation( tooth->xf() ) )
    {
        tooth->updateAnatomicalBasis( tooth->xf() );
    }
    MR::ObjectMesh* objectMesh = tooth;
    return Geometry::getParentBasisMeshTransform( objectMesh );
}

const std::shared_ptr<MR::Mesh>& getMeshInBasisTransform( DataModel::Tooth* tooth, Geometry::BasisType basisType )
{
    switch ( basisType )
    {
    case Geometry::BasisType::World:
        return getWorldBasisMeshTransform( tooth );
        break;
    case Geometry::BasisType::Parent:
        return getParentBasisMeshTransform( tooth );
        break;
    case Geometry::BasisType::Local:
        return tooth->varMesh();
        break;
    default:
        return tooth->varMesh();
        break;
    }
}
