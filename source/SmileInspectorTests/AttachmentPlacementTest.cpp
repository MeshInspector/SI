#include "DentalGeometry/AttachmentPlacement.h"

#include "DataModel/AttachmentShape.h"
#include "DataModel/Tooth.h"
#include "DataModel/XfExtractor.h"

#include "Settings/global_config.h"

#include "MRMesh/MRCube.h"
#include "MRMesh/MRFinally.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshSubdivide.h"

#include <gtest/gtest.h>

#include <utility>

namespace
{

using namespace AttachmentPresets;
using namespace AttachmentPlacement;

// A 10 mm cube standing for a tooth, spanning [-5, 5] on every axis, its anatomical basis the identity:
// mesial along x, buccal along y, occlusal along z. So the buccal surface is the face at y = 5.
std::shared_ptr<DataModel::Tooth> cubeTooth()
{
    MR::Mesh mesh = MR::makeCube( MR::Vector3f::diagonal( 10.f ), MR::Vector3f::diagonal( -5.f ) );
    // Two triangles to a face leave the ray hitting their shared diagonal, where a normal averaged over
    // a hop leans on the faces around the corner. A crown comes finely tessellated; so does this one.
    MR::subdivideMesh( mesh, MR::SubdivideSettings{ .maxEdgeLen = 1.f, .maxEdgeSplits = 100000 } );

    auto tooth = std::make_shared<DataModel::Tooth>();
    tooth->setMesh( std::make_shared<MR::Mesh>( std::move( mesh ) ) );
    tooth->setAnatomicalBasis( {} );
    tooth->setOcclusalDirection( MR::Vector3f::plusZ() );
    return tooth;
}

Activator activator(
    const Anchor anchor = Anchor::crownCenter, const float offset = 0.f, const float mesialOffset = 0.f,
    const Orientation orientation = Orientation::horizontal )
{
    return Activator{
        .library = "0_active",
        .shape = "Root tip",
        .orientation = orientation,
        .position = Placement{ .anchor = anchor, .offset = offset, .mesialOffset = mesialOffset } };
}

// Rotation of @p degrees in axes of tooth itself, counterclockwise seen from occlusal side, as table of movements
// writes it for that tooth: signed per quadrant, under rotation sign convention in effect
XfUtils::TransformValues turned( const ToothID tooth, const float degrees )
{
    return {
        .rotation =
            float( XfUtils::getTransformValueSign( tooth.quadrant(), XfUtils::TransformType::Rotation ) ) * degrees };
}

Activator rotationalActivator()
{
    Activator rotational = activator();
    rotational.shape = "Rotation CW";
    rotational.shapeBySign = ShapeBySign{ .axis = "rotation", .positive = "Rotation CW", .negative = "Rotation CCW" };
    return rotational;
}

void setRotationSignInverted( const bool inverted )
{
    MLHelpers::GlobalConfig::modifyValue<bool>( "technical.InvertRotationSign", inverted );
}

} // namespace

TEST( SmileInspectorTests_AttachmentPlacement, LandsOnTheBuccalSurface )
{
    const auto xf = placementXf( *cubeTooth(), activator() );
    ASSERT_TRUE( xf.has_value() );
    EXPECT_NEAR( xf->b.x, 0.f, 1e-4f );
    EXPECT_NEAR( xf->b.y, 5.f, 1e-4f );
    EXPECT_NEAR( xf->b.z, 0.f, 1e-4f );
}

TEST( SmileInspectorTests_AttachmentPlacement, TheAnchorDecidesTheHeight )
{
    const auto cervical = placementXf( *cubeTooth(), activator( Anchor::cervical, 2.f ) );
    const auto occlusal = placementXf( *cubeTooth(), activator( Anchor::occlusal, -2.f ) );
    ASSERT_TRUE( cervical.has_value() );
    ASSERT_TRUE( occlusal.has_value() );
    EXPECT_NEAR( cervical->b.z, -3.f, 1e-4f );
    EXPECT_NEAR( occlusal->b.z, 3.f, 1e-4f );
}

TEST( SmileInspectorTests_AttachmentPlacement, TheMesialOffsetSlidesAlongTheCrown )
{
    const auto xf = placementXf( *cubeTooth(), activator( Anchor::crownCenter, 0.f, 2.f ) );
    ASSERT_TRUE( xf.has_value() );
    EXPECT_NEAR( xf->b.x, 2.f, 1e-4f );
    EXPECT_NEAR( xf->b.y, 5.f, 1e-4f );
}

TEST( SmileInspectorTests_AttachmentPlacement, TheShapeFacesTheTooth )
{
    // A cube has two triangles to a face, so the normal averaged over a hop is tilted by the neighbours;
    // the direction is what matters here, not the angle.
    const auto xf = placementXf( *cubeTooth(), activator() );
    ASSERT_TRUE( xf.has_value() );
    EXPECT_GT( MR::dot( xf->A * DataModel::AttachmentDirs::toothDir, -MR::Vector3f::plusY() ), 0.5f );
    EXPECT_GT( MR::dot( xf->A * DataModel::AttachmentDirs::upDir, MR::Vector3f::plusZ() ), 0.5f );
}

TEST( SmileInspectorTests_AttachmentPlacement, VerticalTurnsTheShapeAQuarter )
{
    // Turned around the axis it is glued by, so its up becomes where its right pointed.
    const auto flat = placementXf( *cubeTooth(), activator() );
    const auto upright = placementXf( *cubeTooth(), activator( Anchor::crownCenter, 0.f, 0.f, Orientation::vertical ) );
    ASSERT_TRUE( flat.has_value() );
    ASSERT_TRUE( upright.has_value() );

    const MR::Vector3f turned = upright->A * DataModel::AttachmentDirs::upDir;
    const MR::Vector3f right = flat->A * DataModel::AttachmentDirs::rightDir;
    EXPECT_NEAR( ( turned - right ).length(), 0.f, 1e-4f );
}

TEST( SmileInspectorTests_AttachmentPlacement, AToothWithoutAMeshIsNoPlacement )
{
    EXPECT_FALSE( placementXf( DataModel::Tooth{}, activator() ).has_value() );
}

TEST( SmileInspectorTests_AttachmentPlacement, AnActivatorOfOneShapeKeepsItWhateverTheMovement )
{
    EXPECT_EQ( shapeOf( activator(), { .rotation = -1.f }, ToothID::fromFdi( 13 ) ), "Root tip" );
}

// Shape is one body on every tooth: the same physical turn takes the same shape in every quadrant
TEST( SmileInspectorTests_AttachmentPlacement, AMirroredPairFollowsThePhysicalTurn )
{
    const Activator rotational = rotationalActivator();
    for ( const int fdi : { 13, 23, 33, 43 } )
    {
        const ToothID tooth = ToothID::fromFdi( fdi );
        EXPECT_EQ( shapeOf( rotational, turned( tooth, 6.f ), tooth ), "Rotation CCW" ) << "tooth " << fdi;
        EXPECT_EQ( shapeOf( rotational, turned( tooth, -6.f ), tooth ), "Rotation CW" ) << "tooth " << fdi;
    }
}

// The same number of table on 13 and on 23 turns the two opposite ways, and so takes opposite shapes
TEST( SmileInspectorTests_AttachmentPlacement, TheSameNumberOnMirroredTeethTakesOppositeShapes )
{
    const Activator rotational = rotationalActivator();
    for ( const auto [rightFdi, leftFdi] : { std::pair{ 13, 23 }, std::pair{ 43, 33 } } )
    {
        EXPECT_NE(
            shapeOf( rotational, { .rotation = -6.f }, ToothID::fromFdi( rightFdi ) ),
            shapeOf( rotational, { .rotation = -6.f }, ToothID::fromFdi( leftFdi ) ) );
        EXPECT_EQ(
            shapeOf( rotational, { .rotation = -6.f }, ToothID::fromFdi( rightFdi ) ),
            shapeOf( rotational, { .rotation = 6.f }, ToothID::fromFdi( leftFdi ) ) );
    }
}

// Convention the table writes rotation in changes the number and not the turn: shape stays. Seen on a client
// table, which writes rotation mesial-in: -6 on 13 is the counterclockwise shape, and it is right there (SI-4586)
TEST( SmileInspectorTests_AttachmentPlacement, RotationSignConventionDoesNotChangeTheShape )
{
    const Activator rotational = rotationalActivator();
    const bool wasInverted = XfUtils::isRotationSignInverted();
    MR_FINALLY
    {
        setRotationSignInverted( wasInverted );
    };

    for ( const bool inverted : { false, true } )
    {
        setRotationSignInverted( inverted );
        for ( const int fdi : { 13, 23, 33, 43 } )
        {
            const ToothID tooth = ToothID::fromFdi( fdi );
            EXPECT_EQ( shapeOf( rotational, turned( tooth, 6.f ), tooth ), "Rotation CCW" )
                << "tooth " << fdi << ", inverted " << inverted;
        }
    }

    setRotationSignInverted( true );
    EXPECT_EQ( shapeOf( rotational, { .rotation = -6.f }, ToothID::fromFdi( 13 ) ), "Rotation CCW" );
    EXPECT_EQ( shapeOf( rotational, { .rotation = -6.f }, ToothID::fromFdi( 23 ) ), "Rotation CW" );
}

// buccal movement is written with the same sign in every quadrant, so a pair picked by it takes the same shape for
// the same number on either side
TEST( SmileInspectorTests_AttachmentPlacement, AnAxisWrittenAlikeOnBothSidesTakesTheSameShape )
{
    Activator bySide = activator();
    bySide.shapeBySign = ShapeBySign{ .axis = "buccal", .positive = "Out", .negative = "In" };

    EXPECT_EQ( shapeOf( bySide, { .buccal = 1.f }, ToothID::fromFdi( 13 ) ), "Out" );
    EXPECT_EQ( shapeOf( bySide, { .buccal = 1.f }, ToothID::fromFdi( 23 ) ), "Out" );
}
