#include "Geometry/PlanarContours.h"

#include "MRMesh/MRFillContours2D.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRObjectMeshData.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRingIterator.h"

#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <string>
#include <vector>

namespace
{

constexpr float cThinnestWall = 1.f;
const PlanarContours::RelaxCrossingsParams cParams{
    .safeAngleDeg = 100.f, .minRadius = 2, .maxRadius = 4, .iterations = 3, .maxShiftInWalls = 0.25f };

// a prism standing on a loop at z = 0 with a flat top on topLoop (or the same loop) at z = 3, open at the bottom
void addPrism(
    std::vector<MR::Vector3f>& points, MR::Triangulation& tris, const std::vector<MR::Vector2f>& loop,
    const bool inward, const std::vector<MR::Vector2f>& topLoop = {} )
{
    const int n = int( loop.size() );
    const int first = int( points.size() );
    for ( const auto& p : loop )
        points.emplace_back( p.x, p.y, 0.f );
    for ( const auto& p : topLoop.empty() ? loop : topLoop )
        points.emplace_back( p.x, p.y, 3.f );
    MR::Vector2f center;
    for ( const auto& p : loop )
        center += p / float( n );
    points.emplace_back( center.x, center.y, 3.f );
    const MR::VertId c( first + 2 * n );
    auto addTri = [&]( MR::VertId a, MR::VertId b, MR::VertId d )
    {
        if ( inward )
            std::swap( b, d );
        tris.push_back( { a, b, d } );
    };
    for ( int i = 0; i < n; ++i )
    {
        const MR::VertId b0( first + i ), b1( first + ( i + 1 ) % n );
        const MR::VertId t0( first + n + i ), t1( first + n + ( i + 1 ) % n );
        addTri( b0, b1, t1 );
        addTri( b0, t1, t0 );
        addTri( t0, t1, c );
    }
}

std::vector<MR::Vector2f> circle( const float radius, const int n )
{
    std::vector<MR::Vector2f> res;
    for ( int i = 0; i < n; ++i )
    {
        const float a = 2.f * MR::PI_F * float( i ) / float( n );
        res.emplace_back( radius * std::cos( a ), radius * std::sin( a ) );
    }
    return res;
}

struct HollowBottom
{
    MR::Mesh mesh;
    MR::FaceBitSet innerFaces;
    MR::VertId firstInnerVert;
};

// the outer wall of a hollow model cut by its bottom plane, with a piece of the inner side standing on `innerLoop`
HollowBottom makeHollowBottom(
    const std::vector<MR::Vector2f>& innerLoop, const std::vector<MR::Vector2f>& innerTop = {} )
{
    std::vector<MR::Vector3f> points;
    MR::Triangulation tris;
    addPrism( points, tris, circle( 10.f, 48 ), false );
    const int outerFaceCount = int( tris.size() );
    HollowBottom res;
    res.firstInnerVert = MR::VertId( int( points.size() ) );
    addPrism( points, tris, innerLoop, true, innerTop );

    res.mesh = MR::Mesh::fromTriangles( MR::VertCoords( points.begin(), points.end() ), tris );
    res.innerFaces.resize( res.mesh.topology.faceSize() );
    for ( int f = outerFaceCount; f < int( tris.size() ); ++f )
        res.innerFaces.set( MR::FaceId( f ) );
    return res;
}

// a gyroid strut cut along its wall: a needle whose sides close up into one slit at its tip, both running over the
// same segment, the tip itself two vertices at one point
std::vector<MR::Vector2f> needleWithSlitTip()
{
    return { { -1.f, -0.05f }, { -0.5f, -0.05f }, { 0.f, -0.05f },  { 0.5f, -0.05f },
             { 0.6f, 0.f },    { 0.7f, 0.f },     { 0.7f, 0.f },    { 0.6f, 0.f },
             { 0.5f, 0.05f },  { 0.f, 0.05f },    { -0.5f, 0.05f }, { -1.f, 0.05f } };
}

MR::Expected<void> fillBottom( const MR::Mesh& mesh )
{
    MR::ObjectMeshData data;
    data.mesh = std::make_shared<MR::Mesh>( mesh );
    auto contours = MR::findLeftBoundary( mesh.topology );
    return MR::fillPlanarHole( data, contours );
}

} // namespace

TEST( SmileInspectorTests_PrintableModelBottomRelax, ANeedleWithASlitTipIsRelaxedSoTheBottomFills )
{
    HollowBottom hollow = makeHollowBottom( needleWithSlitTip() );
    const auto contours = MR::findLeftBoundary( hollow.mesh.topology );
    ASSERT_EQ( contours.size(), 2u );
    const auto unrelaxed = fillBottom( hollow.mesh );
    ASSERT_FALSE( unrelaxed.has_value() );
    EXPECT_NE( unrelaxed.error().find( "self-intersections" ), std::string::npos ) << unrelaxed.error();

    const MR::Mesh before = hollow.mesh;
    ASSERT_TRUE(
        PlanarContours::relaxCutContourCrossings(
            hollow.mesh, contours, hollow.innerFaces, MR::Vector3f::plusZ(), cThinnestWall, cParams ) );
    EXPECT_TRUE( fillBottom( hollow.mesh ).has_value() );

    int moved = 0;
    for ( const MR::VertId v : hollow.mesh.topology.getValidVerts() )
    {
        const MR::Vector3f shift = hollow.mesh.points[v] - before.points[v];
        if ( v < hollow.firstInnerVert )
            EXPECT_EQ( shift, MR::Vector3f() ) << "an outer vertex moved: " << int( v );
        EXPECT_LE( shift.length(), 0.25f * cThinnestWall + 1e-6f );
        EXPECT_EQ( shift.z, 0.f );
        moved += shift != MR::Vector3f();
    }
    EXPECT_GT( moved, 0 );
}

// a bow tie with straight walls on it is undone only by turning the walls over, which the relax refuses
TEST( SmileInspectorTests_PrintableModelBottomRelax, ABowTieThatWouldTurnItsWallsOverIsLeftAlone )
{
    auto loop = circle( 2.f, 48 );
    loop[5] = loop[6] + 0.5f * ( loop[6] - loop[5] );
    HollowBottom hollow = makeHollowBottom( loop );
    ASSERT_FALSE( fillBottom( hollow.mesh ).has_value() );

    const MR::Mesh before = hollow.mesh;
    EXPECT_FALSE(
        PlanarContours::relaxCutContourCrossings(
            hollow.mesh, MR::findLeftBoundary( hollow.mesh.topology ), hollow.innerFaces, MR::Vector3f::plusZ(),
            cThinnestWall, cParams ) );
    for ( const MR::VertId v : hollow.mesh.topology.getValidVerts() )
        EXPECT_EQ( hollow.mesh.points[v], before.points[v] );
}

TEST( SmileInspectorTests_PrintableModelBottomRelax, CleanContoursAreLeftAlone )
{
    HollowBottom hollow = makeHollowBottom( circle( 2.f, 48 ) );
    const MR::Mesh before = hollow.mesh;
    EXPECT_FALSE(
        PlanarContours::relaxCutContourCrossings(
            hollow.mesh, MR::findLeftBoundary( hollow.mesh.topology ), hollow.innerFaces, MR::Vector3f::plusZ(),
            cThinnestWall, cParams ) );
    for ( const MR::VertId v : hollow.mesh.topology.getValidVerts() )
        EXPECT_EQ( hollow.mesh.points[v], before.points[v] );
}

// the sides of a needle cross at its cut behind a sharp tip, which touches the outer wall with its neighbours and stays
TEST( SmileInspectorTests_PrintableModelBottomRelax, ANeedleCrossingBeforeAFixedSharpTipIsRelaxedAroundIt )
{
    std::vector<MR::Vector2f> top = { { -1.f, -0.05f }, { -0.5f, -0.05f }, { 0.f, -0.05f }, { 0.3f, -0.04f },
                                      { 0.5f, -0.03f }, { 0.7f, 0.f },     { 0.5f, 0.03f }, { 0.3f, 0.04f },
                                      { 0.f, 0.05f },   { -0.5f, 0.05f },  { -1.f, 0.05f } };
    std::vector<MR::Vector2f> bottom = top;
    bottom[3].y = 0.02f;
    bottom[7].y = -0.02f;
    HollowBottom hollow = makeHollowBottom( bottom, top );
    const MR::VertId tip = hollow.firstInnerVert + 5;
    for ( const MR::EdgeId e : MR::orgRing( hollow.mesh.topology, tip ) )
        if ( const MR::FaceId f = hollow.mesh.topology.left( e ) )
            hollow.innerFaces.reset( f );
    const auto contours = MR::findLeftBoundary( hollow.mesh.topology );
    ASSERT_FALSE( fillBottom( hollow.mesh ).has_value() );

    const MR::Mesh before = hollow.mesh;
    ASSERT_TRUE(
        PlanarContours::relaxCutContourCrossings(
            hollow.mesh, contours, hollow.innerFaces, MR::Vector3f::plusZ(), cThinnestWall, cParams ) );
    EXPECT_TRUE( fillBottom( hollow.mesh ).has_value() );
    EXPECT_EQ( hollow.mesh.points[tip], before.points[tip] );
}
