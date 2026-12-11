#include "XfTestAssertions.h"

#include "Geometry/XfUtils.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRMatrix3.h"
#include "MRMesh/MRVector3.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

// XfUtils::slerp has to be reparametrizable: collision resolving reshapes a tooth's pace by inserting a key point
// at slerp of the two ends, which keeps the path only if slerping to that intermediate and continuing from it stays
// on the same curve. Why each pose pair is here, what the other two tests do and do not prove, and a picture per
// case: https://gist.github.com/gorbovskoy-evg/2171443f39078956253eccfdd66b4ce1

namespace
{

constexpr const char* PICTURE_BASE =
    "https://gist.githubusercontent.com/gorbovskoy-evg/2171443f39078956253eccfdd66b4ce1/raw/";

MR::AffineXf3f makeRotationXf( const MR::Vector3f& axis, float angleRad, const MR::Vector3f& shift )
{
    return MR::AffineXf3f{ MR::Matrix3f::rotation( axis.normalized(), angleRad ), shift };
}

MR::AffineXf3f makeToothLikeXf( float angleRad, const MR::Vector3f& shift )
{
    return makeRotationXf( { 0.3f, 1.f, -0.2f }, angleRad, shift );
}

struct PosePair
{
    const char* name = "";
    const char* picture = "";
    MR::AffineXf3f initialXf;
    MR::AffineXf3f finalXf;
    MR::Vector3f toothOrigin;
};

std::string traceOf( const PosePair& posePair )
{
    return std::string( posePair.name ) + " - " + PICTURE_BASE + posePair.picture;
}

std::vector<PosePair> pathCases()
{
    // upper triangular linear parts: a pure shear, and a shear composed with a non-uniform scale
    const MR::Matrix3f shear{ { 1.f, 0.25f, -0.1f }, { 0.f, 1.f, 0.3f }, { 0.f, 0.f, 1.f } };
    const MR::Matrix3f scaledShear{ { 1.4f, 0.35f, -0.14f }, { 0.f, 0.7f, 0.21f }, { 0.f, 0.f, 1.1f } };

    return {
        PosePair{
            "one axis, small angles",
            "slerp-one-axis-small-angles.svg",
            makeToothLikeXf( 0.f, {} ),
            makeToothLikeXf( 0.7f, { 2.5f, -1.25f, 0.75f } ),
            { 1.5f, 2.f, -3.f } },
        PosePair{
            "different rotation axes",
            "slerp-different-rotation-axes.svg",
            makeRotationXf( { 1.f, 0.f, 0.f }, 0.4f, {} ),
            makeRotationXf( { 0.f, 0.6f, 0.8f }, 1.3f, { 2.5f, -1.25f, 0.75f } ),
            { 1.5f, 2.f, -3.f } },
        PosePair{
            "nearly opposite poses",
            "slerp-nearly-opposite-poses.svg",
            makeRotationXf( { 1.f, 0.f, 0.f }, -1.45f, {} ),
            makeRotationXf( { 0.2f, 0.9f, -0.3f }, 1.45f, { 1.f, 2.f, -0.5f } ),
            { -0.5f, 1.25f, 4.f } },
        PosePair{
            "translation only",
            "slerp-translation-only.svg",
            MR::AffineXf3f{},
            MR::AffineXf3f{ MR::Matrix3f{}, MR::Vector3f{ 2.5f, -1.25f, 0.75f } },
            { 1.5f, 2.f, -3.f } },
        PosePair{
            "rotation only",
            "slerp-rotation-only.svg",
            makeRotationXf( { 1.f, 0.f, 0.f }, 0.4f, {} ),
            makeRotationXf( { 0.f, 0.6f, 0.8f }, 1.3f, {} ),
            { 1.5f, 2.f, -3.f } },
        PosePair{
            "non-uniform scale and shear",
            "slerp-non-uniform-scale-and-shear.svg",
            MR::AffineXf3f{ MR::Matrix3f::rotation( MR::Vector3f{ 1.f, 0.2f, 0.f }.normalized(), 0.2f ) * shear, {} },
            MR::AffineXf3f{
                MR::Matrix3f::rotation( MR::Vector3f{ 0.f, 0.6f, 0.8f }.normalized(), 1.f ) * scaledShear,
                { 2.5f, -1.25f, 0.75f } },
            { 1.5f, 2.f, -3.f } },
    };
}

constexpr float TOLERANCE = 1e-5f;

} // namespace

TEST( SmileInspectorTests_XfUtilsSlerp, SlerpToIntermediateKeepsThePath )
{
    for ( const PosePair& posePair : pathCases() )
    {
        SCOPED_TRACE( traceOf( posePair ) );

        for ( const float intermediateWeight : { 0.15f, 0.4f, 0.5f, 0.85f } )
        {
            const MR::AffineXf3f intermediateXf =
                XfUtils::slerp( posePair.initialXf, posePair.finalXf, intermediateWeight, posePair.toothOrigin );

            for ( const float innerWeight : { 0.f, 0.2f, 0.5f, 0.9f, 1.f } )
            {
                const MR::AffineXf3f viaIntermediate =
                    XfUtils::slerp( posePair.initialXf, intermediateXf, innerWeight, posePair.toothOrigin );
                const MR::AffineXf3f direct = XfUtils::slerp(
                    posePair.initialXf, posePair.finalXf, innerWeight * intermediateWeight, posePair.toothOrigin );
                EXPECT_XF_NEAR( viaIntermediate, direct, TOLERANCE );
            }
        }
    }
}

TEST( SmileInspectorTests_XfUtilsSlerp, SlerpFromIntermediateKeepsThePath )
{
    for ( const PosePair& posePair : pathCases() )
    {
        SCOPED_TRACE( traceOf( posePair ) );

        for ( const float intermediateWeight : { 0.15f, 0.4f, 0.5f, 0.85f } )
        {
            const MR::AffineXf3f intermediateXf =
                XfUtils::slerp( posePair.initialXf, posePair.finalXf, intermediateWeight, posePair.toothOrigin );

            for ( const float innerWeight : { 0.f, 0.25f, 0.6f, 1.f } )
            {
                const MR::AffineXf3f viaIntermediate =
                    XfUtils::slerp( intermediateXf, posePair.finalXf, innerWeight, posePair.toothOrigin );
                const MR::AffineXf3f direct = XfUtils::slerp(
                    posePair.initialXf, posePair.finalXf,
                    intermediateWeight + innerWeight * ( 1.f - intermediateWeight ), posePair.toothOrigin );
                EXPECT_XF_NEAR( viaIntermediate, direct, TOLERANCE );
            }
        }
    }
}

TEST( SmileInspectorTests_XfUtilsSlerp, SlerpMovesToothOriginAlongAStraightLine )
{
    const MR::AffineXf3f initialXf = makeToothLikeXf( 0.1f, MR::Vector3f{ 0.f, 0.f, 0.f } );
    const MR::AffineXf3f finalXf = makeToothLikeXf( 1.2f, MR::Vector3f{ 4.f, -2.f, 1.f } );
    const MR::Vector3f toothOrigin{ 2.f, -1.f, 0.5f };

    const MR::Vector3f initialOrigin = initialXf( toothOrigin );
    const MR::Vector3f finalOrigin = finalXf( toothOrigin );

    for ( const float weight : { 0.1f, 0.33f, 0.5f, 0.75f, 0.99f } )
    {
        const MR::Vector3f interpolatedOrigin =
            XfUtils::slerp( initialXf, finalXf, weight, toothOrigin )( toothOrigin );
        const MR::Vector3f expectedOrigin = ( 1.f - weight ) * initialOrigin + weight * finalOrigin;
        EXPECT_NEAR( ( interpolatedOrigin - expectedOrigin ).length(), 0.f, 1e-4f ) << "weight " << weight;
    }
}

TEST( SmileInspectorTests_XfUtilsSlerp, ChainedIntermediatesKeepThePath )
{
    const MR::AffineXf3f initialXf = makeToothLikeXf( 0.f, MR::Vector3f{ 0.f, 0.f, 0.f } );
    const MR::AffineXf3f finalXf = makeToothLikeXf( 1.1f, MR::Vector3f{ -3.f, 2.f, 1.5f } );
    const MR::Vector3f toothOrigin{ 0.75f, -2.f, 1.f };

    // a profile that slows a tooth down twice in a row, the way the resolver stacks its corrections
    const MR::AffineXf3f firstIntermediateXf = XfUtils::slerp( initialXf, finalXf, 0.3f, toothOrigin );
    const MR::AffineXf3f secondIntermediateXf = XfUtils::slerp( firstIntermediateXf, finalXf, 0.5f, toothOrigin );

    EXPECT_XF_NEAR( secondIntermediateXf, XfUtils::slerp( initialXf, finalXf, 0.65f, toothOrigin ), TOLERANCE );

    const MR::AffineXf3f insideSecondSegment =
        XfUtils::slerp( firstIntermediateXf, secondIntermediateXf, 0.5f, toothOrigin );
    EXPECT_XF_NEAR( insideSecondSegment, XfUtils::slerp( initialXf, finalXf, 0.475f, toothOrigin ), TOLERANCE );
}

TEST( SmileInspectorTests_XfUtilsSlerp, SlerpClampsTheWeightToTheSegment )
{
    const MR::AffineXf3f initialXf = makeToothLikeXf( 0.f, MR::Vector3f{ 0.f, 0.f, 0.f } );
    const MR::AffineXf3f finalXf = makeToothLikeXf( 0.8f, MR::Vector3f{ 1.f, -2.f, 0.5f } );
    const MR::Vector3f toothOrigin{ 1.f, 1.f, 1.f };

    EXPECT_XF_NEAR(
        XfUtils::slerp( initialXf, finalXf, 1.5f, toothOrigin ), XfUtils::slerp( initialXf, finalXf, 1.f, toothOrigin ),
        0.f );
    EXPECT_XF_NEAR(
        XfUtils::slerp( initialXf, finalXf, -0.5f, toothOrigin ),
        XfUtils::slerp( initialXf, finalXf, 0.f, toothOrigin ), 0.f );
}
