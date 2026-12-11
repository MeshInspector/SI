#pragma once

#include "Geometry/exports.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRMesh.h"

namespace Sim
{
struct MeshRigidBody;
} // namespace Sim

struct CollisionSimulator
{
    GEOMETRY_API bool init( MR::Mesh& mesh, MR::AffineXf3f upperToLowerTr = {} );
    GEOMETRY_API MR::AffineXf3f run( const std::vector<std::pair<MR::Vector3f, MR::Vector3f>>& forces );
    GEOMETRY_API std::pair<MR::Vector3f, MR::Vector3f> getCurrentVelocity() const;
    GEOMETRY_API int getStep() const { return step_; };
    GEOMETRY_API MR::AffineXf3f getToCM() const { return trToCM_; };
private:
    int step_ = 0;
    std::shared_ptr<Sim::MeshRigidBody> body;
    MR::AffineXf3f mainAxizOrientation_, trToCM_;
};
