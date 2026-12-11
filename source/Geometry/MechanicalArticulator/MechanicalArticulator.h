#pragma once

#include "Geometry/exports.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRDistanceMap.h"
#include "MRMesh/MRDistanceMapParams.h"
#include "MRMesh/MRMesh.h"

struct CollisionSimulator;

class MechanicalArticulator
{
public:
    struct Input
    {
        MR::Mesh upperJaw;
        MR::Mesh lowerJaw;
    };
    struct Stat
    {
        int numForces = 0;
        float totalForce = 0.f;
        float averageForce = 0.f;
        MR::FaceBitSet upperJawCollisions;
        MR::VertBitSet lowerJawCollisionsVerts;
    } stat;
    struct TimeStat
    {
        float time = 0.f;
        float calculationTime = 0.f;
        float simulationTime = 0.f;
    } timeStat;
    GEOMETRY_API MechanicalArticulator( Input&& );
    GEOMETRY_API MR::AffineXf3f run( bool useCollider, float forceCoeff );

    MR::AffineXf3f runCollider( float forceCoeff = 1.f );

    GEOMETRY_API std::pair<MR::Vector3f, MR::Vector3f> getCurrentVelocity() const;
    GEOMETRY_API int getStep() const;
    GEOMETRY_API MR::AffineXf3f getToCM() const { return toCM_; };
private:
    const Input input_;
    MR::AffineXf3f currentXf_, toCM_;
    std::shared_ptr<CollisionSimulator> collisionSimulator_;
    MR::Mesh upperJawTransformed_; // to lower

    MR::MeshToDistanceMapParams params_;
    MR::DistanceMap distanceMap_;
};
