#include "DentalGeometry/RealGingiva/InitialTrimline.h"

#include "Geometry/ArchFormApproximation.h"
#include "Geometry/TrimlineUtils.h"

#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshFillHole.h"
#include "MRMesh/MRRegularGridMesh.h"

#include <gtest/gtest.h>

namespace
{

constexpr float cGridStep = 0.5f;
constexpr size_t cGridWidth = 81;
constexpr size_t cGridHeight = 61;
constexpr float cCrownRadius = 3.f;
const MR::Vector3f cLeftCrownCenter( 14.f, 15.f, 0.f );
const MR::Vector3f cRightCrownCenter( 26.f, 15.f, 0.f );
const ToothID cLeftTooth = ToothID::fromFdi( 11 );
const ToothID cRightTooth = ToothID::fromFdi( 21 );

// a flat scan 40 x 30 mm in the z = 0 plane
MR::Mesh makeFlatScan()
{
    auto mesh = MR::makeRegularGridMesh(
        cGridWidth, cGridHeight, []( size_t, size_t ) { return true; },
        []( size_t x, size_t y ) { return MR::Vector3f( float( x ) * cGridStep, float( y ) * cGridStep, 0.f ); } );
    EXPECT_TRUE( mesh.has_value() );
    return std::move( *mesh );
}

MR::VertId findNearestVert( const MR::Mesh& mesh, const MR::Vector3f& point )
{
    MR::VertId nearestVert;
    float nearestDistSq = FLT_MAX;
    for ( const MR::VertId v : mesh.topology.getValidVerts() )
    {
        const float distSq = ( mesh.points[v] - point ).lengthSq();
        if ( distSq < nearestDistSq )
        {
            nearestDistSq = distSq;
            nearestVert = v;
        }
    }
    return nearestVert;
}

MR::FaceBitSet facesWithinRadius( const MR::Mesh& mesh, const MR::Vector3f& center, const float radius )
{
    MR::FaceBitSet faces( mesh.topology.faceSize() );
    for ( const MR::FaceId f : mesh.topology.getValidFaces() )
        if ( ( mesh.triCenter( f ) - center ).length() < radius )
            faces.set( f );
    return faces;
}

// a straight arch along x, so the arch coordinate of a point is its x
class StraightArch : public IArchForm
{
public:
    explicit StraightArch( const float archY ) : archY_( archY ) {}
    virtual std::shared_ptr<IArchForm> clone() const override { return std::make_shared<StraightArch>( *this ); }
    virtual std::shared_ptr<MR::Polyline3> buildPolyline( float ) override { return {}; }
    virtual MR::Vector3f operator()( const float t ) const override { return { t, archY_, 0.f }; }
    virtual bool operator==( const IArchForm& other ) const override
    {
        return dynamic_cast<const StraightArch*>( &other ) != nullptr;
    }
    virtual MR::Vector3f tangentNorm( const float ) const override { return MR::Vector3f::plusX(); }
    virtual MR::Vector3f outerOrthoNorm( const float ) const override { return MR::Vector3f::plusY(); }
    virtual float getClosestPoint( const MR::Vector3f& point, const float*, float ) const override { return point.x; }
    virtual MR::Plane3f getBasePlane() const override { return { MR::Vector3f::plusZ(), 0.f }; }
    virtual MR::Matrix3f getBasis() const override { return {}; }
    virtual std::map<float, float> buildLengthMap( const float, const bool, const float, const float ) const override
    {
        return {};
    }
    virtual void modifyArchKeypoint( const KeyPoint, const MR::Vector3f& ) override {}
    virtual void modifyArchShape( const float, const MR::Vector3f& ) override {}
    virtual void applyTransform( const MR::AffineXf3f& ) override {}
    virtual const std::vector<float> getControlsPoints( const int ) const override { return {}; }
    virtual int getOriginIndex( const int ) const override { return 0; }
private:
    float archY_ = 0.f;
};

// three crowns in a row, the last one alone past a 9 mm gap, wider than twice cGapLayoutOffset
const MR::Vector3f cGapLeftCrownCenter( 8.f, 15.f, 0.f );
const MR::Vector3f cGapMiddleCrownCenter( 15.f, 15.f, 0.f );
const MR::Vector3f cLoneCrownCenter( 30.f, 15.f, 0.f );
constexpr float cGapLayoutOffset = 3.f;

struct LoneToothLayout
{
    MR::Mesh jawScanMesh;
    MR::Mesh gingivaScanMesh;
    DentalContainer<MR::FaceBitSet> toothAreas;
};

LoneToothLayout makeLoneToothLayout()
{
    LoneToothLayout layout{ .jawScanMesh = makeFlatScan() };
    layout.toothAreas[ToothID::fromFdi( 12 )] =
        facesWithinRadius( layout.jawScanMesh, cGapLeftCrownCenter, cCrownRadius );
    layout.toothAreas[ToothID::fromFdi( 11 )] =
        facesWithinRadius( layout.jawScanMesh, cGapMiddleCrownCenter, cCrownRadius );
    layout.toothAreas[ToothID::fromFdi( 21 )] = facesWithinRadius( layout.jawScanMesh, cLoneCrownCenter, cCrownRadius );
    layout.gingivaScanMesh = layout.jawScanMesh;
    for ( const auto toothArea : layout.toothAreas )
        layout.gingivaScanMesh.deleteFaces( toothArea.value() );
    return layout;
}

void expectLineRoundTheLoneTooth(
    const MR::Mesh& gingivaScanMesh, const std::vector<MR::VertId>& keyVerts, const float gapOffset )
{
    ASSERT_GE( keyVerts.size(), 3 );
    const float gapMiddleX = 0.5f * ( cGapMiddleCrownCenter.x + cLoneCrownCenter.x );
    bool passesBeyondLeftCrown = false;
    bool passesBeyondLoneCrownCenter = false;
    size_t gapMiddleKeyVertCount = 0;
    for ( const MR::VertId v : keyVerts )
    {
        const MR::Vector3f& point = gingivaScanMesh.points[v];
        passesBeyondLeftCrown = passesBeyondLeftCrown || point.x < cGapLeftCrownCenter.x - cCrownRadius;
        passesBeyondLoneCrownCenter = passesBeyondLoneCrownCenter || point.x > cLoneCrownCenter.x;
        // mid-gap the nearest source is the bridge along the arch, so the line keeps the offset from the arch
        if ( std::abs( point.x - gapMiddleX ) < 2.f )
        {
            ++gapMiddleKeyVertCount;
            EXPECT_NEAR( std::abs( point.y - cGapMiddleCrownCenter.y ), gapOffset, 2.f * cGridStep );
        }
    }
    EXPECT_TRUE( passesBeyondLeftCrown );
    EXPECT_TRUE( passesBeyondLoneCrownCenter );
    EXPECT_GE( gapMiddleKeyVertCount, 2 );
}

} // namespace

TEST( SmileInspectorTests_InitialTrimline, DropSharpTurnsDropsOnlyTheSpike )
{
    const MR::Mesh mesh = makeFlatScan();
    // a square loop with a spike poking out of its right side
    const std::vector<MR::Vector3f> loopPoints{ { 10.f, 10.f, 0.f },  { 15.f, 10.f, 0.f }, { 20.f, 10.f, 0.f },
                                                { 30.f, 12.5f, 0.f }, { 20.f, 15.f, 0.f }, { 20.f, 20.f, 0.f },
                                                { 15.f, 20.f, 0.f },  { 10.f, 20.f, 0.f } };
    std::vector<MR::VertId> keyVerts;
    for ( const MR::Vector3f& point : loopPoints )
        keyVerts.push_back( findNearestVert( mesh, point ) );
    const MR::VertId spikeVert = keyVerts[3];

    std::vector<MR::VertId> keptAll = keyVerts;
    TrimlineUtils::dropSharpTurns( keptAll, mesh, 60.f, 0 );
    EXPECT_EQ( keptAll, keyVerts );

    std::vector<MR::VertId> keptThree = keyVerts;
    TrimlineUtils::dropSharpTurns( keptThree, mesh, 179.f, keptThree.size() );
    EXPECT_EQ( keptThree.size(), 3 );

    TrimlineUtils::dropSharpTurns( keyVerts, mesh, 60.f, keyVerts.size() / 2 );
    ASSERT_EQ( keyVerts.size(), loopPoints.size() - 1 );
    EXPECT_EQ( std::ranges::find( keyVerts, spikeVert ), keyVerts.end() );
}

TEST( SmileInspectorTests_InitialTrimline, DropSharpTurnsBesideFixedKeepsTheFixedPoints )
{
    const MR::Mesh mesh = makeFlatScan();
    // the same square loop with a spike, the spike standing for the end of a terminal cap
    const std::vector<MR::Vector3f> loopPoints{ { 10.f, 10.f, 0.f },  { 15.f, 10.f, 0.f }, { 20.f, 10.f, 0.f },
                                                { 30.f, 12.5f, 0.f }, { 20.f, 15.f, 0.f }, { 20.f, 20.f, 0.f },
                                                { 15.f, 20.f, 0.f },  { 10.f, 20.f, 0.f } };
    std::vector<MR::VertId> keyVerts;
    for ( const MR::Vector3f& point : loopPoints )
        keyVerts.push_back( findNearestVert( mesh, point ) );
    const MR::VertId spikeVert = keyVerts[3];
    MR::VertBitSet fixedVerts( mesh.topology.vertSize() );
    fixedVerts.set( spikeVert );

    std::vector<MR::VertId> keptBesideSpike = keyVerts;
    EXPECT_EQ( TrimlineUtils::dropSharpTurnsBesideFixed( keptBesideSpike, fixedVerts, mesh, 60.f, 1 ), 1 );
    EXPECT_NE( std::ranges::find( keptBesideSpike, spikeVert ), keptBesideSpike.end() );
    EXPECT_EQ( std::ranges::find( keptBesideSpike, keyVerts[2] ), keptBesideSpike.end() );

    fixedVerts.set( keyVerts[2] );
    fixedVerts.set( keyVerts[4] );
    std::vector<MR::VertId> keptAroundFixedRun = keyVerts;
    EXPECT_EQ(
        TrimlineUtils::dropSharpTurnsBesideFixed( keptAroundFixedRun, fixedVerts, mesh, 60.f, keyVerts.size() ), 0 );
    EXPECT_EQ( keptAroundFixedRun, keyVerts );
}

// a scan closed by a fan to a point below it, as a solid scan with its base filled
MR::Mesh closeWithBase( MR::Mesh mesh )
{
    const MR::EdgeId rimEdge = mesh.topology.findHoleRepresentiveEdges().front();
    const MR::VertId baseVert = MR::fillHoleTrivially( mesh, rimEdge );
    mesh.points[baseVert] = { 20.f, 15.f, -20.f };
    return mesh;
}

// the flat scan turned straight down along y = cBaseWallY, as the gingiva of a solid scan meets the wall of its base
constexpr size_t cBaseWallRow = 12;
constexpr float cBaseWallY = float( cBaseWallRow ) * cGridStep;
// a crown 3.5 mm from the wall, closer than twice the offset of 4 mm the test lays the line at
const MR::Vector3f cCrownByTheWallCenter( 20.f, cBaseWallY + 3.5f + cCrownRadius, 0.f );

MR::Mesh makeScanWithBaseWall()
{
    auto mesh = MR::makeRegularGridMesh(
        cGridWidth, cGridHeight, []( size_t, size_t ) { return true; },
        []( size_t x, size_t y )
        {
            const float wallDepth = y < cBaseWallRow ? float( cBaseWallRow - y ) * cGridStep : 0.f;
            return MR::Vector3f( float( x ) * cGridStep, std::max( float( y ) * cGridStep, cBaseWallY ), -wallDepth );
        } );
    EXPECT_TRUE( mesh.has_value() );
    return closeWithBase( std::move( *mesh ) );
}

struct LineByTheWall
{
    MR::Mesh gingivaScanMesh;
    std::vector<MR::VertId> keyVerts;
};

LineByTheWall layLineByTheWall( const float minBaseEdgeLength )
{
    const MR::Mesh jawScanMesh = makeScanWithBaseWall();
    EXPECT_TRUE( jawScanMesh.topology.isClosed() );
    DentalContainer<MR::FaceBitSet> toothAreas;
    toothAreas[cLeftTooth] = facesWithinRadius( jawScanMesh, cCrownByTheWallCenter, cCrownRadius );
    LineByTheWall lineByTheWall{ .gingivaScanMesh = jawScanMesh };
    lineByTheWall.gingivaScanMesh.deleteFaces( toothAreas[cLeftTooth] );

    RealGingiva::InitialTrimlineParams params;
    params.marginOffset = 4.f;
    params.controllersAmount = 30;
    params.terminalTooth = false;
    params.minBaseEdgeLength = minBaseEdgeLength;
    const auto trimline = RealGingiva::buildInitialTrimline(
        lineByTheWall.gingivaScanMesh, jawScanMesh, toothAreas, nullptr, {}, params );
    EXPECT_TRUE( trimline.has_value() ) << trimline.error();
    if ( trimline )
        lineByTheWall.keyVerts = trimline->keyVerts;
    return lineByTheWall;
}

void expectLineKeepsTheOffsetAroundTheCrowns( const MR::Mesh& jawScanMesh )
{
    DentalContainer<MR::FaceBitSet> toothAreas;
    toothAreas[cLeftTooth] = facesWithinRadius( jawScanMesh, cLeftCrownCenter, cCrownRadius );
    toothAreas[cRightTooth] = facesWithinRadius( jawScanMesh, cRightCrownCenter, cCrownRadius );

    // the gingiva scan is the jaw scan with the crowns cut out, its vertices left where they were
    MR::Mesh gingivaScanMesh = jawScanMesh;
    gingivaScanMesh.deleteFaces( toothAreas[cLeftTooth] | toothAreas[cRightTooth] );

    RealGingiva::InitialTrimlineParams params;
    params.marginOffset = 4.f;
    params.controllersAmount = 30;
    params.terminalTooth = false;
    const auto trimline =
        RealGingiva::buildInitialTrimline( gingivaScanMesh, jawScanMesh, toothAreas, nullptr, {}, params );
    ASSERT_TRUE( trimline.has_value() ) << trimline.error();

    EXPECT_TRUE( trimline->marginVerts.index()[cLeftTooth] && trimline->marginVerts.index()[cRightTooth] );
    EXPECT_TRUE( trimline->forbiddenVerts.none() );
    ASSERT_GE( trimline->keyVerts.size(), 3 );

    const MR::VertBitSet scanBoundaryVerts = gingivaScanMesh.topology.findBdVerts();
    for ( const MR::VertId v : trimline->keyVerts )
    {
        EXPECT_FALSE( scanBoundaryVerts.test( v ) );
        const MR::Vector3f& point = gingivaScanMesh.points[v];
        const float distToCrowns =
            std::min( ( point - cLeftCrownCenter ).length(), ( point - cRightCrownCenter ).length() ) - cCrownRadius;
        EXPECT_NEAR( distToCrowns, params.marginOffset, 2.f * cGridStep );
    }
}

TEST( SmileInspectorTests_InitialTrimline, LineKeepsTheOffsetAroundTheCrowns )
{
    expectLineKeepsTheOffsetAroundTheCrowns( makeFlatScan() );
}

TEST( SmileInspectorTests_InitialTrimline, SolidScanWithNoRimGetsTheLineToo )
{
    const MR::Mesh solidScanMesh = closeWithBase( makeFlatScan() );
    ASSERT_TRUE( solidScanMesh.topology.isClosed() );
    expectLineKeepsTheOffsetAroundTheCrowns( solidScanMesh );
}

TEST( SmileInspectorTests_InitialTrimline, SolidScanLineStopsMidwayToTheBaseWall )
{
    const LineByTheWall lineByTheWall = layLineByTheWall( 20.f );
    ASSERT_GE( lineByTheWall.keyVerts.size(), 3 );
    size_t towardsWallKeyVertCount = 0;
    for ( const MR::VertId v : lineByTheWall.keyVerts )
    {
        const MR::Vector3f& point = lineByTheWall.gingivaScanMesh.points[v];
        EXPECT_GT( point.y, cBaseWallY );
        EXPECT_FLOAT_EQ( point.z, 0.f );
        if ( std::abs( point.x - cCrownByTheWallCenter.x ) < 1.5f && point.y < cCrownByTheWallCenter.y )
        {
            ++towardsWallKeyVertCount;
            const float distToCrown = ( point - cCrownByTheWallCenter ).length() - cCrownRadius;
            EXPECT_NEAR( distToCrown, 1.75f, 2.f * cGridStep );
        }
    }
    EXPECT_GE( towardsWallKeyVertCount, 1 );
}

TEST( SmileInspectorTests_InitialTrimline, SolidScanLineRunsDownTheWallWithoutTheBaseEdge )
{
    // a base edge needing more length than the scan has leaves the solid scan with no rim at all
    const LineByTheWall lineByTheWall = layLineByTheWall( FLT_MAX );
    ASSERT_GE( lineByTheWall.keyVerts.size(), 3 );
    const auto onTheWall = [&]( const MR::VertId v )
    {
        return lineByTheWall.gingivaScanMesh.points[v].z < 0.f;
    };
    EXPECT_TRUE( std::ranges::any_of( lineByTheWall.keyVerts, onTheWall ) );
}

TEST( SmileInspectorTests_InitialTrimline, LineTakesInALoneToothPastAGap )
{
    const LoneToothLayout layout = makeLoneToothLayout();
    RealGingiva::InitialTrimlineParams params;
    params.marginOffset = cGapLayoutOffset;
    params.controllersAmount = 40;
    params.keyPointsPerTooth = 0;
    params.terminalTooth = false;
    const StraightArch arch( cGapMiddleCrownCenter.y );
    const auto trimline = RealGingiva::buildInitialTrimline(
        layout.gingivaScanMesh, layout.jawScanMesh, layout.toothAreas, &arch, {}, params );
    ASSERT_TRUE( trimline.has_value() ) << trimline.error();
    expectLineRoundTheLoneTooth( layout.gingivaScanMesh, trimline->keyVerts, params.marginOffset );
}

TEST( SmileInspectorTests_InitialTrimline, TerminalOffsetRampsOverTheLoneToothNotOverTheGap )
{
    const LoneToothLayout layout = makeLoneToothLayout();
    RealGingiva::InitialTrimlineParams params;
    params.marginOffset = cGapLayoutOffset;
    params.controllersAmount = 40;
    params.keyPointsPerTooth = 0;
    params.terminalTooth = true;
    params.terminalToothOffset = 0.f;
    params.terminalTransitionTeeth = 0;
    const StraightArch arch( cGapMiddleCrownCenter.y );
    const auto trimline = RealGingiva::buildInitialTrimline(
        layout.gingivaScanMesh, layout.jawScanMesh, layout.toothAreas, &arch, {}, params );
    ASSERT_TRUE( trimline.has_value() ) << trimline.error();
    // the middle tooth keeps the full offset, and a ramp from it over the gap would halve it mid-gap
    expectLineRoundTheLoneTooth( layout.gingivaScanMesh, trimline->keyVerts, params.marginOffset );
}

TEST( SmileInspectorTests_InitialTrimline, KeyPointsKeepToTheirTeethAsTheOffsetChanges )
{
    const LoneToothLayout layout = makeLoneToothLayout();
    const StraightArch arch( cGapMiddleCrownCenter.y );
    for ( const float offset : { cGapLayoutOffset, cGapLayoutOffset + 1.f } )
    {
        RealGingiva::InitialTrimlineParams params;
        params.marginOffset = offset;
        params.keyPointsPerTooth = 1;
        params.terminalTooth = false;
        const auto trimline = RealGingiva::buildInitialTrimline(
            layout.gingivaScanMesh, layout.jawScanMesh, layout.toothAreas, &arch, {}, params );
        ASSERT_TRUE( trimline.has_value() ) << trimline.error();
        // a point across the middle of each tooth on either side of the arch, wherever the offset puts the line
        for ( const MR::Vector3f& crownCenter : { cGapLeftCrownCenter, cGapMiddleCrownCenter, cLoneCrownCenter } )
        {
            const auto acrossTheTooth = [&]( const MR::VertId v, const bool outer )
            {
                const MR::Vector3f& point = layout.gingivaScanMesh.points[v];
                return std::abs( point.x - crownCenter.x ) <= cGridStep && ( point.y > crownCenter.y ) == outer;
            };
            EXPECT_TRUE(
                std::ranges::any_of( trimline->keyVerts, [&]( MR::VertId v ) { return acrossTheTooth( v, true ); } ) );
            EXPECT_TRUE(
                std::ranges::any_of( trimline->keyVerts, [&]( MR::VertId v ) { return acrossTheTooth( v, false ); } ) );
        }
    }
}
