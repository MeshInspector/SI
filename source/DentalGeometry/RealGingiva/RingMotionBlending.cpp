#include "RingMotionBlending.h"

#include "Geometry/DisplacementSmoother.h"

#include "MRMesh/MRParallelFor.h"
#include "MRMesh/MRQuaternion.h"

namespace
{

using RealGingiva::RingMotionBlending;

// A rigid motion: the real part is the rotation, the dual part carries the translation.
struct DualQuaternion
{
    MR::Quaternionf real{ 1.f, 0.f, 0.f, 0.f };
    MR::Quaternionf dual{ 0.f, 0.f, 0.f, 0.f };
};

DualQuaternion makeDualQuaternion( const MR::AffineXf3f& xf )
{
    DualQuaternion dualQuaternion;
    dualQuaternion.real = MR::Quaternionf( xf.A ).normalized();
    // in the identity's hemisphere, which the blend adds the rest of the weight with
    if ( dualQuaternion.real.a < 0.f )
        dualQuaternion.real = -dualQuaternion.real;
    dualQuaternion.dual = 0.5f * ( MR::Quaternionf( 0.f, xf.b ) * dualQuaternion.real );
    return dualQuaternion;
}

MR::Vector3f applyDualQuaternion( const DualQuaternion& blended, const MR::Vector3f& point )
{
    const float norm = blended.real.norm();
    if ( !( norm > 0.f ) )
        return point;
    const MR::Quaternionf real = blended.real / norm;
    const MR::Quaternionf dual = blended.dual / norm;
    const MR::Vector3f translation = 2.f * ( dual * real.conjugate() ).im();
    return MR::Matrix3f( real ) * point + translation;
}

// The weights of up to three rings from the first one on: one solve gives all three, a ring per coordinate.
void solveRingWeights(
    const GeometryUtils::DisplacementSmoother& smoother, const std::vector<RealGingiva::MarginRing>& rings,
    const size_t firstRingIndex, std::vector<MR::VertScalars>& ringWeights )
{
    const size_t vertCount = ringWeights[firstRingIndex].size();
    const size_t ringCount = std::min<size_t>( 3, rings.size() - firstRingIndex );
    MR::VertCoords weightField( vertCount );
    for ( size_t coordinate = 0; coordinate < ringCount; ++coordinate )
        for ( const MR::VertId v : rings[firstRingIndex + coordinate].verts )
            weightField[v][int( coordinate )] = 1.f;
    smoother.apply( MR::VertCoords( vertCount ), weightField );
    for ( size_t coordinate = 0; coordinate < ringCount; ++coordinate )
    {
        MR::VertScalars& ringWeight = ringWeights[firstRingIndex + coordinate];
        for ( MR::VertId v( 0 ); v < vertCount; ++v )
            ringWeight[v] = std::clamp( weightField[v][int( coordinate )], 0.f, 1.f );
    }
}

RingMotionBlending::VertRingWeights selectHeaviestRings(
    const std::vector<MR::VertScalars>& ringWeights, const MR::VertId v )
{
    RingMotionBlending::VertRingWeights heaviestRings{};
    for ( size_t ringIndex = 0; ringIndex < ringWeights.size(); ++ringIndex )
    {
        // an insertion into the sorted few: the lightest of them falls off the end
        RingMotionBlending::RingWeight candidate{ uint32_t( ringIndex ), ringWeights[ringIndex][v] };
        for ( RingMotionBlending::RingWeight& kept : heaviestRings )
            if ( candidate.weight > kept.weight )
                std::swap( candidate, kept );
    }
    return heaviestRings;
}

// a ring that closes up with its gap moves differently at every point, as its own vertices do
DualQuaternion ringDualQuaternionAt(
    const std::vector<DualQuaternion>& ringDualQuaternions, const std::vector<RealGingiva::RingMotion>& motions,
    const size_t ringIndex, const MR::Vector3f& zeroStagePoint )
{
    const RealGingiva::RingMotion& motion = motions[ringIndex];
    return motion.gapBlend ? makeDualQuaternion( motion.xfAt( zeroStagePoint ) ) : ringDualQuaternions[ringIndex];
}

MR::Vector3f blendRingMotions(
    const std::vector<DualQuaternion>& ringDualQuaternions, const std::vector<RealGingiva::RingMotion>& motions,
    const RingMotionBlending::VertRingWeights& vertRingWeights, const MR::Vector3f& zeroStagePoint )
{
    DualQuaternion blended{ .real = MR::Quaternionf( 0.f, 0.f, 0.f, 0.f ) };
    std::optional<MR::Quaternionf> leadReal;
    float movingWeightSum = 0.f;
    for ( const RingMotionBlending::RingWeight& ringWeight : vertRingWeights )
    {
        if ( !( ringWeight.weight > 0.f ) || !motions[ringWeight.ringIndex].moves )
            continue;
        const DualQuaternion ringDualQuaternion =
            ringDualQuaternionAt( ringDualQuaternions, motions, ringWeight.ringIndex, zeroStagePoint );
        // the heaviest moving ring sets the hemisphere, so a quaternion and its negative do not cancel out in the sum
        if ( !leadReal )
            leadReal = ringDualQuaternion.real;
        const float signedWeight =
            MR::dot( ringDualQuaternion.real, *leadReal ) < 0.f ? -ringWeight.weight : ringWeight.weight;
        blended.real = blended.real + signedWeight * ringDualQuaternion.real;
        blended.dual = blended.dual + signedWeight * ringDualQuaternion.dual;
        movingWeightSum += ringWeight.weight;
    }
    if ( !leadReal )
        return zeroStagePoint;
    // what the moving rings leave over belongs to the identity, so the far gingiva stays where it is
    blended.real = blended.real + MR::Quaternionf( std::max( 0.f, 1.f - movingWeightSum ), MR::Vector3f{} );
    return applyDualQuaternion( blended, zeroStagePoint );
}

} // namespace

namespace RealGingiva
{

MR::Expected<void> RingMotionBlending::prepare(
    const MR::VertCoords& zeroStagePoints, const std::vector<MarginRing>& rings, const SurfaceSolveSetup& solveSetup )
{
    const MR::MeshTopology& solveTopology = solveSetup.topology;
    const SurfaceSolveVerts& solveVerts = solveSetup.verts;
    const MR::VertBitSet weightedVerts = dropUnheldPieces( solveTopology, solveSetup.region.freeVerts );
    if ( weightedVerts.none() )
        return MR::unexpected( "Nothing between the margin rings and the anchors to solve weights for" );
    // only the scan is blended; the wall and the base are the wall follower's afterwards
    blendedVerts_ =
        ( solveVerts.deformableVerts - solveVerts.distalAnchors ) & ( weightedVerts | solveVerts.ringVerts );

    std::vector<MR::VertScalars> ringWeights( rings.size(), MR::VertScalars( solveTopology.vertSize(), 0.f ) );
    const GeometryUtils::DisplacementSmoother smoother( solveTopology, weightedVerts, zeroStagePoints );
    MR::ParallelFor(
        size_t( 0 ), ( rings.size() + 2 ) / 3,
        [&]( const size_t tripleIndex ) { solveRingWeights( smoother, rings, 3 * tripleIndex, ringWeights ); } );

    blendedVertList_.assign( begin( blendedVerts_ ), end( blendedVerts_ ) );
    blendedVertRingWeights_.resize( blendedVertList_.size() );
    MR::ParallelFor(
        blendedVertList_, [&]( const size_t listIndex )
        { blendedVertRingWeights_[listIndex] = selectHeaviestRings( ringWeights, blendedVertList_[listIndex] ); } );
    return {};
}

void RingMotionBlending::apply(
    const MR::VertCoords& zeroStagePoints, const std::vector<RingMotion>& motions, MR::VertCoords& points ) const
{
    std::vector<DualQuaternion> ringDualQuaternions( motions.size() );
    for ( size_t ringIndex = 0; ringIndex < motions.size(); ++ringIndex )
        if ( motions[ringIndex].moves )
            ringDualQuaternions[ringIndex] = makeDualQuaternion( motions[ringIndex].zeroToTarget );

    MR::ParallelFor(
        blendedVertList_,
        [&]( const size_t listIndex )
        {
            const MR::VertId v = blendedVertList_[listIndex];
            points[v] = blendRingMotions(
                ringDualQuaternions, motions, blendedVertRingWeights_[listIndex], zeroStagePoints[v] );
        } );
    // a ring of a missing tooth closes up with its gap, which no single rigid motion of it does
    placeMovingRings( motions, zeroStagePoints, points );
}

} // namespace RealGingiva
