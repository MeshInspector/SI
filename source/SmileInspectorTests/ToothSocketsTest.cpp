#include "DentalGeometry/RealGingiva/ToothSockets.h"

#include "MRMesh/MRBox.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRegularGridMesh.h"

#include <gtest/gtest.h>

#include <cfloat>

namespace
{

constexpr float cGridStep = 0.25f; // mm
constexpr size_t cGridWidth = 81; // 20 mm
constexpr size_t cGridHeight = 21; // 5 mm
constexpr float cSocketRadius = 3.f;
const ToothID cFirstTooth = ToothID::fromFdi( 11 );
const ToothID cSecondTooth = ToothID::fromFdi( 21 );
// the crown patches run over these x, both over y in [1.5, 3.5]; the papilla between them is split at x = 7.5
constexpr float cFirstPatchMinX = 3.f;
constexpr float cFirstPatchMaxX = 6.f;
constexpr float cSecondPatchMinX = 9.f;
constexpr float cSecondPatchMaxX = 12.f;
// a spike on either half of the papilla, which smoothing the first tooth's socket must flatten on its side only
const MR::Vector3f cFirstSpikeCenter( 6.75f, 2.5f, 0.f );
const MR::Vector3f cSecondSpikeCenter( 8.25f, 2.5f, 0.f );
constexpr float cSpikeHeight = 2.f;

struct TwoTeethZeroStage
{
    MR::Mesh mesh;
    DataModel::RealGingivaMarkup markup;
};

float spikeHeightAt( const MR::Vector3f& spikeCenter, const float x, const float y )
{
    const float distanceSq =
        ( x - spikeCenter.x ) * ( x - spikeCenter.x ) + ( y - spikeCenter.y ) * ( y - spikeCenter.y );
    return cSpikeHeight * std::exp( -distanceSq / ( 0.2f * 0.2f ) );
}

MR::Vector3f gridPoint( const size_t column, const size_t row )
{
    const float x = float( column ) * cGridStep;
    const float y = float( row ) * cGridStep;
    return { x, y, spikeHeightAt( cFirstSpikeCenter, x, y ) + spikeHeightAt( cSecondSpikeCenter, x, y ) };
}

MR::FaceBitSet collectFaces( const MR::Mesh& mesh, const MR::Box2f& area )
{
    MR::FaceBitSet faces( mesh.topology.faceSize() );
    for ( const MR::FaceId f : mesh.topology.getValidFaces() )
    {
        const MR::Vector3f faceCenter = mesh.triCenter( f );
        if ( area.contains( { faceCenter.x, faceCenter.y } ) )
            faces.set( f );
    }
    return faces;
}

MR::FaceBitSet collectPatch( const MR::Mesh& mesh, const float minX, const float maxX )
{
    return collectFaces( mesh, MR::Box2f( { minX, 1.5f }, { maxX, 3.5f } ) );
}

TwoTeethZeroStage makeTwoTeethZeroStage()
{
    TwoTeethZeroStage zeroStage;
    auto grid = MR::makeRegularGridMesh( cGridWidth, cGridHeight, []( size_t, size_t ) { return true; }, gridPoint );
    EXPECT_TRUE( grid.has_value() );
    zeroStage.mesh = std::move( *grid );
    zeroStage.markup.underTooth[cFirstTooth] = collectPatch( zeroStage.mesh, cFirstPatchMinX, cFirstPatchMaxX );
    zeroStage.markup.underTooth[cSecondTooth] = collectPatch( zeroStage.mesh, cSecondPatchMinX, cSecondPatchMaxX );
    zeroStage.markup.deformable = zeroStage.mesh.topology.getValidFaces();
    return zeroStage;
}

MR::FaceId findFaceAt( const MR::Mesh& mesh, const float x, const float y )
{
    MR::FaceId nearestFace;
    float nearestDistanceSq = FLT_MAX;
    for ( const MR::FaceId f : mesh.topology.getValidFaces() )
    {
        const MR::Vector3f faceCenter = mesh.triCenter( f );
        const float distanceSq =
            ( faceCenter.x - x ) * ( faceCenter.x - x ) + ( faceCenter.y - y ) * ( faceCenter.y - y );
        if ( distanceSq < nearestDistanceSq )
        {
            nearestDistanceSq = distanceSq;
            nearestFace = f;
        }
    }
    return nearestFace;
}

MR::VertId findVertAt( const MR::Mesh& mesh, const MR::Vector3f& position )
{
    MR::VertId nearestVert;
    float nearestDistanceSq = FLT_MAX;
    for ( const MR::VertId v : mesh.topology.getValidVerts() )
    {
        const MR::Vector3f offset = mesh.points[v] - position;
        const float distanceSq = offset.x * offset.x + offset.y * offset.y;
        if ( distanceSq < nearestDistanceSq )
        {
            nearestDistanceSq = distanceSq;
            nearestVert = v;
        }
    }
    return nearestVert;
}

} // namespace

TEST( SmileInspectorTests_ToothSockets, SplitsThePapillaBetweenTheTwoTeeth )
{
    const TwoTeethZeroStage zeroStage = makeTwoTeethZeroStage();
    const auto sockets = RealGingiva::computeToothSockets( zeroStage.mesh, zeroStage.markup, cSocketRadius );
    ASSERT_TRUE( sockets.index()[cFirstTooth] );
    ASSERT_TRUE( sockets.index()[cSecondTooth] );
    const MR::FaceBitSet& firstSocket = sockets[cFirstTooth];
    const MR::FaceBitSet& secondSocket = sockets[cSecondTooth];

    EXPECT_TRUE( ( zeroStage.markup.underTooth[cFirstTooth] - firstSocket ).none() );
    EXPECT_TRUE( ( zeroStage.markup.underTooth[cSecondTooth] - secondSocket ).none() );
    EXPECT_TRUE( ( firstSocket & secondSocket ).none() );

    const MR::FaceId firstHalfOfPapilla = findFaceAt( zeroStage.mesh, 7.f, 2.5f );
    const MR::FaceId secondHalfOfPapilla = findFaceAt( zeroStage.mesh, 8.f, 2.5f );
    EXPECT_TRUE( firstSocket.test( firstHalfOfPapilla ) );
    EXPECT_FALSE( secondSocket.test( firstHalfOfPapilla ) );
    EXPECT_TRUE( secondSocket.test( secondHalfOfPapilla ) );
    EXPECT_FALSE( firstSocket.test( secondHalfOfPapilla ) );

    const MR::FaceId beyondTheRadius = findFaceAt( zeroStage.mesh, 19.5f, 2.5f );
    EXPECT_FALSE( firstSocket.test( beyondTheRadius ) );
    EXPECT_FALSE( secondSocket.test( beyondTheRadius ) );
}

TEST( SmileInspectorTests_ToothSockets, SmoothsTheMissingToothsHalfOfThePapillaOnly )
{
    const TwoTeethZeroStage zeroStage = makeTwoTeethZeroStage();
    const auto sockets = RealGingiva::computeToothSockets( zeroStage.mesh, zeroStage.markup, cSocketRadius );
    ASSERT_TRUE( sockets.index()[cFirstTooth] );

    MR::VertCoords points = zeroStage.mesh.points;
    const RealGingiva::SocketSmoother smoother(
        zeroStage.mesh, std::make_shared<const MR::MeshTopology>( zeroStage.mesh.topology ), sockets[cFirstTooth],
        { .blendWidth = 0.5f, .relaxIterations = 5 } );
    smoother.apply( points );

    const MR::VertId firstSpikeTip = findVertAt( zeroStage.mesh, cFirstSpikeCenter );
    EXPECT_LT( points[firstSpikeTip].z, 0.5f * zeroStage.mesh.points[firstSpikeTip].z );

    const MR::VertBitSet movableVerts = MR::getInnerVerts( zeroStage.mesh.topology, sockets[cFirstTooth] );
    const MR::VertId secondSpikeTip = findVertAt( zeroStage.mesh, cSecondSpikeCenter );
    EXPECT_FALSE( movableVerts.test( secondSpikeTip ) );
    for ( const MR::VertId v : zeroStage.mesh.topology.getValidVerts() )
    {
        if ( !movableVerts.test( v ) )
            EXPECT_EQ( points[v], zeroStage.mesh.points[v] );
    }
}

TEST( SmileInspectorTests_ToothSockets, MembraneStaysWithinTheHeightsOfItsRim )
{
    const TwoTeethZeroStage zeroStage = makeTwoTeethZeroStage();
    const auto sockets = RealGingiva::computeToothSockets( zeroStage.mesh, zeroStage.markup, cSocketRadius );
    ASSERT_TRUE( sockets.index()[cFirstTooth] );
    const MR::VertBitSet freeVerts = MR::getInnerVerts( zeroStage.mesh.topology, sockets[cFirstTooth] );
    const MR::VertBitSet rimVerts = MR::getIncidentVerts( zeroStage.mesh.topology, sockets[cFirstTooth] ) - freeVerts;
    ASSERT_TRUE( freeVerts.any() );

    // no relax and no blend: what is left is the membrane alone, which a solver keeping the rim smooth would overshoot
    MR::VertCoords points = zeroStage.mesh.points;
    const RealGingiva::SocketSmoother smoother(
        zeroStage.mesh, std::make_shared<const MR::MeshTopology>( zeroStage.mesh.topology ), sockets[cFirstTooth],
        { .blendWidth = 0.f, .relaxIterations = 0 } );
    smoother.apply( points );

    float lowestRim = FLT_MAX;
    float highestRim = -FLT_MAX;
    for ( const MR::VertId v : rimVerts )
    {
        lowestRim = std::min( lowestRim, points[v].z );
        highestRim = std::max( highestRim, points[v].z );
    }
    for ( const MR::VertId v : freeVerts )
    {
        EXPECT_GE( points[v].z, lowestRim - 1e-5f );
        EXPECT_LE( points[v].z, highestRim + 1e-5f );
    }
}

TEST( SmileInspectorTests_ToothSockets, CarriesTheSocketsDownTheWallSplitAsThePapilla )
{
    TwoTeethZeroStage zeroStage = makeTwoTeethZeroStage();
    // the rows under y = 1 stand for the wall, so the cutting line runs along y = 1
    const MR::FaceBitSet wall = collectFaces( zeroStage.mesh, MR::Box2f( { 0.f, 0.f }, { 20.f, 1.f } ) );
    zeroStage.markup.deformable = zeroStage.mesh.topology.getValidFaces() - wall;
    const auto sockets = RealGingiva::computeToothSockets( zeroStage.mesh, zeroStage.markup, cSocketRadius );
    ASSERT_TRUE( ( sockets[cFirstTooth] & wall ).none() );

    constexpr float cWallReach = 0.6f;
    const auto wallSockets = RealGingiva::extendSocketsOntoWall( zeroStage.mesh, sockets, wall, cWallReach );
    const MR::FaceBitSet& firstSocket = wallSockets[cFirstTooth];
    const MR::FaceBitSet& secondSocket = wallSockets[cSecondTooth];
    EXPECT_TRUE( ( sockets[cFirstTooth] - firstSocket ).none() );
    EXPECT_TRUE( ( firstSocket & secondSocket ).none() );

    const MR::FaceId wallUnderFirstTooth = findFaceAt( zeroStage.mesh, 4.5f, 0.75f );
    const MR::FaceId wallUnderSecondTooth = findFaceAt( zeroStage.mesh, 10.5f, 0.75f );
    EXPECT_TRUE( firstSocket.test( wallUnderFirstTooth ) );
    EXPECT_FALSE( secondSocket.test( wallUnderFirstTooth ) );
    EXPECT_TRUE( secondSocket.test( wallUnderSecondTooth ) );
    EXPECT_FALSE( firstSocket.test( wallUnderSecondTooth ) );

    const MR::FaceId beyondTheReach = findFaceAt( zeroStage.mesh, 4.5f, 0.1f );
    EXPECT_FALSE( firstSocket.test( beyondTheReach ) );
}
