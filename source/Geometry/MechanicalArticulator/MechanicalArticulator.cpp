#include "MechanicalArticulator.h"

#include "Geometry/GeometryDumper.h"
#include "Geometry/MechanicalArticulator/CollisionSimulator.h"

#include "Utils/Logs.h"

#include "MRMesh/MRMeshCollide.h"

// #pragma optimize( "", off )

MechanicalArticulator::MechanicalArticulator( Input&& input ) : input_( std::move( input ) )
{
    // Logs::info( "Num tries lowerJaw: {}", input_.lowerJaw.topology.getValidFaces().count() );
    // Logs::info( "Num tries upperJaw: {}", input_.upperJaw.topology.getValidFaces().count() );
    input_.lowerJaw.getAABBTree();
    collisionSimulator_ = std::make_shared<CollisionSimulator>();
    upperJawTransformed_ = input_.upperJaw;
    collisionSimulator_->init( upperJawTransformed_ ); // Mesh will be transformed to CM here inside simulator
    upperJawTransformed_.getAABBTree();
    toCM_ = collisionSimulator_->getToCM();

    // SP:: create distance map
    // input_.lowerJaw

    MR::MeshToDistanceMapParams params( MR::Vector3f::plusZ(), MR::Vector2i{ 300, 300 }, upperJawTransformed_ );
    params.allowNegativeValues = true;
    params_ = params;
    distanceMap_ = MR::computeDistanceMap( upperJawTransformed_, params );
}

MR::AffineXf3f MechanicalArticulator::run( bool useCollider, float forceCoeff )
{
    if ( useCollider )
        return runCollider( forceCoeff );
    auto startTime = std::chrono::high_resolution_clock::now();

    auto lowerToUpper = currentXf_.inverse();
    auto fromUpperToUpperMap = params_.xf().inverse();
    auto tr = fromUpperToUpperMap * lowerToUpper;
    const MR::VertBitSet& validVerts = input_.lowerJaw.topology.getValidVerts();
    MR::VertBitSet collidedVertsAboveUpperJaw( validVerts.size() );
    for ( const auto& v : validVerts )
    {
        auto p = tr( input_.lowerJaw.points[v] );
        float& x = p[0];
        float& y = p[1];
        float& z = p[2];
        if ( auto opt = distanceMap_.getInterpolated( x, y ) )
        {
            float zImterpolated = *opt;
            if ( zImterpolated < z )
            {
                collidedVertsAboveUpperJaw.set( v );
            }
        }
    }

    auto collideTime = std::chrono::high_resolution_clock::now();
    auto collideDuration = collideTime - startTime;
    float collideDurationSec = collideDuration.count() * 1e-9f;

    std::vector<std::pair<MR::Vector3f, MR::Vector3f>> forces;
    for ( const auto& v : collidedVertsAboveUpperJaw )
    {
        auto p = input_.lowerJaw.points[v];
        auto force = forceCoeff * .5f * input_.lowerJaw.dirDblArea( v ) / 6;
        forces.push_back( { force, p } );
    }
    currentXf_ = collisionSimulator_->run( forces );
    {
        stat = {};
        stat.numForces = int( forces.size() );
        if ( stat.numForces )
        {
            for ( auto& f : forces )
            {
                stat.totalForce += f.first.length();
            }
            stat.averageForce = stat.totalForce / float( stat.numForces );
            stat.lowerJawCollisionsVerts = collidedVertsAboveUpperJaw;
        }
    }
    auto finishTime = std::chrono::high_resolution_clock::now();
    auto simDuration = finishTime - collideTime;
    float simDurationSec = simDuration.count() * 1e-9f;
    float durationSec = collideDurationSec + simDurationSec;

    timeStat.time += durationSec;
    timeStat.calculationTime += collideDurationSec;
    timeStat.simulationTime += simDurationSec;

    return currentXf_;
}

MR::AffineXf3f MechanicalArticulator::runCollider( float forceCoeff )
{
    auto startTime = std::chrono::high_resolution_clock::now();
    auto collidingTries = MR::findCollidingTriangleBitsets( input_.lowerJaw, upperJawTransformed_, &currentXf_ );
    auto lowCollidingTries = collidingTries.first;

    auto collideTime = std::chrono::high_resolution_clock::now();
    auto collideDuration = collideTime - startTime;
    float collideDurationSec = collideDuration.count() * 1e-9f;
    std::vector<std::pair<MR::Vector3f, MR::Vector3f>> forces;
    for ( const auto& f : lowCollidingTries )
    {
        auto p = input_.lowerJaw.triCenter( f );
        auto force = forceCoeff * .5f * input_.lowerJaw.dirDblArea( f );
        forces.push_back( { force, p } );
    }
    currentXf_ = collisionSimulator_->run( forces );
    {
        stat = {};
        stat.numForces = int( forces.size() );
        if ( stat.numForces )
        {
            for ( auto& f : forces )
            {
                stat.totalForce += f.first.length();
            }
            stat.averageForce = stat.totalForce / float( stat.numForces );
            stat.upperJawCollisions = collidingTries.second;
        }
    }

    auto finishTime = std::chrono::high_resolution_clock::now();
    auto simDuration = finishTime - collideTime;
    float simDurationSec = simDuration.count() * 1e-9f;
    float durationSec = collideDurationSec + simDurationSec;

    timeStat.time += durationSec;
    timeStat.calculationTime += collideDurationSec;
    timeStat.simulationTime += simDurationSec;

    return currentXf_;
}

std::pair<MR::Vector3f, MR::Vector3f> MechanicalArticulator::getCurrentVelocity() const
{
    return collisionSimulator_->getCurrentVelocity();
}

int MechanicalArticulator::getStep() const
{
    return collisionSimulator_->getStep();
}
