#include "DentalGeometry/GenerateGingiva.h"
#include "DentalGeometry/RealGingiva/BaseRing.h"
#include "DentalGeometry/RealGingiva/BlackTriangleSaddle.h"
#include "DentalGeometry/RealGingiva/CrownPatches.h"
#include "DentalGeometry/RealGingiva/GingivaDeformers.h"
#include "DentalGeometry/RealGingiva/RootClearance.h"
#include "DentalGeometry/RealGingiva/ZeroStageBuilder.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/RealGingiva.h"
#include "DataModel/ZeroStageGingiva.h"

#include "Geometry/ContourUtils.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRCube.h"
#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshMath.h"
#include "MRMesh/MRMeshProject.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRegularGridMesh.h"
#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{

constexpr float cGridStep = 0.5f;
constexpr size_t cGridWidth = 81;
constexpr size_t cGridHeight = 61;
constexpr float cCrownRadius = 3.f;
constexpr float cBaseLevel = -10.f;
const MR::Vector3f cLeftCrownCenter( 14.f, 15.f, 0.f );
const MR::Vector3f cRightCrownCenter( 26.f, 15.f, 0.f );
const ToothID cLeftTooth = ToothID::fromFdi( 11 );
const ToothID cRightTooth = ToothID::fromFdi( 21 );

using ScanHeight = float ( * )( float x, float y );

float flatHeight( float, float )
{
    return 0.f;
}

// past y = 19 the scan runs down 30 degrees, a millimetre off the crowns, as a vestibule does
float vestibuleHeight( float, const float y )
{
    constexpr float cVestibuleY = 19.f;
    return -std::max( y - cVestibuleY, 0.f ) * std::tan( MR::PI_F / 6.f );
}

// a cone 2 mm deep between the crowns, inside the line
float dimpleHeight( const float x, const float y )
{
    constexpr float cDimpleRadius = 1.5f;
    constexpr float cDimpleDepth = 2.f;
    const float distanceToDimple = MR::Vector2f( x - 20.f, y - 15.f ).length();
    return -std::max( 1.f - distanceToDimple / cDimpleRadius, 0.f ) * cDimpleDepth;
}

// the crowns on a plateau 22 x 8 mm, the scan running down 30 degrees all round it
float plateauHeight( const float x, const float y )
{
    const float distanceOffPlateau = std::max( { std::abs( y - 15.f ) - 4.f, 9.f - x, x - 31.f, 0.f } );
    return -distanceOffPlateau * std::tan( MR::PI_F / 6.f );
}

// a trough 0.6 mm deep across the scan between the crowns
float troughHeight( const float x, float )
{
    constexpr float cTroughHalfWidth = 3.f;
    constexpr float cTroughDepth = 0.6f;
    return -std::max( 1.f - std::abs( x - 20.f ) / cTroughHalfWidth, 0.f ) * cTroughDepth;
}

// a scan 40 x 30 mm around the z = 0 plane
MR::Mesh makeFlatScan( const ScanHeight scanHeight = flatHeight )
{
    auto mesh = MR::makeRegularGridMesh(
        cGridWidth, cGridHeight, []( size_t, size_t ) { return true; },
        [scanHeight]( size_t x, size_t y )
        {
            const float pointX = float( x ) * cGridStep;
            const float pointY = float( y ) * cGridStep;
            return MR::Vector3f( pointX, pointY, scanHeight( pointX, pointY ) );
        } );
    EXPECT_TRUE( mesh.has_value() );
    return std::move( *mesh );
}

MR::FaceBitSet facesWithinRadius( const MR::Mesh& mesh, const MR::Vector3f& center, const float radius )
{
    MR::FaceBitSet faces( mesh.topology.faceSize() );
    for ( const MR::FaceId f : mesh.topology.getValidFaces() )
        if ( ( mesh.triCenter( f ) - center ).length() < radius )
            faces.set( f );
    return faces;
}

MR::Contour3f makeCircle( const MR::Vector3f& center, const float radius )
{
    constexpr int cPointCount = 32;
    MR::Contour3f circle;
    for ( int i = 0; i <= cPointCount; ++i )
    {
        const float angle = 2.f * MR::PI_F * float( i % cPointCount ) / float( cPointCount );
        circle.push_back( center + radius * MR::Vector3f( std::cos( angle ), std::sin( angle ), 0.f ) );
    }
    return circle;
}

} // namespace

TEST( SmileInspectorTests_ZeroStageBuilder, SaddleHangsMidwayBelowTheContact )
{
    // two crowns touching at the top, the space between them widening away from the occlusal side
    const MR::Mesh crown = MR::makeSphere( { .radius = 1.f, .numMeshVertices = 4000 } );
    const RealGingiva::PlacedTooth left{ &crown, MR::AffineXf3f::translation( { -1.1f, 0.f, 1.f } ) };
    const RealGingiva::PlacedTooth right{ &crown, MR::AffineXf3f::translation( { 1.1f, 0.f, 1.f } ) };
    const MR::Vector3f occlusalDir( 0.f, 0.f, 1.f );
    const RealGingiva::SaddleParams params{ .crownClearance = 0.3f, .minSag = 0.1f, .maxSag = 2.f };

    const RealGingiva::Saddle saddle = RealGingiva::layOutSaddle(
        { 0.3f, -1.5f, 0.9f }, { -0.3f, 1.5f, 0.9f }, left, right, occlusalDir, params, 0.2f );

    ASSERT_FALSE( saddle.points.empty() );
    const MR::Vector3f& middle = saddle.points[saddle.points.size() / 2];
    EXPECT_NEAR( middle.x, 0.f, 0.02f );
    // the gap is 0.3 mm on each side only from 0.69 mm below the centres down
    EXPECT_LT( middle.z, 0.32f );
    EXPECT_GE( saddle.clearance, 0.28f );
    EXPECT_LE( saddle.sag, params.maxSag );
}

TEST( SmileInspectorTests_ZeroStageBuilder, SaddleBetweenOverlappingTeethStaysInTheOverlap )
{
    // inside both crowns the signed distances turn the slide outwards, so an undamped one swings out of the overlap
    const MR::Mesh firstCrown = MR::makeCube( { 2.3f, 2.f, 2.f }, { -2.f, -1.f, -2.f } );
    const MR::Mesh secondCrown = MR::makeCube( { 2.1f, 2.f, 2.f }, { -0.1f, -1.f, -2.f } );
    const RealGingiva::PlacedTooth first{ &firstCrown, {} };
    const RealGingiva::PlacedTooth second{ &secondCrown, {} };
    const RealGingiva::SaddleParams params{ .crownClearance = 0.3f, .minSag = 0.1f, .maxSag = 2.f };
    constexpr float cSpacing = 0.2f;

    const RealGingiva::Saddle saddle = RealGingiva::layOutSaddle(
        { 0.f, -1.5f, 0.f }, { 0.f, 1.5f, 0.f }, first, second, { 0.f, 0.f, 1.f }, params, cSpacing );

    ASSERT_FALSE( saddle.points.empty() );
    for ( size_t i = 0; i < saddle.points.size(); ++i )
    {
        EXPECT_GE( saddle.points[i].x, -0.11f ) << "point " << i;
        EXPECT_LE( saddle.points[i].x, 0.31f ) << "point " << i;
        if ( i > 0 )
            EXPECT_LT( std::abs( saddle.points[i].x - saddle.points[i - 1].x ), cSpacing ) << "point " << i;
    }
}

TEST( SmileInspectorTests_ZeroStageBuilder, BridgeThroughAFaceAroundItsEndIsCaught )
{
    // a face leaning back from the start of the bridge, and the flat fan around its end
    MR::VertCoords vertPositions;
    for ( const MR::Vector3f& vertPos :
          { MR::Vector3f( 0.f, 0.f, 0.f ), MR::Vector3f( 2.f, 1.f, -1.f ), MR::Vector3f( 2.f, -1.f, -1.f ),
            MR::Vector3f( 2.f, 0.f, 0.f ), MR::Vector3f( 3.f, 0.f, 0.f ), MR::Vector3f( 2.f, 0.5f, 0.f ) } )
        vertPositions.push_back( vertPos );
    MR::Triangulation triangles;
    triangles.push_back( { MR::VertId( 0 ), MR::VertId( 1 ), MR::VertId( 2 ) } );
    triangles.push_back( { MR::VertId( 3 ), MR::VertId( 4 ), MR::VertId( 5 ) } );
    const MR::Mesh mesh = MR::Mesh::fromTriangles( std::move( vertPositions ), triangles );
    const MR::VertId from( 0 );
    const MR::VertId to( 3 );

    // its second segment crosses the leaning face at (4/3, 0, -2/3), far from the start
    EXPECT_TRUE( RealGingiva::bridgePassesThroughScan( mesh, from, to, { { 1.f, 0.f, -1.f } } ) );
    // the straight bridge meets both faces only at its ends
    EXPECT_FALSE( RealGingiva::bridgePassesThroughScan( mesh, from, to, {} ) );
    EXPECT_FALSE( RealGingiva::bridgePassesThroughScan( mesh, from, to, { { 1.f, 0.f, 0.f } } ) );
}

namespace
{

const DataModel::GingivaBasis cFlatScanBasis{
    .occlusalDir = MR::Vector3f::plusZ(), .facialDir = MR::Vector3f::minusY(), .basePoint = { 20.f, 15.f, 0.f } };

struct FlatScanTeeth
{
    DentalContainer<MR::Contour3f> margins;
    DentalContainer<MR::AffineXf3f> xfs;

    FlatScanTeeth()
    {
        margins[cLeftTooth] = makeCircle( cLeftCrownCenter, cCrownRadius );
        margins[cRightTooth] = makeCircle( cRightCrownCenter, cCrownRadius );
        xfs[cLeftTooth] = {};
        xfs[cRightTooth] = {};
    }
};

DentalUtils::GingivaGeneratorParams makeFlatScanBase( const float baseLevel )
{
    DentalUtils::GingivaGeneratorParams fakeGingivaParams;
    fakeGingivaParams.occlusalDirection = cFlatScanBasis.occlusalDir;
    fakeGingivaParams.occlusalPlanePoint = cFlatScanBasis.basePoint;
    fakeGingivaParams.baseOcclusalShift = baseLevel;
    fakeGingivaParams.baseWidth = 8.f;
    return fakeGingivaParams;
}

// The zero stage of the flat scan with two crowns; a hole of the given radius is punched into the scan after the line.
MR::Expected<RealGingiva::ZeroStageResult> buildOnFlatScan(
    const MR::Vector3f& scanHoleCenter, const float scanHoleRadius, const RealGingiva::ZeroStageParams& params = {},
    const ScanHeight scanHeight = flatHeight, const float baseLevel = cBaseLevel )
{
    const MR::Mesh jawScanMesh = makeFlatScan( scanHeight );
    DentalContainer<MR::FaceBitSet> toothAreas;
    toothAreas[cLeftTooth] = facesWithinRadius( jawScanMesh, cLeftCrownCenter, cCrownRadius );
    toothAreas[cRightTooth] = facesWithinRadius( jawScanMesh, cRightCrownCenter, cCrownRadius );
    MR::Mesh gingivaScanMesh = jawScanMesh;
    gingivaScanMesh.deleteFaces( toothAreas[cLeftTooth] | toothAreas[cRightTooth] );

    RealGingiva::InitialTrimlineParams lineParams;
    lineParams.marginOffset = 4.f;
    lineParams.controllersAmount = 30;
    lineParams.terminalTooth = false;
    const auto trimline =
        RealGingiva::buildInitialTrimline( gingivaScanMesh, jawScanMesh, toothAreas, nullptr, {}, lineParams );
    if ( !trimline )
        return MR::unexpected( trimline.error() );
    // deleting faces keeps the vertex ids the line was laid out with
    gingivaScanMesh.deleteFaces( facesWithinRadius( gingivaScanMesh, scanHoleCenter, scanHoleRadius ) );

    const FlatScanTeeth teeth;
    const DentalUtils::GingivaGeneratorParams fakeGingivaParams = makeFlatScanBase( baseLevel );

    return RealGingiva::buildZeroStageGingiva(
        { .gingivaScanMesh = gingivaScanMesh,
          .marginVerts = trimline->marginVerts,
          .trimlineKeyVerts = trimline->keyVerts,
          .basis = cFlatScanBasis,
          .toothMargins = teeth.margins,
          .toothXfs = teeth.xfs,
          .fakeGingivaParams = fakeGingivaParams,
          .params = params,
          .terminalCaps = trimline->terminalCaps } );
}

} // namespace

TEST( SmileInspectorTests_ZeroStageBuilder, FlatScanGetsCrownPatchesAndAWallDownToTheBase )
{
    const auto zeroStage = buildOnFlatScan( {}, 0.f );
    ASSERT_TRUE( zeroStage.has_value() ) << zeroStage.error();

    const DataModel::RealGingivaMarkup& markup = zeroStage->markup;
    EXPECT_TRUE( zeroStage->mesh.topology.findHoleRepresentiveEdges().empty() );
    ASSERT_TRUE( markup.underTooth.index()[cLeftTooth] && markup.underTooth.index()[cRightTooth] );
    const std::array<std::pair<MR::Vector3f, ToothID>, 2> crowns{
        std::pair{ cLeftCrownCenter, cLeftTooth }, std::pair{ cRightCrownCenter, cRightTooth } };
    for ( const auto& [crownCenter, tooth] : crowns )
    {
        ASSERT_TRUE( markup.underTooth[tooth].any() );
        for ( const MR::FaceId f : markup.underTooth[tooth] )
            EXPECT_LT( ( zeroStage->mesh.triCenter( f ) - crownCenter ).length(), cCrownRadius + cGridStep );
    }
    EXPECT_TRUE( markup.exportRegions.wall.any() );
    EXPECT_TRUE( markup.exportRegions.bottom.any() );
    EXPECT_TRUE( ( markup.deformable & markup.exportRegions.wall ).none() );
    EXPECT_NEAR( markup.bottomOcclusalLevel, cBaseLevel, 0.01f );
}

TEST( SmileInspectorTests_ZeroStageBuilder, HoleOfTheScanInsideTheLineIsClosed )
{
    // between the crowns, 3 mm off both rings: inside the line, and no crown's hole
    const auto zeroStage = buildOnFlatScan( { 20.f, 15.f, 0.f }, 1.f );
    ASSERT_TRUE( zeroStage.has_value() ) << zeroStage.error();
    EXPECT_TRUE( zeroStage->mesh.topology.findHoleRepresentiveEdges().empty() );
    EXPECT_TRUE( zeroStage->markup.exportRegions.wall.any() );
}

TEST( SmileInspectorTests_ZeroStageBuilder, WallIsDecimatedWithItsTrimlineAndBaseRingKept )
{
    RealGingiva::ZeroStageParams gridParams;
    gridParams.wall.edgeLengthRatio = 0.f;
    const auto gridWall = buildOnFlatScan( {}, 0.f, gridParams );
    const auto decimatedWall = buildOnFlatScan( {}, 0.f );
    ASSERT_TRUE( gridWall.has_value() ) << gridWall.error();
    ASSERT_TRUE( decimatedWall.has_value() ) << decimatedWall.error();

    const DataModel::RealGingivaMarkup& gridMarkup = gridWall->markup;
    const DataModel::RealGingivaMarkup& decimatedMarkup = decimatedWall->markup;
    EXPECT_LT( decimatedMarkup.exportRegions.wall.count(), gridMarkup.exportRegions.wall.count() * 2 / 3 );
    EXPECT_EQ( decimatedMarkup.deformable.count(), gridMarkup.deformable.count() );
    EXPECT_EQ( decimatedMarkup.exportRegions.bottom.count(), gridMarkup.exportRegions.bottom.count() );
    EXPECT_EQ( decimatedMarkup.exportRegions.bottomBoundary.count(), gridMarkup.exportRegions.bottomBoundary.count() );
    EXPECT_TRUE( decimatedWall->mesh.topology.findHoleRepresentiveEdges().empty() );
    EXPECT_EQ( decimatedWall->mesh.topology.numValidFaces(), int( decimatedWall->mesh.topology.faceSize() ) );
    for ( const MR::UndirectedEdgeId ue : decimatedMarkup.exportRegions.bottomBoundary )
    {
        EXPECT_NEAR( decimatedWall->mesh.orgPnt( ue ).z, cBaseLevel, 1e-4f );
        EXPECT_TRUE(
            decimatedMarkup.exportRegions.bottom.test( decimatedWall->mesh.topology.left( ue ) ) ||
            decimatedMarkup.exportRegions.bottom.test( decimatedWall->mesh.topology.right( ue ) ) );
    }
}

TEST( SmileInspectorTests_ZeroStageBuilder, ClosedContourCenterCountsTheFirstPointOnce )
{
    // a square far from the origin, where counting a corner twice would pull the centre towards it
    const MR::Contour3f open{ { 100.f, 0.f, 0.f }, { 102.f, 0.f, 0.f }, { 102.f, 2.f, 0.f }, { 100.f, 2.f, 0.f } };
    MR::Contour3f closed = open;
    closed.push_back( open.front() );
    const MR::Vector3f squareCenter( 101.f, 1.f, 0.f );
    EXPECT_NEAR( ( ContourUtils::getClosedContourCenter( open ) - squareCenter ).length(), 0.f, 1e-5f );
    EXPECT_NEAR( ( ContourUtils::getClosedContourCenter( closed ) - squareCenter ).length(), 0.f, 1e-5f );
}

namespace
{

MR::Expected<RealGingiva::ZeroStageResult> rebuildFlatScanWall(
    const RealGingiva::ZeroStageResult& zeroStage, const MR::VertBitSet& wallSeeds, const float baseLevel )
{
    const FlatScanTeeth teeth;
    const DentalUtils::GingivaGeneratorParams fakeGingivaParams = makeFlatScanBase( baseLevel );
    const RealGingiva::ZeroStageParams params;
    return RealGingiva::rebuildZeroStageWall(
        zeroStage.mesh, zeroStage.markup, wallSeeds,
        { .toothMargins = teeth.margins,
          .toothXfs = teeth.xfs,
          .fakeGingivaParams = fakeGingivaParams,
          .params = params.wall },
        cFlatScanBasis, params.interproximalOverlapHops, params.socketRadius );
}

MR::FaceBitSet scanFaces( const RealGingiva::ZeroStageResult& zeroStage )
{
    return zeroStage.mesh.topology.getValidFaces() - zeroStage.markup.exportRegions.wall -
        zeroStage.markup.exportRegions.bottom;
}

} // namespace

TEST( SmileInspectorTests_ZeroStageBuilder, WallStoodAgainOnTheSameBaseIsTheBuiltOne )
{
    const auto zeroStage = buildOnFlatScan( {}, 0.f );
    ASSERT_TRUE( zeroStage.has_value() ) << zeroStage.error();
    ASSERT_TRUE( zeroStage->wallSeeds.any() );

    const auto rebuilt = rebuildFlatScanWall( *zeroStage, zeroStage->wallSeeds, cBaseLevel );
    ASSERT_TRUE( rebuilt.has_value() ) << rebuilt.error();

    EXPECT_EQ( rebuilt->mesh.topology.getValidFaces(), zeroStage->mesh.topology.getValidFaces() );
    EXPECT_EQ( rebuilt->mesh.topology.getValidVerts(), zeroStage->mesh.topology.getValidVerts() );
    for ( const MR::VertId v : zeroStage->mesh.topology.getValidVerts() )
        ASSERT_EQ( rebuilt->mesh.points[v], zeroStage->mesh.points[v] ) << int( v );
    EXPECT_EQ( rebuilt->markup.exportRegions.wall, zeroStage->markup.exportRegions.wall );
    EXPECT_EQ( rebuilt->markup.exportRegions.bottom, zeroStage->markup.exportRegions.bottom );
    EXPECT_EQ( rebuilt->markup.exportRegions.crown, zeroStage->markup.exportRegions.crown );
    EXPECT_EQ( rebuilt->markup.exportRegions.interproximal, zeroStage->markup.exportRegions.interproximal );
    EXPECT_EQ( rebuilt->markup.deformable, zeroStage->markup.deformable );
    EXPECT_EQ( rebuilt->wallSeeds, zeroStage->wallSeeds );
}

TEST( SmileInspectorTests_ZeroStageBuilder, WallStoodAgainReachesTheNewBaseAndKeepsTheScan )
{
    const auto zeroStage = buildOnFlatScan( {}, 0.f );
    ASSERT_TRUE( zeroStage.has_value() ) << zeroStage.error();
    constexpr float cLowerBaseLevel = cBaseLevel - 4.f;

    const auto rebuilt = rebuildFlatScanWall( *zeroStage, zeroStage->wallSeeds, cLowerBaseLevel );
    ASSERT_TRUE( rebuilt.has_value() ) << rebuilt.error();

    EXPECT_NEAR( rebuilt->markup.bottomOcclusalLevel, cLowerBaseLevel, 0.01f );
    EXPECT_TRUE( rebuilt->mesh.topology.findHoleRepresentiveEdges().empty() );
    const MR::FaceBitSet keptFaces = scanFaces( *zeroStage );
    EXPECT_EQ( scanFaces( *rebuilt ), keptFaces );
    for ( const MR::VertId v : MR::getIncidentVerts( zeroStage->mesh.topology, keptFaces ) )
        ASSERT_EQ( rebuilt->mesh.points[v], zeroStage->mesh.points[v] ) << int( v );
    EXPECT_EQ( rebuilt->markup.underTooth[cLeftTooth], zeroStage->markup.underTooth[cLeftTooth] );
    EXPECT_EQ( rebuilt->markup.underTooth[cRightTooth], zeroStage->markup.underTooth[cRightTooth] );
}

TEST( SmileInspectorTests_ZeroStageBuilder, WallOfAZeroStageSavedWithoutSeedsIsStoodAgain )
{
    const auto zeroStage = buildOnFlatScan( {}, 0.f );
    ASSERT_TRUE( zeroStage.has_value() ) << zeroStage.error();

    const auto rebuilt = rebuildFlatScanWall( *zeroStage, {}, cBaseLevel );
    ASSERT_TRUE( rebuilt.has_value() ) << rebuilt.error();

    EXPECT_TRUE( rebuilt->mesh.topology.findHoleRepresentiveEdges().empty() );
    EXPECT_TRUE( rebuilt->wallSeeds.any() );
    EXPECT_EQ( scanFaces( *rebuilt ), scanFaces( *zeroStage ) );
    EXPECT_NEAR( rebuilt->markup.bottomOcclusalLevel, cBaseLevel, 0.01f );
}

namespace
{

// above where the line on the vestibule runs, below the crowns
constexpr float cBaseAboveVestibuleLevel = -0.5f;
const float cBaseCutClearance = RealGingiva::ZeroStageParams{}.wall.baseCutClearance;

float lowestLevelOf( const MR::Mesh& mesh, const MR::VertBitSet& verts )
{
    float lowestLevel = std::numeric_limits<float>::max();
    for ( const MR::VertId v : verts )
        lowestLevel = std::min( lowestLevel, mesh.points[v].z );
    return lowestLevel;
}

float lowestScanLevel( const RealGingiva::ZeroStageResult& zeroStage )
{
    return lowestLevelOf( zeroStage.mesh, MR::getIncidentVerts( zeroStage.mesh.topology, scanFaces( zeroStage ) ) );
}

// the wall and the bottom included
float lowestLevel( const RealGingiva::ZeroStageResult& zeroStage )
{
    return lowestLevelOf( zeroStage.mesh, zeroStage.mesh.topology.getValidVerts() );
}

} // namespace

TEST( SmileInspectorTests_ZeroStageBuilder, ScanRunningBelowTheBaseIsCutOffFlatJustAboveIt )
{
    const auto onLowBase = buildOnFlatScan( {}, 0.f, {}, vestibuleHeight );
    ASSERT_TRUE( onLowBase.has_value() ) << onLowBase.error();
    ASSERT_LT( lowestScanLevel( *onLowBase ), cBaseAboveVestibuleLevel - 0.5f );

    const auto zeroStage = buildOnFlatScan( {}, 0.f, {}, vestibuleHeight, cBaseAboveVestibuleLevel );
    ASSERT_TRUE( zeroStage.has_value() ) << zeroStage.error();

    EXPECT_TRUE( zeroStage->mesh.topology.findHoleRepresentiveEdges().empty() );
    EXPECT_TRUE( zeroStage->markup.exportRegions.wall.any() );
    EXPECT_NEAR( zeroStage->markup.bottomOcclusalLevel, cBaseAboveVestibuleLevel, 0.01f );
    EXPECT_NEAR( lowestScanLevel( *zeroStage ), cBaseAboveVestibuleLevel + cBaseCutClearance, 1e-4f );
    EXPECT_GE( lowestLevel( *zeroStage ), cBaseAboveVestibuleLevel - 1e-4f );
    EXPECT_EQ( zeroStage->markup.underTooth[cLeftTooth].count(), onLowBase->markup.underTooth[cLeftTooth].count() );
    EXPECT_EQ( zeroStage->markup.underTooth[cRightTooth].count(), onLowBase->markup.underTooth[cRightTooth].count() );
}

TEST( SmileInspectorTests_ZeroStageBuilder, DimpleBelowTheBaseInsideTheLineIsClosedFlat )
{
    constexpr float cBaseAboveDimpleLevel = -1.f;
    const auto zeroStage = buildOnFlatScan( {}, 0.f, {}, dimpleHeight, cBaseAboveDimpleLevel );
    ASSERT_TRUE( zeroStage.has_value() ) << zeroStage.error();

    EXPECT_TRUE( zeroStage->mesh.topology.findHoleRepresentiveEdges().empty() );
    EXPECT_TRUE( zeroStage->markup.exportRegions.wall.any() );
    EXPECT_NEAR( lowestScanLevel( *zeroStage ), cBaseAboveDimpleLevel + cBaseCutClearance, 1e-4f );
    EXPECT_GE( lowestLevel( *zeroStage ), cBaseAboveDimpleLevel - 1e-4f );
}

TEST( SmileInspectorTests_ZeroStageBuilder, WallStoodAgainOnARaisedBaseCutsOffTheScanBelowIt )
{
    const auto zeroStage = buildOnFlatScan( {}, 0.f, {}, vestibuleHeight );
    ASSERT_TRUE( zeroStage.has_value() ) << zeroStage.error();
    ASSERT_LT( lowestScanLevel( *zeroStage ), cBaseAboveVestibuleLevel - 0.5f );

    const auto rebuilt = rebuildFlatScanWall( *zeroStage, zeroStage->wallSeeds, cBaseAboveVestibuleLevel );
    ASSERT_TRUE( rebuilt.has_value() ) << rebuilt.error();

    EXPECT_TRUE( rebuilt->mesh.topology.findHoleRepresentiveEdges().empty() );
    EXPECT_NEAR( rebuilt->markup.bottomOcclusalLevel, cBaseAboveVestibuleLevel, 0.01f );
    EXPECT_NEAR( lowestScanLevel( *rebuilt ), cBaseAboveVestibuleLevel + cBaseCutClearance, 1e-4f );
    EXPECT_GE( lowestLevel( *rebuilt ), cBaseAboveVestibuleLevel - 1e-4f );
    EXPECT_EQ( rebuilt->markup.underTooth[cLeftTooth].count(), zeroStage->markup.underTooth[cLeftTooth].count() );
    EXPECT_EQ( rebuilt->markup.underTooth[cRightTooth].count(), zeroStage->markup.underTooth[cRightTooth].count() );
}

TEST( SmileInspectorTests_ZeroStageBuilder, BaseAboveTheMarginsIsRefusedRatherThanCutThroughTheCrowns )
{
    const auto zeroStage = buildOnFlatScan( {}, 0.f );
    ASSERT_TRUE( zeroStage.has_value() ) << zeroStage.error();

    const auto rebuilt = rebuildFlatScanWall( *zeroStage, zeroStage->wallSeeds, 1.f );
    ASSERT_FALSE( rebuilt.has_value() );
    EXPECT_NE( rebuilt.error().find( "cut through the crown" ), std::string::npos ) << rebuilt.error();
}

TEST( SmileInspectorTests_ZeroStageBuilder, LineWhollyBelowTheBaseLeavesTheCutAlongThePlane )
{
    constexpr float cBaseAbovePlateauEdgeLevel = -0.3f;
    const auto onLowBase = buildOnFlatScan( {}, 0.f, {}, plateauHeight );
    ASSERT_TRUE( onLowBase.has_value() ) << onLowBase.error();
    ASSERT_LT( lowestScanLevel( *onLowBase ), cBaseAbovePlateauEdgeLevel - 0.5f );

    const auto zeroStage = buildOnFlatScan( {}, 0.f, {}, plateauHeight, cBaseAbovePlateauEdgeLevel );
    ASSERT_TRUE( zeroStage.has_value() ) << zeroStage.error();

    EXPECT_TRUE( zeroStage->mesh.topology.findHoleRepresentiveEdges().empty() );
    EXPECT_TRUE( zeroStage->markup.exportRegions.wall.any() );
    EXPECT_NEAR( lowestScanLevel( *zeroStage ), cBaseAbovePlateauEdgeLevel + cBaseCutClearance, 1e-4f );
    EXPECT_GE( lowestLevel( *zeroStage ), cBaseAbovePlateauEdgeLevel - 1e-4f );
}

TEST( SmileInspectorTests_ZeroStageBuilder, BaseAboveTheGingivaBetweenTheTeethIsRefusedRatherThanPartingTheScan )
{
    constexpr float cBaseAboveTroughLevel = -0.3f;
    const auto onLowBase = buildOnFlatScan( {}, 0.f, {}, troughHeight );
    ASSERT_TRUE( onLowBase.has_value() ) << onLowBase.error();
    ASSERT_LT( lowestScanLevel( *onLowBase ), cBaseAboveTroughLevel );

    const auto zeroStage = buildOnFlatScan( {}, 0.f, {}, troughHeight, cBaseAboveTroughLevel );
    ASSERT_FALSE( zeroStage.has_value() );
    EXPECT_NE( zeroStage.error().find( "part the scan in two" ), std::string::npos ) << zeroStage.error();
}

namespace
{

// Each edge by its two ends, which a save keeps while it numbers the edges anew.
std::set<std::pair<MR::VertId, MR::VertId>> edgeEnds(
    const MR::MeshTopology& topology, const MR::UndirectedEdgeBitSet& edges )
{
    std::set<std::pair<MR::VertId, MR::VertId>> ends;
    for ( const MR::UndirectedEdgeId ue : edges )
    {
        const MR::VertId org = topology.org( ue );
        const MR::VertId dest = topology.dest( ue );
        ends.emplace( std::min( org, dest ), std::max( org, dest ) );
    }
    return ends;
}

void saveZeroStage( const RealGingiva::ZeroStageResult& built, const std::filesystem::path& caseFolder )
{
    auto zeroStage = std::make_shared<DataModel::ZeroStageGingiva>();
    zeroStage->setGeometry( { .zeroStageMesh = built.mesh, .markup = built.markup, .basis = cFlatScanBasis } );
    MR::Object caseRoot;
    caseRoot.setName( "Case" );
    caseRoot.addChild( zeroStage );
    const auto saved = DataModel::saveToFolder( caseRoot, caseFolder, DataModel::CaseFileType::Autosave );
    ASSERT_TRUE( saved.has_value() ) << saved.error();
}

void expectLoadedLikeBuilt( const RealGingiva::ZeroStageResult& built, const std::filesystem::path& caseFolder )
{
    const auto caseTree = DataModel::loadFromFolder( caseFolder, DataModel::CaseFileType::Autosave );
    ASSERT_TRUE( caseTree.has_value() ) << caseTree.error();
    const auto loaded = caseTree->root->find<DataModel::ZeroStageGingiva>();
    ASSERT_TRUE( loaded && loaded->meshPtr() );
    EXPECT_EQ( loaded->getMarkup().toothSockets, built.markup.toothSockets );
    EXPECT_EQ( loaded->getMarkup().exportRegions.crown, built.markup.exportRegions.crown );
    DataModel::RealGingiva gingiva;
    gingiva.setGeometry( *loaded->meshPtr(), loaded->getMarkup().exportRegions );
    // a crease on any other edge is a speck on the bottom
    EXPECT_EQ(
        edgeEnds( gingiva.meshPtr()->topology, gingiva.creases() ),
        edgeEnds( built.mesh.topology, built.markup.exportRegions.bottomBoundary ) );
}

// The json object holding this field, wherever it is among the children.
Json::Value* findObjectJsonWith( Json::Value& objectJson, const std::string& field )
{
    if ( objectJson.isMember( field ) )
        return &objectJson;
    if ( !objectJson["Children"].isObject() )
        return nullptr;
    for ( const std::string& childKey : objectJson["Children"].getMemberNames() )
        if ( Json::Value* found = findObjectJsonWith( objectJson["Children"][childKey], field ) )
            return found;
    return nullptr;
}

Json::Value* findZeroStageJson( Json::Value& objectJson )
{
    return findObjectJsonWith( objectJson, "Markup" );
}

std::filesystem::path findCaseJson( const std::filesystem::path& caseFolder )
{
    for ( const auto& entry : std::filesystem::directory_iterator( caseFolder ) )
        if ( entry.path().extension() == ".json" )
            return entry.path();
    return {};
}

} // namespace

TEST( SmileInspectorTests_ZeroStageBuilder, GingivaOfALoadedZeroStageHasItsCreasesRoundTheBottom )
{
    const auto built = buildOnFlatScan( {}, 0.f );
    ASSERT_TRUE( built.has_value() ) << built.error();
    ASSERT_TRUE( built->markup.exportRegions.bottomBoundary.any() );
    const MR::UniqueTemporaryFolder caseFolder;
    ASSERT_NO_FATAL_FAILURE( saveZeroStage( *built, caseFolder ) );
    expectLoadedLikeBuilt( *built, caseFolder );
}

TEST( SmileInspectorTests_ZeroStageBuilder, ZeroStageOfVersion8IsReadWithItsSocketsAndWithoutItsEdgeIds )
{
    const auto built = buildOnFlatScan( {}, 0.f );
    ASSERT_TRUE( built.has_value() ) << built.error();
    const MR::UniqueTemporaryFolder caseFolder;
    ASSERT_NO_FATAL_FAILURE( saveZeroStage( *built, caseFolder ) );

    // written over as a build of version 8 wrote it: the crown and the edges in the markup, the sockets beside it
    std::filesystem::path caseJsonPath;
    for ( const auto& entry : std::filesystem::directory_iterator( caseFolder ) )
        if ( caseJsonPath.empty() && entry.path().extension() == ".json" )
            caseJsonPath = entry.path();
    auto caseJson = MR::deserializeJsonValue( caseJsonPath );
    ASSERT_TRUE( caseJson.has_value() ) << caseJson.error();
    ( *caseJson )["DataModelVersion"] = 8;
    Json::Value* zeroStageJson = findZeroStageJson( *caseJson );
    ASSERT_TRUE( zeroStageJson );
    Json::Value& markupJson = ( *zeroStageJson )["Markup"];
    markupJson["exportRegions"]["crown"] =
        MLHelpers::JsonReflection::serializeObject( built->markup.exportRegions.crown );
    markupJson["exportRegions"]["bottomBoundary"] =
        MLHelpers::JsonReflection::serializeObject( built->markup.exportRegions.bottomBoundary );
    ( *zeroStageJson )["ToothSockets"] = markupJson["toothSockets"];
    markupJson.removeMember( "toothSockets" );
    zeroStageJson->removeMember( "Params" );
    ASSERT_TRUE( MR::serializeJsonValue( *caseJson, caseJsonPath ).has_value() );

    expectLoadedLikeBuilt( *built, caseFolder );
    // built with the config's, which is all a case of version 8 knew, and with its rings left as they were
    const auto caseTree = DataModel::loadFromFolder( caseFolder, DataModel::CaseFileType::Autosave );
    ASSERT_TRUE( caseTree.has_value() ) << caseTree.error();
    const auto loaded = caseTree->root->find<DataModel::ZeroStageGingiva>();
    ASSERT_TRUE( loaded );
    DataModel::ZeroStageParams expectedParams = DataModel::loadZeroStageParams();
    expectedParams.marginCorrection.enabled = false;
    EXPECT_EQ(
        MLHelpers::JsonReflection::serializeObject( loaded->getParams() ),
        MLHelpers::JsonReflection::serializeObject( expectedParams ) );
}

TEST( SmileInspectorTests_ZeroStageBuilder, RealGingivaKeepsItsParamsThroughASave )
{
    const auto built = buildOnFlatScan( {}, 0.f );
    ASSERT_TRUE( built.has_value() ) << built.error();
    DataModel::ZeroStageParams params;
    params.socketRadius = 1.25f;
    params.wall.tangentScale = 0.3f;
    DataModel::DeformerParams tuning;
    tuning.sockets.wallReach = 0.5f;
    tuning.cleanup.passes = 1;
    auto realGingiva = DataModel::makeRealGingiva(
        { .zeroStageMesh = built->mesh,
          .markup = built->markup,
          .basis = cFlatScanBasis,
          .params = params,
          .baseRing = built->baseRing },
        DataModel::GingivaDeformerType::Laplacian, tuning );
    MR::Object caseRoot;
    caseRoot.setName( "Case" );
    caseRoot.addChild( realGingiva );
    const MR::UniqueTemporaryFolder caseFolder;
    const auto saved = DataModel::saveToFolder( caseRoot, caseFolder, DataModel::CaseFileType::Autosave );
    ASSERT_TRUE( saved.has_value() ) << saved.error();

    const auto caseTree = DataModel::loadFromFolder( caseFolder, DataModel::CaseFileType::Autosave );
    ASSERT_TRUE( caseTree.has_value() ) << caseTree.error();
    const auto loaded = caseTree->root->find<DataModel::RealGingiva>();
    ASSERT_TRUE( loaded && loaded->getZeroStage() );
    EXPECT_EQ( loaded->getDeformerParams(), tuning );
    EXPECT_EQ(
        MLHelpers::JsonReflection::serializeObject( loaded->getZeroStage()->getParams() ),
        MLHelpers::JsonReflection::serializeObject( params ) );
    ASSERT_TRUE( loaded->getZeroStage()->getBaseRingLayout() );
    EXPECT_EQ(
        MLHelpers::JsonReflection::serializeObject( *loaded->getZeroStage()->getBaseRingLayout() ),
        MLHelpers::JsonReflection::serializeObject( built->baseRing ) );
}

TEST( SmileInspectorTests_ZeroStageBuilder, ParamsTheCaseLacksComeFromTheConfigAndUnknownOnesAreSkipped )
{
    const auto built = buildOnFlatScan( {}, 0.f );
    ASSERT_TRUE( built.has_value() ) << built.error();
    DataModel::ZeroStageParams params;
    params.socketRadius = 1.25f;
    params.wall.tangentScale = 0.3f;
    DataModel::DeformerParams tuning;
    tuning.sockets.wallReach = 0.5f;
    tuning.cleanup.passes = 1;
    auto realGingiva = DataModel::makeRealGingiva(
        { .zeroStageMesh = built->mesh, .markup = built->markup, .basis = cFlatScanBasis, .params = params },
        DataModel::GingivaDeformerType::Laplacian, tuning );
    MR::Object caseRoot;
    caseRoot.setName( "Case" );
    caseRoot.addChild( realGingiva );
    const MR::UniqueTemporaryFolder caseFolder;
    ASSERT_TRUE( DataModel::saveToFolder( caseRoot, caseFolder, DataModel::CaseFileType::Autosave ).has_value() );

    // as a later build that added a field and dropped another would have written it
    const auto caseJsonPath = findCaseJson( caseFolder );
    ASSERT_FALSE( caseJsonPath.empty() );
    auto caseJson = MR::deserializeJsonValue( caseJsonPath );
    ASSERT_TRUE( caseJson.has_value() ) << caseJson.error();
    Json::Value* realGingivaJson = findObjectJsonWith( *caseJson, "DeformerParams" );
    Json::Value* zeroStageJson = findZeroStageJson( *caseJson );
    ASSERT_TRUE( realGingivaJson && zeroStageJson );
    ( *realGingivaJson )["DeformerParams"]["sockets"].removeMember( "wallReach" );
    ( *realGingivaJson )["DeformerParams"]["droppedSince"] = 1;
    ( *zeroStageJson )["Params"].removeMember( "socketRadius" );
    ( *zeroStageJson )["Params"].removeMember( "marginCorrection" );
    ( *zeroStageJson )["Params"]["wall"]["droppedSince"] = 1;
    ASSERT_TRUE( MR::serializeJsonValue( *caseJson, caseJsonPath ).has_value() );

    const auto caseTree = DataModel::loadFromFolder( caseFolder, DataModel::CaseFileType::Autosave );
    ASSERT_TRUE( caseTree.has_value() ) << caseTree.error();
    const auto loaded = caseTree->root->find<DataModel::RealGingiva>();
    ASSERT_TRUE( loaded && loaded->getZeroStage() );
    EXPECT_EQ( loaded->getDeformerParams().sockets.wallReach, DataModel::loadDeformerParams().sockets.wallReach );
    EXPECT_EQ( loaded->getDeformerParams().cleanup.passes, 1 );
    EXPECT_EQ( loaded->getZeroStage()->getParams().socketRadius, DataModel::loadZeroStageParams().socketRadius );
    EXPECT_EQ( loaded->getZeroStage()->getParams().wall.tangentScale, 0.3f );
    // the rings of a zero stage saved before they could be smoothed were left as the scan had them
    EXPECT_FALSE( loaded->getZeroStage()->getParams().marginCorrection.enabled );
    EXPECT_EQ(
        loaded->getZeroStage()->getParams().marginCorrection.smoothIterations,
        DataModel::loadZeroStageParams().marginCorrection.smoothIterations );
}

namespace
{

MR::Expected<RealGingiva::ZeroStageResult> buildOnPlateauWithShiftReach( const float reach )
{
    RealGingiva::ZeroStageParams params;
    params.wall.automaticBaseShiftReach = reach;
    params.wall.keepTerminalTeethUnshifted = false;
    return buildOnFlatScan( {}, 0.f, params, plateauHeight );
}

} // namespace

TEST( SmileInspectorTests_ZeroStageBuilder, AutomaticBaseShiftIsFittedInStepsWithinItsReachAndIsNoneWithoutOne )
{
    const auto unshifted = buildOnPlateauWithShiftReach( 0.f );
    ASSERT_TRUE( unshifted.has_value() ) << unshifted.error();
    EXPECT_EQ( unshifted->automaticBaseShift, 0.f );

    for ( const float reach : { 1.f, 4.f } )
    {
        const auto shifted = buildOnPlateauWithShiftReach( reach );
        ASSERT_TRUE( shifted.has_value() ) << shifted.error();
        const float shift = shifted->automaticBaseShift;
        EXPECT_LE( std::abs( shift ), reach ) << "reach " << reach;
        EXPECT_EQ( shift / 0.25f, std::round( shift / 0.25f ) ) << "reach " << reach;
    }

    // two teeth are both terminal: a shift faded out at them moves nothing, so none is fitted
    RealGingiva::ZeroStageParams tapered;
    tapered.wall.keepTerminalTeethUnshifted = true;
    const auto taperedStage = buildOnFlatScan( {}, 0.f, tapered, plateauHeight );
    ASSERT_TRUE( taperedStage.has_value() ) << taperedStage.error();
    EXPECT_EQ( taperedStage->automaticBaseShift, 0.f );
}

TEST( SmileInspectorTests_ZeroStageBuilder, WallStoodAgainWithItsStoredShiftFitsNoOther )
{
    const auto built = buildOnPlateauWithShiftReach( 4.f );
    ASSERT_TRUE( built.has_value() ) << built.error();
    constexpr float cStoredShift = 1.5f;
    RealGingiva::ZeroStageParams params;
    params.wall.keepTerminalTeethUnshifted = false;
    const FlatScanTeeth teeth;
    const auto rebuilt = RealGingiva::rebuildZeroStageWall(
        built->mesh, built->markup, built->wallSeeds,
        { .toothMargins = teeth.margins,
          .toothXfs = teeth.xfs,
          .fakeGingivaParams = makeFlatScanBase( cBaseLevel ),
          .params = params.wall,
          .automaticBaseShift = cStoredShift },
        cFlatScanBasis, params.interproximalOverlapHops, params.socketRadius );
    ASSERT_TRUE( rebuilt.has_value() ) << rebuilt.error();
    EXPECT_EQ( rebuilt->automaticBaseShift, cStoredShift );
}

TEST( SmileInspectorTests_ZeroStageBuilder, WallIsPushedOffARootSplitWhereItIsPushedAndTheRestIsKept )
{
    // the body of the gingiva, its side x > 7 standing for the wall, and a root sticking out through that side
    MR::Mesh gingivaMesh = MR::makeUVSphere( 10.f, 32, 32 );
    MR::FaceBitSet wallFaces( gingivaMesh.topology.faceSize() );
    for ( const auto f : gingivaMesh.topology.getValidFaces() )
    {
        if ( gingivaMesh.triCenter( f ).x > 7.f )
            wallFaces.set( f );
    }
    const MR::VertBitSet keptVerts =
        MR::getIncidentVerts( gingivaMesh.topology, gingivaMesh.topology.getValidFaces() - wallFaces );
    const MR::VertCoords pointsBefore = gingivaMesh.points;
    const size_t wallFaceCountBefore = wallFaces.count();

    const ToothID tooth = ToothID::fromFdi( 17 );
    const MR::Mesh rootMesh = MR::makeUVSphere( 1.5f, 16, 16 );
    DentalContainer<const MR::Mesh*> toothMeshes;
    toothMeshes[tooth] = &rootMesh;
    DentalContainer<MR::AffineXf3f> toothXfs;
    toothXfs[tooth] = MR::AffineXf3f::translation( MR::Vector3f( 10.f, 0.f, 0.f ) );

    RealGingiva::WallRootClearanceParams params;
    const RealGingiva::RootClearanceStats stats =
        RealGingiva::keepWallClearOfRoots( gingivaMesh, wallFaces, toothMeshes, toothXfs, params );
    EXPECT_GT( stats.intrudedVertCount, 0 );
    EXPECT_GT( wallFaces.count(), wallFaceCountBefore );

    for ( const auto v : keptVerts )
        ASSERT_EQ( gingivaMesh.points[v], pointsBefore[v] );

    const MR::AffineXf3f jawToTooth = toothXfs[tooth].inverse();
    const MR::VertBitSet wallVerts = MR::getIncidentVerts( gingivaMesh.topology, wallFaces ) - keptVerts;
    float worstClearance = std::numeric_limits<float>::max();
    for ( const auto v : wallVerts )
    {
        const auto distance = MR::findSignedDistance( jawToTooth( gingivaMesh.points[v] ), rootMesh );
        ASSERT_TRUE( distance.has_value() );
        worstClearance = std::min( worstClearance, distance->dist );
    }
    // the pushes are spread and smoothed, so some of the clearance may go, but no part of the root is left outside
    EXPECT_GT( worstClearance, 0.f );
}

namespace
{

float distanceToRing( const std::vector<MR::Vector3f>& ring, const MR::Vector3f& point )
{
    float nearestDistance = FLT_MAX;
    for ( size_t slice = 0; slice < ring.size(); ++slice )
    {
        const MR::Vector3f& start = ring[slice];
        const MR::Vector3f segment = ring[( slice + 1 ) % ring.size()] - start;
        const float share = std::clamp( MR::dot( point - start, segment ) / segment.lengthSq(), 0.f, 1.f );
        nearestDistance = std::min( nearestDistance, ( start + segment * share - point ).length() );
    }
    return nearestDistance;
}

MR::VertBitSet collectBaseRingVerts( const RealGingiva::ZeroStageResult& zeroStage )
{
    const MR::MeshTopology& topology = zeroStage.mesh.topology;
    MR::VertBitSet baseRingVerts( topology.vertSize() );
    for ( const MR::UndirectedEdgeId ue : zeroStage.markup.exportRegions.bottomBoundary )
    {
        baseRingVerts.set( topology.org( ue ) );
        baseRingVerts.set( topology.dest( ue ) );
    }
    return baseRingVerts;
}

std::optional<size_t> findSliceAt( const std::vector<MR::Vector3f>& ring, const MR::Vector3f& point )
{
    const auto found = std::ranges::find( ring, point );
    return found != ring.end() ? std::optional<size_t>( found - ring.begin() ) : std::nullopt;
}

} // namespace

TEST( SmileInspectorTests_ZeroStageBuilder, BaseRingHasAVertexPerSliceOfTheFakeGingivasBase )
{
    const auto zeroStage = buildOnFlatScan( {}, 0.f );
    ASSERT_TRUE( zeroStage.has_value() ) << zeroStage.error();
    const std::vector<MR::Vector3f>& ring = zeroStage->baseRing.zeroStageRing;
    ASSERT_FALSE( ring.empty() );

    const MR::VertBitSet baseRingVerts = collectBaseRingVerts( *zeroStage );
    size_t sliceVertCount = 0;
    for ( const MR::VertId v : baseRingVerts )
    {
        EXPECT_LT( distanceToRing( ring, zeroStage->mesh.points[v] ), 1e-3f ) << int( v );
        if ( findSliceAt( ring, zeroStage->mesh.points[v] ) )
            ++sliceVertCount;
    }
    // the trimline the wall was stood from has three times as many
    EXPECT_GE( sliceVertCount, ring.size() * 9 / 10 );
    EXPECT_LE( baseRingVerts.count(), ring.size() + ring.size() / 10 );
    EXPECT_TRUE( zeroStage->mesh.topology.findHoleRepresentiveEdges().empty() );
}

namespace
{

size_t countTurnedBottomFaces( const RealGingiva::ZeroStageResult& zeroStage, const MR::VertCoords& points )
{
    size_t turnedCount = 0;
    for ( const MR::FaceId f : zeroStage.markup.exportRegions.bottom )
        if ( RealGingiva::isFaceTurned(
                 MR::dirDblArea( zeroStage.mesh.topology, zeroStage.mesh.points, f ),
                 MR::dirDblArea( zeroStage.mesh.topology, points, f ) ) )
            ++turnedCount;
    return turnedCount;
}

} // namespace

TEST( SmileInspectorTests_ZeroStageBuilder, StageLaysTheBaseOutAroundItsTeethSliceBySlice )
{
    const auto zeroStage = buildOnFlatScan( {}, 0.f );
    ASSERT_TRUE( zeroStage.has_value() ) << zeroStage.error();
    const FlatScanTeeth teeth;
    const DataModel::BaseRingLayout& baseRing = zeroStage->baseRing;

    DentalContainer<MR::AffineXf3f> movedXfs = teeth.xfs;
    movedXfs[cRightTooth] = MR::AffineXf3f::translation( { 2.f, 1.f, 0.f } );
    // the extracted tooth keeps its slices, standing in for it where its neighbour carries it
    DentalContainer<MR::AffineXf3f> extractedXfs = movedXfs;
    extractedXfs.remove( cLeftTooth );
    // unsmoothed, the base goes exactly onto the stage's ring; smoothed along it, it keeps near
    for ( const auto [baseSmoothingRadius, offRingTolerance] : { std::pair( 0.f, 1e-3f ), std::pair( 4.f, 0.25f ) } )
    {
        RealGingiva::DeformerParams params;
        params.baseSmoothingRadius = baseSmoothingRadius;
        const auto deformer = RealGingiva::makePreparedDeformer(
            DataModel::GingivaDeformerType::Laplacian, params, zeroStage->mesh, zeroStage->markup, cFlatScanBasis,
            &baseRing );
        ASSERT_EQ( deformer->type(), DataModel::GingivaDeformerType::Laplacian );
        for ( const DentalContainer<MR::AffineXf3f>* stageXfs : { &movedXfs, &extractedXfs } )
        {
            MR::VertCoords points = zeroStage->mesh.points;
            const auto deformed = deformer->deformPoints(
                { .zeroStageMesh = zeroStage->mesh,
                  .markup = zeroStage->markup,
                  .basis = cFlatScanBasis,
                  .zeroStageToothXfs = teeth.xfs,
                  .targetToothXfs = *stageXfs },
                points );
            ASSERT_TRUE( deformed.has_value() ) << deformed.error();
            EXPECT_EQ( countTurnedBottomFaces( *zeroStage, points ), 0u ) << "smoothing " << baseSmoothingRadius;

            const std::vector<MR::Vector3f> stageRing = RealGingiva::layOutBaseRing( baseRing, teeth.xfs, *stageXfs );
            ASSERT_EQ( stageRing.size(), baseRing.zeroStageRing.size() );
            size_t sliceVertCount = 0;
            for ( const MR::VertId v : collectBaseRingVerts( *zeroStage ) )
            {
                const auto slice = findSliceAt( baseRing.zeroStageRing, zeroStage->mesh.points[v] );
                if ( !slice )
                    continue;
                ++sliceVertCount;
                EXPECT_NEAR( ( points[v] - stageRing[*slice] ).length(), 0.f, offRingTolerance )
                    << "slice " << *slice << ", smoothing " << baseSmoothingRadius;
            }
            EXPECT_GE( sliceVertCount, stageRing.size() * 9 / 10 );
        }
    }
}
