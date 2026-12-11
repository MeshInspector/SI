#include "DentalGeometry/RealGingiva/BaseClearance.h"
#include "DentalGeometry/RealGingiva/CollarCleanup.h"
#include "DentalGeometry/RealGingiva/CrownPatches.h"
#include "DentalGeometry/RealGingiva/GingivaDeformerBase.h"
#include "DentalGeometry/RealGingiva/GingivaDeformers.h"
#include "DentalGeometry/RealGingiva/MarginRings.h"
#include "DentalGeometry/RealGingiva/RingMotionBlending.h"
#include "DentalGeometry/RealGingiva/RootClearance.h"

#include "Geometry/GingivaWallBuilder.h"

#include "MRMesh/MRConstants.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRMeshMath.h"
#include "MRMesh/MRMeshProject.h"
#include "MRMesh/MRParallelFor.h"
#include "MRMesh/MRPositionVertsSmoothly.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRegularGridMesh.h"
#include "MRMesh/MRRingIterator.h"

#include <gtest/gtest.h>

namespace
{

constexpr float cSphereRadius = 10.f;
constexpr float cPatchCosine = 0.9f; // how much of the pole the stand-in crown patch covers
constexpr float cBaseLevel = -8.f;
constexpr float cBaseWidening = 1.3f;
const ToothID cTooth = ToothID::fromFdi( 11 );
// the deformers whose shared behaviour every test of it checks
constexpr std::array cFollowingDeformerTypes{
    DataModel::GingivaDeformerType::Laplacian, DataModel::GingivaDeformerType::Arap,
    DataModel::GingivaDeformerType::FollowNearestTeeth };

// A sphere whose polar cap stands in for the patch under one crown and the band around it for the collar.
struct SphereZeroStage
{
    MR::Mesh mesh;
    DataModel::RealGingivaMarkup markup;
    DataModel::GingivaBasis basis;
    DentalContainer<MR::AffineXf3f> zeroStageToothXfs;
};

MR::FaceBitSet collectPolarCap( const MR::Mesh& mesh )
{
    MR::FaceBitSet cap( mesh.topology.faceSize() );
    for ( const MR::FaceId f : mesh.topology.getValidFaces() )
        if ( mesh.triCenter( f ).normalized().z > cPatchCosine )
            cap.set( f );
    return cap;
}

void setUpBasisAndTooth( SphereZeroStage& zeroStage )
{
    zeroStage.basis.occlusalDir = MR::Vector3f::plusZ();
    zeroStage.basis.facialDir = MR::Vector3f::plusY();
    zeroStage.zeroStageToothXfs[cTooth] = MR::AffineXf3f{};
}

SphereZeroStage makeSphereZeroStage( const int deformableCollarHops )
{
    SphereZeroStage zeroStage;
    zeroStage.mesh = MR::makeUVSphere( cSphereRadius, 64, 32 );
    const MR::FaceBitSet patch = collectPolarCap( zeroStage.mesh );
    zeroStage.markup.underTooth[cTooth] = patch;
    MR::FaceBitSet deformable = patch;
    MR::expand( zeroStage.mesh.topology, deformable, deformableCollarHops );
    zeroStage.markup.deformable = deformable;
    setUpBasisAndTooth( zeroStage );
    return zeroStage;
}

void dropLowerHalf( MR::Mesh& mesh )
{
    MR::FaceBitSet lowerFaces( mesh.topology.faceSize() );
    for ( const MR::FaceId f : mesh.topology.getValidFaces() )
    {
        MR::Vector3f a, b, c;
        mesh.getTriPoints( f, a, b, c );
        if ( std::min( { a.z, b.z, c.z } ) < -1e-4f )
            lowerFaces.set( f );
    }
    mesh.deleteFaces( lowerFaces );
    mesh.pack();
}

// The upper half as the cut scan with a wall grown down from its equator to a wider base ring, as a zero stage has.
MR::Expected<SphereZeroStage> makeWalledSphereZeroStage()
{
    SphereZeroStage zeroStage;
    zeroStage.mesh = MR::makeUVSphere( cSphereRadius, 64, 32 );
    dropLowerHalf( zeroStage.mesh );
    MR::FaceBitSet patch = collectPolarCap( zeroStage.mesh );

    auto boundaryVerts = GingivaWallBuilder::getSingleBoundaryVertsOrdered( zeroStage.mesh );
    if ( !boundaryVerts )
        return MR::unexpected( boundaryVerts.error() );
    std::vector<MR::Vector3f> baseRing( boundaryVerts->size() );
    for ( size_t i = 0; i < boundaryVerts->size(); ++i )
    {
        const MR::Vector3f& boundaryPoint = zeroStage.mesh.points[( *boundaryVerts )[i]];
        baseRing[i] = MR::Vector3f( boundaryPoint.x * cBaseWidening, boundaryPoint.y * cBaseWidening, cBaseLevel );
    }
    GingivaWallBuilder::WallParams wallParams;
    wallParams.verticalResolution = 10;
    wallParams.smoothingPasses = 2;
    auto wall = GingivaWallBuilder::appendWallToBottomRing( zeroStage.mesh, *boundaryVerts, baseRing, wallParams );
    if ( !wall )
        return MR::unexpected( wall.error() );

    patch.resize( zeroStage.mesh.topology.faceSize() );
    zeroStage.markup.underTooth[cTooth] = patch;
    zeroStage.markup.exportRegions.crown = patch;
    zeroStage.markup.exportRegions.wall = wall->wall;
    zeroStage.markup.exportRegions.bottom = wall->bottom;
    zeroStage.markup.deformable = zeroStage.mesh.topology.getValidFaces() - wall->wall - wall->bottom;
    zeroStage.markup.bottomOcclusalLevel = cBaseLevel;
    setUpBasisAndTooth( zeroStage );
    return zeroStage;
}

DataModel::GingivaDeformerInput makeInput(
    const SphereZeroStage& zeroStage, const DentalContainer<MR::AffineXf3f>& targetToothXfs )
{
    return DataModel::GingivaDeformerInput{
        zeroStage.mesh, zeroStage.markup, zeroStage.basis, zeroStage.zeroStageToothXfs, targetToothXfs };
}

DentalContainer<MR::AffineXf3f> makeToothShift( const MR::Vector3f& shift )
{
    DentalContainer<MR::AffineXf3f> targetToothXfs;
    targetToothXfs[cTooth] = MR::AffineXf3f::translation( shift );
    return targetToothXfs;
}

MR::VertBitSet collectRingVerts( const MR::Mesh& mesh, const DataModel::RealGingivaMarkup& markup )
{
    return RealGingiva::collectRingVerts(
        mesh.topology, RealGingiva::collectMarginRings( mesh.topology, markup.underTooth ) );
}

float travelled( const MR::Mesh& deformed, const SphereZeroStage& zeroStage, const MR::VertId v )
{
    return ( deformed.points[v] - zeroStage.mesh.points[v] ).length();
}

MR::VertId findVertAt( const MR::Mesh& mesh, const MR::Vector3f& position )
{
    MR::VertId found;
    for ( const MR::VertId v : mesh.topology.getValidVerts() )
        if ( !found && mesh.points[v] == position )
            found = v;
    return found;
}

// three teeth of one quadrant in a row along x, one vertex or two per ring, and the middle tooth missing
struct ThreeRingRow
{
    MR::VertCoords zeroStagePoints;
    std::vector<RealGingiva::MarginRing> rings;
    DentalContainer<MR::AffineXf3f> zeroStageToothXfs;
};

ThreeRingRow makeThreeRingRow( const std::vector<float>& ringXs, const std::vector<std::vector<int>>& ringVertIdxs )
{
    const std::vector<ToothID> teeth{ ToothID::fromFdi( 44 ), ToothID::fromFdi( 45 ), ToothID::fromFdi( 46 ) };
    ThreeRingRow row;
    for ( const float x : ringXs )
        row.zeroStagePoints.push_back( MR::Vector3f( x, 0.f, 0.f ) );
    for ( size_t ringIdx = 0; ringIdx < teeth.size(); ++ringIdx )
    {
        RealGingiva::MarginRing ring{ .tooth = teeth[ringIdx] };
        for ( const int vertIdx : ringVertIdxs[ringIdx] )
            ring.verts.push_back( MR::VertId( vertIdx ) );
        row.rings.push_back( std::move( ring ) );
        row.zeroStageToothXfs[teeth[ringIdx]] = MR::AffineXf3f{};
    }
    return row;
}

} // namespace

TEST( SmileInspectorTests_LaplacianGingivaDeformer, MarginRingsFollowTheirTooth )
{
    const SphereZeroStage zeroStage = makeSphereZeroStage( 6 );
    const auto rings = RealGingiva::collectMarginRings( zeroStage.mesh.topology, zeroStage.markup.underTooth );
    ASSERT_EQ( rings.size(), 1u );
    ASSERT_FALSE( rings.front().verts.empty() );
    EXPECT_EQ( rings.front().tooth, cTooth );

    const MR::Vector3f shift( 0.f, 0.f, 2.f );
    const auto motions = RealGingiva::computeRingMotions(
        rings, zeroStage.zeroStageToothXfs, makeToothShift( shift ), zeroStage.mesh.points );
    ASSERT_EQ( motions.size(), 1u );
    EXPECT_TRUE( motions.front().moves );
    for ( const MR::VertId v : rings.front().verts )
        EXPECT_NEAR(
            ( motions.front().apply( zeroStage.mesh.points[v] ) - zeroStage.mesh.points[v] - shift ).length(), 0.f,
            1e-4f );

    // A tooth absent on the requested stage with no other tooth to follow leaves its ring alone.
    const auto idle = RealGingiva::computeRingMotions( rings, zeroStage.zeroStageToothXfs, {}, zeroStage.mesh.points );
    EXPECT_FALSE( idle.front().moves );
}

TEST( SmileInspectorTests_LaplacianGingivaDeformer, RingOfAMissingToothFollowsItsNeighbours )
{
    const ThreeRingRow row = makeThreeRingRow( { 0.f, 10.f, 20.f }, { { 0 }, { 1 }, { 2 } } );
    DentalContainer<MR::AffineXf3f> targetToothXfs;
    targetToothXfs[row.rings[0].tooth] = MR::AffineXf3f::translation( MR::Vector3f( 0.f, 0.f, 1.f ) );
    targetToothXfs[row.rings[2].tooth] = MR::AffineXf3f::translation( MR::Vector3f( 0.f, 0.f, 3.f ) );

    // Halfway between the two, the ring takes half of each motion instead of staying where it was.
    const auto motions =
        RealGingiva::computeRingMotions( row.rings, row.zeroStageToothXfs, targetToothXfs, row.zeroStagePoints );
    ASSERT_EQ( motions.size(), 3u );
    EXPECT_TRUE( motions[1].moves );
    EXPECT_NEAR(
        ( motions[1].apply( row.zeroStagePoints[MR::VertId( 1 )] ) - MR::Vector3f( 10.f, 0.f, 2.f ) ).length(), 0.f,
        1e-4f );
}

TEST( SmileInspectorTests_LaplacianGingivaDeformer, RingOfAMissingToothClosesUpWithTheSpace )
{
    const ThreeRingRow row = makeThreeRingRow( { 5.f, 8.f, 12.f, 15.f }, { { 0 }, { 1, 2 }, { 3 } } );
    DentalContainer<MR::AffineXf3f> targetToothXfs;
    targetToothXfs[row.rings[0].tooth] = MR::AffineXf3f::translation( MR::Vector3f( 4.f, 0.f, 0.f ) );
    targetToothXfs[row.rings[2].tooth] = MR::AffineXf3f::translation( MR::Vector3f( -4.f, 0.f, 0.f ) );

    // the 10 mm gap closes to 2 mm, so the 4 mm ring in it shrinks to 0.8 mm instead of running over the neighbours
    const auto motions =
        RealGingiva::computeRingMotions( row.rings, row.zeroStageToothXfs, targetToothXfs, row.zeroStagePoints );
    ASSERT_TRUE( motions[1].gapBlend.has_value() );
    EXPECT_NEAR( motions[1].apply( row.zeroStagePoints[MR::VertId( 1 )] ).x, 9.6f, 1e-4f );
    EXPECT_NEAR( motions[1].apply( row.zeroStagePoints[MR::VertId( 2 )] ).x, 10.4f, 1e-4f );
}

TEST( SmileInspectorTests_LaplacianGingivaDeformer, HoldsTheGingivaBehindTheLastToothOnlyWhereTheScanGoesOn )
{
    // a strip along x, 1 mm cells; the last two teeth of a quadrant sit on it at x = 10 and x = 20..21
    const auto strip = MR::makeRegularGridMesh(
        31, 3, []( size_t, size_t ) { return true; },
        []( const size_t x, const size_t y ) { return MR::Vector3f( float( x ), float( y ), 0.f ); } );
    ASSERT_TRUE( strip.has_value() );
    const std::vector<RealGingiva::MarginRing> rings{
        { .tooth = ToothID::fromFdi( 46 ), .verts = { findVertAt( *strip, { 10.f, 1.f, 0.f } ) } },
        { .tooth = ToothID::fromFdi( 47 ),
          .verts = { findVertAt( *strip, { 20.f, 0.f, 0.f } ), findVertAt( *strip, { 21.f, 2.f, 0.f } ) } } };
    DataModel::GingivaBasis basis;
    basis.occlusalDir = MR::Vector3f::plusZ();

    MR::VertBitSet scanGoingOn = strip->topology.getValidVerts();
    const MR::VertBitSet heldBehind = RealGingiva::collectDistalAnchorVerts( *strip, scanGoingOn, basis, rings, 2.5f );
    ASSERT_TRUE( heldBehind.any() );
    for ( const MR::VertId v : heldBehind )
        EXPECT_GT( strip->points[v].x, 23.f );

    MR::VertBitSet scanEndingAtTheTooth = scanGoingOn;
    for ( const MR::VertId v : scanGoingOn )
        if ( strip->points[v].x > 21.f )
            scanEndingAtTheTooth.reset( v );
    EXPECT_TRUE( RealGingiva::collectDistalAnchorVerts( *strip, scanEndingAtTheTooth, basis, rings, 2.5f ).none() );
}

TEST( SmileInspectorTests_LaplacianGingivaDeformer, HoldsNoGingivaOfTheOtherSideBehindTheLastTooth )
{
    // the strip stands in for an arch with a gap: past 25 the distal plane runs on to the other side's last ring
    const auto strip = MR::makeRegularGridMesh(
        31, 3, []( size_t, size_t ) { return true; },
        []( const size_t x, const size_t y ) { return MR::Vector3f( float( x ), float( y ), 0.f ); } );
    ASSERT_TRUE( strip.has_value() );
    const MR::VertId otherSideRingVert = findVertAt( *strip, { 29.f, 1.f, 0.f } );
    const std::vector<RealGingiva::MarginRing> rings{
        { .tooth = ToothID::fromFdi( 24 ), .verts = { findVertAt( *strip, { 10.f, 1.f, 0.f } ) } },
        { .tooth = ToothID::fromFdi( 25 ),
          .verts = { findVertAt( *strip, { 20.f, 0.f, 0.f } ), findVertAt( *strip, { 21.f, 2.f, 0.f } ) } },
        { .tooth = ToothID::fromFdi( 16 ), .verts = { otherSideRingVert } } };
    DataModel::GingivaBasis basis;
    basis.occlusalDir = MR::Vector3f::plusZ();

    const MR::VertBitSet heldBehind =
        RealGingiva::collectDistalAnchorVerts( *strip, strip->topology.getValidVerts(), basis, rings, 2.5f );
    ASSERT_TRUE( heldBehind.any() );
    EXPECT_FALSE( heldBehind.test( otherSideRingVert ) );
    // halfway along the scan's own reach past 25, which the other side's longer one would push back to x > 23.5
    EXPECT_TRUE( heldBehind.test( findVertAt( *strip, { 23.f, 1.f, 0.f } ) ) );
    for ( const MR::VertId v : heldBehind )
        EXPECT_LT( strip->points[v].x, 24.75f );
}

TEST( SmileInspectorTests_LaplacianGingivaDeformer, PinsTheRingAndHoldsTheRim )
{
    for ( const DataModel::GingivaDeformerType deformerType : cFollowingDeformerTypes )
    {
        SCOPED_TRACE( magic_enum::enum_name( deformerType ) );
        const SphereZeroStage zeroStage = makeSphereZeroStage( 12 );
        const auto deformer = RealGingiva::makeDeformer( deformerType, RealGingiva::DeformerParams{} );
        ASSERT_EQ( deformer->type(), deformerType );
        ASSERT_TRUE( deformer->prepare( zeroStage.mesh, zeroStage.markup, zeroStage.basis ).has_value() );

        const MR::Vector3f shift( 0.f, 0.f, 1.5f );
        const auto deformed = deformer->deform( makeInput( zeroStage, makeToothShift( shift ) ) );
        ASSERT_TRUE( deformed.has_value() );

        for ( const MR::VertId v : collectRingVerts( zeroStage.mesh, zeroStage.markup ) )
            EXPECT_NEAR( ( deformed->mesh.points[v] - zeroStage.mesh.points[v] - shift ).length(), 0.f, 1e-3f );

        // the solver carries the collar between the ring and the held rim part of the way
        const MR::VertBitSet ringVerts = collectRingVerts( zeroStage.mesh, zeroStage.markup );
        const MR::VertBitSet collarVerts =
            MR::getIncidentVerts( zeroStage.mesh.topology, zeroStage.markup.deformable ) - ringVerts;
        size_t partlyCarriedVertCount = 0;
        for ( const MR::VertId v : collarVerts )
            if ( const float travel = travelled( deformed->mesh, zeroStage, v );
                 travel > 0.2f * shift.length() && travel < 0.8f * shift.length() )
                ++partlyCarriedVertCount;
        EXPECT_GT( partlyCarriedVertCount, 0u );

        // Outside the deformable region the scan is left exactly as it was scanned.
        const MR::VertBitSet deformableVerts =
            MR::getIncidentVerts( zeroStage.mesh.topology, zeroStage.markup.deformable );
        for ( const MR::VertId v : zeroStage.mesh.topology.getValidVerts() )
            if ( !deformableVerts.test( v ) )
                EXPECT_NEAR( travelled( deformed->mesh, zeroStage, v ), 0.f, 1e-4f );
        // nothing behind the tooth anchors the collar, so its rim is held where it was
        const MR::VertBitSet rimVerts =
            deformableVerts - MR::getInnerVerts( zeroStage.mesh.topology, zeroStage.markup.deformable );
        ASSERT_TRUE( rimVerts.any() );
        for ( const MR::VertId v : rimVerts )
            EXPECT_NEAR( travelled( deformed->mesh, zeroStage, v ), 0.f, 1e-4f );

        // the same answer twice in a row: the solver starts from the zero stage, not from what it produced last
        const auto again = deformer->deform( makeInput( zeroStage, makeToothShift( shift ) ) );
        ASSERT_TRUE( again.has_value() );
        for ( const MR::VertId v : zeroStage.mesh.topology.getValidVerts() )
            EXPECT_NEAR( ( again->mesh.points[v] - deformed->mesh.points[v] ).length(), 0.f, 1e-4f );
    }
}

TEST( SmileInspectorTests_LaplacianGingivaDeformer, ToothLeftWhereItWasLeavesTheZeroStageExactly )
{
    SphereZeroStage zeroStage = makeSphereZeroStage( 12 );
    // a transform whose inverse rounds: the quotient of the two is no exact identity
    zeroStage.zeroStageToothXfs[cTooth] = MR::AffineXf3f(
        MR::Matrix3f::rotation( MR::Vector3f( 0.3f, 0.7f, 0.2f ).normalized(), 0.37f ),
        MR::Vector3f( 0.3f, -1.1f, 2.7f ) );
    const auto deformer =
        RealGingiva::makeDeformer( DataModel::GingivaDeformerType::Laplacian, RealGingiva::DeformerParams{} );
    ASSERT_TRUE( deformer->prepare( zeroStage.mesh, zeroStage.markup, zeroStage.basis ).has_value() );

    MR::VertCoords points = zeroStage.mesh.points;
    ASSERT_TRUE( deformer->deformPoints( makeInput( zeroStage, zeroStage.zeroStageToothXfs ), points ).has_value() );
    EXPECT_EQ( points, zeroStage.mesh.points );
}

TEST( SmileInspectorTests_LaplacianGingivaDeformer, ScanIslandNothingHoldsStaysAsBuilt )
{
    for ( const DataModel::GingivaDeformerType deformerType : cFollowingDeformerTypes )
    {
        SCOPED_TRACE( magic_enum::enum_name( deformerType ) );
        SphereZeroStage zeroStage = makeSphereZeroStage( 12 );
        const MR::FaceId firstIslandFace( zeroStage.mesh.topology.faceSize() );
        const MR::VertId firstIslandVert( zeroStage.mesh.topology.vertSize() );
        MR::Mesh island = MR::makeUVSphere( 1.f, 8, 8 );
        island.transform( MR::AffineXf3f::translation( MR::Vector3f( 0.f, 3.f * cSphereRadius, 0.f ) ) );
        zeroStage.mesh.addMesh( island );
        zeroStage.markup.deformable.resize( zeroStage.mesh.topology.faceSize() );
        for ( MR::FaceId f = firstIslandFace; f < zeroStage.mesh.topology.faceSize(); ++f )
            zeroStage.markup.deformable.set( f );

        const auto deformer = RealGingiva::makeDeformer( deformerType, RealGingiva::DeformerParams{} );
        ASSERT_TRUE( deformer->prepare( zeroStage.mesh, zeroStage.markup, zeroStage.basis ).has_value() );
        MR::VertCoords points = zeroStage.mesh.points;
        ASSERT_TRUE(
            deformer->deformPoints( makeInput( zeroStage, makeToothShift( MR::Vector3f( 0.f, 0.f, 1.5f ) ) ), points )
                .has_value() );
        for ( MR::VertId v = firstIslandVert; v < zeroStage.mesh.topology.vertSize(); ++v )
            EXPECT_EQ( points[v], zeroStage.mesh.points[v] );
        for ( const MR::VertId v : zeroStage.mesh.topology.getValidVerts() )
            EXPECT_TRUE( std::isfinite( points[v].x ) && std::isfinite( points[v].y ) && std::isfinite( points[v].z ) );
    }
}

TEST( SmileInspectorTests_LaplacianGingivaDeformer, DeformsStagesSideBySide )
{
    for ( const DataModel::GingivaDeformerType deformerType : cFollowingDeformerTypes )
    {
        SCOPED_TRACE( magic_enum::enum_name( deformerType ) );
        const auto zeroStage = makeWalledSphereZeroStage();
        ASSERT_TRUE( zeroStage.has_value() );
        const auto deformer = RealGingiva::makePreparedDeformer(
            deformerType, RealGingiva::DeformerParams{}, zeroStage->mesh, zeroStage->markup, zeroStage->basis );
        ASSERT_EQ( deformer->type(), deformerType );

        constexpr size_t cStageCount = 8;
        std::vector<DentalContainer<MR::AffineXf3f>> stageToothXfs;
        for ( size_t stage = 0; stage < cStageCount; ++stage )
            stageToothXfs.push_back( makeToothShift( MR::Vector3f( 0.25f * float( stage ), 0.f, 0.1f ) ) );

        std::vector<MR::VertCoords> oneByOne( cStageCount, zeroStage->mesh.points );
        for ( size_t stage = 0; stage < cStageCount; ++stage )
            ASSERT_TRUE( deformer->deformPoints( makeInput( *zeroStage, stageToothXfs[stage] ), oneByOne[stage] ) );

        // the solver is shared by the stages: built once, it only reads its factorization
        std::vector<MR::VertCoords> sideBySide( cStageCount, zeroStage->mesh.points );
        std::vector<char> succeeded( cStageCount, 0 );
        MR::ParallelFor(
            size_t( 0 ), cStageCount,
            [&]( const size_t stage )
            {
                succeeded[stage] =
                    deformer->deformPoints( makeInput( *zeroStage, stageToothXfs[stage] ), sideBySide[stage] )
                        .has_value();
            } );
        for ( size_t stage = 0; stage < cStageCount; ++stage )
        {
            ASSERT_TRUE( succeeded[stage] );
            for ( const MR::VertId v : zeroStage->mesh.topology.getValidVerts() )
                ASSERT_EQ( sideBySide[stage][v], oneByOne[stage][v] );
        }
    }
}

TEST( SmileInspectorTests_LaplacianGingivaDeformer, BaseRingFollowsTheTeethAndStaysOnItsPlane )
{
    for ( const DataModel::GingivaDeformerType deformerType : cFollowingDeformerTypes )
    {
        SCOPED_TRACE( magic_enum::enum_name( deformerType ) );
        const auto zeroStage = makeWalledSphereZeroStage();
        ASSERT_EQ( zeroStage.has_value() ? std::string{} : zeroStage.error(), std::string{} );
        const auto deformer = RealGingiva::makePreparedDeformer(
            deformerType, RealGingiva::DeformerParams{}, zeroStage->mesh, zeroStage->markup, zeroStage->basis );
        ASSERT_EQ( deformer->type(), deformerType );

        const MR::Vector3f shift( 3.f, 0.f, 0.f );
        const auto deformed = deformer->deform( makeInput( *zeroStage, makeToothShift( shift ) ) );
        ASSERT_TRUE( deformed.has_value() );
        EXPECT_TRUE( deformed->mesh.topology.findHoleRepresentiveEdges().empty() );

        // the only tooth owns the whole base, so the ring travels with it and never leaves its own plane
        const MR::VertBitSet baseVerts =
            MR::getIncidentVerts( zeroStage->mesh.topology, zeroStage->markup.exportRegions.bottom );
        ASSERT_TRUE( baseVerts.any() );
        for ( const MR::VertId v : baseVerts )
        {
            EXPECT_NEAR( deformed->mesh.points[v].z, cBaseLevel, 1e-3f );
            const MR::Vector3f travel = deformed->mesh.points[v] - zeroStage->mesh.points[v];
            EXPECT_NEAR( travel.x, shift.x, 1e-2f );
            EXPECT_NEAR( travel.y, shift.y, 1e-2f );
        }
    }
}

TEST( SmileInspectorTests_LaplacianGingivaDeformer, StaticDeformerIsTheFallback )
{
    for ( const DataModel::GingivaDeformerType deformerType : cFollowingDeformerTypes )
    {
        SCOPED_TRACE( magic_enum::enum_name( deformerType ) );
        const SphereZeroStage zeroStage = makeSphereZeroStage( 4 );

        // No patch at all: no ring to carry the gingiva by, and the static deformer has to stand in.
        const DataModel::RealGingivaMarkup emptyMarkup;
        const auto deformer = RealGingiva::makePreparedDeformer(
            deformerType, RealGingiva::DeformerParams{}, zeroStage.mesh, emptyMarkup, zeroStage.basis );
        ASSERT_TRUE( deformer );
        EXPECT_EQ( deformer->type(), DataModel::GingivaDeformerType::Static );

        const auto deformed = deformer->deform( makeInput( zeroStage, makeToothShift( { 0.f, 0.f, 3.f } ) ) );
        ASSERT_TRUE( deformed.has_value() );
        for ( const MR::VertId v : zeroStage.mesh.topology.getValidVerts() )
            EXPECT_NEAR( travelled( deformed->mesh, zeroStage, v ), 0.f, 1e-6f );
    }
}

namespace
{

// the deformer with none of the post-processing, as the surface solve alone leaves the gingiva
RealGingiva::DeformerParams makeSurfaceOnlyParams()
{
    RealGingiva::DeformerParams params;
    params.relayUnderTooth = false;
    params.untangle.enabled = false;
    params.rootClearance.enabled = false;
    params.baseClearance.enabled = false;
    return params;
}

MR::VertId findNearestVert( const MR::Mesh& mesh, const MR::Vector3f& position )
{
    MR::VertId nearest;
    float nearestDistanceSq = FLT_MAX;
    for ( const MR::VertId v : mesh.topology.getValidVerts() )
        if ( const float distanceSq = ( mesh.points[v] - position ).lengthSq(); distanceSq < nearestDistanceSq )
        {
            nearest = v;
            nearestDistanceSq = distanceSq;
        }
    return nearest;
}

// Folds the collar by hand: one vertex of it is pushed through the sphere, the rest of the surface stays as built.
class FoldingDeformer : public RealGingiva::GingivaDeformerBase
{
public:
    FoldingDeformer(
        const RealGingiva::DeformerParams& params, const MR::VertId foldedVert, const MR::Vector3f& push,
        MR::VertBitSet surfaceHeldVerts = {} )
      : GingivaDeformerBase( params ), foldedVert_( foldedVert ), push_( push ),
        surfaceHeldVertsToSet_( std::move( surfaceHeldVerts ) )
    {}
    virtual DataModel::GingivaDeformerType type() const override { return DataModel::GingivaDeformerType::Laplacian; }
protected:
    virtual MR::Expected<void> prepareSurface_(
        const MR::Mesh&, const DataModel::RealGingivaMarkup&, const DataModel::GingivaBasis&,
        const std::vector<RealGingiva::MarginRing>& ) override
    {
        surfaceHeldVerts_ = surfaceHeldVertsToSet_;
        return {};
    }
    virtual MR::Expected<void> deformSurfacePoints_(
        const DataModel::GingivaDeformerInput&, const std::vector<RealGingiva::RingMotion>&,
        MR::VertCoords& points ) const override
    {
        points[foldedVert_] += push_;
        return {};
    }
private:
    MR::VertId foldedVert_;
    MR::Vector3f push_;
    MR::VertBitSet surfaceHeldVertsToSet_;
};

} // namespace

TEST( SmileInspectorTests_GingivaPostProcessing, PatchUnderTheCrownIsLaidOutOverItsMovedRing )
{
    const SphereZeroStage zeroStage = makeSphereZeroStage( 12 );
    // the ring tilts with the tooth, and the laplacian, keeping the zero-stage shape, does not tilt the cap inside it
    DentalContainer<MR::AffineXf3f> targetToothXfs;
    targetToothXfs[cTooth] = MR::AffineXf3f::linear( MR::Matrix3f::rotation( MR::Vector3f::plusX(), 0.3f ) );
    const DataModel::GingivaDeformerInput input = makeInput( zeroStage, targetToothXfs );

    const RealGingiva::DeformerParams surfaceOnlyParams = makeSurfaceOnlyParams();
    const auto surfaceOnlyDeformer = RealGingiva::makePreparedDeformer(
        DataModel::GingivaDeformerType::Laplacian, surfaceOnlyParams, zeroStage.mesh, zeroStage.markup,
        zeroStage.basis );
    RealGingiva::DeformerParams relayParams = surfaceOnlyParams;
    relayParams.relayUnderTooth = true;
    const auto relayDeformer = RealGingiva::makePreparedDeformer(
        DataModel::GingivaDeformerType::Laplacian, relayParams, zeroStage.mesh, zeroStage.markup, zeroStage.basis );
    MR::VertCoords surfaceOnlyPoints = zeroStage.mesh.points;
    ASSERT_TRUE( surfaceOnlyDeformer->deformPoints( input, surfaceOnlyPoints ).has_value() );
    MR::VertCoords relaidPoints = zeroStage.mesh.points;
    ASSERT_TRUE( relayDeformer->deformPoints( input, relaidPoints ).has_value() );

    // inside the ring: the ring's displacement interpolated harmonically; everywhere else what the surface solve gave
    const MR::MeshTopology& topology = zeroStage.mesh.topology;
    const MR::VertBitSet patchInnerVerts = MR::getInnerVerts( topology, zeroStage.markup.underTooth[cTooth] );
    MR::VertCoords displacement( surfaceOnlyPoints.size() );
    for ( const MR::VertId v : topology.getValidVerts() )
        displacement[v] = surfaceOnlyPoints[v] - zeroStage.mesh.points[v];
    MR::positionVertsSmoothlySharpBd(
        topology, displacement, MR::PositionVertsSmoothlyParams{ .region = &patchInnerVerts } );
    size_t relaidVertCount = 0;
    for ( const MR::VertId v : topology.getValidVerts() )
    {
        if ( !patchInnerVerts.test( v ) )
        {
            EXPECT_EQ( relaidPoints[v], surfaceOnlyPoints[v] );
            continue;
        }
        EXPECT_NEAR( ( relaidPoints[v] - zeroStage.mesh.points[v] - displacement[v] ).length(), 0.f, 1e-3f );
        if ( ( relaidPoints[v] - surfaceOnlyPoints[v] ).length() > 1e-2f )
            ++relaidVertCount;
    }
    EXPECT_GT( relaidVertCount, 0u );
}

TEST( SmileInspectorTests_GingivaPostProcessing, PatchPushedThroughTheCollarIsCutOutOfIt )
{
    SphereZeroStage zeroStage = makeSphereZeroStage( 12 );
    const MR::FaceBitSet patch = zeroStage.markup.underTooth[cTooth];
    // as a built zero stage has it: the deformed mesh's crown region is where the patches are
    zeroStage.markup.exportRegions.crown = patch;
    // a patch vertex by the rim, pushed out past the collar: its faces run under the collar and come out through it
    const MR::VertId pushedVert =
        findNearestVert( zeroStage.mesh, cSphereRadius * MR::Vector3f( 0.f, 0.375f, 0.927f ).normalized() );
    ASSERT_TRUE( pushedVert.valid() );
    ASSERT_TRUE( MR::getInnerVerts( zeroStage.mesh.topology, patch ).test( pushedVert ) );
    const MR::Vector3f push( 0.f, 4.4f, -2.5f );
    RealGingiva::DeformerParams params = makeSurfaceOnlyParams();
    params.underToothFill = DataModel::UnderToothFill::Moved;
    params.cleanup.refillLongEdges = false;
    params.cleanup.fixSelfIntersections = true;
    FoldingDeformer pushing( params, pushedVert, push );
    ASSERT_TRUE( pushing.prepare( zeroStage.mesh, zeroStage.markup, zeroStage.basis ).has_value() );

    const DentalContainer<MR::AffineXf3f> targetToothXfs = makeToothShift( MR::Vector3f( 0.f, 0.f, 0.1f ) );
    const DataModel::GingivaDeformerInput input = makeInput( zeroStage, targetToothXfs );
    MR::Mesh pushedMesh = zeroStage.mesh;
    ASSERT_TRUE( pushing.deformPoints( input, pushedMesh.points ).has_value() );
    const auto pushedPairs = RealGingiva::findSelfIntersectingPairs( pushedMesh, zeroStage.markup.deformable );
    ASSERT_TRUE( pushedPairs.has_value() );
    const bool crossesTheCollar = std::ranges::any_of(
        *pushedPairs,
        [&]( const MR::FaceFace& pair ) { return patch.test( pair.aFace ) != patch.test( pair.bFace ); } );
    ASSERT_TRUE( crossesTheCollar );

    // the collar is the outer surface, kept: the patch crossing it is what is cut and filled anew
    const auto deformed = pushing.deform( input );
    ASSERT_TRUE( deformed.has_value() );
    EXPECT_TRUE( ( patch - deformed->mesh.topology.getValidFaces() ).any() );
    const auto pairsLeft = MR::findSelfCollidingTriangles( deformed->mesh );
    ASSERT_TRUE( pairsLeft.has_value() );
    EXPECT_TRUE( pairsLeft->empty() );
}

TEST( SmileInspectorTests_GingivaPostProcessing, FoldInTheCollarIsSolvedAgain )
{
    const SphereZeroStage zeroStage = makeSphereZeroStage( 12 );
    // a collar vertex on the way from the cap to the rim, pushed 3 mm into the sphere: the faces round it turn over
    const MR::VertId foldedVert =
        findNearestVert( zeroStage.mesh, cSphereRadius * MR::Vector3f( 0.f, 0.6f, 0.8f ).normalized() );
    ASSERT_TRUE( foldedVert.valid() );
    const MR::Vector3f push = -3.f * zeroStage.mesh.points[foldedVert].normalized();
    const MR::VertBitSet ringVerts = collectRingVerts( zeroStage.mesh, zeroStage.markup );
    ASSERT_FALSE( ringVerts.test( foldedVert ) );
    // a ring that moves at all, or the base leaves the gingiva as built and never gets to the fold
    const DentalContainer<MR::AffineXf3f> targetToothXfs = makeToothShift( { 0.f, 0.f, 1e-3f } );
    const DataModel::GingivaDeformerInput input = makeInput( zeroStage, targetToothXfs );

    const RealGingiva::DeformerParams surfaceOnlyParams = makeSurfaceOnlyParams();
    FoldingDeformer folding( surfaceOnlyParams, foldedVert, push );
    ASSERT_TRUE( folding.prepare( zeroStage.mesh, zeroStage.markup, zeroStage.basis ).has_value() );
    MR::VertCoords foldedPoints = zeroStage.mesh.points;
    ASSERT_TRUE( folding.deformPoints( input, foldedPoints ).has_value() );
    EXPECT_NEAR( ( foldedPoints[foldedVert] - zeroStage.mesh.points[foldedVert] ).length(), push.length(), 1e-4f );

    RealGingiva::DeformerParams untangleParams = surfaceOnlyParams;
    untangleParams.untangle.enabled = true;
    // the relax after the re-solve rounds the sphere off a little, which is not what this checks
    untangleParams.untangle.relaxIterations = 0;
    FoldingDeformer untangling( untangleParams, foldedVert, push );
    ASSERT_TRUE( untangling.prepare( zeroStage.mesh, zeroStage.markup, zeroStage.basis ).has_value() );
    MR::VertCoords untangledPoints = zeroStage.mesh.points;
    ASSERT_TRUE( untangling.deformPoints( input, untangledPoints ).has_value() );

    // nothing around the fold moved, so the re-solve lays the vertex back near where it was scanned
    EXPECT_LT( ( untangledPoints[foldedVert] - zeroStage.mesh.points[foldedVert] ).length(), 0.1f * push.length() );
    // the rings and the rim of the zone are held
    const MR::VertBitSet rimVerts = MR::getBoundaryVerts( zeroStage.mesh.topology, &zeroStage.markup.deformable );
    for ( const MR::VertId v : ringVerts | rimVerts )
        EXPECT_EQ( untangledPoints[v], foldedPoints[v] );
}

TEST( SmileInspectorTests_GingivaPostProcessing, UntanglingLeavesWhatTheSurfaceHoldsWhereItIs )
{
    const SphereZeroStage zeroStage = makeSphereZeroStage( 12 );
    const MR::MeshTopology& topology = zeroStage.mesh.topology;
    const MR::VertId foldedVert =
        findNearestVert( zeroStage.mesh, cSphereRadius * MR::Vector3f( 0.f, 0.6f, 0.8f ).normalized() );
    ASSERT_TRUE( foldedVert.valid() );
    const MR::Vector3f push = -3.f * zeroStage.mesh.points[foldedVert].normalized();
    // a neighbour of the fold stands for a distal anchor: the laplacian holds it, though it is neither ring nor rim
    const MR::VertId anchorVert = topology.dest( topology.edgeWithOrg( foldedVert ) );
    const MR::VertBitSet ringVerts = collectRingVerts( zeroStage.mesh, zeroStage.markup );
    const MR::VertBitSet rimVerts = MR::getBoundaryVerts( topology, &zeroStage.markup.deformable );
    ASSERT_FALSE( ringVerts.test( anchorVert ) || rimVerts.test( anchorVert ) );
    MR::VertBitSet anchorVerts( topology.vertSize() );
    anchorVerts.set( anchorVert );
    const DentalContainer<MR::AffineXf3f> targetToothXfs = makeToothShift( { 0.f, 0.f, 1e-3f } );
    const DataModel::GingivaDeformerInput input = makeInput( zeroStage, targetToothXfs );

    RealGingiva::DeformerParams untangleParams = makeSurfaceOnlyParams();
    untangleParams.untangle.enabled = true;
    // the re-solve alone lays a free neighbour back exactly where it was; it is the relax after it that moves it
    untangleParams.untangle.relaxIterations = 5;
    FoldingDeformer unanchored( untangleParams, foldedVert, push );
    ASSERT_TRUE( unanchored.prepare( zeroStage.mesh, zeroStage.markup, zeroStage.basis ).has_value() );
    MR::VertCoords unanchoredPoints = zeroStage.mesh.points;
    ASSERT_TRUE( unanchored.deformPoints( input, unanchoredPoints ).has_value() );
    // otherwise the re-solve moves the neighbour, and holding it would prove nothing
    ASSERT_GT( ( unanchoredPoints[anchorVert] - zeroStage.mesh.points[anchorVert] ).length(), 1e-3f );

    FoldingDeformer anchored( untangleParams, foldedVert, push, anchorVerts );
    ASSERT_TRUE( anchored.prepare( zeroStage.mesh, zeroStage.markup, zeroStage.basis ).has_value() );
    MR::VertCoords anchoredPoints = zeroStage.mesh.points;
    ASSERT_TRUE( anchored.deformPoints( input, anchoredPoints ).has_value() );
    EXPECT_EQ( anchoredPoints[anchorVert], zeroStage.mesh.points[anchorVert] );
}

TEST( SmileInspectorTests_GingivaPostProcessing, SliverOfTheScanIsNoFold )
{
    SphereZeroStage zeroStage = makeSphereZeroStage( 12 );
    const MR::MeshTopology& topology = zeroStage.mesh.topology;
    // a collar vertex laid all but onto its neighbour, as a scan leaves slivers here and there
    const MR::VertId pushedVert =
        findNearestVert( zeroStage.mesh, cSphereRadius * MR::Vector3f( 0.f, 0.6f, 0.8f ).normalized() );
    ASSERT_TRUE( pushedVert.valid() );
    const MR::VertId sliverVert = topology.dest( topology.edgeWithOrg( pushedVert ) );
    zeroStage.mesh.points[sliverVert] = zeroStage.mesh.points[pushedVert] +
        1e-5f * ( zeroStage.mesh.points[sliverVert] - zeroStage.mesh.points[pushedVert] ).normalized();
    zeroStage.mesh.invalidateCaches();
    // a twentieth of a millimetre: the sliver's edge grows hundredfold, the faces round it hardly change
    const MR::Vector3f push = 0.05f * zeroStage.mesh.points[pushedVert].normalized();
    const DentalContainer<MR::AffineXf3f> targetToothXfs = makeToothShift( { 0.f, 0.f, 1e-3f } );
    const DataModel::GingivaDeformerInput input = makeInput( zeroStage, targetToothXfs );

    const RealGingiva::DeformerParams surfaceOnlyParams = makeSurfaceOnlyParams();
    FoldingDeformer pushing( surfaceOnlyParams, pushedVert, push );
    ASSERT_TRUE( pushing.prepare( zeroStage.mesh, zeroStage.markup, zeroStage.basis ).has_value() );
    MR::VertCoords pushedPoints = zeroStage.mesh.points;
    ASSERT_TRUE( pushing.deformPoints( input, pushedPoints ).has_value() );

    RealGingiva::DeformerParams untangleParams = surfaceOnlyParams;
    untangleParams.untangle.enabled = true;
    FoldingDeformer untangling( untangleParams, pushedVert, push );
    ASSERT_TRUE( untangling.prepare( zeroStage.mesh, zeroStage.markup, zeroStage.basis ).has_value() );
    MR::VertCoords untangledPoints = zeroStage.mesh.points;
    ASSERT_TRUE( untangling.deformPoints( input, untangledPoints ).has_value() );
    size_t differingCount = 0;
    for ( const MR::VertId v : topology.getValidVerts() )
        if ( untangledPoints[v] != pushedPoints[v] )
            ++differingCount;
    EXPECT_EQ( differingCount, 0u );
}

TEST( SmileInspectorTests_GingivaPostProcessing, NothingFoldedIsLeftAsTheSurfaceSolveGaveIt )
{
    const SphereZeroStage zeroStage = makeSphereZeroStage( 12 );
    const DentalContainer<MR::AffineXf3f> targetToothXfs = makeToothShift( { 0.f, 0.f, 1.f } );
    const DataModel::GingivaDeformerInput input = makeInput( zeroStage, targetToothXfs );
    const RealGingiva::DeformerParams surfaceOnlyParams = makeSurfaceOnlyParams();
    RealGingiva::DeformerParams untangleParams = surfaceOnlyParams;
    untangleParams.untangle.enabled = true;
    const auto surfaceOnlyDeformer = RealGingiva::makePreparedDeformer(
        DataModel::GingivaDeformerType::Laplacian, surfaceOnlyParams, zeroStage.mesh, zeroStage.markup,
        zeroStage.basis );
    const auto untangleDeformer = RealGingiva::makePreparedDeformer(
        DataModel::GingivaDeformerType::Laplacian, untangleParams, zeroStage.mesh, zeroStage.markup, zeroStage.basis );
    MR::VertCoords surfaceOnlyPoints = zeroStage.mesh.points;
    ASSERT_TRUE( surfaceOnlyDeformer->deformPoints( input, surfaceOnlyPoints ).has_value() );
    MR::VertCoords untangledPoints = zeroStage.mesh.points;
    ASSERT_TRUE( untangleDeformer->deformPoints( input, untangledPoints ).has_value() );
    size_t differingCount = 0;
    for ( const MR::VertId v : zeroStage.mesh.topology.getValidVerts() )
        if ( untangledPoints[v] != surfaceOnlyPoints[v] )
            ++differingCount;
    EXPECT_EQ( differingCount, 0u );
}

TEST( SmileInspectorTests_GingivaPostProcessing, RootRaisedIntoTheGingivaIsCoveredAgain )
{
    const SphereZeroStage zeroStage = makeSphereZeroStage( 4 );
    // a root 2 mm under the top of the sphere, raised so that it sticks 1 mm out of it
    constexpr float cRootRadius = 2.f;
    const MR::Mesh root = MR::makeUVSphere( cRootRadius, 32, 16 );
    DentalContainer<const MR::Mesh*> toothMeshes;
    toothMeshes[cTooth] = &root;
    DentalContainer<MR::AffineXf3f> zeroStageToothXfs;
    zeroStageToothXfs[cTooth] = MR::AffineXf3f::translation( { 0.f, 0.f, cSphereRadius - cRootRadius - 2.f } );
    DentalContainer<MR::AffineXf3f> targetToothXfs;
    targetToothXfs[cTooth] = MR::AffineXf3f::translation( { 0.f, 0.f, cSphereRadius - cRootRadius + 1.f } );
    const DataModel::GingivaDeformerInput rootInput{
        .zeroStageMesh = zeroStage.mesh,
        .markup = zeroStage.markup,
        .basis = zeroStage.basis,
        .zeroStageToothXfs = zeroStageToothXfs,
        .targetToothXfs = targetToothXfs,
        .toothMeshes = &toothMeshes };

    constexpr float cMinClearance = 0.4f;
    MR::VertCoords points = zeroStage.mesh.points;
    const RealGingiva::RootClearanceStats stats = RealGingiva::keepClearOfRoots(
        rootInput, zeroStage.mesh.topology, zeroStage.mesh.topology.getValidVerts(), {}, {},
        { .minClearance = cMinClearance, .spreadRadius = 2.f, .iterations = 5 }, points );
    EXPECT_GT( stats.intrudedVertCount, 0 );
    EXPECT_EQ( stats.remainingVertCount, 0 );

    const MR::AffineXf3f targetToTooth = targetToothXfs[cTooth].inverse();
    for ( const MR::VertId v : zeroStage.mesh.topology.getValidVerts() )
    {
        const auto distance = MR::findSignedDistance( targetToTooth( points[v] ), root );
        ASSERT_TRUE( distance.has_value() );
        EXPECT_GT( distance->dist, cMinClearance - 0.01f );
        // the push spreads over the top of the sphere and never reaches its lower half
        if ( zeroStage.mesh.points[v].z < 0.f )
            EXPECT_EQ( points[v], zeroStage.mesh.points[v] );
    }
}

TEST( SmileInspectorTests_GingivaPostProcessing, UnderToothFillIsTheOnePreparedWith )
{
    const auto zeroStage = makeWalledSphereZeroStage();
    ASSERT_TRUE( zeroStage.has_value() );
    const MR::Vector3f shift( 1.f, 0.f, 0.5f );
    const DentalContainer<MR::AffineXf3f> targetToothXfs = makeToothShift( shift );
    const DataModel::GingivaDeformerInput input = makeInput( *zeroStage, targetToothXfs );
    const MR::FaceBitSet& zeroStagePatch = zeroStage->markup.underTooth[cTooth];
    RealGingiva::DeformerParams params = makeSurfaceOnlyParams();
    params.cleanup.refillLongEdges = false;
    params.cleanup.fixSelfIntersections = false;

    params.underToothFill = DataModel::UnderToothFill::FilledAnew;
    const auto refillingDeformer = RealGingiva::makePreparedDeformer(
        DataModel::GingivaDeformerType::Laplacian, params, zeroStage->mesh, zeroStage->markup, zeroStage->basis );
    ASSERT_EQ( refillingDeformer->underToothFill(), DataModel::UnderToothFill::FilledAnew );
    EXPECT_TRUE( refillingDeformer->changesTopology() );
    const auto refilled = refillingDeformer->deform( input );
    ASSERT_TRUE( refilled.has_value() );
    EXPECT_TRUE( refilled->mesh.topology.findHoleRepresentiveEdges().empty() );
    EXPECT_TRUE( ( refilled->mesh.topology.getValidFaces() & zeroStagePatch ).none() );
    EXPECT_TRUE( ( refilled->regions.crown & zeroStagePatch ).none() );
    EXPECT_TRUE( refilled->regions.crown.any() );
    // the new patch spans the moved ring, so it went along with the tooth
    const MR::VertBitSet crownVerts = MR::getIncidentVerts( refilled->mesh.topology, refilled->regions.crown );
    for ( const MR::VertId v : collectRingVerts( zeroStage->mesh, zeroStage->markup ) )
    {
        EXPECT_TRUE( crownVerts.test( v ) );
        EXPECT_NEAR( ( refilled->mesh.points[v] - zeroStage->mesh.points[v] - shift ).length(), 0.f, 1e-3f );
    }

    params.underToothFill = DataModel::UnderToothFill::Open;
    const auto openingDeformer = RealGingiva::makePreparedDeformer(
        DataModel::GingivaDeformerType::Laplacian, params, zeroStage->mesh, zeroStage->markup, zeroStage->basis );
    DataModel::GingivaDeformerInput onScreenInput = input;
    onScreenInput.isRealTime = true;
    const auto open = openingDeformer->deform( onScreenInput );
    ASSERT_TRUE( open.has_value() );
    EXPECT_EQ( open->mesh.topology.findHoleRepresentiveEdges().size(), 1u );
    EXPECT_TRUE( ( open->mesh.topology.getValidFaces() & zeroStagePatch ).none() );
    EXPECT_TRUE( open->regions.crown.none() );
    // left open on screen only: the stage baked or exported keeps the zero-stage fill under the crown
    const auto exported = openingDeformer->deform( input );
    ASSERT_TRUE( exported.has_value() );
    EXPECT_EQ( exported->mesh.topology, zeroStage->mesh.topology );

    params.underToothFill = DataModel::UnderToothFill::Moved;
    const auto movingDeformer = RealGingiva::makePreparedDeformer(
        DataModel::GingivaDeformerType::Laplacian, params, zeroStage->mesh, zeroStage->markup, zeroStage->basis );
    EXPECT_FALSE( movingDeformer->changesTopology() );
    const auto moved = movingDeformer->deform( input );
    ASSERT_TRUE( moved.has_value() );
    EXPECT_EQ( moved->mesh.topology, zeroStage->mesh.topology );
}

TEST( SmileInspectorTests_GingivaPostProcessing, StretchedCollarIsCutOutAndFilledAnew )
{
    const MR::Mesh zeroStageMesh = MR::makeUVSphere( cSphereRadius, 64, 32 );
    MR::Mesh deformed = zeroStageMesh;
    // one vertex dragged far out of the surface stretches every edge around it
    const MR::VertId draggedVert =
        findNearestVert( zeroStageMesh, cSphereRadius * MR::Vector3f( 0.6f, 0.f, 0.8f ).normalized() );
    ASSERT_TRUE( draggedVert.valid() );
    deformed.points[draggedVert] *= 1.6f;
    deformed.invalidateCaches();

    const RealGingiva::CollarCleanupParams params{
        .refillLongEdges = true,
        .longEdgeFactor = 3.f,
        .expandHops = 1,
        .edgeLength = 1.f,
        .relaxIterations = 5,
        .measuresLongestEdge = true };
    const auto cleanup =
        RealGingiva::cleanUpCollar( deformed, zeroStageMesh, zeroStageMesh.topology.getValidFaces(), {}, params );
    ASSERT_TRUE( cleanup.has_value() );
    EXPECT_GT( cleanup->longEdgeFaceCount, 0 );
    EXPECT_TRUE( cleanup->removedFaces.any() );
    EXPECT_TRUE( cleanup->newFaces.any() );
    EXPECT_FALSE( deformed.topology.hasVert( draggedVert ) );
    EXPECT_TRUE( deformed.topology.findHoleRepresentiveEdges().empty() );
    EXPECT_LT( cleanup->longestEdgeAfter, cleanup->longestEdgeBefore );
    for ( const MR::UndirectedEdgeId ue : MR::getIncidentEdges( deformed.topology, cleanup->newFaces ) )
        EXPECT_LT( deformed.edgeLength( ue ), 3.f * cSphereRadius / 4.f );
}

TEST( SmileInspectorTests_GingivaPostProcessing, CrossingTheScanAlreadyHadIsLeftAsScanned )
{
    MR::Mesh zeroStageMesh = MR::makeUVSphere( cSphereRadius, 64, 32 );
    // a vertex slid sideways past its neighbours: its faces cross theirs, as a scan sometimes does
    const MR::VertId slidVert =
        findNearestVert( zeroStageMesh, cSphereRadius * MR::Vector3f( 0.6f, 0.f, 0.8f ).normalized() );
    ASSERT_TRUE( slidVert.valid() );
    zeroStageMesh.points[slidVert] += MR::Vector3f( 0.f, 3.f, 0.f );
    zeroStageMesh.invalidateCaches();
    const MR::FaceBitSet allFaces = zeroStageMesh.topology.getValidFaces();
    const auto zeroStagePairs = RealGingiva::findSelfIntersectingPairs( zeroStageMesh, allFaces );
    ASSERT_TRUE( zeroStagePairs.has_value() );
    ASSERT_FALSE( zeroStagePairs->empty() );

    const RealGingiva::CollarCleanupParams params{ .expandHops = 1, .edgeLength = 1.f };
    const auto nothingNew = RealGingiva::findNewSelfIntersections( zeroStageMesh, allFaces, *zeroStagePairs );
    ASSERT_TRUE( nothingNew.has_value() );
    EXPECT_TRUE( nothingNew->none() );
    MR::Mesh keptAsScanned = zeroStageMesh;
    const auto leftAlone = RealGingiva::cleanUpCollar( keptAsScanned, zeroStageMesh, allFaces, *nothingNew, params );
    ASSERT_TRUE( leftAlone.has_value() );
    EXPECT_TRUE( leftAlone->removedFaces.none() );
    EXPECT_EQ( keptAsScanned.topology, zeroStageMesh.topology );

    // the same crossing made by the deformation is cut out and filled anew
    const auto allNew = RealGingiva::findNewSelfIntersections( zeroStageMesh, allFaces, {} );
    ASSERT_TRUE( allNew.has_value() );
    MR::Mesh deformed = zeroStageMesh;
    const auto cutOut = RealGingiva::cleanUpCollar( deformed, zeroStageMesh, allFaces, *allNew, params );
    ASSERT_TRUE( cutOut.has_value() );
    EXPECT_GT( cutOut->selfIntersectingFaceCount, 0 );
    EXPECT_TRUE( cutOut->removedFaces.any() );
}

TEST( SmileInspectorTests_GingivaPostProcessing, NewCrossingOfFacesTheScanHadCrossingOthersIsFound )
{
    MR::Mesh mesh = MR::makeUVSphere( cSphereRadius, 64, 32 );
    const MR::VertId slidVert = findNearestVert( mesh, cSphereRadius * MR::Vector3f( 0.6f, 0.f, 0.8f ).normalized() );
    ASSERT_TRUE( slidVert.valid() );
    mesh.points[slidVert] += MR::Vector3f( 0.f, 3.f, 0.f );
    mesh.invalidateCaches();
    const MR::FaceBitSet allFaces = mesh.topology.getValidFaces();
    const auto pairs = RealGingiva::findSelfIntersectingPairs( mesh, allFaces );
    ASSERT_TRUE( pairs.has_value() );
    // a crossing both of whose faces cross others too: the scan is taken to have had all crossings but this one
    std::map<MR::FaceId, int> pairCountOfFace;
    for ( const MR::FaceFace& pair : *pairs )
    {
        ++pairCountOfFace[pair.aFace];
        ++pairCountOfFace[pair.bFace];
    }
    const auto newPair = std::ranges::find_if(
        *pairs, [&]( const MR::FaceFace& pair )
        { return pairCountOfFace[pair.aFace] > 1 && pairCountOfFace[pair.bFace] > 1; } );
    ASSERT_NE( newPair, pairs->end() );
    std::vector<MR::FaceFace> zeroStagePairs = *pairs;
    std::erase( zeroStagePairs, *newPair );

    const auto newSelfIntersections = RealGingiva::findNewSelfIntersections( mesh, allFaces, zeroStagePairs );
    ASSERT_TRUE( newSelfIntersections.has_value() );
    EXPECT_EQ( newSelfIntersections->count(), 2u );
    EXPECT_TRUE( newSelfIntersections->test( newPair->aFace ) );
    EXPECT_TRUE( newSelfIntersections->test( newPair->bFace ) );
}

TEST( SmileInspectorTests_GingivaPostProcessing, LaterPassTakesOnlyTheCrossingsOfTheFill )
{
    MR::Mesh mesh = MR::makeUVSphere( cSphereRadius, 64, 32 );
    const MR::VertId slidVert = findNearestVert( mesh, cSphereRadius * MR::Vector3f( 0.6f, 0.f, 0.8f ).normalized() );
    ASSERT_TRUE( slidVert.valid() );
    mesh.points[slidVert] += MR::Vector3f( 0.f, 3.f, 0.f );
    mesh.invalidateCaches();
    const MR::FaceBitSet allFaces = mesh.topology.getValidFaces();
    const auto pairs = RealGingiva::findSelfIntersectingPairs( mesh, allFaces );
    ASSERT_TRUE( pairs.has_value() );
    std::map<MR::FaceId, int> pairCountOfFace;
    for ( const MR::FaceFace& pair : *pairs )
    {
        ++pairCountOfFace[pair.aFace];
        ++pairCountOfFace[pair.bFace];
    }
    const auto pairOfTheFill = std::ranges::find_if(
        *pairs, [&]( const MR::FaceFace& pair )
        { return pairCountOfFace[pair.aFace] > 1 && pairCountOfFace[pair.bFace] > 1; } );
    ASSERT_NE( pairOfTheFill, pairs->end() );
    const MR::FaceId fillFace = pairOfTheFill->aFace;
    const MR::FaceId partnerFace = pairOfTheFill->bFace;
    MR::FaceBitSet fill( mesh.topology.faceSize() );
    fill.set( fillFace );

    // with nothing on the zero stage, a crossing of the fill is taken whole and any other crossing is not
    const auto allNew = RealGingiva::findNewCrossingsOfFill( mesh, allFaces, {}, fill );
    ASSERT_TRUE( allNew.has_value() );
    MR::FaceBitSet facesCrossingTheFill( mesh.topology.faceSize() );
    for ( const MR::FaceFace& pair : *pairs )
        if ( pair.aFace == fillFace || pair.bFace == fillFace )
            facesCrossingTheFill.set( pair.aFace ).set( pair.bFace );
    EXPECT_EQ( *allNew, facesCrossingTheFill );
    EXPECT_LT( allNew->count(), pairCountOfFace.size() );

    // a crossing with a fold the scan already had is not taken: the fold stays, so the fill would cross it again
    std::vector<MR::FaceFace> zeroStagePairs = *pairs;
    std::erase_if(
        zeroStagePairs, [&]( const MR::FaceFace& pair ) { return pair.aFace == fillFace || pair.bFace == fillFace; } );
    const MR::FaceBitSet scanFoldFaces = RealGingiva::facesInPairs( zeroStagePairs );
    ASSERT_TRUE( scanFoldFaces.test( partnerFace ) );
    const auto overAFold = RealGingiva::findNewCrossingsOfFill( mesh, allFaces, zeroStagePairs, fill );
    ASSERT_TRUE( overAFold.has_value() );
    MR::FaceBitSet facesCrossingTheFillOffTheFold( mesh.topology.faceSize() );
    for ( const MR::FaceFace& pair : *pairs )
    {
        const MR::FaceId otherFace = pair.aFace == fillFace ? pair.bFace : pair.aFace;
        if ( ( pair.aFace == fillFace || pair.bFace == fillFace ) && !scanFoldFaces.test( otherFace ) )
            facesCrossingTheFillOffTheFold.set( pair.aFace ).set( pair.bFace );
    }
    EXPECT_EQ( *overAFold, facesCrossingTheFillOffTheFold );
    EXPECT_FALSE( overAFold->test( partnerFace ) );
}

TEST( SmileInspectorTests_GingivaPostProcessing, LaterPassCutGrowsOverNoFoldOfTheScan )
{
    MR::Mesh zeroStageMesh = MR::makeUVSphere( cSphereRadius, 64, 32 );
    const MR::VertId slidVert =
        findNearestVert( zeroStageMesh, cSphereRadius * MR::Vector3f( 0.6f, 0.f, 0.8f ).normalized() );
    ASSERT_TRUE( slidVert.valid() );
    zeroStageMesh.points[slidVert] += MR::Vector3f( 0.f, 3.f, 0.f );
    zeroStageMesh.invalidateCaches();
    const MR::FaceBitSet allFaces = zeroStageMesh.topology.getValidFaces();
    const auto pairs = RealGingiva::findSelfIntersectingPairs( zeroStageMesh, allFaces );
    ASSERT_TRUE( pairs.has_value() );
    ASSERT_FALSE( pairs->empty() );
    // one face of the fold stands for the fill of the pass before; the rest of the fold the scan already had
    const MR::FaceId fillFace = pairs->front().aFace;
    MR::FaceBitSet fill( zeroStageMesh.topology.faceSize() );
    fill.set( fillFace );
    std::vector<MR::FaceFace> zeroStagePairs = *pairs;
    std::erase_if(
        zeroStagePairs, [&]( const MR::FaceFace& pair ) { return pair.aFace == fillFace || pair.bFace == fillFace; } );
    // the fill's own face stands for what a later pass found crossing elsewhere
    const MR::FaceBitSet crossings = fill;
    const MR::FaceBitSet scanFoldFaces = RealGingiva::facesInPairs( zeroStagePairs ) - fill;

    MR::Mesh unguarded = zeroStageMesh;
    const auto unguardedCleanup = RealGingiva::cleanUpCollar(
        unguarded, zeroStageMesh, allFaces, crossings, { .expandHops = 2, .edgeLength = 1.f } );
    ASSERT_TRUE( unguardedCleanup.has_value() );
    // the widened cut reaches the fold: what the guard is for
    ASSERT_TRUE( unguardedCleanup->removedFaces.intersects( scanFoldFaces ) );

    MR::Mesh guarded = zeroStageMesh;
    const auto guardedCleanup = RealGingiva::cleanUpCollar(
        guarded, zeroStageMesh, allFaces, crossings,
        { .expandHops = 2, .edgeLength = 1.f, .keptFaces = &scanFoldFaces } );
    ASSERT_TRUE( guardedCleanup.has_value() );
    EXPECT_FALSE( guardedCleanup->removedFaces.intersects( scanFoldFaces ) );
}

TEST( SmileInspectorTests_GingivaPostProcessing, NarrowZoneIsNotTakenWholeAsAThinStrip )
{
    const MR::Mesh zeroStageMesh = MR::makeUVSphere( cSphereRadius, 64, 32 );
    MR::Mesh deformed = zeroStageMesh;
    const MR::VertId draggedVert = findNearestVert( zeroStageMesh, MR::Vector3f( cSphereRadius, 0.f, 0.f ) );
    ASSERT_TRUE( draggedVert.valid() );
    deformed.points[draggedVert] *= 1.6f;
    deformed.invalidateCaches();
    // a band round the equator a couple of faces wide: all of it is thinner than the strip hops
    MR::FaceBitSet band( zeroStageMesh.topology.faceSize() );
    for ( const MR::FaceId f : zeroStageMesh.topology.getValidFaces() )
        band.set( f, std::abs( zeroStageMesh.triCenter( f ).z ) < 1.f );
    ASSERT_GT( band.count(), 100u );

    const RealGingiva::CollarCleanupParams params{
        .refillLongEdges = true,
        .longEdgeFactor = 3.f,
        .expandHops = 1,
        .stripHops = 2,
        .edgeLength = 0.25f,
        .fill = { .edgeLength = 0.25f } };
    const auto cleanup = RealGingiva::cleanUpCollar( deformed, zeroStageMesh, band, {}, params );
    ASSERT_TRUE( cleanup.has_value() );
    // taken whole, the band would close into a ring with two rims, and the cut would be dropped
    EXPECT_TRUE( cleanup->removedFaces.any() );
    EXPECT_LT( cleanup->removedFaces.count(), band.count() / 2 );
}

TEST( SmileInspectorTests_GingivaPostProcessing, EachFillTakesTheMarkingOfItsOwnCut )
{
    const MR::Mesh zeroStageMesh = MR::makeUVSphere( cSphereRadius, 64, 32 );
    MR::Mesh deformed = zeroStageMesh;
    // two vertices on opposite sides dragged far out: two cuts, only the first of them in the marked region
    const MR::Vector3f markedCenter = cSphereRadius * MR::Vector3f( 0.6f, 0.f, 0.8f ).normalized();
    const MR::Vector3f unmarkedCenter = -markedCenter;
    for ( const MR::Vector3f& center : { markedCenter, unmarkedCenter } )
    {
        const MR::VertId draggedVert = findNearestVert( zeroStageMesh, center );
        ASSERT_TRUE( draggedVert.valid() );
        deformed.points[draggedVert] *= 1.6f;
    }
    deformed.invalidateCaches();
    constexpr float cMarkingRadius = 4.f;
    MR::FaceBitSet marking( zeroStageMesh.topology.faceSize() );
    for ( const MR::FaceId f : zeroStageMesh.topology.getValidFaces() )
        marking.set( f, ( zeroStageMesh.triCenter( f ) - markedCenter ).length() < cMarkingRadius );

    const RealGingiva::CollarCleanupParams params{
        .refillLongEdges = true,
        .longEdgeFactor = 3.f,
        .expandHops = 1,
        .edgeLength = 0.5f,
        .fill = { .edgeLength = 0.5f },
        .inheritedMarkings = { &marking } };
    const auto cleanup =
        RealGingiva::cleanUpCollar( deformed, zeroStageMesh, zeroStageMesh.topology.getValidFaces(), {}, params );
    ASSERT_TRUE( cleanup.has_value() );
    ASSERT_TRUE( cleanup->newFaces.any() );
    size_t markedFillFaceCount = 0;
    for ( const MR::FaceId f : deformed.topology.getValidFaces() )
    {
        const MR::Vector3f triCenter = deformed.triCenter( f );
        // the fill of the marked cut and the halves of the marked faces its edges split stay marked
        if ( ( triCenter - markedCenter ).length() < cMarkingRadius - 1.f )
            EXPECT_TRUE( MR::contains( marking, f ) );
        // the fill of the other cut does not take a marking its cut never had
        if ( ( triCenter - unmarkedCenter ).length() < cMarkingRadius )
            EXPECT_FALSE( MR::contains( marking, f ) );
        if ( cleanup->newFaces.test( f ) && MR::contains( marking, f ) )
            ++markedFillFaceCount;
    }
    EXPECT_GT( markedFillFaceCount, 0u );
    EXPECT_TRUE( ( marking & cleanup->removedFaces ).none() );
}

TEST( SmileInspectorTests_GingivaPostProcessing, CutAtTheEdgeOfTheZoneSplitsNothingBeyondIt )
{
    const MR::Mesh zeroStageMesh = MR::makeUVSphere( cSphereRadius, 64, 32 );
    // the upper half is the zone, the lower one stands for the wall below the cutting line
    MR::FaceBitSet zone( zeroStageMesh.topology.faceSize() );
    for ( const MR::FaceId f : zeroStageMesh.topology.getValidFaces() )
        if ( zeroStageMesh.triCenter( f ).z > 0.f )
            zone.set( f );
    const MR::FaceBitSet wallFaces = zeroStageMesh.topology.getValidFaces() - zone;
    MR::Mesh deformed = zeroStageMesh;
    // a vertex on the line between them dragged far stretches the zone's edges along it
    const MR::VertId draggedVert = findNearestVert( zeroStageMesh, MR::Vector3f( cSphereRadius, 0.f, 0.f ) );
    ASSERT_TRUE( draggedVert.valid() );
    deformed.points[draggedVert] += MR::Vector3f( 0.f, 0.f, 4.f );
    deformed.invalidateCaches();

    const RealGingiva::CollarCleanupParams params{
        .refillLongEdges = true,
        .longEdgeFactor = 3.f,
        .expandHops = 1,
        .edgeLength = 0.5f,
        .relaxIterations = 5,
        .fill = { .edgeLength = 0.5f } };
    const auto cleanup = RealGingiva::cleanUpCollar( deformed, zeroStageMesh, zone, {}, params );
    ASSERT_TRUE( cleanup.has_value() );
    ASSERT_TRUE( cleanup->removedFaces.any() );
    // every face of the wall is still there, and every face made since is the fill's own
    EXPECT_EQ( deformed.topology.getValidFaces() & wallFaces, wallFaces );
    for ( MR::FaceId f( zeroStageMesh.topology.faceSize() ); f < deformed.topology.faceSize(); ++f )
        if ( deformed.topology.hasFace( f ) )
            EXPECT_TRUE( cleanup->newFaces.test( f ) );
}

TEST( SmileInspectorTests_GingivaPostProcessing, NewSpikeIsCutOutAndFilledAnew )
{
    const MR::Mesh zeroStageMesh = MR::makeUVSphere( cSphereRadius, 64, 32 );
    MR::Mesh deformed = zeroStageMesh;
    const MR::VertId foldedVert =
        findNearestVert( zeroStageMesh, cSphereRadius * MR::Vector3f( 0.6f, 0.f, 0.8f ).normalized() );
    ASSERT_TRUE( foldedVert.valid() );
    // slid sideways past its neighbours, the vertex folds some of its faces back over the others
    deformed.points[foldedVert] += MR::Vector3f( 0.f, 3.f, 0.f );
    deformed.invalidateCaches();
    const MR::FaceBitSet allFaces = zeroStageMesh.topology.getValidFaces();

    // neither stretched edges nor self-intersections are looked for, so only the spike can be cut out
    RealGingiva::CollarCleanupParams params{ .expandHops = 1, .edgeLength = 1.f, .relaxIterations = 5 };
    MR::Mesh spikeKept = deformed;
    const auto spikeOff = RealGingiva::cleanUpCollar( spikeKept, zeroStageMesh, allFaces, {}, params );
    ASSERT_TRUE( spikeOff.has_value() );
    EXPECT_EQ( spikeOff->spikeFaceCount, 0 );
    EXPECT_EQ( spikeKept.topology, deformed.topology );

    params.spikeAngleDeg = 120.f;
    // the same fold already on the zero stage is the scan's own, not a spike the deformation made
    MR::Mesh foldedOnZeroStage = deformed;
    const auto alreadyFolded = RealGingiva::cleanUpCollar( foldedOnZeroStage, deformed, allFaces, {}, params );
    ASSERT_TRUE( alreadyFolded.has_value() );
    EXPECT_EQ( alreadyFolded->spikeFaceCount, 0 );
    EXPECT_EQ( foldedOnZeroStage.topology, deformed.topology );

    const auto cleanup = RealGingiva::cleanUpCollar( deformed, zeroStageMesh, allFaces, {}, params );
    ASSERT_TRUE( cleanup.has_value() );
    EXPECT_GT( cleanup->spikeFaceCount, 0 );
    EXPECT_FALSE( deformed.topology.hasVert( foldedVert ) );
    EXPECT_TRUE( deformed.topology.findHoleRepresentiveEdges().empty() );
    const float spikeCos = std::cos( 120.f * MR::PI_F / 180.f );
    for ( const MR::UndirectedEdgeId ue : MR::getInnerEdges( deformed.topology, cleanup->newFaces ) )
        EXPECT_GT( deformed.dihedralAngleCos( ue ), spikeCos );
}

namespace
{

struct CutAndFillFaceCounts
{
    size_t cutFaceCount = 0;
    size_t fillFaceCount = 0;
};

// the cleanup of a stretched cut whose every fill face must have joined `crownFaces`
CutAndFillFaceCounts cleanUpUnderCrown(
    const MR::Mesh& deformed, const MR::Mesh& zeroStageMesh, const float crownEdgeLength, MR::FaceBitSet& crownFaces )
{
    MR::Mesh cleaned = deformed;
    const RealGingiva::CollarCleanupParams params{
        .refillLongEdges = true,
        .longEdgeFactor = 3.f,
        .crownEdgeLength = crownEdgeLength,
        .expandHops = 1,
        .edgeLength = 0.25f,
        .fill = { .edgeLength = 0.25f },
        .crownFaces = &crownFaces };
    const auto cleanup =
        RealGingiva::cleanUpCollar( cleaned, zeroStageMesh, zeroStageMesh.topology.getValidFaces(), {}, params );
    EXPECT_TRUE( cleanup.has_value() );
    if ( !cleanup )
        return {};
    EXPECT_TRUE( ( cleanup->newFaces - crownFaces ).none() );
    return { .cutFaceCount = cleanup->removedFaces.count(), .fillFaceCount = cleanup->newFaces.count() };
}

} // namespace

TEST( SmileInspectorTests_GingivaPostProcessing, CutMostlyUnderACrownIsFilledAsACrownPatch )
{
    const MR::Mesh zeroStageMesh = MR::makeUVSphere( cSphereRadius, 64, 32 );
    MR::Mesh deformed = zeroStageMesh;
    const MR::Vector3f crownCenter = cSphereRadius * MR::Vector3f( 0.6f, 0.f, 0.8f ).normalized();
    const MR::VertId draggedVert = findNearestVert( zeroStageMesh, crownCenter );
    ASSERT_TRUE( draggedVert.valid() );
    deformed.points[draggedVert] *= 1.6f;
    deformed.invalidateCaches();
    MR::FaceBitSet crownPatch( zeroStageMesh.topology.faceSize() );
    for ( const MR::FaceId f : zeroStageMesh.topology.getValidFaces() )
        crownPatch.set( f, ( zeroStageMesh.triCenter( f ) - crownCenter ).length() < 4.f );

    MR::FaceBitSet crownFacesAtCollarLength = crownPatch;
    MR::FaceBitSet crownFacesAtCrownLength = crownPatch;
    const CutAndFillFaceCounts atCollarLength =
        cleanUpUnderCrown( deformed, zeroStageMesh, 0.f, crownFacesAtCollarLength );
    const CutAndFillFaceCounts atCrownLength =
        cleanUpUnderCrown( deformed, zeroStageMesh, 1.f, crownFacesAtCrownLength );
    // the same cut, so fewer faces come only from a coarser split
    EXPECT_EQ( atCrownLength.cutFaceCount, atCollarLength.cutFaceCount );
    EXPECT_GT( atCrownLength.fillFaceCount, 0u );
    EXPECT_LT( atCrownLength.fillFaceCount, atCollarLength.fillFaceCount );
}

TEST( SmileInspectorTests_GingivaPostProcessing, CutMostlyOutsideACrownIsFilledAsCollar )
{
    const MR::Mesh zeroStageMesh = MR::makeUVSphere( cSphereRadius, 64, 32 );
    MR::Mesh deformed = zeroStageMesh;
    const MR::VertId draggedVert =
        findNearestVert( zeroStageMesh, cSphereRadius * MR::Vector3f( 0.6f, 0.f, 0.8f ).normalized() );
    ASSERT_TRUE( draggedVert.valid() );
    deformed.points[draggedVert] *= 1.6f;
    deformed.invalidateCaches();
    // one face of the cut is under a crown, the rest of it is collar
    const MR::FaceId crownFace = zeroStageMesh.topology.left( zeroStageMesh.topology.edgeWithOrg( draggedVert ) );
    ASSERT_TRUE( crownFace.valid() );
    MR::FaceBitSet crownFaces( zeroStageMesh.topology.faceSize() );
    crownFaces.set( crownFace );

    const RealGingiva::CollarCleanupParams params{
        .refillLongEdges = true,
        .longEdgeFactor = 3.f,
        .expandHops = 1,
        .edgeLength = 0.25f,
        .fill = { .edgeLength = 0.25f },
        .crownFaces = &crownFaces };
    const auto cleanup =
        RealGingiva::cleanUpCollar( deformed, zeroStageMesh, zeroStageMesh.topology.getValidFaces(), {}, params );
    ASSERT_TRUE( cleanup.has_value() );
    ASSERT_TRUE( cleanup->removedFaces.test( crownFace ) );
    EXPECT_TRUE( cleanup->newFaces.any() );
    EXPECT_TRUE( ( cleanup->newFaces & crownFaces ).none() );
    EXPECT_FALSE( MR::contains( crownFaces, crownFace ) );
}

TEST( SmileInspectorTests_GingivaPostProcessing, CrownFillAtTheEdgeOfTheZoneSplitsNothingOutsideIt )
{
    const MR::Mesh zeroStageMesh = MR::makeUVSphere( cSphereRadius, 64, 32 );
    MR::Mesh deformed = zeroStageMesh;
    const MR::Vector3f crownCenter = cSphereRadius * MR::Vector3f( 0.6f, 0.f, 0.8f ).normalized();
    const MR::VertId draggedVert = findNearestVert( zeroStageMesh, crownCenter );
    ASSERT_TRUE( draggedVert.valid() );
    deformed.points[draggedVert] *= 1.6f;
    deformed.invalidateCaches();
    // the zone is the crown patch alone, so a cut widened over all of it has its rim on faces outside the zone
    MR::FaceBitSet zone( zeroStageMesh.topology.faceSize() );
    for ( const MR::FaceId f : zeroStageMesh.topology.getValidFaces() )
        zone.set( f, ( zeroStageMesh.triCenter( f ) - crownCenter ).length() < 2.5f );
    MR::FaceBitSet crownFaces = zone;
    const MR::FaceBitSet facesOutsideZone = zeroStageMesh.topology.getValidFaces() - zone;
    const double areaOutsideZoneBefore = deformed.area( facesOutsideZone );

    const RealGingiva::CollarCleanupParams params{
        .refillLongEdges = true,
        .longEdgeFactor = 3.f,
        .expandHops = 8,
        .edgeLength = 0.25f,
        .fill = { .edgeLength = 0.25f, .splitsRim = true },
        .crownFaces = &crownFaces };
    const auto cleanup = RealGingiva::cleanUpCollar( deformed, zeroStageMesh, zone, {}, params );
    ASSERT_TRUE( cleanup.has_value() );
    ASSERT_TRUE( cleanup->newFaces.any() );
    EXPECT_TRUE( ( cleanup->newFaces - crownFaces ).none() );
    // a face outside the zone split by the fill would hand part of its area to a new face
    EXPECT_NEAR( deformed.area( facesOutsideZone ), areaOutsideZoneBefore, 1e-6 * areaOutsideZoneBefore );
}

namespace
{

float meanTravel( const MR::VertCoords& points, const MR::VertCoords& zeroStagePoints, const MR::VertBitSet& verts )
{
    double travel = 0.;
    for ( const MR::VertId v : verts )
        travel += ( points[v] - zeroStagePoints[v] ).length();
    return verts.any() ? float( travel / double( verts.count() ) ) : 0.f;
}

// How far the collar vertices went off their carry, as shares of the ring's farthest travel; infinite if one is not
// finite.
struct CollarOffCarry
{
    bool ringFinite = true; // every ring vertex is finite, so the shares below are measured against a real travel
    float ringTravel = 0.f; // the farthest any ring vertex travelled, mm
    float furthestPastRing = 0.f; // the collar's farthest travel
    float furthestPastCarry = 0.f; // travel beyond what the tooth, moved rigidly, would give the vertex
    float furthestAgainstCarry = 0.f; // travel against the direction the tooth would carry the vertex in
};

void takeLarger( float& largest, const float candidate )
{
    largest = std::isfinite( candidate ) ? std::max( largest, candidate ) : FLT_MAX;
}

CollarOffCarry measureCollarOffCarry(
    const SphereZeroStage& zeroStage, const MR::AffineXf3f& toothXf, const MR::VertCoords& points,
    const MR::VertBitSet& ringVerts, const MR::VertBitSet& collarVerts )
{
    CollarOffCarry offCarry;
    for ( const MR::VertId v : ringVerts )
    {
        const float ringVertTravel = ( points[v] - zeroStage.mesh.points[v] ).length();
        offCarry.ringFinite = offCarry.ringFinite && std::isfinite( ringVertTravel );
        takeLarger( offCarry.ringTravel, ringVertTravel );
    }
    for ( const MR::VertId v : collarVerts )
    {
        const MR::Vector3f zeroStagePoint = zeroStage.mesh.points[v];
        const MR::Vector3f carried = toothXf( zeroStagePoint ) - zeroStagePoint;
        const MR::Vector3f travel = points[v] - zeroStagePoint;
        takeLarger( offCarry.furthestPastRing, travel.length() / offCarry.ringTravel );
        takeLarger( offCarry.furthestPastCarry, ( travel.length() - carried.length() ) / offCarry.ringTravel );
        if ( carried.lengthSq() > 0.f )
            takeLarger( offCarry.furthestAgainstCarry, -dot( travel, carried.normalized() ) / offCarry.ringTravel );
    }
    return offCarry;
}

} // namespace

// the collar is carried between its ring and the rim, so no part of it goes further than the tooth would carry it
TEST( SmileInspectorTests_LaplacianGingivaDeformer, CollarGoesNoFurtherThanItsToothWouldCarryIt )
{
    const MR::Vector3f marginRingCenter( 0.f, 0.f, cSphereRadius * cPatchCosine );
    const std::vector<std::pair<std::string, MR::AffineXf3f>> toothMotions{
        { "shift sideways", MR::AffineXf3f::translation( MR::Vector3f( 3.f, 0.f, 0.f ) ) },
        { "extrusion", MR::AffineXf3f::translation( MR::Vector3f( 0.f, 0.f, 1.5f ) ) },
        { "intrusion", MR::AffineXf3f::translation( MR::Vector3f( 0.f, 0.f, -1.5f ) ) },
        { "derotation",
          MR::AffineXf3f::xfAround( MR::Matrix3f::rotation( MR::Vector3f::plusZ(), 0.3f ), marginRingCenter ) },
        { "tip",
          MR::AffineXf3f::xfAround( MR::Matrix3f::rotation( MR::Vector3f::plusX(), 0.2f ), marginRingCenter ) } };
    const std::vector<std::pair<std::string, RealGingiva::DeformerParams>> paramSets{
        { "surface solve", makeSurfaceOnlyParams() }, { "post-processed", RealGingiva::DeformerParams{} } };

    for ( const int collarHops : { 3, 12 } )
    {
        const SphereZeroStage zeroStage = makeSphereZeroStage( collarHops );
        for ( const DataModel::GingivaDeformerType deformerType : cFollowingDeformerTypes )
            for ( const auto& [paramsName, params] : paramSets )
            {
                SCOPED_TRACE(
                    fmt::format(
                        "{}, a collar of {} rows, {}", magic_enum::enum_name( deformerType ), collarHops,
                        paramsName ) );
                const auto deformer = RealGingiva::makeDeformer( deformerType, params );
                ASSERT_TRUE( deformer->prepare( zeroStage.mesh, zeroStage.markup, zeroStage.basis ).has_value() );
                const MR::VertBitSet ringVerts = collectRingVerts( zeroStage.mesh, zeroStage.markup );
                const MR::VertBitSet collarVerts =
                    MR::getIncidentVerts( zeroStage.mesh.topology, zeroStage.markup.deformable ) -
                    MR::getIncidentVerts( zeroStage.mesh.topology, zeroStage.markup.underTooth[cTooth] );
                ASSERT_TRUE( collarVerts.any() );
                // a surface solve carries the collar between a ring and a rim it holds, and no further than the ring
                const bool solvesTheSurface = deformerType != DataModel::GingivaDeformerType::FollowNearestTeeth;

                for ( const auto& [motionName, toothXf] : toothMotions )
                {
                    DentalContainer<MR::AffineXf3f> targetToothXfs;
                    targetToothXfs[cTooth] = toothXf;
                    const auto deformed = deformer->deform( makeInput( zeroStage, targetToothXfs ) );
                    ASSERT_TRUE( deformed.has_value() );
                    const CollarOffCarry offCarry =
                        measureCollarOffCarry( zeroStage, toothXf, deformed->mesh.points, ringVerts, collarVerts );
                    ASSERT_TRUE( offCarry.ringFinite ) << motionName;
                    ASSERT_GT( offCarry.ringTravel, 0.5f ) << motionName;
                    EXPECT_LE( offCarry.furthestPastCarry, 0.02f ) << motionName;
                    EXPECT_LE( offCarry.furthestAgainstCarry, 0.02f ) << motionName;
                    if ( solvesTheSurface )
                        EXPECT_LE( offCarry.furthestPastRing, 1.02f ) << motionName;
                }
            }
    }
}

TEST( SmileInspectorTests_LaplacianGingivaDeformer, CuttingLineFollowsTheTeethThroughTheWall )
{
    const auto zeroStage = makeWalledSphereZeroStage();
    ASSERT_TRUE( zeroStage.has_value() );
    const MR::MeshTopology& topology = zeroStage->mesh.topology;
    const MR::VertBitSet cuttingLineVerts = MR::getIncidentVerts( topology, zeroStage->markup.deformable ) &
        MR::getIncidentVerts( topology, zeroStage->markup.exportRegions.wall );
    ASSERT_TRUE( cuttingLineVerts.any() );
    const MR::Vector3f shift( 3.f, 0.f, 0.f );
    const DentalContainer<MR::AffineXf3f> targetToothXfs = makeToothShift( shift );
    const DataModel::GingivaDeformerInput input = makeInput( *zeroStage, targetToothXfs );

    for ( const DataModel::GingivaDeformerType deformerType : cFollowingDeformerTypes )
    {
        SCOPED_TRACE( magic_enum::enum_name( deformerType ) );
        RealGingiva::DeformerParams params = makeSurfaceOnlyParams();
        params.cleanup.refillLongEdges = false;
        params.cleanup.fixSelfIntersections = false;
        params.cutLineFollowsTeeth = false;
        const auto heldLineDeformer = RealGingiva::makePreparedDeformer(
            deformerType, params, zeroStage->mesh, zeroStage->markup, zeroStage->basis );
        params.cutLineFollowsTeeth = true;
        const auto followingLineDeformer = RealGingiva::makePreparedDeformer(
            deformerType, params, zeroStage->mesh, zeroStage->markup, zeroStage->basis );
        ASSERT_EQ( followingLineDeformer->type(), deformerType );

        MR::VertCoords heldLinePoints = zeroStage->mesh.points;
        ASSERT_TRUE( heldLineDeformer->deformPoints( input, heldLinePoints ).has_value() );
        MR::VertCoords followingLinePoints = zeroStage->mesh.points;
        ASSERT_TRUE( followingLineDeformer->deformPoints( input, followingLinePoints ).has_value() );

        // solved alone, the scan's edge holds the line; solved down the wall, the line goes a good part of the way
        const float heldLineTravel = meanTravel( heldLinePoints, zeroStage->mesh.points, cuttingLineVerts );
        const float followingLineTravel = meanTravel( followingLinePoints, zeroStage->mesh.points, cuttingLineVerts );
        EXPECT_GT( followingLineTravel, 0.2f * shift.length() );
        EXPECT_GT( followingLineTravel, heldLineTravel + 0.1f * shift.length() );

        // the base ring is the follower's either way: on its own plane, carried by the only tooth
        for ( const MR::VertId v : MR::getIncidentVerts( topology, zeroStage->markup.exportRegions.bottom ) )
        {
            EXPECT_NEAR( followingLinePoints[v].z, cBaseLevel, 1e-3f );
            EXPECT_NEAR( followingLinePoints[v].x - zeroStage->mesh.points[v].x, shift.x, 1e-2f );
        }
        for ( const MR::VertId v : topology.getValidVerts() )
            ASSERT_TRUE( std::isfinite( followingLinePoints[v].x ) && std::isfinite( followingLinePoints[v].z ) );
    }
}

namespace
{

// the largest jump of the base's displacement from one vertex of its ring to the next
float largestBaseJump(
    const MR::MeshTopology& topology, const MR::FaceBitSet& bottom, const MR::VertCoords& zeroStagePoints,
    const MR::VertCoords& points )
{
    float largestJump = 0.f;
    for ( const MR::EdgeLoop& loop : MR::findLeftBoundary( topology, bottom ) )
        for ( const MR::EdgeId e : loop )
        {
            const MR::VertId from = topology.org( e );
            const MR::VertId to = topology.dest( e );
            const MR::Vector3f jump = ( points[to] - zeroStagePoints[to] ) - ( points[from] - zeroStagePoints[from] );
            largestJump = std::max( largestJump, jump.length() );
        }
    return largestJump;
}

} // namespace

TEST( SmileInspectorTests_LaplacianGingivaDeformer, BaseMovesSmoothlyUnderTwoTeethMovingApart )
{
    auto zeroStage = makeWalledSphereZeroStage();
    ASSERT_TRUE( zeroStage.has_value() );
    // the cap split into two crowns side by side, which then move apart
    const ToothID otherTooth = ToothID::fromFdi( 21 );
    const MR::FaceBitSet cap = zeroStage->markup.underTooth[cTooth];
    MR::FaceBitSet leftHalf( cap.size() );
    for ( const MR::FaceId f : cap )
        if ( zeroStage->mesh.triCenter( f ).x < 0.f )
            leftHalf.set( f );
    zeroStage->markup.underTooth[cTooth] = cap - leftHalf;
    zeroStage->markup.underTooth[otherTooth] = leftHalf;
    zeroStage->zeroStageToothXfs[otherTooth] = MR::AffineXf3f{};
    DentalContainer<MR::AffineXf3f> targetToothXfs;
    targetToothXfs[cTooth] = MR::AffineXf3f::translation( { 2.f, 0.f, 0.f } ) *
        MR::AffineXf3f::linear( MR::Matrix3f::rotation( MR::Vector3f::plusY(), 0.3f ) );
    targetToothXfs[otherTooth] = MR::AffineXf3f::translation( { -2.f, 0.f, 0.f } ) *
        MR::AffineXf3f::linear( MR::Matrix3f::rotation( MR::Vector3f::plusY(), -0.3f ) );
    const DataModel::GingivaDeformerInput input = makeInput( *zeroStage, targetToothXfs );

    for ( const DataModel::GingivaDeformerType deformerType : cFollowingDeformerTypes )
    {
        SCOPED_TRACE( magic_enum::enum_name( deformerType ) );
        RealGingiva::DeformerParams params = makeSurfaceOnlyParams();
        params.cleanup.refillLongEdges = false;
        params.cleanup.fixSelfIntersections = false;
        params.baseSmoothingRadius = 0.f;
        const auto roughDeformer = RealGingiva::makePreparedDeformer(
            deformerType, params, zeroStage->mesh, zeroStage->markup, zeroStage->basis );
        params.baseSmoothingRadius = 4.f;
        const auto smoothDeformer = RealGingiva::makePreparedDeformer(
            deformerType, params, zeroStage->mesh, zeroStage->markup, zeroStage->basis );
        MR::VertCoords roughPoints = zeroStage->mesh.points;
        ASSERT_TRUE( roughDeformer->deformPoints( input, roughPoints ).has_value() );
        MR::VertCoords smoothPoints = zeroStage->mesh.points;
        ASSERT_TRUE( smoothDeformer->deformPoints( input, smoothPoints ).has_value() );

        const MR::MeshTopology& topology = zeroStage->mesh.topology;
        const MR::FaceBitSet& bottom = zeroStage->markup.exportRegions.bottom;
        const float roughJump = largestBaseJump( topology, bottom, zeroStage->mesh.points, roughPoints );
        const float smoothJump = largestBaseJump( topology, bottom, zeroStage->mesh.points, smoothPoints );
        EXPECT_LT( smoothJump, roughJump );
        // the bottom keeps facing the way it did: no face of it turned over
        for ( const MR::FaceId f : bottom )
            EXPECT_GT(
                MR::dot(
                    MR::dirDblArea( topology, smoothPoints, f ),
                    MR::dirDblArea( topology, zeroStage->mesh.points, f ) ),
                0.f );
        // and it stays on its plane
        for ( const MR::VertId v : MR::getIncidentVerts( topology, bottom ) )
            EXPECT_NEAR( smoothPoints[v].z, cBaseLevel, 1e-3f );
    }
}

namespace
{

// How far the edges around the inner vertices of the region stretched or shrank, relative to their zero-stage length.
double meanEdgeStrain( const MR::Mesh& zeroStageMesh, const MR::VertCoords& points, const MR::FaceBitSet& region )
{
    double strainSum = 0.;
    size_t edgeCount = 0;
    for ( const MR::VertId v : MR::getInnerVerts( zeroStageMesh.topology, region ) )
        for ( const MR::EdgeId e : MR::orgRing( zeroStageMesh.topology, v ) )
        {
            const MR::VertId neighbour = zeroStageMesh.topology.dest( e );
            const float zeroStageLength = ( zeroStageMesh.points[v] - zeroStageMesh.points[neighbour] ).length();
            strainSum += std::abs( ( points[v] - points[neighbour] ).length() - zeroStageLength ) / zeroStageLength;
            ++edgeCount;
        }
    return edgeCount > 0 ? strainSum / double( edgeCount ) : 0.;
}

// the collar's mean edge strain after the crown turns 30 degrees; nothing if the deformer fell back or failed
std::optional<double> collarStrainOnARotation(
    const SphereZeroStage& zeroStage, const DataModel::GingivaDeformerType deformerType )
{
    RealGingiva::DeformerParams params = makeSurfaceOnlyParams();
    params.cleanup.refillLongEdges = false;
    params.cleanup.fixSelfIntersections = false;
    DentalContainer<MR::AffineXf3f> targetToothXfs;
    targetToothXfs[cTooth] = MR::AffineXf3f::linear( MR::Matrix3f::rotation( MR::Vector3f::plusX(), MR::PI_F / 6.f ) );
    const auto deformer =
        RealGingiva::makePreparedDeformer( deformerType, params, zeroStage.mesh, zeroStage.markup, zeroStage.basis );
    MR::VertCoords points = zeroStage.mesh.points;
    if ( deformer->type() != deformerType || !deformer->deformPoints( makeInput( zeroStage, targetToothXfs ), points ) )
        return std::nullopt;
    return meanEdgeStrain( zeroStage.mesh, points, zeroStage.markup.deformable - zeroStage.markup.underTooth[cTooth] );
}

} // namespace

TEST( SmileInspectorTests_ArapGingivaDeformer, KeepsMoreOfTheScanThanTheLaplacianOnARotation )
{
    const auto zeroStage = makeWalledSphereZeroStage();
    ASSERT_TRUE( zeroStage.has_value() );
    const auto laplacianStrain = collarStrainOnARotation( *zeroStage, DataModel::GingivaDeformerType::Laplacian );
    const auto arapStrain = collarStrainOnARotation( *zeroStage, DataModel::GingivaDeformerType::Arap );
    ASSERT_TRUE( laplacianStrain && arapStrain );
    ASSERT_GT( *laplacianStrain, 0. );
    EXPECT_LT( *arapStrain, *laplacianStrain );
}

TEST( SmileInspectorTests_ArapGingivaDeformer, KeepsMoreOfTheScanThanTheRingBlendingItStartsFrom )
{
    const auto zeroStage = makeWalledSphereZeroStage();
    ASSERT_TRUE( zeroStage.has_value() );
    const auto nearestTeethStrain =
        collarStrainOnARotation( *zeroStage, DataModel::GingivaDeformerType::FollowNearestTeeth );
    const auto arapStrain = collarStrainOnARotation( *zeroStage, DataModel::GingivaDeformerType::Arap );
    ASSERT_TRUE( nearestTeethStrain && arapStrain );
    ASSERT_GT( *nearestTeethStrain, 0. );
    EXPECT_LT( *arapStrain, *nearestTeethStrain );
}

namespace
{

MR::Vector3f rippledPlatePoint( const size_t column, const size_t row )
{
    const float x = 0.5f * float( column );
    const float y = 0.5f * float( row );
    return MR::Vector3f( x, y, 0.03f * std::sin( 1.3f * x ) * std::cos( 1.1f * y ) );
}

} // namespace

TEST( SmileInspectorTests_ArapGingivaDeformer, NearlyFlatScanMovesNoFurtherThanTheCrownCarriesIt )
{
    // a plate 20 mm across with ripples of 30 um: the one-rings are nearly flat, which a careless rotation fit inflates
    const auto plate = MR::makeRegularGridMesh( 41, 41, []( size_t, size_t ) { return true; }, rippledPlatePoint );
    ASSERT_TRUE( plate.has_value() );
    SphereZeroStage zeroStage;
    zeroStage.mesh = *plate;
    const MR::Vector3f crownCenter( 10.f, 10.f, 0.f );
    MR::FaceBitSet patch( zeroStage.mesh.topology.faceSize() );
    MR::FaceBitSet deformable( zeroStage.mesh.topology.faceSize() );
    for ( const MR::FaceId f : zeroStage.mesh.topology.getValidFaces() )
    {
        const MR::Vector3f triCenter = zeroStage.mesh.triCenter( f );
        const float distanceToCrown = MR::Vector2f( triCenter.x - crownCenter.x, triCenter.y - crownCenter.y ).length();
        patch.set( f, distanceToCrown < 2.5f );
        deformable.set( f, distanceToCrown < 8.f );
    }
    zeroStage.markup.underTooth[cTooth] = patch;
    zeroStage.markup.deformable = deformable;
    setUpBasisAndTooth( zeroStage );

    RealGingiva::DeformerParams params = makeSurfaceOnlyParams();
    params.cleanup.refillLongEdges = false;
    params.cleanup.fixSelfIntersections = false;
    // the crown turns about its own axis and shifts: no point of the plate need travel further than the crown carries
    // it
    DentalContainer<MR::AffineXf3f> targetToothXfs;
    targetToothXfs[cTooth] = MR::AffineXf3f::translation( MR::Vector3f( 1.f, 0.f, 0.5f ) ) *
        MR::AffineXf3f::xfAround( MR::Matrix3f::rotation( MR::Vector3f::plusZ(), 0.2f ), crownCenter );
    float longestToothTravel = 0.f;
    for ( const MR::VertId v : MR::getIncidentVerts( zeroStage.mesh.topology, deformable ) )
        longestToothTravel = std::max(
            longestToothTravel,
            ( targetToothXfs[cTooth]( zeroStage.mesh.points[v] ) - zeroStage.mesh.points[v] ).length() );

    const auto deformer = RealGingiva::makePreparedDeformer(
        DataModel::GingivaDeformerType::Arap, params, zeroStage.mesh, zeroStage.markup, zeroStage.basis );
    ASSERT_EQ( deformer->type(), DataModel::GingivaDeformerType::Arap );
    MR::VertCoords points = zeroStage.mesh.points;
    ASSERT_TRUE( deformer->deformPoints( makeInput( zeroStage, targetToothXfs ), points ).has_value() );
    float longestTravel = 0.f;
    for ( const MR::VertId v : zeroStage.mesh.topology.getValidVerts() )
    {
        ASSERT_TRUE( std::isfinite( points[v].x ) && std::isfinite( points[v].y ) && std::isfinite( points[v].z ) );
        longestTravel = std::max( longestTravel, ( points[v] - zeroStage.mesh.points[v] ).length() );
    }
    EXPECT_LT( longestTravel, longestToothTravel + 0.05f );
}

namespace
{

MR::Vector3f flatPlatePoint( const size_t column, const size_t row )
{
    return MR::Vector3f( 0.5f * float( column ), 0.5f * float( row ), 0.f );
}

// a plate 30 by 10 mm with three crowns in a row: the middle tooth is missing, and its neighbours close the space
struct GapClosingPlate
{
    SphereZeroStage zeroStage;
    std::vector<RealGingiva::MarginRing> rings;
    size_t missingRingIndex = 0;
    DentalContainer<MR::AffineXf3f> targetToothXfs;
};

GapClosingPlate makeGapClosingPlate()
{
    GapClosingPlate plate;
    SphereZeroStage& zeroStage = plate.zeroStage;
    zeroStage.mesh = *MR::makeRegularGridMesh( 61, 21, []( size_t, size_t ) { return true; }, flatPlatePoint );
    zeroStage.basis.occlusalDir = MR::Vector3f::plusZ();
    zeroStage.basis.facialDir = MR::Vector3f::plusY();
    const std::array teeth{ ToothID::fromFdi( 44 ), ToothID::fromFdi( 45 ), ToothID::fromFdi( 46 ) };
    const std::array crownXs{ 6.f, 15.f, 24.f };
    const MR::MeshTopology& topology = zeroStage.mesh.topology;
    MR::FaceBitSet deformable( topology.faceSize() );
    for ( size_t toothIndex = 0; toothIndex < teeth.size(); ++toothIndex )
    {
        MR::FaceBitSet patch( topology.faceSize() );
        for ( const MR::FaceId f : topology.getValidFaces() )
        {
            const MR::Vector3f triCenter = zeroStage.mesh.triCenter( f );
            patch.set( f, MR::Vector2f( triCenter.x - crownXs[toothIndex], triCenter.y - 5.f ).length() < 2.f );
            deformable.set( f, triCenter.x > 1.f && triCenter.x < 29.f && triCenter.y > 1.f && triCenter.y < 9.f );
        }
        zeroStage.markup.underTooth[teeth[toothIndex]] = patch;
        zeroStage.zeroStageToothXfs[teeth[toothIndex]] = MR::AffineXf3f{};
    }
    zeroStage.markup.deformable = deformable;
    plate.targetToothXfs[teeth[0]] = MR::AffineXf3f::translation( MR::Vector3f( 3.f, 0.f, 0.f ) );
    plate.targetToothXfs[teeth[2]] = MR::AffineXf3f::translation( MR::Vector3f( -3.f, 0.f, 0.f ) );
    plate.rings = RealGingiva::collectMarginRings( topology, zeroStage.markup.underTooth );
    for ( size_t ringIndex = 0; ringIndex < plate.rings.size(); ++ringIndex )
        if ( plate.rings[ringIndex].tooth == teeth[1] )
            plate.missingRingIndex = ringIndex;
    return plate;
}

// how much more the edges at the ring of the missing tooth are stretched than on the zero stage, the worst of them
float longestStretchAtTheMissingRing( const GapClosingPlate& plate, const MR::VertCoords& points )
{
    const MR::Mesh& zeroStageMesh = plate.zeroStage.mesh;
    float longestStretch = 0.f;
    for ( const MR::VertId v : plate.rings[plate.missingRingIndex].verts )
        for ( const MR::EdgeId e : MR::orgRing( zeroStageMesh.topology, v ) )
        {
            const MR::VertId neighbour = zeroStageMesh.topology.dest( e );
            const float restLength = ( zeroStageMesh.points[neighbour] - zeroStageMesh.points[v] ).length();
            longestStretch = std::max( longestStretch, ( points[neighbour] - points[v] ).length() / restLength );
        }
    return longestStretch;
}

} // namespace

TEST( SmileInspectorTests_RingMotionBlending, GingivaAroundTheRingOfAMissingToothGoesAlongWithIt )
{
    const GapClosingPlate plate = makeGapClosingPlate();
    const SphereZeroStage& zeroStage = plate.zeroStage;
    const RealGingiva::SurfaceSolveSetup solve =
        RealGingiva::setUpSurfaceSolve( zeroStage.mesh, zeroStage.markup, zeroStage.basis, plate.rings, 0.f, false );
    RealGingiva::RingMotionBlending ringBlending;
    ASSERT_TRUE( ringBlending.prepare( zeroStage.mesh.points, plate.rings, solve ).has_value() );

    const auto motions = RealGingiva::computeRingMotions(
        plate.rings, zeroStage.zeroStageToothXfs, plate.targetToothXfs, zeroStage.mesh.points );
    ASSERT_TRUE( motions[plate.missingRingIndex].gapBlend.has_value() );
    MR::VertCoords points = zeroStage.mesh.points;
    ringBlending.apply( zeroStage.mesh.points, motions, points );
    // the ring closes up with the space, and the gingiva next to it goes along instead of tearing off it
    EXPECT_LT( longestStretchAtTheMissingRing( plate, points ), 1.5f );
}

namespace
{

// the plate after a deform, with the untangling on or off
MR::VertCoords deformPlate(
    const GapClosingPlate& plate, const DataModel::GingivaDeformerType deformerType,
    const RealGingiva::DeformerParams& params, const DentalContainer<MR::AffineXf3f>& targetToothXfs )
{
    const SphereZeroStage& zeroStage = plate.zeroStage;
    const auto deformer =
        RealGingiva::makePreparedDeformer( deformerType, params, zeroStage.mesh, zeroStage.markup, zeroStage.basis );
    EXPECT_EQ( deformer->type(), deformerType );
    MR::VertCoords points = zeroStage.mesh.points;
    EXPECT_TRUE( deformer->deformPoints( makeInput( zeroStage, targetToothXfs ), points ).has_value() );
    return points;
}

} // namespace

TEST( SmileInspectorTests_GingivaPostProcessing, UntanglingLeavesTheDistalAnchorsWhereTheyAre )
{
    const GapClosingPlate plate = makeGapClosingPlate();
    const SphereZeroStage& zeroStage = plate.zeroStage;
    const MR::MeshTopology& topology = zeroStage.mesh.topology;
    RealGingiva::DeformerParams untangleParams = makeSurfaceOnlyParams();
    untangleParams.untangle.enabled = true;
    untangleParams.distalAnchorOffset = 1.f;
    RealGingiva::DeformerParams surfaceOnlyParams = untangleParams;
    surfaceOnlyParams.untangle.enabled = false;
    const MR::VertBitSet distalAnchors =
        RealGingiva::setUpSurfaceSolve(
            zeroStage.mesh, zeroStage.markup, zeroStage.basis, plate.rings, untangleParams.distalAnchorOffset, false )
            .verts.distalAnchors;
    ASSERT_TRUE( distalAnchors.any() );
    MR::VertBitSet nearAnchorVerts = distalAnchors;
    MR::expand( topology, nearAnchorVerts, 3 );
    nearAnchorVerts -= distalAnchors;
    // the last crown alone runs over the anchors behind it, the other two stay: the collar between them folds
    DentalContainer<MR::AffineXf3f> targetToothXfs = zeroStage.zeroStageToothXfs;
    targetToothXfs[ToothID::fromFdi( 46 )] = MR::AffineXf3f::translation( MR::Vector3f( 3.f, 0.f, 0.f ) );
    for ( const DataModel::GingivaDeformerType deformerType : cFollowingDeformerTypes )
    {
        SCOPED_TRACE( magic_enum::enum_name( deformerType ) );
        const MR::VertCoords untangledPoints = deformPlate( plate, deformerType, untangleParams, targetToothXfs );
        const MR::VertCoords surfacePoints = deformPlate( plate, deformerType, surfaceOnlyParams, targetToothXfs );
        // otherwise the anchors staying put would prove nothing
        const size_t untangledNearAnchorCount = std::ranges::count_if(
            nearAnchorVerts, [&]( const MR::VertId v ) { return untangledPoints[v] != surfacePoints[v]; } );
        ASSERT_GT( untangledNearAnchorCount, 0u );
        for ( const MR::VertId v : distalAnchors )
            EXPECT_EQ( untangledPoints[v], zeroStage.mesh.points[v] );
    }
}

TEST( SmileInspectorTests_GingivaDeformerBase, RefusesToDeformUnlessPrepared )
{
    const SphereZeroStage zeroStage = makeSphereZeroStage( 12 );
    SphereZeroStage ringlessZeroStage = zeroStage;
    ringlessZeroStage.markup.underTooth = {};
    const DentalContainer<MR::AffineXf3f> targetToothXfs = makeToothShift( MR::Vector3f::plusZ() );
    const DataModel::GingivaDeformerInput input = makeInput( zeroStage, targetToothXfs );
    for ( const DataModel::GingivaDeformerType deformerType : cFollowingDeformerTypes )
    {
        SCOPED_TRACE( magic_enum::enum_name( deformerType ) );
        const auto deformer = RealGingiva::makeDeformer( deformerType, RealGingiva::DeformerParams{} );
        MR::VertCoords points = zeroStage.mesh.points;
        EXPECT_FALSE( deformer->deformPoints( input, points ).has_value() );

        ASSERT_TRUE( deformer->prepare( zeroStage.mesh, zeroStage.markup, zeroStage.basis ).has_value() );
        ASSERT_TRUE( deformer->deformPoints( input, points ).has_value() );
        // a prepare that fails leaves no deformer of the zero stage before it behind
        ASSERT_FALSE( deformer->prepare( ringlessZeroStage.mesh, ringlessZeroStage.markup, ringlessZeroStage.basis )
                          .has_value() );
        points = zeroStage.mesh.points;
        const auto deformed = deformer->deformPoints( input, points );
        ASSERT_FALSE( deformed.has_value() );
        EXPECT_EQ( deformed.error(), "The gingiva deformer was not prepared" );
    }
}

TEST( SmileInspectorTests_LaplacianGingivaDeformer, GingivaAroundTheRingOfAMissingToothClosesUpWithoutASeam )
{
    const GapClosingPlate plate = makeGapClosingPlate();
    const SphereZeroStage& zeroStage = plate.zeroStage;
    for ( const DataModel::GingivaDeformerType deformerType : cFollowingDeformerTypes )
    {
        SCOPED_TRACE( magic_enum::enum_name( deformerType ) );
        const auto deformer = RealGingiva::makePreparedDeformer(
            deformerType, makeSurfaceOnlyParams(), zeroStage.mesh, zeroStage.markup, zeroStage.basis );
        ASSERT_EQ( deformer->type(), deformerType );
        MR::VertCoords points = zeroStage.mesh.points;
        ASSERT_TRUE( deformer->deformPoints( makeInput( zeroStage, plate.targetToothXfs ), points ).has_value() );
        EXPECT_LT( longestStretchAtTheMissingRing( plate, points ), 1.5f );
    }
}

namespace
{

constexpr std::array cRowOfCrownXs{ 6.f, 15.f, 24.f, 33.f };
const std::array cRowOfTeeth{
    ToothID::fromFdi( 14 ), ToothID::fromFdi( 13 ), ToothID::fromFdi( 12 ), ToothID::fromFdi( 11 ) };

// A flat scan 40 by 10 mm with four crowns in a row, its edge walled down to a base 8 mm below.
MR::Expected<SphereZeroStage> makeWalledPlateZeroStage()
{
    SphereZeroStage zeroStage;
    zeroStage.mesh = *MR::makeRegularGridMesh( 81, 21, []( size_t, size_t ) { return true; }, flatPlatePoint );
    const MR::FaceBitSet scanFaces = zeroStage.mesh.topology.getValidFaces();
    auto boundaryVerts = GingivaWallBuilder::getSingleBoundaryVertsOrdered( zeroStage.mesh );
    if ( !boundaryVerts )
        return MR::unexpected( boundaryVerts.error() );
    std::vector<MR::Vector3f> baseRing( boundaryVerts->size() );
    for ( size_t i = 0; i < boundaryVerts->size(); ++i )
    {
        const MR::Vector3f& boundaryPoint = zeroStage.mesh.points[( *boundaryVerts )[i]];
        baseRing[i] = MR::Vector3f( boundaryPoint.x, boundaryPoint.y, cBaseLevel );
    }
    GingivaWallBuilder::WallParams wallParams;
    wallParams.verticalResolution = 10;
    auto wall = GingivaWallBuilder::appendWallToBottomRing( zeroStage.mesh, *boundaryVerts, baseRing, wallParams );
    if ( !wall )
        return MR::unexpected( wall.error() );

    const MR::MeshTopology& topology = zeroStage.mesh.topology;
    MR::FaceBitSet crowns( topology.faceSize() );
    for ( size_t toothIdx = 0; toothIdx < cRowOfTeeth.size(); ++toothIdx )
    {
        MR::FaceBitSet patch( topology.faceSize() );
        for ( const MR::FaceId f : scanFaces )
        {
            const MR::Vector3f triCenter = zeroStage.mesh.triCenter( f );
            patch.set( f, MR::Vector2f( triCenter.x - cRowOfCrownXs[toothIdx], triCenter.y - 5.f ).length() < 2.f );
        }
        crowns |= patch;
        zeroStage.markup.underTooth[cRowOfTeeth[toothIdx]] = patch;
        zeroStage.zeroStageToothXfs[cRowOfTeeth[toothIdx]] = MR::AffineXf3f{};
    }
    zeroStage.markup.exportRegions.crown = crowns;
    zeroStage.markup.exportRegions.wall = wall->wall;
    zeroStage.markup.exportRegions.bottom = wall->bottom;
    zeroStage.markup.deformable = scanFaces;
    zeroStage.markup.bottomOcclusalLevel = cBaseLevel;
    zeroStage.basis.occlusalDir = MR::Vector3f::plusZ();
    zeroStage.basis.facialDir = MR::Vector3f::plusY();
    return zeroStage;
}

// The share of the moved crown's shift that the vertices carry along it, on average.
float meanShareOfShift(
    const MR::VertCoords& zeroStagePoints, const MR::VertCoords& points, const MR::VertBitSet& verts,
    const MR::Vector3f& shift )
{
    double shareSum = 0.;
    for ( const MR::VertId v : verts )
        shareSum += dot( points[v] - zeroStagePoints[v], shift ) / shift.lengthSq();
    return verts.any() ? float( shareSum / double( verts.count() ) ) : 0.f;
}

MR::VertBitSet collectFacialVertsUnder(
    const MR::VertCoords& points, const MR::VertBitSet& verts, const float crownX, const float minY, const float minZ,
    const float maxZ )
{
    MR::VertBitSet nearbyVerts( verts.size() );
    for ( const MR::VertId v : verts )
        nearbyVerts.set(
            v,
            std::abs( points[v].x - crownX ) < 1.f && points[v].y > minY && points[v].z >= minZ &&
                points[v].z <= maxZ );
    return nearbyVerts;
}

} // namespace

TEST( SmileInspectorTests_LaplacianGingivaDeformer, WallUnderAMovedCrownFollowsIt )
{
    const auto zeroStage = makeWalledPlateZeroStage();
    ASSERT_TRUE( zeroStage.has_value() );
    const MR::MeshTopology& topology = zeroStage->mesh.topology;
    const MR::Vector3f shift( 0.f, 3.f, 0.f );
    // a tooth left out of the targets counts as missing and goes with its neighbours, so the others stand still
    DentalContainer<MR::AffineXf3f> targetToothXfs = zeroStage->zeroStageToothXfs;
    targetToothXfs[cRowOfTeeth[1]] = MR::AffineXf3f::translation( shift );
    const DataModel::GingivaDeformerInput input = makeInput( *zeroStage, targetToothXfs );
    const MR::VertBitSet baseVerts = MR::getIncidentVerts( topology, zeroStage->markup.exportRegions.bottom );
    const MR::VertBitSet wallVerts = MR::getIncidentVerts( topology, zeroStage->markup.exportRegions.wall ) - baseVerts;
    const MR::VertCoords& zeroStagePoints = zeroStage->mesh.points;
    // on the cheek side, under the moved crown and under the one three teeth away; the wall half way down
    const MR::VertBitSet ownBaseVerts =
        collectFacialVertsUnder( zeroStagePoints, baseVerts, cRowOfCrownXs[1], 9.f, -9.f, 0.f );
    const MR::VertBitSet farBaseVerts =
        collectFacialVertsUnder( zeroStagePoints, baseVerts, cRowOfCrownXs[3], 9.f, -9.f, 0.f );
    const MR::VertBitSet ownWallVerts =
        collectFacialVertsUnder( zeroStagePoints, wallVerts, cRowOfCrownXs[1], 9.f, -5.f, -3.f );
    const MR::VertBitSet farWallVerts =
        collectFacialVertsUnder( zeroStagePoints, wallVerts, cRowOfCrownXs[3], 9.f, -5.f, -3.f );
    ASSERT_TRUE( ownBaseVerts.any() && farBaseVerts.any() && ownWallVerts.any() && farWallVerts.any() );

    for ( const DataModel::GingivaDeformerType deformerType : cFollowingDeformerTypes )
    {
        SCOPED_TRACE( magic_enum::enum_name( deformerType ) );
        RealGingiva::DeformerParams params = makeSurfaceOnlyParams();
        params.cleanup.refillLongEdges = false;
        params.cleanup.fixSelfIntersections = false;
        const auto deformer = RealGingiva::makePreparedDeformer(
            deformerType, params, zeroStage->mesh, zeroStage->markup, zeroStage->basis );
        MR::VertCoords points = zeroStage->mesh.points;
        ASSERT_TRUE( deformer->deformPoints( input, points ).has_value() );

        // the base under the crown goes with it, the base under a crown that stood still stays
        EXPECT_GT( meanShareOfShift( zeroStagePoints, points, ownBaseVerts, shift ), 0.65f );
        EXPECT_NEAR( meanShareOfShift( zeroStagePoints, points, farBaseVerts, shift ), 0.f, 0.02f );
        // and the wall between the scan and the base, half way down, goes close to half the way
        EXPECT_GT( meanShareOfShift( zeroStagePoints, points, ownWallVerts, shift ), 0.45f );
        EXPECT_NEAR( meanShareOfShift( zeroStagePoints, points, farWallVerts, shift ), 0.f, 0.02f );
    }
}

TEST( SmileInspectorTests_LaplacianGingivaDeformer, BaseStaysUnfoldedUnderTwoCrownsClosingASpace )
{
    const auto zeroStage = makeWalledPlateZeroStage();
    ASSERT_TRUE( zeroStage.has_value() );
    const MR::MeshTopology& topology = zeroStage->mesh.topology;
    const MR::FaceBitSet& bottom = zeroStage->markup.exportRegions.bottom;
    for ( const float closingPerCrown : { 2.f, 3.5f, 4.5f } )
    {
        // two neighbouring crowns move towards each other; at 4.5 mm each they would overlap, a margin beyond any case
        DentalContainer<MR::AffineXf3f> targetToothXfs = zeroStage->zeroStageToothXfs;
        targetToothXfs[cRowOfTeeth[1]] = MR::AffineXf3f::translation( MR::Vector3f( closingPerCrown, 0.f, 0.f ) );
        targetToothXfs[cRowOfTeeth[2]] = MR::AffineXf3f::translation( MR::Vector3f( -closingPerCrown, 0.f, 0.f ) );
        const DataModel::GingivaDeformerInput input = makeInput( *zeroStage, targetToothXfs );
        for ( const DataModel::GingivaDeformerType deformerType : cFollowingDeformerTypes )
        {
            SCOPED_TRACE( fmt::format( "{}, {} mm each", magic_enum::enum_name( deformerType ), closingPerCrown ) );
            RealGingiva::DeformerParams params = makeSurfaceOnlyParams();
            params.cleanup.refillLongEdges = false;
            params.cleanup.fixSelfIntersections = false;
            const auto deformer = RealGingiva::makePreparedDeformer(
                deformerType, params, zeroStage->mesh, zeroStage->markup, zeroStage->basis );
            MR::VertCoords points = zeroStage->mesh.points;
            ASSERT_TRUE( deformer->deformPoints( input, points ).has_value() );
            size_t turnedFaceCount = 0;
            for ( const MR::FaceId f : bottom )
                if ( RealGingiva::isFaceTurned(
                         MR::dirDblArea( topology, zeroStage->mesh.points, f ),
                         MR::dirDblArea( topology, points, f ) ) )
                    ++turnedFaceCount;
            EXPECT_EQ( turnedFaceCount, 0u );
        }
    }
}

TEST( SmileInspectorTests_LaplacianGingivaDeformer, BaseUnderAMissingToothGoesWithTheTeethThatAreThere )
{
    const auto zeroStage = makeWalledPlateZeroStage();
    ASSERT_TRUE( zeroStage.has_value() );
    const MR::Vector3f shift( 3.f, 0.f, 0.f );
    // the second tooth is extracted, and the first closes the space it left
    DentalContainer<MR::AffineXf3f> targetToothXfs = zeroStage->zeroStageToothXfs;
    targetToothXfs.remove( cRowOfTeeth[1] );
    targetToothXfs[cRowOfTeeth[0]] = MR::AffineXf3f::translation( shift );
    const DataModel::GingivaDeformerInput input = makeInput( *zeroStage, targetToothXfs );
    const MR::VertCoords& zeroStagePoints = zeroStage->mesh.points;
    const MR::VertBitSet baseVerts =
        MR::getIncidentVerts( zeroStage->mesh.topology, zeroStage->markup.exportRegions.bottom );
    // under the gap, nearer the moved crown and nearer the one that stood still
    const MR::VertBitSet nearMovedVerts = collectFacialVertsUnder( zeroStagePoints, baseVerts, 12.f, 9.f, -9.f, 0.f );
    const MR::VertBitSet nearStillVerts = collectFacialVertsUnder( zeroStagePoints, baseVerts, 18.f, 9.f, -9.f, 0.f );
    ASSERT_TRUE( nearMovedVerts.any() && nearStillVerts.any() );

    for ( const DataModel::GingivaDeformerType deformerType : cFollowingDeformerTypes )
    {
        SCOPED_TRACE( magic_enum::enum_name( deformerType ) );
        RealGingiva::DeformerParams params = makeSurfaceOnlyParams();
        params.cleanup.refillLongEdges = false;
        params.cleanup.fixSelfIntersections = false;
        params.baseSmoothingRadius = 0.f;
        const auto deformer = RealGingiva::makePreparedDeformer(
            deformerType, params, zeroStage->mesh, zeroStage->markup, zeroStage->basis );
        MR::VertCoords points = zeroStagePoints;
        ASSERT_TRUE( deformer->deformPoints( input, points ).has_value() );

        // the ring of the missing tooth would stretch the base evenly over the gap; the teeth there carry it instead
        EXPECT_GT( meanShareOfShift( zeroStagePoints, points, nearMovedVerts, shift ), 0.85f );
        EXPECT_LT( meanShareOfShift( zeroStagePoints, points, nearStillVerts, shift ), 0.15f );
    }
}

namespace
{

// the lowest of the vertices outside the bottom, by the occlusal +Z
float lowestOutsideBottom(
    const MR::MeshTopology& topology, const MR::FaceBitSet& bottom, const MR::VertCoords& points )
{
    const MR::VertBitSet bottomVerts = MR::getIncidentVerts( topology, bottom );
    float lowestLevel = FLT_MAX;
    for ( const MR::VertId v : topology.getValidVerts() - bottomVerts )
        lowestLevel = std::min( lowestLevel, points[v].z );
    return lowestLevel;
}

} // namespace

TEST( SmileInspectorTests_GingivaPostProcessing, CollarPushedUnderTheBaseIsLiftedAboveItSmoothly )
{
    const auto zeroStage = makeWalledSphereZeroStage();
    ASSERT_TRUE( zeroStage.has_value() );
    const MR::MeshTopology& topology = zeroStage->mesh.topology;
    // a collar vertex a ring above the cutting line, pushed far under the base
    const MR::VertId pushedVert = findNearestVert( zeroStage->mesh, MR::Vector3f( cSphereRadius, 0.f, 1.f ) );
    ASSERT_TRUE( pushedVert );
    ASSERT_TRUE( zeroStage->markup.deformable.test( topology.left( topology.edgeWithOrg( pushedVert ) ) ) );
    const MR::Vector3f push( 0.f, 0.f, -10.f );
    // the tooth only has to move for the deformer to run at all
    const DentalContainer<MR::AffineXf3f> targetToothXfs = makeToothShift( MR::Vector3f( 0.1f, 0.f, 0.f ) );
    const DataModel::GingivaDeformerInput input = makeInput( *zeroStage, targetToothXfs );

    RealGingiva::DeformerParams params = makeSurfaceOnlyParams();
    params.cleanup.refillLongEdges = false;
    params.cleanup.fixSelfIntersections = false;
    FoldingDeformer unliftedDeformer( params, pushedVert, push );
    ASSERT_TRUE( unliftedDeformer.prepare( zeroStage->mesh, zeroStage->markup, zeroStage->basis ).has_value() );
    MR::VertCoords unliftedPoints = zeroStage->mesh.points;
    ASSERT_TRUE( unliftedDeformer.deformPoints( input, unliftedPoints ).has_value() );
    ASSERT_LT( unliftedPoints[pushedVert].z, cBaseLevel );

    params.baseClearance.enabled = true;
    FoldingDeformer liftedDeformer( params, pushedVert, push );
    ASSERT_TRUE( liftedDeformer.prepare( zeroStage->mesh, zeroStage->markup, zeroStage->basis ).has_value() );
    MR::VertCoords liftedPoints = zeroStage->mesh.points;
    ASSERT_TRUE( liftedDeformer.deformPoints( input, liftedPoints ).has_value() );

    EXPECT_GE( lowestOutsideBottom( topology, zeroStage->markup.exportRegions.bottom, liftedPoints ), cBaseLevel );
    EXPECT_GE( liftedPoints[pushedVert].z, cBaseLevel );
    // relaxed, the lifted vertex lies among its neighbours instead of as a spike under the rest
    MR::Vector3f neighbourCentroid;
    int neighbourCount = 0;
    for ( const MR::EdgeId e : MR::orgRing( topology, pushedVert ) )
    {
        neighbourCentroid += liftedPoints[topology.dest( e )];
        ++neighbourCount;
    }
    neighbourCentroid /= float( neighbourCount );
    EXPECT_LT( ( liftedPoints[pushedVert] - neighbourCentroid ).length(), 1.f );
    // the lift fades out over the collar around, which had not sunk itself
    size_t fadedVertCount = 0;
    for ( const MR::VertId v : topology.getValidVerts() )
        if ( v != pushedVert && liftedPoints[v] != unliftedPoints[v] )
            ++fadedVertCount;
    EXPECT_GT( fadedVertCount, 0u );
    // the base ring stays on its plane, and what lies far from the push is left as the deformation gave it
    for ( const MR::VertId v : MR::getIncidentVerts( topology, zeroStage->markup.exportRegions.bottom ) )
        EXPECT_NEAR( liftedPoints[v].z, cBaseLevel, 1e-4f );
    for ( const MR::VertId v : topology.getValidVerts() )
        if ( ( zeroStage->mesh.points[v] - zeroStage->mesh.points[pushedVert] ).length() > 3.f )
            ASSERT_EQ( liftedPoints[v], unliftedPoints[v] ) << "vertex " << int( v );
}

TEST( SmileInspectorTests_LaplacianGingivaDeformer, NothingChangesWhenNothingSinksUnderTheBase )
{
    const auto zeroStage = makeWalledSphereZeroStage();
    ASSERT_TRUE( zeroStage.has_value() );
    const DentalContainer<MR::AffineXf3f> targetToothXfs = makeToothShift( MR::Vector3f( 3.f, 0.f, -2.f ) );
    const DataModel::GingivaDeformerInput input = makeInput( *zeroStage, targetToothXfs );
    for ( const DataModel::GingivaDeformerType deformerType : cFollowingDeformerTypes )
    {
        SCOPED_TRACE( magic_enum::enum_name( deformerType ) );
        RealGingiva::DeformerParams params;
        params.cleanup.refillLongEdges = false;
        params.cleanup.fixSelfIntersections = false;
        params.baseClearance.enabled = false;
        const auto unliftedDeformer = RealGingiva::makePreparedDeformer(
            deformerType, params, zeroStage->mesh, zeroStage->markup, zeroStage->basis );
        MR::VertCoords unliftedPoints = zeroStage->mesh.points;
        ASSERT_TRUE( unliftedDeformer->deformPoints( input, unliftedPoints ).has_value() );
        ASSERT_GE(
            lowestOutsideBottom( zeroStage->mesh.topology, zeroStage->markup.exportRegions.bottom, unliftedPoints ),
            cBaseLevel );

        params.baseClearance.enabled = true;
        const auto liftedDeformer = RealGingiva::makePreparedDeformer(
            deformerType, params, zeroStage->mesh, zeroStage->markup, zeroStage->basis );
        MR::VertCoords liftedPoints = zeroStage->mesh.points;
        ASSERT_TRUE( liftedDeformer->deformPoints( input, liftedPoints ).has_value() );
        EXPECT_TRUE( liftedPoints == unliftedPoints );
    }
}

namespace
{

constexpr float cDipGridStep = 0.25f; // mm
constexpr float cDipRadius = 2.f; // mm
constexpr float cDipDepth = 1.f; // mm
constexpr float cDipBaseLevel = -0.5f; // mm, so the dip goes under it within half its radius

MR::Vector3f makeDipPoint( const size_t x, const size_t y )
{
    const MR::Vector2f gridPoint( float( x ) * cDipGridStep - 5.f, float( y ) * cDipGridStep - 5.f );
    return MR::Vector3f(
        gridPoint.x, gridPoint.y, -cDipDepth * std::max( 0.f, 1.f - gridPoint.length() / cDipRadius ) );
}

} // namespace

TEST( SmileInspectorTests_GingivaPostProcessing, DipUnderATiltedBaseIsLiftedAboveItAndFadedOut )
{
    const auto grid = MR::makeRegularGridMesh( 41, 41, []( size_t, size_t ) { return true; }, makeDipPoint );
    ASSERT_TRUE( grid.has_value() );
    const MR::MeshTopology& topology = grid->topology;
    // tilted, so the lift is taken along the plane's normal and not along an axis
    const MR::Matrix3f tilt = MR::Matrix3f::rotation( MR::Vector3f::plusX(), 0.5f );
    MR::VertCoords points = grid->points;
    for ( const MR::VertId v : topology.getValidVerts() )
        points[v] = tilt * points[v];
    const MR::VertCoords tiltedPoints = points;
    const MR::Plane3f basePlane( tilt * MR::Vector3f::plusZ(), cDipBaseLevel );
    const DataModel::DeformerParams::BaseClearance params;

    const RealGingiva::BaseClearanceStats stats =
        RealGingiva::keepAboveBase( topology, tiltedPoints, basePlane, topology.getValidVerts(), {}, params, points );

    EXPECT_GT( stats.sunkVertCount, 0 );
    EXPECT_NEAR( stats.deepestBelowBase, cDipDepth + cDipBaseLevel, 1e-4f );
    // relaxing averages vertices already above the base, so nothing needs projecting again
    EXPECT_EQ( stats.remainingVertCount, 0 );
    const float sunkRadius = cDipRadius * ( 1.f + cDipBaseLevel / cDipDepth );
    for ( const MR::VertId v : topology.getValidVerts() )
    {
        EXPECT_GE( basePlane.distance( points[v] ), 0.f ) << "vertex " << int( v );
        // the lift fades out within its spread of the sunk vertices
        const float radius = MR::Vector2f( grid->points[v].x, grid->points[v].y ).length();
        if ( radius > sunkRadius + params.spreadRadius + 2 * cDipGridStep )
            EXPECT_EQ( points[v], tiltedPoints[v] ) << "vertex " << int( v );
    }
    // the bottom of the dip ends up a floor just above the base, no spike left under the rest
    const MR::VertId dipCenter = findVertAt( *grid, MR::Vector3f( 0.f, 0.f, -cDipDepth ) );
    ASSERT_TRUE( dipCenter );
    EXPECT_LT( basePlane.distance( points[dipCenter] ), 0.1f );
}

TEST( SmileInspectorTests_GingivaPostProcessing, WallFootSunkUnderTheBaseIsLiftedAboveIt )
{
    const auto zeroStage = makeWalledSphereZeroStage();
    ASSERT_TRUE( zeroStage.has_value() );
    const MR::MeshTopology& topology = zeroStage->mesh.topology;
    const MR::FaceBitSet& bottom = zeroStage->markup.exportRegions.bottom;
    const MR::VertBitSet bottomVerts = MR::getIncidentVerts( topology, bottom );
    const MR::VertBitSet wallVerts = MR::getIncidentVerts( topology, zeroStage->markup.exportRegions.wall );
    const MR::VertBitSet cuttingLineVerts = wallVerts & MR::getIncidentVerts( topology, zeroStage->markup.deformable );
    // the foot of the wall on one side carried in past the ring and under the base, the ring held on its plane
    constexpr float cFootHeight = 2.f; // mm
    constexpr float cFootSink = 3.f; // mm
    constexpr float cFootInward = 2.f; // mm
    MR::VertCoords points = zeroStage->mesh.points;
    for ( const MR::VertId v : wallVerts - bottomVerts )
        if ( points[v].x > 0.f && points[v].z < cBaseLevel + cFootHeight )
        {
            const float footShare = 1.f - ( points[v].z - cBaseLevel ) / cFootHeight;
            const MR::Vector3f inward = -MR::Vector3f( points[v].x, points[v].y, 0.f ).normalized();
            points[v] += inward * ( cFootInward * footShare ) - MR::Vector3f::plusZ() * ( cFootSink * footShare );
        }
    const MR::Plane3f basePlane( MR::Vector3f::plusZ(), cBaseLevel );
    ASSERT_LT( lowestOutsideBottom( topology, bottom, points ), cBaseLevel - 0.5f );

    const MR::VertBitSet movableVerts =
        topology.getValidVerts() - bottomVerts - collectRingVerts( zeroStage->mesh, zeroStage->markup );
    const MR::VertCoords sunkPoints = points;
    const RealGingiva::BaseClearanceStats stats = RealGingiva::keepAboveBase(
        topology, zeroStage->mesh.points, basePlane, movableVerts, cuttingLineVerts,
        DataModel::DeformerParams::BaseClearance{}, points );

    EXPECT_GT( stats.sunkVertCount, 0 );
    EXPECT_EQ( stats.remainingVertCount, 0 );
    EXPECT_GE( lowestOutsideBottom( topology, bottom, points ), cBaseLevel );
    for ( const MR::VertId v : bottomVerts )
        EXPECT_EQ( points[v], sunkPoints[v] );
    // lifted and relaxed, the foot comes out of the bottom without folding back across the ring
    EXPECT_EQ( stats.turnedFaceCount, 0 );
    float lowestFootLevel = FLT_MAX;
    float innermostFootRadius = FLT_MAX;
    for ( const MR::VertId v : wallVerts - bottomVerts )
        if ( points[v].x > 0.f && sunkPoints[v] != zeroStage->mesh.points[v] )
        {
            lowestFootLevel = std::min( lowestFootLevel, points[v].z );
            innermostFootRadius = std::min( innermostFootRadius, MR::Vector2f( points[v].x, points[v].y ).length() );
        }
    // still carried in past the ring, the foot is relaxed up off the bottom instead of lying flat on it
    EXPECT_LT( innermostFootRadius, cSphereRadius * cBaseWidening );
    EXPECT_GT( lowestFootLevel, cBaseLevel + 10 * DataModel::DeformerParams::BaseClearance{}.clearance );
}

TEST( SmileInspectorTests_GingivaPostProcessing, HairUnderTheBaseIsLeftAndASinkJustPastItBarelyMoves )
{
    const auto grid = MR::makeRegularGridMesh( 41, 41, []( size_t, size_t ) { return true; }, makeDipPoint );
    ASSERT_TRUE( grid.has_value() );
    const MR::MeshTopology& topology = grid->topology;
    const DataModel::DeformerParams::BaseClearance params;
    // float noise under the plane the zero stage put a dipping wall onto is no sink
    MR::VertCoords hairPoints = grid->points;
    const MR::Plane3f hairAboveDipPlane( MR::Vector3f::plusZ(), -cDipDepth + 0.4f * params.clearance );
    const RealGingiva::BaseClearanceStats hairStats = RealGingiva::keepAboveBase(
        topology, grid->points, hairAboveDipPlane, topology.getValidVerts(), {}, params, hairPoints );
    EXPECT_EQ( hairStats.sunkVertCount, 0 );
    EXPECT_TRUE( hairPoints == grid->points );

    // a sink just past that noise moves the surface about as little, rather than relaxing the whole spread in full
    MR::VertCoords shallowPoints = grid->points;
    const float shallowSink = 0.6f * params.clearance;
    const MR::Plane3f shallowPlane( MR::Vector3f::plusZ(), -cDipDepth + shallowSink );
    const RealGingiva::BaseClearanceStats shallowStats = RealGingiva::keepAboveBase(
        topology, grid->points, shallowPlane, topology.getValidVerts(), {}, params, shallowPoints );
    EXPECT_GT( shallowStats.sunkVertCount, 0 );
    float largestMove = 0.f;
    for ( const MR::VertId v : topology.getValidVerts() )
        largestMove = std::max( largestMove, ( shallowPoints[v] - grid->points[v] ).length() );
    EXPECT_LT( largestMove, 3 * params.clearance );
}

namespace
{

constexpr float cSlopeGridStep = 0.25f; // mm
constexpr float cSlopeRise = 0.3f; // mm of height per mm up the slope
constexpr float cSlopeJitter = 0.03f; // mm, every other column higher, as an uneven triangulation leaves a row
constexpr float cSlopeSink = 0.25f; // mm at the foot, fading out 2 mm up

MR::Vector3f makeSlopePoint( const size_t x, const size_t y )
{
    const float slopeY = float( y ) * cSlopeGridStep;
    const float jitter = y > 0 && x % 2 == 1 ? cSlopeJitter : 0.f;
    return MR::Vector3f( float( x ) * cSlopeGridStep, slopeY, cSlopeRise * slopeY + jitter );
}

} // namespace

TEST( SmileInspectorTests_GingivaPostProcessing, SlopeSunkUnevenlyAlongTheBaseRisesWithoutSpikes )
{
    constexpr int cGridSize = 41;
    const auto grid =
        MR::makeRegularGridMesh( cGridSize, cGridSize, []( size_t, size_t ) { return true; }, makeSlopePoint );
    ASSERT_TRUE( grid.has_value() );
    const MR::MeshTopology& topology = grid->topology;
    // the first row is the base ring on the plane; the rows above it sink as an intruded tooth carries the wall down
    MR::VertCoords points = grid->points;
    MR::VertBitSet movableVerts = topology.getValidVerts();
    for ( const MR::VertId v : topology.getValidVerts() )
    {
        if ( grid->points[v].y == 0.f )
            movableVerts.reset( v );
        else
            points[v].z -= cSlopeSink * std::max( 0.f, 1.f - grid->points[v].y / 2.f );
    }
    const MR::Plane3f basePlane( MR::Vector3f::plusZ(), 0.f );

    const RealGingiva::BaseClearanceStats stats = RealGingiva::keepAboveBase(
        topology, grid->points, basePlane, movableVerts, {}, DataModel::DeformerParams::BaseClearance{}, points );

    EXPECT_GT( stats.sunkVertCount, 0 );
    EXPECT_EQ( stats.remainingVertCount, 0 );
    const auto gridVert = [&]( const int column, const int row )
    {
        return MR::VertId( row * cGridSize + column );
    };
    // rows that sank by different depths along them keep the unevenness the slope had, rather than turning it into
    // spikes
    for ( int row = 1; row < 12; ++row )
        for ( int column = 2; column + 2 < cGridSize; ++column )
        {
            const float level = points[gridVert( column, row )].z;
            EXPECT_GT( level, points[gridVert( column, row - 1 )].z ) << "column " << column << ", row " << row;
            if ( column % 2 == 1 )
            {
                EXPECT_GT( level, points[gridVert( column - 1, row )].z ) << "column " << column << ", row " << row;
                EXPECT_GT( level, points[gridVert( column + 1, row )].z ) << "column " << column << ", row " << row;
            }
        }
}
