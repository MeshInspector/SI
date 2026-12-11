#pragma once

#include "exports.h"

#include "DataModel/Tooth.h"

#include "Geometry/ObjectsNonSolidTransformation.h"

// in case of mesh now in a world coordinates (means have trivial worldXf)
// return original shared_ptr, else transform mesh and tooth anatomical basis to world basis and return it
DENTALGEOMETRY_API const std::shared_ptr<MR::Mesh>& getWorldBasisMeshTransform( DataModel::Tooth* tooth );

// in case of mesh now in a world coordinates (means have trivial xf)
// return original shared_ptr, else transform mesh and tooth anatomical basis to parent basis and return it
DENTALGEOMETRY_API const std::shared_ptr<MR::Mesh>& getParentBasisMeshTransform( DataModel::Tooth* tooth );

// Based on basisType return `mesh()`, `getParentBasisMeshTransform()` , or `getWorldBasisMeshTransform()`
DENTALGEOMETRY_API const std::shared_ptr<MR::Mesh>& getMeshInBasisTransform(
    DataModel::Tooth* tooth, Geometry::BasisType basisType );
