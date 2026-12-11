#include "DataModel/ToothId.h"
#include "DataModel/XfExtractor.h"

#include "Geometry/AngleUtils.h"
#include "Geometry/XfUtils.h"

#include "Settings/global_config.h"
#include "Utils/JsonReflections.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRMatrix3.h"
#include "MRMesh/MRVector3.h"

#include <gtest/gtest.h>
#include <json/value.h>

#include <array>

namespace XfUtils
{

namespace
{

// world axes: +X patient right, +Y anterior, +Z superior; mesialDirection states FDI anatomy, not what the code derives
struct ToothAnatomy
{
    ToothID tid;
    MR::Vector3f mesialDirection;
    MR::Vector3f buccalDirection;
    MR::Vector3f occlusalDirection;
};

const MR::Vector3f cToothOrigin{ 3.f, -7.f, 11.f };

// central incisor of every quadrant: labial faces forward, the occlusal direction points at the biting edge
std::array<ToothAnatomy, 4> centralIncisors()
{
    const MR::Vector3f right = MR::Vector3f::plusX();
    const MR::Vector3f anterior = MR::Vector3f::plusY();
    const MR::Vector3f superior = MR::Vector3f::plusZ();
    return { {
        { ToothID::fromFdi( 11 ), -right, anterior, -superior },
        { ToothID::fromFdi( 21 ), right, anterior, -superior },
        { ToothID::fromFdi( 31 ), right, anterior, superior },
        { ToothID::fromFdi( 41 ), -right, anterior, superior },
    } };
}

TransformValues reportedValues( const ToothAnatomy& tooth, const MR::AffineXf3f& worldXf )
{
    const MR::AffineXf3f basis = XfUtils::worldToBasis( tooth.buccalDirection, tooth.occlusalDirection, cToothOrigin );
    return extractXfSigned( XfUtils::toReferenceBasis( basis, worldXf ), tooth.tid );
}

// rotation around the tooth origin that carries the `from` direction towards `to` by `angle`
MR::AffineXf3f rotationCarrying( const MR::Vector3f& from, const MR::Vector3f& to, float angle )
{
    const MR::AffineXf3f aroundOrigin =
        MR::AffineXf3f::linear( MR::Matrix3f::rotation( MR::cross( from, to ), angle ) );
    return MR::AffineXf3f::translation( cToothOrigin ) * aroundOrigin * MR::AffineXf3f::translation( -cToothOrigin );
}

void setRotationSignInverted( bool inverted )
{
    MLHelpers::GlobalConfig::modifyValue<bool>( "technical.InvertRotationSign", inverted );
}

constexpr float cAngleEps = 1.e-3f;
constexpr float cLengthEps = 1.e-4f;

} // namespace

TEST( SmileInspectorTests_DataModelXf, RotationIsPositiveWhenMesialGoesBuccally )
{
    for ( const ToothAnatomy& tooth : centralIncisors() )
    {
        const MR::AffineXf3f mesialOut =
            rotationCarrying( tooth.mesialDirection, tooth.buccalDirection, degToRad( 7.f ) );
        const TransformValues values = reportedValues( tooth, mesialOut );

        EXPECT_NEAR( values.rotation.degrees(), 7.f, cAngleEps );
        EXPECT_NEAR( values.inclination.degrees(), 0.f, cAngleEps );
        EXPECT_NEAR( values.angulation.degrees(), 0.f, cAngleEps );
    }
}

TEST( SmileInspectorTests_DataModelXf, InclinationIsPositiveWhenCrownGoesBuccally )
{
    for ( const ToothAnatomy& tooth : centralIncisors() )
    {
        const MR::AffineXf3f buccalCrownTorque =
            rotationCarrying( tooth.occlusalDirection, tooth.buccalDirection, degToRad( 5.f ) );
        const TransformValues values = reportedValues( tooth, buccalCrownTorque );

        EXPECT_NEAR( values.inclination.degrees(), 5.f, cAngleEps );
        EXPECT_NEAR( values.rotation.degrees(), 0.f, cAngleEps );
        EXPECT_NEAR( values.angulation.degrees(), 0.f, cAngleEps );
    }
}

TEST( SmileInspectorTests_DataModelXf, AngulationIsPositiveWhenCrownGoesMesially )
{
    for ( const ToothAnatomy& tooth : centralIncisors() )
    {
        const MR::AffineXf3f mesialCrownTip =
            rotationCarrying( tooth.occlusalDirection, tooth.mesialDirection, degToRad( 3.f ) );
        const TransformValues values = reportedValues( tooth, mesialCrownTip );

        EXPECT_NEAR( values.angulation.degrees(), 3.f, cAngleEps );
        EXPECT_NEAR( values.rotation.degrees(), 0.f, cAngleEps );
        EXPECT_NEAR( values.inclination.degrees(), 0.f, cAngleEps );
    }
}

TEST( SmileInspectorTests_DataModelXf, TranslationsFollowTheirAnatomicDirections )
{
    for ( const ToothAnatomy& tooth : centralIncisors() )
    {
        const TransformValues mesialShift =
            reportedValues( tooth, MR::AffineXf3f::translation( tooth.mesialDirection * 0.75f ) );
        EXPECT_NEAR( mesialShift.mesial.mm(), 0.75f, cLengthEps );
        EXPECT_NEAR( mesialShift.buccal.mm(), 0.f, cLengthEps );
        EXPECT_NEAR( mesialShift.occlusal.mm(), 0.f, cLengthEps );

        const TransformValues buccalShift =
            reportedValues( tooth, MR::AffineXf3f::translation( tooth.buccalDirection * 0.5f ) );
        EXPECT_NEAR( buccalShift.buccal.mm(), 0.5f, cLengthEps );
        EXPECT_NEAR( buccalShift.mesial.mm(), 0.f, cLengthEps );
        EXPECT_NEAR( buccalShift.occlusal.mm(), 0.f, cLengthEps );

        const TransformValues occlusalShift =
            reportedValues( tooth, MR::AffineXf3f::translation( tooth.occlusalDirection * 0.25f ) );
        EXPECT_NEAR( occlusalShift.occlusal.mm(), 0.25f, cLengthEps );
        EXPECT_NEAR( occlusalShift.mesial.mm(), 0.f, cLengthEps );
        EXPECT_NEAR( occlusalShift.buccal.mm(), 0.f, cLengthEps );
    }
}

TEST( SmileInspectorTests_DataModelXf, RotationSignIsNotInvertedByDefault )
{
    EXPECT_FALSE( isRotationSignInverted() );
}

TEST( SmileInspectorTests_DataModelXf, InvertRotationSignFlipsRotationOnly )
{
    const bool wasInverted = isRotationSignInverted();
    setRotationSignInverted( true );

    for ( const ToothAnatomy& tooth : centralIncisors() )
    {
        const MR::AffineXf3f mesialOut =
            rotationCarrying( tooth.mesialDirection, tooth.buccalDirection, degToRad( 7.f ) );
        EXPECT_NEAR( reportedValues( tooth, mesialOut ).rotation.degrees(), -7.f, cAngleEps );

        const MR::AffineXf3f buccalCrownTorque =
            rotationCarrying( tooth.occlusalDirection, tooth.buccalDirection, degToRad( 5.f ) );
        EXPECT_NEAR( reportedValues( tooth, buccalCrownTorque ).inclination.degrees(), 5.f, cAngleEps );

        const MR::AffineXf3f mesialCrownTip =
            rotationCarrying( tooth.occlusalDirection, tooth.mesialDirection, degToRad( 3.f ) );
        EXPECT_NEAR( reportedValues( tooth, mesialCrownTip ).angulation.degrees(), 3.f, cAngleEps );

        const TransformValues mesialShift =
            reportedValues( tooth, MR::AffineXf3f::translation( tooth.mesialDirection * 0.75f ) );
        EXPECT_NEAR( mesialShift.mesial.mm(), 0.75f, cLengthEps );
    }

    setRotationSignInverted( wasInverted );
}

TEST( SmileInspectorTests_DataModelXf, TransformValues )
{
    TransformValues transformValues = { degToRad( 32.f ), degToRad( 21.f ), degToRad( 11.f ), 234, 567, 8 };
    const auto upperLeft = loadXfSigned( transformValues, ToothID::fromFdi( 11 ) );
    const auto upperRight = loadXfSigned( transformValues, ToothID::fromFdi( 21 ) );
    const auto lowerRight = loadXfSigned( transformValues, ToothID::fromFdi( 31 ) );
    const auto lowerLeft = loadXfSigned( transformValues, ToothID::fromFdi( 41 ) );

    TransformValues resUL = extractXfSigned( upperLeft, ToothID::fromFdi( 11 ) );
    TransformValues resUR = extractXfSigned( upperRight, ToothID::fromFdi( 21 ) );
    TransformValues resLR = extractXfSigned( lowerRight, ToothID::fromFdi( 31 ) );
    TransformValues resLL = extractXfSigned( lowerLeft, ToothID::fromFdi( 41 ) );

    ASSERT_FLOAT_EQ( resUL.inclination.degrees(), 32.f );
    ASSERT_FLOAT_EQ( resUL.angulation.degrees(), 21 );
    ASSERT_FLOAT_EQ( resUL.rotation.degrees(), 11 );
    ASSERT_FLOAT_EQ( resUL.mesial.mm(), 234 );
    ASSERT_FLOAT_EQ( resUL.buccal.cm(), 56.7f );
    ASSERT_FLOAT_EQ( resUL.occlusal.microns(), 8000 );

    ASSERT_FLOAT_EQ( resUR.inclination.degrees(), 32 );
    ASSERT_FLOAT_EQ( resUR.angulation.degrees(), 21 );
    ASSERT_FLOAT_EQ( resUR.rotation.degrees(), 11 );
    ASSERT_FLOAT_EQ( resUR.mesial, 234 );
    ASSERT_FLOAT_EQ( resUR.buccal, 567 );
    ASSERT_FLOAT_EQ( resUR.occlusal, 8 );

    ASSERT_FLOAT_EQ( resLR.inclination.degrees(), 32 );
    ASSERT_FLOAT_EQ( resLR.angulation.degrees(), 21 );
    ASSERT_FLOAT_EQ( resLR.rotation.degrees(), 11 );
    ASSERT_FLOAT_EQ( resLR.mesial, 234 );
    ASSERT_FLOAT_EQ( resLR.buccal, 567 );
    ASSERT_FLOAT_EQ( resLR.occlusal, 8 );

    ASSERT_FLOAT_EQ( resLL.inclination.degrees(), 32 );
    ASSERT_FLOAT_EQ( resLL.angulation.degrees(), 21 );
    ASSERT_FLOAT_EQ( resLL.rotation.degrees(), 11 );
    ASSERT_FLOAT_EQ( resLL.mesial, 234 );
    ASSERT_FLOAT_EQ( resLL.buccal, 567 );
    ASSERT_FLOAT_EQ( resLL.occlusal, 8 );
    /*
    const TransformValues basis = { degToRad( 28.f ), degToRad( 13.f ), degToRad( 45.f ), 17, 5, 2 };
    const auto tid = ToothID::fromFdi( 11 );
    const MR::AffineXf3f basisXf = loadXfSigned( basis, tid );

    const TransformValues degreesTarget = { 5, 24, 11, 36, 17, 48 };
    const MR::AffineXf3f targetXf = loadXfSigned( degreesTarget, tid );

    const TransformValues deltaXfValuesInReferenceBasis =
        getDeltaXfValuesInReferenceBasis( basisXf, targetXf, upperLeft, tid );

    const MR::AffineXf3f deltaXfInReferenceBasis = getDeltaXfInReferenceBasis( basisXf, targetXf, upperLeft );
    const TransformValues deltaXfValuesInReferenceBasis2 = extractXfSigned( deltaXfInReferenceBasis, tid );

    const MR::AffineXf3f targetXf2 =
        addDeltaXfValuesInReferenceBasisToXf( basisXf, deltaXfValuesInReferenceBasis, upperLeft, tid );

    const MR::AffineXf3f targetXf3 =
        addDeltaXfValuesInReferenceBasisToXf( basisXf, deltaXfValuesInReferenceBasis2, upperLeft, tid );

    const MR::AffineXf3f targetXf4 = addDeltaXfInReferenceBasisToXf( basisXf, deltaXfInReferenceBasis, upperLeft );
*/
}

TEST( SmileInspectorTests_DataModelXf, Json )
{
    TransformValues transformValues = { degToRad( 32.f ), degToRad( 21.f ), degToRad( 11.f ), 234.f, 567.f, 8.f };

    TransformValuesNamed transformValuesForConfig = transformValues;
    TransformValuesNamed transformValuesForConfig2;
    transformValuesForConfig2 = transformValues;
    TransformValuesNamed transformValuesForConfig3(
        { degToRad( 32.f ), degToRad( 21.f ), degToRad( 11.f ), 234, 567, 8 } );
    TransformValuesNamed transformValuesForConfig4( transformValues );

    TransformValues transformValues2 = transformValuesForConfig3;

    Json::Value json;
    json["DentalGeometryXf"] = MLHelpers::JsonReflection::serializeObject( transformValues );
    json["DentalGeometryXf2"] = MLHelpers::JsonReflection::serializeObject( transformValues2 );
    json["DentalGeometryNamedXf"] = MLHelpers::JsonReflection::serializeObject( transformValuesForConfig );
    json["DentalGeometryNamedXf2"] = MLHelpers::JsonReflection::serializeObject( transformValuesForConfig2 );
    json["DentalGeometryNamedXf3"] = MLHelpers::JsonReflection::serializeObject( transformValuesForConfig3 );

    TransformValuesNamed val;
    MLHelpers::JsonReflection::deserializeObject( val, json["DentalGeometryNamedXf"] );

    TransformValues val2 =
        MLHelpers::JsonReflection::deserializeObject<TransformValuesNamed>( json["DentalGeometryNamedXf"] );

    ASSERT_EQ( val, val2 );

    MR::AffineXf3f xf = loadXf( val );
    MR::AffineXf3f xf2 = loadXf( val2 );

    ASSERT_EQ( xf, xf2 );

    //    std::cout << json.toStyledString();
}

// ----------------------------------------------------------------------------------------------
// SI-4208: the table of movements may write the translation along the axes the tooth has turned to,
// so that dragging it along one of them moves one value. The angles are read as they always were
// ----------------------------------------------------------------------------------------------

namespace
{

MR::AffineXf3f basisOf( const ToothAnatomy& tooth )
{
    return XfUtils::worldToBasis( tooth.buccalDirection, tooth.occlusalDirection, cToothOrigin );
}

// Where the setup leaves the tooth: turned by 20 degrees and moved, the case the two readings differ in
MR::AffineXf3f finalPose( const ToothAnatomy& tooth )
{
    const MR::AffineXf3f turned = rotationCarrying( tooth.mesialDirection, tooth.buccalDirection, degToRad( 20.f ) );
    return MR::AffineXf3f::translation( tooth.mesialDirection * 2.5f + tooth.buccalDirection * 1.f ) * turned;
}

MR::Vector3f unitAxis( const int axis )
{
    return { axis == 0 ? 1.f : 0.f, axis == 1 ? 1.f : 0.f, axis == 2 ? 1.f : 0.f };
}

// What the tooth at `pose` calls its own axes, in world: a compass drags along these
MR::Vector3f toothAxisInWorld( const MR::AffineXf3f& basis, const MR::AffineXf3f& pose, const int axis )
{
    return basis.A * ( toReferenceBasis( basis, pose ).A * unitAxis( axis ) );
}

std::array<float, 3> anglesOf( const TransformValues& values )
{
    return { values.inclination.degrees(), values.angulation.degrees(), values.rotation.degrees() };
}

std::array<float, 3> translationOf( const TransformValues& values )
{
    return { values.mesial.mm(), values.buccal.mm(), values.occlusal.mm() };
}

// The pose a tooth starts from: its mesh is cut out where it stands in the scan
const MR::AffineXf3f cInitial;

} // namespace

TEST( SmileInspectorTests_DataModelXf, TargetBasisKeepsTheAngles )
{
    for ( const ToothAnatomy& tooth : centralIncisors() )
    {
        const MR::AffineXf3f basis = basisOf( tooth );
        const MR::AffineXf3f turnedSource =
            rotationCarrying( tooth.occlusalDirection, tooth.buccalDirection, degToRad( 4.f ) );
        for ( const MR::AffineXf3f& source : { cInitial, turnedSource } )
        {
            const auto was =
                anglesOf( getDeltaXfValuesInReferenceBasis( basis, finalPose( tooth ), source, tooth.tid ) );
            const auto now = anglesOf( getDeltaXfValuesInTargetBasis( basis, finalPose( tooth ), source, tooth.tid ) );
            for ( size_t i = 0; i < was.size(); ++i )
                EXPECT_NEAR( was[i], now[i], cAngleEps ) << "fdi " << tooth.tid.fdi() << ", angle " << i;
        }
    }
}

// A tooth that has not turned has the same axes at both ends of its movement, so both readings agree
TEST( SmileInspectorTests_DataModelXf, TargetBasisEqualsReferenceBasisWithoutRotation )
{
    for ( const ToothAnatomy& tooth : centralIncisors() )
    {
        const MR::AffineXf3f basis = basisOf( tooth );
        const MR::AffineXf3f moved =
            MR::AffineXf3f::translation( tooth.mesialDirection * 1.5f + tooth.occlusalDirection * 0.3f );

        const auto was = translationOf( getDeltaXfValuesInReferenceBasis( basis, moved, cInitial, tooth.tid ) );
        const auto now = translationOf( getDeltaXfValuesInTargetBasis( basis, moved, cInitial, tooth.tid ) );
        for ( size_t i = 0; i < was.size(); ++i )
            EXPECT_NEAR( was[i], now[i], cLengthEps ) << "fdi " << tooth.tid.fdi() << ", value " << i;
    }
}

// It is the same displacement written along other axes, so its length cannot change
TEST( SmileInspectorTests_DataModelXf, TargetBasisKeepsTheLengthOfTheDisplacement )
{
    for ( const ToothAnatomy& tooth : centralIncisors() )
    {
        const MR::AffineXf3f basis = basisOf( tooth );
        const auto was =
            translationOf( getDeltaXfValuesInReferenceBasis( basis, finalPose( tooth ), cInitial, tooth.tid ) );
        const auto now =
            translationOf( getDeltaXfValuesInTargetBasis( basis, finalPose( tooth ), cInitial, tooth.tid ) );

        const float wasLength = MR::Vector3f( was[0], was[1], was[2] ).length();
        const float nowLength = MR::Vector3f( now[0], now[1], now[2] ).length();
        EXPECT_NEAR( wasLength, nowLength, cLengthEps ) << "fdi " << tooth.tid.fdi();
    }
}

// What the ticket asks for: one millimetre along an axis of the turned tooth moves one value by one
// millimetre, leaves the other two translations alone and does not touch the angles
TEST( SmileInspectorTests_DataModelXf, DragAlongToothAxisMovesOneValueInTargetBasis )
{
    constexpr float cDrag = 1.f; // mm
    for ( const ToothAnatomy& tooth : centralIncisors() )
    {
        const MR::AffineXf3f basis = basisOf( tooth );
        const TransformValues before = getDeltaXfValuesInTargetBasis( basis, finalPose( tooth ), cInitial, tooth.tid );

        for ( int axis = 0; axis < 3; ++axis )
        {
            const MR::AffineXf3f dragged =
                MR::AffineXf3f::translation( cDrag * toothAxisInWorld( basis, finalPose( tooth ), axis ) ) *
                finalPose( tooth );
            const TransformValues after = getDeltaXfValuesInTargetBasis( basis, dragged, cInitial, tooth.tid );

            const auto wasAngles = anglesOf( before );
            const auto nowAngles = anglesOf( after );
            for ( size_t i = 0; i < wasAngles.size(); ++i )
                EXPECT_NEAR( wasAngles[i], nowAngles[i], cAngleEps ) << "axis " << axis << ", angle " << i;

            const auto was = translationOf( before );
            const auto now = translationOf( after );
            for ( int i = 0; i < 3; ++i )
            {
                // the sign of a value follows the quadrant, so only its magnitude is told here
                const float expected = i == axis ? cDrag : 0.f;
                EXPECT_NEAR( std::abs( now[i] - was[i] ), expected, cLengthEps )
                    << "fdi " << tooth.tid.fdi() << ", axis " << axis << ", value " << i;
            }
        }
    }
}

// And the reading it stands beside spreads that same drag over all three values - the complaint the
// ticket came from. Written down so that a change of the old function does not pass unnoticed
TEST( SmileInspectorTests_DataModelXf, DragAlongToothAxisSpreadsInReferenceBasis )
{
    const ToothAnatomy tooth = centralIncisors().front();
    const MR::AffineXf3f basis = basisOf( tooth );
    const TransformValues before = getDeltaXfValuesInReferenceBasis( basis, finalPose( tooth ), cInitial, tooth.tid );

    const MR::AffineXf3f dragged =
        MR::AffineXf3f::translation( toothAxisInWorld( basis, finalPose( tooth ), 0 ) ) * finalPose( tooth );
    const TransformValues after = getDeltaXfValuesInReferenceBasis( basis, dragged, cInitial, tooth.tid );

    const auto was = translationOf( before );
    const auto now = translationOf( after );
    int moved = 0;
    for ( int i = 0; i < 3; ++i )
        moved += std::abs( now[i] - was[i] ) > 0.01f ? 1 : 0;

    // more than one, not all three: how many depends on the plane the tooth was turned in - this one
    // keeps its occlusal axis, so the drag falls into two values rather than three
    EXPECT_GT( moved, 1 );
}

// A value typed into the table lands where it says it does: reading the xf back gives it again
TEST( SmileInspectorTests_DataModelXf, TargetBasisRoundTrip )
{
    for ( const ToothAnatomy& tooth : centralIncisors() )
    {
        const MR::AffineXf3f basis = basisOf( tooth );
        const MR::AffineXf3f source =
            rotationCarrying( tooth.occlusalDirection, tooth.buccalDirection, degToRad( 4.f ) );

        TransformValues values = getDeltaXfValuesInTargetBasis( basis, finalPose( tooth ), source, tooth.tid );
        values.mesial = values.mesial.mm() + 0.5f; // what a doctor types into one cell

        const MR::AffineXf3f target = addDeltaXfValuesInTargetBasisToXf( basis, values, source, tooth.tid );
        const TransformValues read = getDeltaXfValuesInTargetBasis( basis, target, source, tooth.tid );

        EXPECT_NEAR( read.mesial.mm(), values.mesial.mm(), cLengthEps ) << "fdi " << tooth.tid.fdi();
        EXPECT_NEAR( read.buccal.mm(), values.buccal.mm(), cLengthEps ) << "fdi " << tooth.tid.fdi();
        EXPECT_NEAR( read.occlusal.mm(), values.occlusal.mm(), cLengthEps ) << "fdi " << tooth.tid.fdi();
        EXPECT_NEAR( read.inclination.degrees(), values.inclination.degrees(), cAngleEps );
        EXPECT_NEAR( read.angulation.degrees(), values.angulation.degrees(), cAngleEps );
        EXPECT_NEAR( read.rotation.degrees(), values.rotation.degrees(), cAngleEps );
    }
}

// The pair it stands beside keeps its own round trip, untouched by the ticket
TEST( SmileInspectorTests_DataModelXf, ReferenceBasisRoundTrip )
{
    const ToothAnatomy tooth = centralIncisors().front();
    const MR::AffineXf3f basis = basisOf( tooth );
    const MR::AffineXf3f source = rotationCarrying( tooth.occlusalDirection, tooth.buccalDirection, degToRad( 4.f ) );

    const TransformValues values = getDeltaXfValuesInReferenceBasis( basis, finalPose( tooth ), source, tooth.tid );
    const MR::AffineXf3f target = addDeltaXfValuesInReferenceBasisToXf( basis, values, source, tooth.tid );
    const TransformValues read = getDeltaXfValuesInReferenceBasis( basis, target, source, tooth.tid );

    EXPECT_NEAR( read.mesial.mm(), values.mesial.mm(), cLengthEps );
    EXPECT_NEAR( read.buccal.mm(), values.buccal.mm(), cLengthEps );
    EXPECT_NEAR( read.occlusal.mm(), values.occlusal.mm(), cLengthEps );
    EXPECT_NEAR( read.inclination.degrees(), values.inclination.degrees(), cAngleEps );
    EXPECT_NEAR( read.angulation.degrees(), values.angulation.degrees(), cAngleEps );
    EXPECT_NEAR( read.rotation.degrees(), values.rotation.degrees(), cAngleEps );
}

} // namespace XfUtils
