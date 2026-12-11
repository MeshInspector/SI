#include "DentalGeometry/DentalBoolean.h"

#include "MRMesh/MRBooleanOperation.h"
#include "MRMesh/MRCube.h"
#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshSubdivide.h"

#include <gtest/gtest.h>

namespace
{

MR::FaceBitSet findFacesAbove( const MR::Mesh& mesh, const float minZ )
{
    MR::FaceBitSet facesAbove( mesh.topology.faceSize() );
    for ( const auto f : mesh.topology.getValidFaces() )
    {
        if ( mesh.triCenter( f ).z > minZ )
            facesAbove.set( f );
    }
    return facesAbove;
}

MR::Mesh makeOpenCubeCrossingTheCenteredCube()
{
    MR::Mesh openCube = MR::makeCube( MR::Vector3f( 2.f, 2.f, 2.f ), MR::Vector3f( 0.f, 0.f, 0.f ) );
    MR::FaceBitSet bottomTriangle( openCube.topology.faceSize() );
    for ( const auto f : openCube.topology.getValidFaces() )
    {
        if ( openCube.triCenter( f ).z < 0.01f )
        {
            bottomTriangle.set( f );
            break;
        }
    }
    openCube.deleteFaces( bottomTriangle );
    return openCube;
}

} // namespace

TEST( DentalBooleanTest, FailedUnionFallsBackWithTheRegionsOfMeshA )
{
    const MR::Mesh meshA = MR::makeCube( MR::Vector3f( 2.f, 2.f, 2.f ), MR::Vector3f( -1.f, -1.f, -1.f ) );
    const MR::Mesh meshB = makeOpenCubeCrossingTheCenteredCube();
    const MR::FaceBitSet topFacesOfMeshA = findFacesAbove( meshA, 0.9f );

    int healCallbackCalls = 0;
    const DentalBoolean::MeshHealedCallback countHealCallbackCalls =
        [&healCallbackCalls]( const MR::Mesh&, const MR::Mesh&, const MR::FaceMap& )
    {
        ++healCallbackCalls;
    };

    DentalBoolean::DentalBooleanWithMeshHealingParams noHealingParams;
    noHealingParams.maxHealingIterations = 0;

    MR::BooleanResultMapper mapper;
    const MR::BooleanResult booleanResult = DentalBoolean::dentalBooleanWithMeshHealing(
        meshA, meshB, MR::BooleanOperation::Union, nullptr, &mapper, {}, noHealingParams, nullptr,
        countHealCallbackCalls, countHealCallbackCalls );
    ASSERT_TRUE( booleanResult.valid() );
    ASSERT_EQ(
        booleanResult.mesh.topology.numValidFaces(), meshA.topology.numValidFaces() + meshB.topology.numValidFaces() )
        << "the union was expected to fail and fall back to appending B";

    EXPECT_EQ( healCallbackCalls, 0 );
    const MR::FaceBitSet mappedTopFaces = mapper.map( topFacesOfMeshA, MR::BooleanResultMapper::MapObject::A );
    EXPECT_EQ( mappedTopFaces.count(), topFacesOfMeshA.count() );
    for ( const auto f : topFacesOfMeshA )
        EXPECT_TRUE( mappedTopFaces.test( f ) );
}

TEST( DentalBooleanTest, FakeBooleanAsAddPartKeepsTheRegionsOfMeshA )
{
    const MR::Mesh meshA = MR::makeCube( MR::Vector3f( 2.f, 2.f, 2.f ), MR::Vector3f( -1.f, -1.f, -1.f ) );
    const MR::Mesh meshB = MR::makeCube( MR::Vector3f( 2.f, 2.f, 2.f ), MR::Vector3f( 0.f, 0.f, 0.f ) );
    const MR::FaceBitSet topFacesOfMeshA = findFacesAbove( meshA, 0.9f );
    ASSERT_TRUE( topFacesOfMeshA.any() );

    MR::BooleanResultMapper mapper;
    const auto unitedMesh = DentalBoolean::fakeBooleanAsAddPart( meshA, meshB, nullptr, &mapper );
    ASSERT_TRUE( unitedMesh.has_value() );

    const MR::FaceBitSet mappedTopFaces = mapper.map( topFacesOfMeshA, MR::BooleanResultMapper::MapObject::A );
    EXPECT_EQ( mappedTopFaces.count(), topFacesOfMeshA.count() );
    for ( const auto f : topFacesOfMeshA )
        EXPECT_TRUE( mappedTopFaces.test( f ) );

    const MR::VertBitSet& vertsOfMeshA = meshA.topology.getValidVerts();
    EXPECT_EQ( mapper.map( vertsOfMeshA, MR::BooleanResultMapper::MapObject::A ), vertsOfMeshA );

    const MR::FaceBitSet mappedFacesOfMeshB =
        mapper.map( meshB.topology.getValidFaces(), MR::BooleanResultMapper::MapObject::B );
    EXPECT_EQ( mappedFacesOfMeshB.count(), meshB.topology.getValidFaces().count() );
    EXPECT_FALSE( mappedFacesOfMeshB.intersects( meshA.topology.getValidFaces() ) );
    EXPECT_EQ(
        mappedFacesOfMeshB.count() + meshA.topology.getValidFaces().count(),
        unitedMesh->topology.getValidFaces().count() );
}

TEST( DentalBooleanTest, FailureWithNoBadContourFacesHealsTheSelfIntersectionsOnTheContour )
{
    const MR::Mesh meshA = MR::makeCube( MR::Vector3f( 2.f, 2.f, 2.f ), MR::Vector3f( -1.f, -1.f, -1.f ) );
    MR::Mesh selfIntersectingMeshB = MR::makeCube( MR::Vector3f( 2.f, 2.f, 2.f ), MR::Vector3f( 0.5f, 0.5f, 0.5f ) );
    selfIntersectingMeshB.addMesh( MR::makeCube( MR::Vector3f( 2.f, 2.f, 2.f ), MR::Vector3f( 0.f, 0.6f, 0.6f ) ) );
    const MR::BooleanResult failureWithNoBadContourFaces;

    const DentalBoolean::BooleanProblemFaces problemFaces = DentalBoolean::getBooleanProblemFaces(
        meshA, selfIntersectingMeshB, failureWithNoBadContourFaces, nullptr, true );
    EXPECT_TRUE( problemFaces.problemA.none() );
    EXPECT_TRUE( problemFaces.problemB.any() );

    const DentalBoolean::BooleanProblemFaces problemFacesWithoutSelfIntersections =
        DentalBoolean::getBooleanProblemFaces(
            meshA, selfIntersectingMeshB, failureWithNoBadContourFaces, nullptr, false );
    EXPECT_TRUE( problemFacesWithoutSelfIntersections.problemB.none() );
}

TEST( DentalBooleanTest, AVertexInAnInsideOutPocketMarksThePocketOnly )
{
    MR::Mesh meshWithPocket = MR::makeCube( MR::Vector3f( 2.f, 2.f, 2.f ), MR::Vector3f( -1.f, -1.f, -1.f ) );
    const size_t bodyFaceCount = meshWithPocket.topology.faceSize();
    MR::Mesh insideOutPocket = MR::makeCube( MR::Vector3f( 0.5f, 0.5f, 0.5f ), MR::Vector3f( 1.5f, 1.5f, 1.5f ) );
    insideOutPocket.topology.flipOrientation();
    meshWithPocket.addMesh( insideOutPocket );
    const MR::Mesh cornerInPocket = MR::makeCube( MR::Vector3f( 1.f, 1.f, 1.f ), MR::Vector3f( 1.9f, 1.9f, 1.9f ) );

    const DentalBoolean::BooleanProblemFaces problemFaces =
        DentalBoolean::getInsideOutPocketFaces( meshWithPocket, cornerInPocket, nullptr, 0.3f );
    EXPECT_TRUE( problemFaces.problemA.any() );
    EXPECT_GE( problemFaces.problemA.find_first(), MR::FaceId( bodyFaceCount ) ) << "only the pocket's faces";
    EXPECT_TRUE( problemFaces.problemB.none() );

    const MR::Mesh body = MR::makeCube( MR::Vector3f( 2.f, 2.f, 2.f ), MR::Vector3f( -1.f, -1.f, -1.f ) );
    const DentalBoolean::BooleanProblemFaces noPocketFaces =
        DentalBoolean::getInsideOutPocketFaces( body, cornerInPocket, nullptr, 0.3f );
    EXPECT_TRUE( noPocketFaces.problemA.none() );
    EXPECT_TRUE( noPocketFaces.problemB.none() );
}

TEST( DentalBooleanTest, OnlyTheFacesAlongASmallClosedContourAreMarked )
{
    const MR::Mesh meshA = MR::makeCube( MR::Vector3f( 2.f, 2.f, 2.f ), MR::Vector3f( -1.f, -1.f, -1.f ) );
    MR::Mesh meshB = MR::makeCube( MR::Vector3f( 1.f, 1.f, 1.f ), MR::Vector3f( 0.5f, 0.5f, 0.5f ) );
    const size_t largeCubeFaceCount = meshB.topology.faceSize();
    meshB.addMesh( MR::makeCube( MR::Vector3f( 0.1f, 0.1f, 0.1f ), MR::Vector3f( -0.55f, -0.55f, 0.95f ) ) );

    const DentalBoolean::BooleanProblemFaces contourFaces =
        DentalBoolean::getFacesAlongSmallContours( meshA, meshB, nullptr, 0.3f );
    EXPECT_TRUE( contourFaces.problemA.any() );
    EXPECT_TRUE( contourFaces.problemB.any() );
    EXPECT_GE( contourFaces.problemB.find_first(), MR::FaceId( largeCubeFaceCount ) ) << "only the small cube's faces";

    const DentalBoolean::BooleanProblemFaces noContourFaces =
        DentalBoolean::getFacesAlongSmallContours( meshA, meshB, nullptr, 0.05f );
    EXPECT_TRUE( noContourFaces.problemA.none() );
    EXPECT_TRUE( noContourFaces.problemB.none() );
}

TEST( DentalBooleanTest, ACutAndFillDropsTheSmallPiecesItCutOffAndKeepsTheRest )
{
    MR::Mesh mesh = MR::makeUVSphere( 1.f, 32, 32 );
    const size_t cutSphereFaceCount = mesh.topology.faceSize();
    MR::Mesh apartSphere = MR::makeUVSphere( 1.f, 32, 32 );
    apartSphere.transform( MR::AffineXf3f::translation( MR::Vector3f( 5.f, 0.f, 0.f ) ) );
    mesh.addMesh( apartSphere );
    const float apartSphereArea = float( apartSphere.area() );

    MR::FaceBitSet band( mesh.topology.faceSize() );
    for ( const auto f : mesh.topology.getValidFaces() )
        if ( const MR::Vector3f c = mesh.triCenter( f ); c.x < 2.f && c.z > 0.3f && c.z < 0.5f )
            band.set( f );

    DentalBoolean::HealBadRegionWithCutAndFillParams params;
    params.expandHops = 0;
    params.keepOnlyLargestComponent = false;
    const auto numComponentsAfterCut = [&]( const float dropBelow, const MR::VertBitSet* keptVerts )
    {
        MR::Mesh cut = mesh;
        params.dropCutOffPiecesBelow = dropBelow;
        DentalBoolean::healBadRegionWithCutAndFill( cut, band, params, keptVerts );
        return MR::MeshComponents::getNumComponents( cut );
    };
    EXPECT_EQ( numComponentsAfterCut( 0.f, nullptr ), 3u ) << "the cap above the band, its rest, the apart sphere";
    EXPECT_EQ( numComponentsAfterCut( 0.1f, nullptr ), 3u ) << "the cap is 0.38 of the rest, too large to drop";
    MR::VertBitSet capVerts( mesh.topology.vertSize() );
    for ( const auto v : mesh.topology.getValidVerts() )
        if ( mesh.points[v].z > 0.9f )
            capVerts.set( v );
    EXPECT_EQ( numComponentsAfterCut( 0.5f, &capVerts ), 3u ) << "a piece with a kept vertex stays";

    params.dropCutOffPiecesBelow = 0.5f;
    DentalBoolean::healBadRegionWithCutAndFill( mesh, band, params );
    EXPECT_EQ( MR::MeshComponents::getNumComponents( mesh ), 2u );
    MR::FaceBitSet capFaces( mesh.topology.faceSize() );
    for ( const auto f : mesh.topology.getValidFaces() )
        if ( f < cutSphereFaceCount && mesh.triCenter( f ).z > 0.5f )
            capFaces.set( f );
    EXPECT_TRUE( capFaces.none() ) << "the cap above the band is dropped";
    MR::FaceBitSet apartFaces( mesh.topology.faceSize() );
    for ( const auto f : mesh.topology.getValidFaces() )
        if ( mesh.triCenter( f ).x > 2.f )
            apartFaces.set( f );
    EXPECT_NEAR( float( mesh.area( apartFaces ) ), apartSphereArea, 1e-4f )
        << "a component the cut never reached is kept whole";
}

TEST( DentalBooleanTest, ASmallContourOfManyCrossingsIsMarkedToo )
{
    const MR::Mesh meshA = MR::makeCube( MR::Vector3f( 2.f, 2.f, 2.f ), MR::Vector3f( -1.f, -1.f, -1.f ) );
    MR::Mesh denseSmallCube = MR::makeCube( MR::Vector3f( 0.1f, 0.1f, 0.1f ), MR::Vector3f( -0.55f, -0.55f, 0.95f ) );
    MR::SubdivideSettings subdivideSettings;
    subdivideSettings.maxEdgeLen = 0.005f;
    subdivideSettings.maxEdgeSplits = 100000;
    MR::subdivideMesh( denseSmallCube, subdivideSettings );

    const DentalBoolean::BooleanProblemFaces contourFaces =
        DentalBoolean::getFacesAlongSmallContours( meshA, denseSmallCube, nullptr, 0.3f );
    EXPECT_TRUE( contourFaces.problemA.any() );
    EXPECT_GT( contourFaces.problemB.count(), 100u ) << "a contour 0.14 mm across of hundreds of crossings";
}
