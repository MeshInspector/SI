#include "CollisionSimulator.h"

#include "MRMesh/MRBestFit.h"
#include "MRMesh/MRMatrix3.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRQuaternion.h"
#include "MRMesh/MRVector3.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Sim
{
const float cGravityConstant = 9.81f;

struct ForceAtPoint
{
    MR::Vector3f forceW;
    MR::Vector3f pointW;
    ForceAtPoint( std::pair<MR::Vector3f, MR::Vector3f> f )
    {
        forceW = f.first;
        pointW = f.second;
    }
};

struct MeshRigidBody
{
    // State
    MR::Vector3f posW{ 0, 0, 0 }; // center of mass in world coordinates
    MR::Vector3f velW{ 0, 0, 0 }; // center of mass linear velocity in world coordinates
    MR::Quaternionf rotW{}; // orientation body->world
    MR::Vector3f omegaW{ 0, 0, 0 }; // angular speed in world coordinates

    // Mass parameters (body space, around cm)
    float mass = 1.0f;
    float invMass = 1.0f;
    MR::Matrix3f Ibody{};
    MR::Matrix3f invIbody{};

    // "Air"
    float linearDamping = 2.f; // 1/sec
    float angularDamping = 4.f; // 1/sec

    // Vertical axis Z: gravity along -Z
    MR::Vector3f gravityW{ 0.0f, 0.0f, -cGravityConstant };

    // Mass properties equivalent to those of a thin shell (mass ~ area)
    // surfaceDensity: kg/m2 (may be 1.0)
    bool computeMassProps_Shell( MR::Mesh& mesh )
    {
        MR::PointAccumulator acc;
        MR::accumulateFaceCenters( acc, MR::MeshPart{ mesh, nullptr }, nullptr );

        MR::Vector3f centroid;
        MR::Matrix3f eigVecs;
        MR::Vector3f eigVals;
        if ( !acc.getCenteredCovarianceEigen( centroid, eigVecs, eigVals ) )
            return false;

        const float area = float( mesh.area() );
        float surfaceDensity = 1.f / area;
        mass = std::max( 1e-12f, surfaceDensity * area );
        invMass = 1.0f / mass;

        // Inertia from covariance (shell/discrete model on face centers):
        const float trS = eigVals.x + eigVals.y + eigVals.z;
        const float Ix = surfaceDensity * ( trS - eigVals.x );
        const float Iy = surfaceDensity * ( trS - eigVals.y );
        const float Iz = surfaceDensity * ( trS - eigVals.z );

        Ibody = MR::Matrix3f{ { Ix, 0.0f, 0.0f }, { 0.0f, Iy, 0.0f }, { 0.0f, 0.0f, Iz } };
        invIbody = Ibody.inverse();

        // Optionally: initial orientation along main axes
        rotW = MR::Quaternionf( eigVecs );
        rotW.normalize();
        gravityW = rotW( gravityW );

        // centroid is a mass center in body space, if mesh is not centered
        (void)centroid;

        return true;
    }

    // invI_world = R * invI_body * R^T
    MR::Matrix3f invInertiaWorld() const
    {
        const MR::Matrix3f R = MR::Matrix3f( rotW );
        return R * invIbody * R.transposed();
    }

    void step( float dt, const std::vector<ForceAtPoint>& forcesW )
    {
        if ( dt <= 0.0f )
            return;

        // 1) Sum of forces and momentums relative to a mass center
        MR::Vector3f F = mass * gravityW;
        MR::Vector3f tau{ 0, 0, 0 };

        for ( const auto& fp : forcesW )
        {
            F += fp.forceW;
            const MR::Vector3f r = fp.pointW - posW;
            tau += MR::cross( r, fp.forceW );
        }

        // 2) Linear part (semi-implicit Euler) + stable linear damper
        velW += ( F * invMass ) * dt;
        velW *= ( 1.0f / ( 1.0f + linearDamping * dt ) );
        posW += velW * dt;

        // 3) Angular part with a gyroscopic term
        // alpha = I^-1 ( tau - omega x (I omega) )
        {
            const MR::Matrix3f R = MR::Matrix3f( rotW );
            const MR::Matrix3f Iw = R * Ibody * R.transposed();
            const MR::Matrix3f invIw = invInertiaWorld();

            const MR::Vector3f Iw_omega = Iw * omegaW;
            const MR::Vector3f gyro = MR::cross( omegaW, Iw_omega );

            const MR::Vector3f alpha = invIw * ( tau - gyro );
            omegaW += alpha * dt;
            omegaW *= ( 1.0f / ( 1.0f + angularDamping * dt ) );
        }

        // 4) Orientation ( omega in WORLD): dq/dt = 0.5 * [0,omega] * q
        if ( omegaW.lengthSq() > 1e-12f )
        {
            const MR::Quaternionf wq( 0.0f, omegaW ); // (real, imag)
            const MR::Quaternionf dq = ( 0.5f * dt ) * ( wq * rotW );
            rotW = ( rotW + dq ).normalized();
        }
    }
};

} // namespace Sim

bool CollisionSimulator::init( MR::Mesh& mesh, MR::AffineXf3f initialTr )
{
    body = std::make_shared<Sim::MeshRigidBody>();
    mesh.transform( initialTr );

    MR::PointAccumulator acc;
    MR::accumulateFaceCenters( acc, mesh );
    MR::Vector3f centroid = acc.getBasicXf3f().b;
    trToCM_ = MR::AffineXf3f::translation( -centroid );
    mesh.transform( trToCM_ );

    body->computeMassProps_Shell( mesh );
    mainAxizOrientation_ = MR::AffineXf3f( body->rotW, body->posW );

    mesh.transform( trToCM_.inverse() );
    return true;
}

MR::AffineXf3f CollisionSimulator::run( const std::vector<std::pair<MR::Vector3f, MR::Vector3f>>& iForces )
{
    step_++;
    std::vector<Sim::ForceAtPoint> forces;
    for ( const auto& f : iForces )
    {
        forces.push_back(
            Sim::ForceAtPoint( { mainAxizOrientation_.A * f.first, trToCM_( mainAxizOrientation_.A * f.second ) } ) );
    }
    float dt = 1.0f / 60.f;
    body->step( dt, forces );

    return { mainAxizOrientation_.A.inverse() * body->rotW, mainAxizOrientation_.A.inverse() * body->posW };
};

std::pair<MR::Vector3f, MR::Vector3f> CollisionSimulator::getCurrentVelocity() const
{
    return { body->velW, body->omegaW };
}
