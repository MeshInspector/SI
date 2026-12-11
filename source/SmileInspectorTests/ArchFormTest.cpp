// Cross-arch test suite for IArchForm implementations.
//
// Every test below is run for both BSpline (createBSplineArch) and Bezier3
// (createBezier3Arch) against the same DualArchInputParams fixtures. The arch types fit
// curves with different mathematical guarantees -- BSpline interpolates control points
// exactly, Bezier3 is a least-squares cubic fit -- so a few tolerances are widened
// versus the original BSpline-only tests to leave headroom for the looser fit.

#ifdef _WIN32

#include "DataModel/Arch.h"

#include "Geometry/ArchFormApproximation.h"
#include "Geometry/ArchFormBSpline.h"
#include "Geometry/ArchFormOffset.h"
#include "Geometry/ArchFormPolynomial4.h"

#include "MRMesh/MRBestFit.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <gtest/gtest.h>
#include <magic_enum/magic_enum.hpp>

#include <functional>
#include <string>

namespace
{

// Per-arch test fixture: bundles the factory with the max closest-point residual the
// fit type can guarantee on this dataset.
//   - BSpline (rank-2 / quadratic, clamped knots) interpolates ONLY the endpoint guide
//     points; interior teeth land near but not exactly on the curve. On this fixture the
//     worst interior residual is ~0.5 mm.
//   - Bezier3 is a least-squares cubic per side; individual point residuals up to ~2 mm
//     are normal on a 7-point asymmetric half (worst-case at FDI 12 where the Y profile
//     bends sharply between FDI 13 -> FDI 12 -> FDI 11).
struct ArchTestCase
{
    std::function<std::shared_ptr<IArchForm>( const DualArchInputParams& )> factory;
    float maxClosestPointOffsetMm;
    std::string name;
};
using ArchFactory = ArchTestCase;

// clang-format off
// 14 upper-jaw tooth centres in dental world coords, in DentalContainer iteration order
// (FDI 17, 16, 15, 14, 13, 12, 11, 21, 22, 23, 24, 25, 26, 27). Captured from the
// asymmetric case that originally exposed SI-3553.
const std::vector<MR::Vector3f>& archTestUpperCenters()
{
    static const std::vector<MR::Vector3f> centers = {
        { -34.20131f,    17.714294f,  6.8752365f }, // FDI 17
        { -30.272602f,   10.398065f,  7.177768f },  // FDI 16
        { -28.65195f,     1.1278034f, 7.722829f },  // FDI 15
        { -25.679535f,   -5.0331273f, 7.9937696f }, // FDI 14
        { -21.99928f,   -10.818638f,  8.205377f },  // FDI 13
        { -16.63772f,   -16.356993f,  8.319381f },  // FDI 12
        {  -9.960225f,  -18.879173f,  8.167253f },  // FDI 11
        {  -1.8528359f, -18.89223f,   7.777585f },  // FDI 21
        {   4.938415f,  -16.704357f,  7.303376f },  // FDI 22
        {  10.436657f,  -11.547168f,  6.691861f },  // FDI 23
        {  14.539377f,   -6.0681047f, 6.125935f },  // FDI 24
        {  17.828276f,   -0.5115884f, 5.594005f },  // FDI 25
        {  20.552126f,    8.595212f,  4.850651f },  // FDI 26
        {  24.411846f,   16.555496f,  4.129647f },  // FDI 27
    };
    return centers;
}
// clang-format on

// Build a DualArchInputParams from raw centres, mirroring the production
// TeethArch::buildDualArchParams contract (front-midpoint origin, per-tooth sign partition).
DualArchInputParams buildDualArchInputForTest(
    const std::vector<MR::Vector3f>& centers, const size_t rightCentralIdx = 6,
    const ArchPointOrdering ordering = ArchPointOrdering::ByPolarAngle,
    const std::optional<MR::Vector3f>& heldFacialDir = {} )
{
    // The central incisors sit at rightCentralIdx and the one after it.
    const size_t kRightAnchorIdx = rightCentralIdx;
    const size_t kLeftAnchorIdx = rightCentralIdx + 1;

    MR::PointAccumulator acc;
    for ( const auto& c : centers )
        acc.addPoint( c );
    const MR::Plane3f archPlane = acc.getBestPlanef();

    MR::Vector3f volumeVector;
    for ( size_t i = 1; i + 1 < centers.size(); ++i )
        volumeVector += MR::cross( centers[i] - centers[i - 1], centers[i + 1] - centers[i] );
    const MR::Vector3f localOccl =
        archPlane.n.normalized() * ( MR::dot( volumeVector, archPlane.n ) > 0 ? -1.f : +1.f );

    const MR::Vector3f frontMid = 0.5f * ( centers[kRightAnchorIdx] + centers[kLeftAnchorIdx] );
    const MR::Vector3f frontMidProj = archPlane.project( frontMid );
    const MR::Vector3f backMidProj = archPlane.project( 0.5f * ( centers.front() + centers.back() ) );
    const MR::Vector3f facialDir = heldFacialDir ? *heldFacialDir : ( frontMidProj - backMidProj ).normalized();

    const MR::Vector3f vecLeftRight = -MR::cross( localOccl, facialDir );

    DualArchInputParams params;
    params.pointsA.reserve( centers.size() );
    params.pointsB.reserve( centers.size() );
    const float archMidlineProj = MR::dot( vecLeftRight, frontMidProj );
    for ( const auto& c : centers )
    {
        const auto pp = archPlane.project( c );
        if ( MR::dot( vecLeftRight, pp ) < archMidlineProj )
            params.pointsA.push_back( pp );
        else
            params.pointsB.push_back( pp );
    }

    params.facialDir = facialDir;
    params.localOcclusialDir = localOccl;
    params.ordering = ordering;
    return params;
}

class SmileInspectorTests_ArchForm : public ::testing::TestWithParam<ArchFactory>
{
protected:
    std::shared_ptr<IArchForm> makeArch( const DualArchInputParams& params ) const
    {
        return GetParam().factory( params );
    }
    float maxOffsetMm() const { return GetParam().maxClosestPointOffsetMm; }
};

} // namespace

// The closest point on the arch to each tooth centre should land within ~1.5 mm of that
// centre. BSpline interpolates exactly; Bezier3 is a least-squares fit so the tolerance
// is generous enough to cover both.
TEST_P( SmileInspectorTests_ArchForm, GetClosestPointStaysCloseToToothCentre )
{
    const auto& centers = archTestUpperCenters();
    const auto params = buildDualArchInputForTest( centers );
    const auto arch = makeArch( params );
    ASSERT_TRUE( arch );

    const float maxOffset = maxOffsetMm();
    for ( size_t i = 0; i < centers.size(); ++i )
    {
        const float t = arch->getClosestPoint( centers[i] );
        const auto pt = ( *arch )( t );
        const float dr = ( pt - centers[i] ).length();
        EXPECT_LE( dr, maxOffset ) << "Tooth idx " << i << ": closest point on arch is " << dr
                                   << " mm away from the centre";
    }
}

// Iterating teeth in DentalContainer (FDI Universal) order yields a strictly monotonic
// sequence of t-parameters along the arch.
TEST_P( SmileInspectorTests_ArchForm, TParameterMonotonicInToothOrder )
{
    const auto& centers = archTestUpperCenters();
    const auto params = buildDualArchInputForTest( centers );
    const auto arch = makeArch( params );
    ASSERT_TRUE( arch );

    std::vector<float> ts;
    ts.reserve( centers.size() );
    for ( const auto& c : centers )
        ts.push_back( arch->getClosestPoint( c ) );

    for ( size_t i = 1; i < ts.size(); ++i )
    {
        EXPECT_GT( ts[i], ts[i - 1] ) << "t parameter not monotonic between tooth idx " << ( i - 1 ) << " and " << i
                                      << ": t[i-1]=" << ts[i - 1] << " t[i]=" << ts[i];
    }
}

// outerOrthoNorm rotates smoothly along the arch -- adjacent teeth must not have a
// sudden ~90 deg flip in their outward direction.
TEST_P( SmileInspectorTests_ArchForm, OuterDirectionIsContinuousAlongArch )
{
    const auto& centers = archTestUpperCenters();
    const auto params = buildDualArchInputForTest( centers );
    const auto arch = makeArch( params );
    ASSERT_TRUE( arch );

    constexpr float kMinCosBetweenAdjacent = 0.5f; // 60 deg -- generous bound
    for ( size_t i = 1; i < centers.size(); ++i )
    {
        const auto dPrev = arch->outerOrthoNorm( arch->getClosestPoint( centers[i - 1] ) );
        const auto dCur = arch->outerOrthoNorm( arch->getClosestPoint( centers[i] ) );
        const float c = MR::dot( dPrev, dCur );
        EXPECT_GE( c, kMinCosBetweenAdjacent )
            << "outerOrthoNorm flips between tooth idx " << ( i - 1 ) << " and " << i << ": cos=" << c;
    }
}

// outerOrthoNorm points roughly outward from the arch interior at every interior tooth.
// Anatomical outward = (tangent x occlusal), tangent ~= (centers[i+1] - centers[i-1]).
TEST_P( SmileInspectorTests_ArchForm, OuterAlignsWithAnatomicalOutwardDirection )
{
    const auto& centers = archTestUpperCenters();
    const auto params = buildDualArchInputForTest( centers );
    const auto arch = makeArch( params );
    ASSERT_TRUE( arch );

    // Reference "inside the arch" point for the outward-direction sign check.
    MR::Vector3f archInteriorRef;
    for ( const auto& c : centers )
        archInteriorRef += c;
    archInteriorRef /= static_cast<float>( centers.size() );

    constexpr float kMinCos = 0.5f;
    for ( size_t i = 1; i + 1 < centers.size(); ++i )
    {
        const auto tangentRef = ( centers[i + 1] - centers[i - 1] ).normalized();
        MR::Vector3f outwardRef = MR::cross( tangentRef, params.localOcclusialDir ).normalized();
        if ( MR::dot( outwardRef, centers[i] - archInteriorRef ) < 0 )
            outwardRef = -outwardRef;

        const float t = arch->getClosestPoint( centers[i] );
        const auto outDir = arch->outerOrthoNorm( t );
        const float c = MR::dot( outDir, outwardRef );
        EXPECT_GE( c, kMinCos ) << "Tooth idx " << i
                                << ": outerOrthoNorm misaligned with anatomical outward; cos=" << c;
    }
}

// The central incisors are adjacent at the apex stitch. Under the unified buildDualArchParams
// partition the most-medial tooth on each side IS the apex anchor by construction, so no
// other tooth lands in t-space between FDI 11 (last of pointsA) and FDI 21 (first of
// pointsB).
TEST_P( SmileInspectorTests_ArchForm, StitchPreservedForAsymmetricArch )
{
    const auto& centers = archTestUpperCenters();
    const auto params = buildDualArchInputForTest( centers );
    const auto arch = makeArch( params );
    ASSERT_TRUE( arch );

    const float t11 = arch->getClosestPoint( centers[6] );
    const float t21 = arch->getClosestPoint( centers[7] );
    EXPECT_LT( t11, t21 ) << "FDI 11 (last of pointsA) must come before FDI 21 (first of pointsB).";

    for ( size_t i = 0; i < centers.size(); ++i )
    {
        if ( i == 6 || i == 7 )
            continue;
        const float ti = arch->getClosestPoint( centers[i] );
        const bool inside = ( ti > t11 && ti < t21 );
        EXPECT_FALSE( inside ) << "Tooth idx " << i << " (t=" << ti << ") landed between FDI 11 (t=" << t11
                               << ") and FDI 21 (t=" << t21 << ") -- stitch is broken.";
    }
}

// Regression guard for the unified per-tooth partition: when the two central incisors are
// physically swapped across the midline (FDI 11 occupies FDI 21's slot and vice versa),
// the input is no longer monotone in lateral coordinate within each FDI half. The
// front-midpoint partition still routes each tooth to its spatially-correct side, so the
// curve stays smooth and every tooth's closest-point distance stays within tolerance.
TEST_P( SmileInspectorTests_ArchForm, HandlesSwappedCentralIncisors )
{
    auto centers = archTestUpperCenters();
    std::swap( centers[6], centers[7] ); // swap FDI 11 / FDI 21 positions
    const auto params = buildDualArchInputForTest( centers );
    const auto arch = makeArch( params );
    ASSERT_TRUE( arch );

    const float maxOffset = maxOffsetMm();
    for ( size_t i = 0; i < centers.size(); ++i )
    {
        const float t = arch->getClosestPoint( centers[i] );
        const float dr = ( ( *arch )(t)-centers[i] ).length();
        EXPECT_LE( dr, maxOffset ) << "Tooth idx " << i << ": closest point on arch is " << dr
                                   << " mm away from the centre after swap";
    }

    // After swap, idx 6 sits on FDI 21's old (left-of-midline) position, so it gets the
    // smaller t-value of the pair; idx 7 sits on FDI 11's old position and gets the larger
    // t. This is the inverse of the unswapped case and confirms the partition follows
    // physical position, not FDI label.
    const float t6 = arch->getClosestPoint( centers[6] );
    const float t7 = arch->getClosestPoint( centers[7] );
    EXPECT_GT( t6, t7 ) << "Swapped centrals: idx 6 (now on right) must come AFTER idx 7 (now on left)";
}

constexpr float cTestArchOffsetMm = 1.f;

TEST_P( SmileInspectorTests_ArchForm, OffsetArchRunsTheOffsetOutsideAlongTheNormal )
{
    const auto baseArch = makeArch( buildDualArchInputForTest( archTestUpperCenters() ) );
    ASSERT_TRUE( baseArch );
    const ArchFormOffset offsetArch( baseArch, cTestArchOffsetMm );
    const MR::Vector3f planeNormal = baseArch->getBasePlane().n.normalized();

    for ( float t = -0.9f; t <= 0.9f; t += 0.1f )
    {
        const MR::Vector3f shift = offsetArch( t ) - ( *baseArch )( t );
        EXPECT_NEAR( ( shift - baseArch->outerOrthoNorm( t ) * cTestArchOffsetMm ).length(), 0.f, 1e-4f )
            << "t = " << t;
        EXPECT_NEAR( MR::dot( shift, planeNormal ), 0.f, 1e-4f ) << "t = " << t;
    }
}

TEST_P( SmileInspectorTests_ArchForm, OffsetArchReachesItsClosestPointWhereTheBaseArchDoes )
{
    const auto baseArch = makeArch( buildDualArchInputForTest( archTestUpperCenters() ) );
    ASSERT_TRUE( baseArch );
    const ArchFormOffset offsetArch( baseArch, cTestArchOffsetMm );

    for ( float t = -0.8f; t <= 0.8f; t += 0.2f )
    {
        const MR::Vector3f outsidePoint = offsetArch( t ) + offsetArch.outerOrthoNorm( t ) * 0.5f;
        const MR::Vector3f insidePoint = offsetArch( t ) - offsetArch.outerOrthoNorm( t ) * 2.f;
        EXPECT_NEAR( offsetArch.getClosestPoint( outsidePoint ), t, 1e-3f ) << "t = " << t;
        EXPECT_NEAR( offsetArch.getClosestPoint( insidePoint ), t, 1e-3f ) << "t = " << t;
    }
}

TEST_P( SmileInspectorTests_ArchForm, OffsetArchLengthGrowsByTheOffsetTimesTheTurn )
{
    const auto baseArch = makeArch( buildDualArchInputForTest( archTestUpperCenters() ) );
    ASSERT_TRUE( baseArch );
    const ArchFormOffset offsetArch( baseArch, cTestArchOffsetMm );

    const auto baseLengthMap = baseArch->buildLengthMap();
    const auto offsetLengthMap = offsetArch.buildLengthMap();
    for ( const float tEnd : { baseLengthMap.rbegin()->first, baseLengthMap.begin()->first } )
    {
        ASSERT_TRUE( offsetLengthMap.contains( tEnd ) );
        const float lengthGrowth = std::abs( offsetLengthMap.at( tEnd ) ) - std::abs( baseLengthMap.at( tEnd ) );
        const float turn = MR::angle( baseArch->tangentNorm( 0.f ), baseArch->tangentNorm( tEnd ) );
        EXPECT_GT( lengthGrowth, 0.f ) << "t = " << tEnd;
        EXPECT_NEAR( lengthGrowth, cTestArchOffsetMm * turn, 0.05f ) << "t = " << tEnd;
    }
}

TEST_P( SmileInspectorTests_ArchForm, OffsetArchPolylineShiftsEveryBaseVertexOutwards )
{
    const auto baseArch = makeArch( buildDualArchInputForTest( archTestUpperCenters() ) );
    ASSERT_TRUE( baseArch );
    ArchFormOffset offsetArch( baseArch, cTestArchOffsetMm );

    const auto basePolyline = baseArch->buildPolyline();
    const auto offsetPolyline = offsetArch.buildPolyline();
    ASSERT_EQ( offsetPolyline->points.size(), basePolyline->points.size() );
    for ( const auto& vertexPos : offsetPolyline->points )
    {
        const float t = baseArch->getClosestPoint( vertexPos );
        const MR::Vector3f shift = vertexPos - ( *baseArch )( t );
        EXPECT_NEAR( shift.length(), cTestArchOffsetMm, 1e-2f ) << "t = " << t;
        EXPECT_GT( MR::dot( shift, baseArch->outerOrthoNorm( t ) ), 0.f ) << "t = " << t;
    }
}

TEST_P( SmileInspectorTests_ArchForm, OffsetArchCloneEditsItsOwnBaseArch )
{
    const auto baseArch = makeArch( buildDualArchInputForTest( archTestUpperCenters() ) );
    ASSERT_TRUE( baseArch );
    const auto offsetArch = std::make_shared<ArchFormOffset>( baseArch, cTestArchOffsetMm );
    const MR::Vector3f pointBefore = ( *offsetArch )( 0.5f );

    const auto editedArch = offsetArch->clone();
    editedArch->modifyArchShape( 0.5f, offsetArch->outerOrthoNorm( 0.5f ) * 2.f );

    EXPECT_GT( ( ( *editedArch )( 0.5f ) - pointBefore ).length(), 0.5f ) << "the edit did not reach the base arch";
    EXPECT_NEAR( ( ( *offsetArch )( 0.5f ) - pointBefore ).length(), 0.f, 1e-6f )
        << "the edit leaked into the original";
    EXPECT_EQ( baseArchOf( editedArch ), std::static_pointer_cast<ArchFormOffset>( editedArch )->getBaseArch() );
    EXPECT_EQ( baseArchOf( baseArch ), baseArch );
}

TEST_P( SmileInspectorTests_ArchForm, OffsetArchesAreEqualOnlyWithTheSameBaseAndOffset )
{
    const auto baseArch = makeArch( buildDualArchInputForTest( archTestUpperCenters() ) );
    ASSERT_TRUE( baseArch );
    const ArchFormOffset offsetArch( baseArch, cTestArchOffsetMm );

    const ArchFormOffset sameOffsetArch( baseArch->clone(), cTestArchOffsetMm );
    const ArchFormOffset fartherOffsetArch( baseArch, 2.f * cTestArchOffsetMm );
    EXPECT_TRUE( offsetArch.operator==( sameOffsetArch ) );
    EXPECT_FALSE( offsetArch.operator==( fartherOffsetArch ) );
    EXPECT_FALSE( offsetArch.operator==( *baseArch ) );
}

TEST_P( SmileInspectorTests_ArchForm, ArchOfTheCaseReadsBackItsFormAndItsOffset )
{
    const auto baseArch = makeArch( buildDualArchInputForTest( archTestUpperCenters() ) );
    ASSERT_TRUE( baseArch );
    const std::vector<std::shared_ptr<IArchForm>> archForms{
        baseArch, std::make_shared<ArchFormOffset>( baseArch->clone(), cTestArchOffsetMm ) };
    for ( const auto& archForm : archForms )
    {
        auto arch = std::make_shared<DataModel::Arch>();
        arch->setArchForm( archForm );
        MR::Object caseRoot;
        caseRoot.setName( "Case" );
        caseRoot.addChild( arch );
        const MR::UniqueTemporaryFolder caseFolder;
        const auto saved = DataModel::saveToFolder( caseRoot, caseFolder, DataModel::CaseFileType::Autosave );
        ASSERT_TRUE( saved.has_value() ) << saved.error();

        const auto caseTree = DataModel::loadFromFolder( caseFolder, DataModel::CaseFileType::Autosave );
        ASSERT_TRUE( caseTree.has_value() ) << caseTree.error();
        const auto loaded = caseTree->root->find<DataModel::Arch>();
        ASSERT_TRUE( loaded && loaded->getArchForm() );
        EXPECT_TRUE( loaded->getArchForm()->operator==( *archForm ) );
    }
}

INSTANTIATE_TEST_SUITE_P(
    AllArchTypes, SmileInspectorTests_ArchForm,
    ::testing::Values(
        // BSpline (rank-2 quadratic, clamped knots) interpolates only the endpoint guide
        // points; interior teeth sit ~0.1-0.5 mm off the curve. 1.0 mm leaves headroom.
        ArchTestCase{ &createBSplineArch, 1.0f, "BSpline" },
        // Bezier3 is a least-squares cubic per side; on the asymmetric 7-points-per-side
        // fixture the worst-case residual is ~1.5-2 mm at the most-medial tooth (FDI 12)
        // where Y dips sharply between FDI 13 and FDI 11. 2.5 mm leaves headroom.
        ArchTestCase{
            static_cast<std::shared_ptr<IArchForm> ( * )( const DualArchInputParams& )>( &createBezier3Arch ), 2.5f,
            "Bezier3" },
        // The polynomials are least squares fits with nothing pinned, as smooth as the Bezier3: the same headroom
        ArchTestCase{
            []( const DualArchInputParams& params ) { return createPolynomial4Arch( params, true ); }, 2.5f,
            "Polynomial4Symmetric" },
        ArchTestCase{
            []( const DualArchInputParams& params ) { return createPolynomial4Arch( params, false ); }, 2.5f,
            "Polynomial4" } ),
    []( const testing::TestParamInfo<ArchFactory>& info ) -> std::string { return info.param.name; } );

namespace
{

// clang-format off
// 10 upper-jaw centres (FDI 15..25) from the crowding case that exposed the apex fold: 21 and 22
// differ in depth by ~0.1 mm there, which is what mis-orders them under the depth key.
const std::vector<MR::Vector3f>& archTestCrowdedUpperCenters()
{
    static const std::vector<MR::Vector3f> centers = {
        { -18.213797f,  -6.154779f,  4.1391025f }, // FDI 15
        { -16.863987f, -11.633636f,  4.14692f   }, // FDI 14
        { -13.765127f, -17.449709f,  4.1563973f }, // FDI 13
        {  -8.637816f, -21.118979f,  4.1646204f }, // FDI 12
        {  -0.6412470f,-23.250229f,  4.172946f  }, // FDI 11
        {   6.169187f, -20.133812f,  4.173859f  }, // FDI 21
        {  13.687345f, -20.237753f,  4.1793065f }, // FDI 22
        {  16.28632f,  -13.77931f,   4.1730547f }, // FDI 23
        {  20.894829f,  -7.9068203f, 4.168958f  }, // FDI 24
        {  22.475388f,  -1.9959646f, 4.162672f  }, // FDI 25
    };
    return centers;
}

// Lower jaw of a protrusion case: the left molars stand one behind the other 9 mm nearer the midline than 47
const std::vector<MR::Vector3f>& archTestLopsidedLowerCenters()
{
    static const std::vector<MR::Vector3f> centers = {
        {  28.314114f,  21.573545f, -0.739017f }, // FDI 37
        {  28.451363f,   9.697836f, -1.846100f }, // FDI 36
        {  25.612469f,   3.102086f, -4.095359f }, // FDI 35
        {  22.177206f,  -5.772498f, -3.927064f }, // FDI 34
        {  17.411055f, -11.871667f, -4.207710f }, // FDI 33
        {  11.592489f, -15.305990f, -4.079979f }, // FDI 32
        {   5.304767f, -17.537003f, -4.545388f }, // FDI 31
        {   1.050867f, -17.771944f, -4.450925f }, // FDI 41
        {  -5.855037f, -17.057144f, -4.214594f }, // FDI 42
        { -12.036182f, -15.331079f, -4.814482f }, // FDI 43
        { -19.014309f, -10.521315f, -4.140604f }, // FDI 44
        { -23.390602f,  -1.085540f, -4.910935f }, // FDI 45
        { -28.139969f,   6.052359f, -4.806349f }, // FDI 46
        { -31.345930f,  13.828443f, -0.720948f }, // FDI 47
    };
    return centers;
}

// 12 lower-jaw centres (FDI 36..46) from the same case; 33 and 32 differ in depth by ~0.09 mm.
const std::vector<MR::Vector3f>& archTestCrowdedLowerCenters()
{
    static const std::vector<MR::Vector3f> centers = {
        {  22.191416f,   4.4488444f, -3.6505246f }, // FDI 36
        {  20.956877f,  -3.5777972f, -4.081126f  }, // FDI 35
        {  18.377748f, -10.020593f,  -4.4467773f }, // FDI 34
        {  13.869863f, -17.667917f,  -4.899021f  }, // FDI 33
        {   7.5722227f,-17.580568f,  -4.9738784f }, // FDI 32
        {   2.5586386f,-21.498524f,  -5.239659f  }, // FDI 31
        {  -1.6229573f,-19.192703f,  -5.173133f  }, // FDI 41
        {  -7.16438f,  -18.455446f,  -5.204854f  }, // FDI 42
        { -11.941564f, -15.2617f,    -5.0999217f }, // FDI 43
        { -16.309614f,  -9.742395f,  -4.8695836f }, // FDI 44
        { -18.895231f,  -2.8379822f, -4.5451584f }, // FDI 45
        { -21.078838f,   4.996733f,  -4.1675625f }, // FDI 46
    };
    return centers;
}
// clang-format on

struct OrderingCase
{
    std::function<std::shared_ptr<IArchForm>( const DualArchInputParams& )> factory;
    float maxClosestPointOffsetMm;
    ArchPointOrdering ordering;
    const std::vector<MR::Vector3f>* centers;
    size_t rightCentralIdx;
    std::string name;
};

std::vector<OrderingCase> crowdedOrderingCases()
{
    struct JawFixture
    {
        const std::vector<MR::Vector3f>* centers;
        size_t rightCentralIdx;
        const char* name;
    };
    const JawFixture jaws[] = {
        { &archTestCrowdedUpperCenters(), 4, "CrowdedUpper" },
        { &archTestCrowdedLowerCenters(), 5, "CrowdedLower" },
    };
    // ByDepth is deliberately absent: it is the key these fixtures were captured to break.
    const std::pair<ArchPointOrdering, const char*> orderings[] = {
        { ArchPointOrdering::ByPolarAngle, "ByPolarAngle" },
        { ArchPointOrdering::ByToothIndex, "ByToothIndex" },
        { ArchPointOrdering::ByParabolaProjection, "ByParabolaProjection" },
    };
    // Both fits cut the corner of a crowded front, so the residuals run wider than on a healthy one.
    const std::pair<
        std::function<std::shared_ptr<IArchForm>( const DualArchInputParams& )>, std::pair<float, const char*>>
        factories[] = {
            { &createBSplineArch, { 1.6f, "BSpline" } },
            { static_cast<std::shared_ptr<IArchForm> ( * )( const DualArchInputParams& )>( &createBezier3Arch ),
              { 4.0f, "Bezier3" } },
            { []( const DualArchInputParams& params ) { return createPolynomial4Arch( params, true ); },
              { 4.0f, "Polynomial4Symmetric" } },
            { []( const DualArchInputParams& params ) { return createPolynomial4Arch( params, false ); },
              { 4.0f, "Polynomial4" } },
        };

    std::vector<OrderingCase> cases;
    for ( const auto& jaw : jaws )
    {
        for ( const auto& [ordering, orderingName] : orderings )
        {
            for ( const auto& [factory, tolerance] : factories )
            {
                cases.push_back(
                    OrderingCase{
                        factory, tolerance.first, ordering, jaw.centers, jaw.rightCentralIdx,
                        std::string( tolerance.second ) + "_" + orderingName + "_" + jaw.name } );
            }
        }
    }
    return cases;
}

class SmileInspectorTests_ArchOrdering : public ::testing::TestWithParam<OrderingCase>
{
protected:
    DualArchInputParams params() const
    {
        return buildDualArchInputForTest( *GetParam().centers, GetParam().rightCentralIdx, GetParam().ordering );
    }
    std::shared_ptr<IArchForm> makeArch() const { return GetParam().factory( params() ); }
};

// t-parameters read in tooth order for a given fixture and key.
std::vector<float> archCoordsInToothOrder( const IArchForm& arch, const std::vector<MR::Vector3f>& centers )
{
    std::vector<float> ts;
    ts.reserve( centers.size() );
    for ( const auto& c : centers )
        ts.push_back( arch.getClosestPoint( c ) );
    return ts;
}

} // namespace

// The arch coordinate must still grow with the tooth index on a heavily crowded front.
TEST_P( SmileInspectorTests_ArchOrdering, TParameterMonotonicOnCrowdedFront )
{
    const auto arch = makeArch();
    ASSERT_TRUE( arch );

    const auto ts = archCoordsInToothOrder( *arch, *GetParam().centers );
    for ( size_t i = 1; i < ts.size(); ++i )
    {
        EXPECT_GT( ts[i], ts[i - 1] ) << "t not monotonic between tooth idx " << ( i - 1 ) << " and " << i
                                      << ": t[i-1]=" << ts[i - 1] << " t[i]=" << ts[i];
    }
}

// A flip of the outward normal between neighbours is what empties the trimline's search cones.
TEST_P( SmileInspectorTests_ArchOrdering, OuterDirectionIsContinuousOnCrowdedFront )
{
    const auto arch = makeArch();
    ASSERT_TRUE( arch );

    const auto& centers = *GetParam().centers;
    constexpr float kMinCosBetweenAdjacent = 0.5f;
    for ( size_t i = 1; i < centers.size(); ++i )
    {
        const auto dPrev = arch->outerOrthoNorm( arch->getClosestPoint( centers[i - 1] ) );
        const auto dCur = arch->outerOrthoNorm( arch->getClosestPoint( centers[i] ) );
        const float c = MR::dot( dPrev, dCur );
        EXPECT_GE( c, kMinCosBetweenAdjacent )
            << "outerOrthoNorm flips between tooth idx " << ( i - 1 ) << " and " << i << ": cos=" << c;
    }
}

// The arch normal is what splits a tooth's boundary into buccal and lingual, so it has to agree
// with the tooth's own outward direction: the good keys hold within a few degrees, ByDepth hits 90.
TEST_P( SmileInspectorTests_ArchOrdering, OuterAlignsWithAnatomicalOutwardOnCrowdedFront )
{
    const auto archParams = params();
    const auto arch = GetParam().factory( archParams );
    ASSERT_TRUE( arch );

    const auto& centers = *GetParam().centers;
    MR::Vector3f archInteriorRef;
    for ( const auto& c : centers )
        archInteriorRef += c;
    archInteriorRef /= static_cast<float>( centers.size() );

    constexpr float kMinCos = 0.5f;
    for ( size_t i = 1; i + 1 < centers.size(); ++i )
    {
        const auto tangentRef = ( centers[i + 1] - centers[i - 1] ).normalized();
        MR::Vector3f outwardRef = MR::cross( tangentRef, archParams.localOcclusialDir ).normalized();
        if ( MR::dot( outwardRef, centers[i] - archInteriorRef ) < 0 )
            outwardRef = -outwardRef;

        const auto outDir = arch->outerOrthoNorm( arch->getClosestPoint( centers[i] ) );
        const float c = MR::dot( outDir, outwardRef );
        EXPECT_GE( c, kMinCos ) << "Tooth idx " << i
                                << ": outerOrthoNorm misaligned with anatomical outward; cos=" << c;
    }
}

TEST_P( SmileInspectorTests_ArchOrdering, GetClosestPointStaysCloseOnCrowdedFront )
{
    const auto arch = makeArch();
    ASSERT_TRUE( arch );

    const auto& centers = *GetParam().centers;
    for ( size_t i = 0; i < centers.size(); ++i )
    {
        const float t = arch->getClosestPoint( centers[i] );
        const float dr = ( ( *arch )(t)-centers[i] ).length();
        EXPECT_LE( dr, GetParam().maxClosestPointOffsetMm )
            << "Tooth idx " << i << ": closest point on arch is " << dr << " mm away from the centre";
    }
}

INSTANTIATE_TEST_SUITE_P(
    CrowdedFront, SmileInspectorTests_ArchOrdering, ::testing::ValuesIn( crowdedOrderingCases() ),
    []( const testing::TestParamInfo<OrderingCase>& info ) -> std::string { return info.param.name; } );

// Records why the default changed: ByDepth puts FDI 22 ahead of 21 here and folds the polygon.
TEST( SmileInspectorTests_ArchOrderingByDepth, FoldsOnCrowdedFront )
{
    const auto& centers = archTestCrowdedUpperCenters();
    const auto arch = createBSplineArch( buildDualArchInputForTest( centers, 4, ArchPointOrdering::ByDepth ) );
    ASSERT_TRUE( arch );

    const auto ts = archCoordsInToothOrder( *arch, centers );
    bool monotonic = true;
    for ( size_t i = 1; i < ts.size(); ++i )
        monotonic = monotonic && ts[i] > ts[i - 1];
    EXPECT_FALSE( monotonic ) << "ByDepth no longer folds this fixture -- the fixture or the key changed";
}

// Arches of two or three teeth do occur, and every key has to survive them.
TEST( SmileInspectorTests_ArchOrderingSmallSets, ThreeTeethStayMonotone )
{
    const auto& full = archTestCrowdedUpperCenters();
    const std::vector<MR::Vector3f> three{ full[0], full[1], full[2] };

    for ( const auto ordering :
          { ArchPointOrdering::ByDepth, ArchPointOrdering::ByPolarAngle, ArchPointOrdering::ByToothIndex,
            ArchPointOrdering::ByParabolaProjection } )
    {
        const auto params = buildDualArchInputForTest( three, 1, ordering );
        // Three points are below what a geometric key adds over anatomy, so it must step down.
        const auto effective = buildArchBasis2D( params ).ordering;
        if ( ordering == ArchPointOrdering::ByPolarAngle || ordering == ArchPointOrdering::ByParabolaProjection )
            EXPECT_EQ( effective, ArchPointOrdering::ByToothIndex );
        else
            EXPECT_EQ( effective, ordering );

        const auto arch = createBSplineArch( params );
        ASSERT_TRUE( arch ) << "three teeth must still produce an arch";
        const auto ts = archCoordsInToothOrder( *arch, three );
        for ( size_t i = 1; i < ts.size(); ++i )
            EXPECT_GT( ts[i], ts[i - 1] ) << "three-tooth arch not monotonic at idx " << i;
    }
}

namespace
{

// A 14-tooth arch in the arch basis, in anatomical order: the walk must come back as 0, 1, ... 13.
std::vector<MR::Vector2f> buildArchBasisCentersForTest()
{
    std::vector<MR::Vector2f> archBasisCenters;
    for ( int lateralStep = -7; lateralStep <= 7; ++lateralStep )
    {
        if ( lateralStep == 0 )
            continue;
        const float x = 4.f * lateralStep;
        archBasisCenters.emplace_back( x, 0.05f * x * x );
    }
    return archBasisCenters;
}

std::vector<int> walkOrderIndices(
    const std::vector<MR::Vector2f>& archBasisCenters, ArchPointOrdering ordering,
    ArchPointOrdering* outEffective = nullptr )
{
    std::vector<int> indices;
    for ( const auto& [walkKey, index] : orderArchPointsByWalkKey( archBasisCenters, ordering, outEffective ) )
        indices.push_back( index );
    return indices;
}

} // namespace

// Contract of the walk the fake gingiva orders its margins by.
TEST( SmileInspectorTests_ArchWalkKeys, GeometricKeysHoldOnAPlainArch )
{
    const std::vector<int> anatomical{ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13 };

    for ( const auto ordering :
          { ArchPointOrdering::ByDepth, ArchPointOrdering::ByPolarAngle, ArchPointOrdering::ByParabolaProjection } )
    {
        const std::string keyName{ magic_enum::enum_name( ordering ) };
        EXPECT_EQ( walkOrderIndices( buildArchBasisCentersForTest(), ordering ), anatomical )
            << keyName << " reordered a plain arch";

        // Distally, 2mm of it toward the neighbour: the drift closes most of the lateral gap.
        auto driftedTerminalMolar = buildArchBasisCentersForTest();
        driftedTerminalMolar.front() += MR::Vector2f{ 2.f, 7.f };
        EXPECT_EQ( walkOrderIndices( driftedTerminalMolar, ordering ), anatomical )
            << keyName << " lost a distally drifted terminal molar";
    }

    // A lingual push moves a tooth nowhere along the arch, but gives it the depth of its neighbour.
    auto pushedLingualPremolar = buildArchBasisCentersForTest();
    pushedLingualPremolar[4] += MR::Vector2f{ 0.f, 7.f };
    EXPECT_EQ( walkOrderIndices( pushedLingualPremolar, ArchPointOrdering::ByParabolaProjection ), anatomical );
    EXPECT_NE( walkOrderIndices( pushedLingualPremolar, ArchPointOrdering::ByDepth ), anatomical )
        << "ByDepth no longer swaps a lingually pushed tooth -- the fixture or the key changed";

    // Keys that cannot order here hand the points back as given, reversed and all, and say so.
    const std::vector<MR::Vector2f> plainArch = buildArchBasisCentersForTest();
    const std::vector<MR::Vector2f> reversed( plainArch.rbegin(), plainArch.rend() );
    for ( const auto ordering : { ArchPointOrdering::ByToothIndex, ArchPointOrdering::ByArchProjectionBezier3 } )
    {
        ArchPointOrdering effective = ArchPointOrdering::ByDepth;
        EXPECT_EQ( walkOrderIndices( reversed, ordering, &effective ), anatomical )
            << magic_enum::enum_name( ordering ) << " must leave the order to the caller";
        EXPECT_EQ( effective, ArchPointOrdering::ByToothIndex ) << magic_enum::enum_name( ordering );
    }
}

// Locks the nearest-point projection: along x = const a tapered arch reverses both posterior ends.
TEST( SmileInspectorTests_ArchWalkKeys, ParabolaHoldsATaperedArch )
{
    auto taperedPosterior = buildArchBasisCentersForTest();
    taperedPosterior[0].x = -22.f; // terminal molars pulled inside their own neighbours at +-24
    taperedPosterior[13].x = 22.f;

    // The fixture only tests anything while it stays laterally non-monotone at both ends.
    EXPECT_GT( taperedPosterior[0].x, taperedPosterior[1].x );
    EXPECT_LT( taperedPosterior[13].x, taperedPosterior[12].x );

    EXPECT_EQ(
        walkOrderIndices( taperedPosterior, ArchPointOrdering::ByParabolaProjection ),
        std::vector<int>( { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13 } ) )
        << "the parabola key reads the lateral coordinate rather than the nearest point on the curve";
}

TEST( SmileInspectorTests_ArchOrderingSmallSets, TwoTeethAreRejected )
{
    const auto& full = archTestCrowdedUpperCenters();
    const std::vector<MR::Vector3f> two{ full[0], full[1] };

    for ( const auto ordering :
          { ArchPointOrdering::ByDepth, ArchPointOrdering::ByPolarAngle, ArchPointOrdering::ByToothIndex,
            ArchPointOrdering::ByParabolaProjection } )
    {
        // A quadratic needs three control points, so this must come back empty, not unusable.
        EXPECT_FALSE( createBSplineArch( buildDualArchInputForTest( two, 0, ordering ) ) );
    }
}

namespace
{

std::vector<MR::Vector3f> pointsPutOnArch( const IArchForm& arch, const std::vector<MR::Vector3f>& points )
{
    std::vector<MR::Vector3f> movedPoints;
    movedPoints.reserve( points.size() );
    for ( const auto& point : points )
        movedPoints.push_back( ArchUtils::putPointOnArch( arch, point ) );
    return movedPoints;
}

MR::Vector3f centroidOf( const std::vector<MR::Vector3f>& points )
{
    MR::Vector3f centroid;
    for ( const auto& point : points )
        centroid += point / float( points.size() );
    return centroid;
}

float maxDistance( const std::vector<MR::Vector3f>& from, const std::vector<MR::Vector3f>& to )
{
    float maxDist = 0.f;
    for ( size_t i = 0; i < from.size(); ++i )
        maxDist = std::max( maxDist, ( from[i] - to[i] ).length() );
    return maxDist;
}

// the whole arch, the six veneer teeth 13..23 and the crowded front, with the index of FDI 11 in each
struct ToolArchFixture
{
    std::vector<MR::Vector3f> centers;
    size_t rightCentralIdx;
};

std::vector<ToolArchFixture> toolArchFixtures()
{
    const auto& all = archTestUpperCenters();
    return { { all, 6 }, { { all.begin() + 4, all.begin() + 10 }, 2 }, { archTestCrowdedUpperCenters(), 4 } };
}

std::shared_ptr<IArchForm> polynomial4Arch(
    const std::vector<MR::Vector3f>& centers, const size_t rightCentralIdx, const bool symmetric,
    const HuberFitParams& fitParams = {} )
{
    auto params = buildDualArchInputForTest( centers, rightCentralIdx );
    params.polynomialFit = fitParams;
    return createPolynomial4Arch( params, symmetric );
}

// the greatest distance of a point to its closest point on the arch
float maxResidual( const IArchForm& arch, const std::vector<MR::Vector3f>& points )
{
    float farthest = 0.f;
    for ( const auto& point : points )
        farthest = std::max( farthest, ( arch( arch.getClosestPoint( point ) ) - point ).length() );
    return farthest;
}

float rmsResidual( const IArchForm& arch, const std::vector<MR::Vector3f>& points )
{
    float sumSq = 0.f;
    for ( const auto& point : points )
        sumSq += ( arch( arch.getClosestPoint( point ) ) - point ).lengthSq();
    return std::sqrt( sumSq / float( points.size() ) );
}

} // namespace

TEST( SmileInspectorTests_ArchFormPolynomial4, TheTangentIsTheDirectionOfTheCurveAndTheNormalPointsOut )
{
    const auto& centers = archTestUpperCenters();
    const MR::Vector3f centroid = centroidOf( centers );
    for ( const bool symmetric : { true, false } )
    {
        const auto arch = polynomial4Arch( centers, 6, symmetric );
        ASSERT_TRUE( arch ) << ( symmetric ? "symmetric" : "asymmetric" );
        constexpr float h = 1e-3f;
        for ( float t = -1.2f; t <= 1.2f; t += 0.1f )
        {
            const MR::Vector3f finiteDifference = ( ( *arch )( t + h ) - ( *arch )( t - h ) ).normalized();
            const MR::Vector3f tangent = arch->tangentNorm( t );
            const MR::Vector3f outer = arch->outerOrthoNorm( t );
            EXPECT_GT( MR::dot( finiteDifference, tangent ), 0.9999f ) << "t = " << t;
            EXPECT_NEAR( MR::dot( tangent, outer ), 0.f, 1e-4f ) << "t = " << t;
            EXPECT_NEAR( MR::dot( outer, arch->getBasePlane().n ), 0.f, 1e-4f ) << "t = " << t;
            if ( std::abs( t ) <= 1.f )
                EXPECT_GT( MR::dot( outer, ( *arch )(t)-centroid ), 0.f ) << "t = " << t;
        }
    }
}

// Rotate turns a tooth to cross( plane normal, tangent ): the frame must agree with the Bezier3's, sign included
TEST( SmileInspectorTests_ArchFormPolynomial4, ThePlaneNormalAndTheOuterNormalAgreeWithTheBezier3 )
{
    const auto& centers = archTestUpperCenters();
    const auto params = buildDualArchInputForTest( centers );
    const auto bezier = createBezier3Arch( params );
    ASSERT_TRUE( bezier );
    for ( const bool symmetric : { true, false } )
    {
        const auto arch = createPolynomial4Arch( params, symmetric );
        ASSERT_TRUE( arch );
        EXPECT_GT( MR::dot( arch->getBasePlane().n, bezier->getBasePlane().n ), 0.99f );
        EXPECT_GT( MR::dot( arch->getBasis().z, bezier->getBasis().z ), 0.99f );
        for ( const auto& center : centers )
        {
            const float t = arch->getClosestPoint( center );
            const float bezierT = bezier->getClosestPoint( center );
            EXPECT_GT( MR::dot( arch->tangentNorm( t ), bezier->tangentNorm( bezierT ) ), 0.9f ) << "t = " << t;
            EXPECT_GT( MR::dot( arch->outerOrthoNorm( t ), bezier->outerOrthoNorm( bezierT ) ), 0.9f ) << "t = " << t;
        }
    }
}

TEST( SmileInspectorTests_ArchFormPolynomial4, TheClosestPointOfAPointBesideTheArchIsBesideIt )
{
    const auto& centers = archTestUpperCenters();
    for ( const bool symmetric : { true, false } )
    {
        const auto arch = polynomial4Arch( centers, 6, symmetric );
        ASSERT_TRUE( arch );
        for ( float t = -0.9f; t <= 0.9f; t += 0.1f )
            for ( const float offset : { -3.f, -1.f, 1.f, 3.f } )
            {
                const MR::Vector3f beside = ( *arch )( t ) + arch->outerOrthoNorm( t ) * offset;
                EXPECT_NEAR( arch->getClosestPoint( beside ), t, 2e-3f ) << "t = " << t << ", offset " << offset;
            }
        // past the ends the arch goes on straight, and the search follows it there
        for ( const float t : { -1.1f, 1.1f } )
        {
            const MR::Vector3f beside = ( *arch )( t ) + arch->outerOrthoNorm( t );
            EXPECT_NEAR( arch->getClosestPoint( beside ), t, 2e-3f ) << "t = " << t;
        }
    }
}

TEST( SmileInspectorTests_ArchFormPolynomial4, TheClosestPointIsNoFartherThanAnyPointOfADenseSampling )
{
    const auto& centers = archTestUpperCenters();
    const auto arch = polynomial4Arch( centers, 6, false );
    ASSERT_TRUE( arch );
    for ( const auto& center : centers )
    {
        const float closestDistance = ( ( *arch )( arch->getClosestPoint( center ) ) - center ).length();
        float sampledDistance = FLT_MAX;
        for ( float t = -1.15f; t <= 1.15f; t += 1e-3f )
            sampledDistance = std::min( sampledDistance, ( ( *arch )(t)-center ).length() );
        EXPECT_LE( closestDistance, sampledDistance + 1e-3f );
    }
}

// The sides reach different teeth, so t is not mirrored, but the mirror image of any point of the arch is on the arch
TEST( SmileInspectorTests_ArchFormPolynomial4, TheSymmetricArchMirrorsAboutTheMidline )
{
    const auto& centers = archTestUpperCenters();
    const auto arch = polynomial4Arch( centers, 6, true );
    ASSERT_TRUE( arch );
    const MR::Vector3f lateral = arch->getBasis().x;
    const MR::Vector3f apex = ( *arch )( 0.f );
    for ( float t = -0.6f; t <= 0.6f; t += 0.1f )
    {
        const MR::Vector3f point = ( *arch )( t );
        const MR::Vector3f mirrored = point - 2.f * MR::dot( point - apex, lateral ) * lateral;
        EXPECT_NEAR( ( ( *arch )( arch->getClosestPoint( mirrored ) ) - mirrored ).length(), 0.f, 5e-3f )
            << "t = " << t;
    }
}

// The lopsided jaw that showed the fault: a polynomial over a common span ran 35 mm past the molars on its narrow side
TEST( SmileInspectorTests_ArchFormPolynomial4, TheArchEndsAtTheOutermostToothOfEachSide )
{
    const auto& centers = archTestLopsidedLowerCenters();
    for ( const bool symmetric : { true, false } )
    {
        const auto arch = polynomial4Arch( centers, 6, symmetric );
        ASSERT_TRUE( arch ) << ( symmetric ? "symmetric" : "asymmetric" );
        const MR::Vector3f lateral = arch->getBasis().x;
        const MR::Vector3f distal = arch->getBasis().y;
        const MR::Vector3f apex = ( *arch )( 0.f );
        float farthestDistal = -FLT_MAX;
        float minLateral = FLT_MAX;
        float maxLateral = -FLT_MAX;
        for ( const auto& center : centers )
        {
            farthestDistal = std::max( farthestDistal, MR::dot( center - apex, distal ) );
            minLateral = std::min( minLateral, MR::dot( center - apex, lateral ) );
            maxLateral = std::max( maxLateral, MR::dot( center - apex, lateral ) );
        }
        for ( const float end : { -1.f, 1.f } )
        {
            const MR::Vector3f endPoint = ( *arch )( end );
            const float endLateral = MR::dot( endPoint - apex, lateral );
            EXPECT_NEAR( endLateral, end < 0.f ? minLateral : maxLateral, 1e-2f )
                << ( symmetric ? "symmetric" : "asymmetric" ) << ", end " << end;
            EXPECT_LE( MR::dot( endPoint - apex, distal ), farthestDistal + 3.f )
                << ( symmetric ? "symmetric" : "asymmetric" ) << ", end " << end;
        }

        // 36 and 37 share a lateral coordinate: the drawn arch and its last handle go on along the ray to 37
        const auto polyline = arch->buildPolyline( 0.01f );
        const MR::Vector3f drawnEnd = polyline->points[MR::VertId( 0 )];
        EXPECT_LE( ( drawnEnd - centers.front() ).length(), symmetric ? 6.f : 3.f )
            << ( symmetric ? "symmetric" : "asymmetric" );
        const auto handles = arch->getControlsPoints( 1 );
        ASSERT_EQ( handles.size(), 5u );
        EXPECT_LE( ( ( *arch )( handles.front() ) - centers.front() ).length(), symmetric ? 6.f : 3.f )
            << ( symmetric ? "symmetric" : "asymmetric" );
        EXPECT_LE( handles.front(), -1.f );
        EXPECT_GE( handles.back(), 1.f );

        const ArchUtils::ArchFitter fitter = [&]( const std::vector<MR::Vector3f>& points )
        {
            return createPolynomial4Arch( buildDualArchInputForTest( points, 6 ), symmetric );
        };
        const std::vector<bool> allMovable( centers.size(), true );
        const auto toolArch = ArchUtils::fitArchHoldingPoints( centers, allMovable, fitter );
        ASSERT_TRUE( toolArch );
        const auto teethOnArch = pointsPutOnArch( *toolArch, centers );
        EXPECT_LE( maxDistance( centers, teethOnArch ), symmetric ? 6.f : 4.f )
            << ( symmetric ? "symmetric" : "asymmetric" );
        const auto nextArch = ArchUtils::fitArchHoldingPoints( teethOnArch, allMovable, fitter );
        ASSERT_TRUE( nextArch );
        EXPECT_LE( maxDistance( teethOnArch, pointsPutOnArch( *nextArch, teethOnArch ) ), 0.02f )
            << ( symmetric ? "symmetric" : "asymmetric" );
    }
}

// Points taken off a polynomial arch make the same arch again: what the arch tools rely on to come to rest
TEST( SmileInspectorTests_ArchFormPolynomial4, ThePointsOfAnArchGiveTheArchBack )
{
    const auto& centers = archTestUpperCenters();
    for ( const bool symmetric : { true, false } )
    {
        const auto params = buildDualArchInputForTest( centers );
        const auto arch = createPolynomial4Arch( params, symmetric );
        ASSERT_TRUE( arch );
        std::vector<MR::Vector3f> pointsOnArch;
        for ( const auto& center : centers )
            pointsOnArch.push_back( ( *arch )( arch->getClosestPoint( center ) ) );

        // the jaw's facial direction is fixed in production, so the refit gets the frame of the first fit
        const auto refit = createPolynomial4Arch(
            buildDualArchInputForTest( pointsOnArch, 6, ArchPointOrdering::ByPolarAngle, params.facialDir ),
            symmetric );
        ASSERT_TRUE( refit );
        EXPECT_LE( maxResidual( *refit, pointsOnArch ), 1e-2f ) << ( symmetric ? "symmetric" : "asymmetric" );
    }
}

// A row taken off an arch that is not mirror-symmetric comes back only from the asymmetric fit
TEST( SmileInspectorTests_ArchFormPolynomial4, ARowOffALopsidedArchIsGivenBackByTheAsymmetricFitOnly )
{
    const auto& centers = archTestUpperCenters();
    const auto lopsided = polynomial4Arch( centers, 6, false );
    ASSERT_TRUE( lopsided );
    lopsided->modifyArchShape( 0.6f, lopsided->getBasis().y * 5.f );
    lopsided->modifyArchShape( -0.6f, lopsided->getBasis().y * -5.f );
    std::vector<MR::Vector3f> row;
    for ( const auto& center : centers )
        row.push_back( ( *lopsided )( lopsided->getClosestPoint( center ) ) );

    const auto asymmetric = polynomial4Arch( row, 6, false, { .robustIterations = 0 } );
    const auto symmetric = polynomial4Arch( row, 6, true, { .robustIterations = 0 } );
    ASSERT_TRUE( asymmetric && symmetric );
    // the row's own frame is tilted against the arch's, so the asymmetric fit gives it back closely, not exactly
    EXPECT_LE( maxResidual( *asymmetric, row ), 0.25f );
    EXPECT_GE( maxResidual( *symmetric, row ), 0.4f );
    EXPECT_LT( maxResidual( *asymmetric, row ), 0.5f * maxResidual( *symmetric, row ) );
}

// A tooth standing well off the row pulls a plain fit after it; the reweighting lets the fit follow the row instead
TEST( SmileInspectorTests_ArchFormPolynomial4, TheRobustFitLeavesADisplacedToothOut )
{
    auto centers = archTestUpperCenters();
    const MR::Vector3f centroid = centroidOf( centers );
    const size_t displacedIdx = 5;
    centers[displacedIdx] += ( centroid - centers[displacedIdx] ).normalized() * 5.f;
    std::vector<MR::Vector3f> rowWithoutTheTooth;
    for ( size_t i = 0; i < centers.size(); ++i )
        if ( i != displacedIdx )
            rowWithoutTheTooth.push_back( centers[i] );

    const auto plain = polynomial4Arch( centers, 6, false, { .robustIterations = 0 } );
    const auto robust = polynomial4Arch( centers, 6, false, { .robustIterations = 3, .huberDelta = 1.f } );
    ASSERT_TRUE( plain && robust );
    EXPECT_LT( rmsResidual( *robust, rowWithoutTheTooth ), 0.9f * rmsResidual( *plain, rowWithoutTheTooth ) );
    const float plainResidualAtTheTooth =
        ( ( *plain )( plain->getClosestPoint( centers[displacedIdx] ) ) - centers[displacedIdx] ).length();
    const float robustResidualAtTheTooth =
        ( ( *robust )( robust->getClosestPoint( centers[displacedIdx] ) ) - centers[displacedIdx] ).length();
    EXPECT_GT( robustResidualAtTheTooth, plainResidualAtTheTooth + 0.5f );
}

// An inner handle bends the curve between ends that stay put; an end handle leaves the apex and the other end alone
// Every reweighting pass can only bring the fit closer to the row the displaced tooth stands off
TEST( SmileInspectorTests_ArchFormPolynomial4, TheReweightingPassesOnlyBringTheFitCloserToTheRow )
{
    auto centers = archTestUpperCenters();
    const size_t displacedIdx = 5;
    centers[displacedIdx] += ( centroidOf( centers ) - centers[displacedIdx] ).normalized() * 5.f;
    std::vector<MR::Vector3f> rowWithoutTheTooth;
    for ( size_t i = 0; i < centers.size(); ++i )
        if ( i != displacedIdx )
            rowWithoutTheTooth.push_back( centers[i] );

    float previousRms = FLT_MAX;
    for ( const int passes : { 0, 1, 2, 3, 6 } )
    {
        const auto arch = polynomial4Arch( centers, 6, false, { .robustIterations = passes, .huberDelta = 1.f } );
        ASSERT_TRUE( arch ) << passes << " passes";
        const float rms = rmsResidual( *arch, rowWithoutTheTooth );
        EXPECT_LE( rms, previousRms + 1e-4f ) << passes << " passes";
        previousRms = rms;
    }
}

TEST( SmileInspectorTests_ArchFormPolynomial4, AZeroHuberDeltaSwitchesTheReweightingOff )
{
    auto centers = archTestUpperCenters();
    centers[5] += ( centroidOf( centers ) - centers[5] ).normalized() * 5.f;
    for ( const bool symmetric : { true, false } )
    {
        const auto plain = polynomial4Arch( centers, 6, symmetric, { .robustIterations = 0 } );
        const auto noDelta = polynomial4Arch( centers, 6, symmetric, { .robustIterations = 3, .huberDelta = 0.f } );
        ASSERT_TRUE( plain && noDelta );
        EXPECT_TRUE( *noDelta == *plain ) << ( symmetric ? "symmetric" : "asymmetric" );
    }
}

TEST( SmileInspectorTests_ArchFormPolynomial4, AHandleLiftsTheCurveWhereItIsDraggedAndNowhereElse )
{
    const auto& centers = archTestUpperCenters();
    for ( const bool symmetric : { true, false } )
    {
        const auto arch = polynomial4Arch( centers, 6, symmetric );
        ASSERT_TRUE( arch );
        const MR::Vector3f distal = arch->getBasis().y;
        const auto liftAt = [&]( const float t, const MR::Vector3f& before )
        {
            return MR::dot( ( *arch )(t)-before, distal );
        };

        // the sides reach 34 and 24 mm: the symmetric curve, holding a point with its mirror, holds the far end only
        const MR::Vector3f lateral = arch->getBasis().x;
        const MR::Vector3f apex = ( *arch )( 0.f );
        const float farEnd = std::abs( MR::dot( ( *arch )( -1.f ) - apex, lateral ) ) >=
                std::abs( MR::dot( ( *arch )( 1.f ) - apex, lateral ) )
            ? -1.f
            : 1.f;
        const float inner = 0.3f;
        const MR::Vector3f innerBefore = ( *arch )( inner );
        const MR::Vector3f farEndBefore = ( *arch )( farEnd );
        const MR::Vector3f nearEndBefore = ( *arch )( -farEnd );
        arch->modifyArchShape( inner, distal * 1.5f );
        EXPECT_NEAR( liftAt( inner, innerBefore ), 1.5f, 1e-3f ) << ( symmetric ? "symmetric" : "asymmetric" );
        EXPECT_NEAR( liftAt( farEnd, farEndBefore ), 0.f, 1e-3f ) << ( symmetric ? "symmetric" : "asymmetric" );
        if ( !symmetric )
            EXPECT_NEAR( liftAt( -farEnd, nearEndBefore ), 0.f, 1e-3f );

        const MR::Vector3f apexBefore = ( *arch )( 0.f );
        const MR::Vector3f rightEndHeld = ( *arch )( 1.f );
        const MR::Vector3f leftEndHeld = ( *arch )( -1.f );
        const MR::Vector3f mirroredRightEnd = rightEndHeld - 2.f * MR::dot( rightEndHeld - apex, lateral ) * lateral;
        const float mirrorT = arch->getClosestPoint( mirroredRightEnd );
        const MR::Vector3f mirrorBefore = ( *arch )( mirrorT );
        arch->modifyArchShape( 1.f, distal * 2.f );
        EXPECT_NEAR( liftAt( 1.f, rightEndHeld ), 2.f, 1e-3f ) << ( symmetric ? "symmetric" : "asymmetric" );
        EXPECT_NEAR( liftAt( 0.f, apexBefore ), 0.f, 1e-3f ) << ( symmetric ? "symmetric" : "asymmetric" );
        // the symmetric curve cannot hold one end while the other rises: the mirror image of the end rises with it
        if ( symmetric )
            EXPECT_NEAR( liftAt( mirrorT, mirrorBefore ), 2.f, 1e-3f );
        else
            EXPECT_NEAR( liftAt( -1.f, leftEndHeld ), 0.f, 1e-3f );
    }
}

TEST( SmileInspectorTests_ArchFormPolynomial4, TheApexDraggedSidewaysTakesTheArchAlong )
{
    const auto& centers = archTestUpperCenters();
    for ( const bool symmetric : { true, false } )
    {
        const auto arch = polynomial4Arch( centers, 6, symmetric );
        ASSERT_TRUE( arch );
        const MR::Vector3f lateral = arch->getBasis().x;
        std::vector<MR::Vector3f> before;
        for ( const float t : { -1.f, -0.5f, 0.f, 0.5f, 1.f } )
            before.push_back( ( *arch )( t ) );
        arch->modifyArchKeypoint( IArchForm::KeyPoint::Center, lateral * 2.f );
        size_t i = 0;
        for ( const float t : { -1.f, -0.5f, 0.f, 0.5f, 1.f } )
            EXPECT_NEAR( ( ( *arch )(t)-before[i++] - lateral * 2.f ).length(), 0.f, 1e-3f )
                << ( symmetric ? "symmetric" : "asymmetric" ) << ", t = " << t;
    }
}

TEST( SmileInspectorTests_ArchFormPolynomial4, ACloneIsEqualAndAMovedArchMovesItsPoints )
{
    const auto& centers = archTestUpperCenters();
    for ( const bool symmetric : { true, false } )
    {
        const auto arch = polynomial4Arch( centers, 6, symmetric );
        ASSERT_TRUE( arch );
        const auto clone = arch->clone();
        EXPECT_TRUE( *clone == *arch ) << ( symmetric ? "symmetric" : "asymmetric" );

        const MR::Vector3f shift{ 1.f, -2.f, 3.f };
        clone->applyTransform( MR::AffineXf3f::translation( shift ) );
        EXPECT_FALSE( *clone == *arch );
        for ( float t = -1.1f; t <= 1.1f; t += 0.1f )
            EXPECT_NEAR( ( ( *clone )( t ) - ( *arch )(t)-shift ).length(), 0.f, 1e-4f ) << "t = " << t;
    }
}

TEST( SmileInspectorTests_ArchFormPolynomial4, BeyondTheEndsTheArchGoesOnAlongItsEndTangent )
{
    const auto& centers = archTestUpperCenters();
    const auto arch = polynomial4Arch( centers, 6, false );
    ASSERT_TRUE( arch );
    for ( const float end : { -1.f, 1.f } )
    {
        const MR::Vector3f beyond = ( *arch )( end * 1.2f ) - ( *arch )( end );
        EXPECT_NEAR( MR::cross( beyond.normalized(), arch->tangentNorm( end ) ).length(), 0.f, 1e-4f ) << "end " << end;
        EXPECT_GT( MR::dot( beyond, arch->tangentNorm( end ) ) * end, 0.f ) << "end " << end;
    }
}

// The polynomial tool arches are least squares fits with nothing pinned, so the teeth put on one give it back exactly
// Shape turns a tooth and puts its buccal point on the arch: a second press on the same arch is a no-op
TEST( SmileInspectorTests_ArchFormPolynomial4, ShapeOnAFixedArchMovesAToothOnlyOnce )
{
    const auto arch = polynomial4Arch( archTestUpperCenters(), 6, true );
    ASSERT_TRUE( arch );
    const MR::Vector3f occlusal = arch->getBasePlane().n.normalized();
    for ( const float t : { -0.8f, -0.3f, 0.2f, 0.7f } )
    {
        const MR::Vector3f outer = arch->outerOrthoNorm( t );
        const MR::Vector3f buccalPoint = ( *arch )( t ) + outer * 1.5f + arch->tangentNorm( t ) * 0.7f;
        const MR::Vector3f origin = buccalPoint - outer * 4.f;
        const MR::Vector3f buccal = MR::Matrix3f::rotation( occlusal, 0.3f ) * outer;

        const MR::AffineXf3f firstPress = ArchUtils::moveToothToArch(
            arch, ArchUtils::MovementType::Complex, {}, occlusal, buccal, buccalPoint, &origin );
        const MR::Vector3f placedPoint = firstPress( buccalPoint );
        EXPECT_NEAR( ( ArchUtils::putPointOnArch( *arch, placedPoint ) - placedPoint ).length(), 0.f, 1e-3f )
            << "t = " << t;

        const MR::Vector3f placedOrigin = firstPress( origin );
        const MR::AffineXf3f secondPress = ArchUtils::moveToothToArch(
            arch, ArchUtils::MovementType::Complex, firstPress, occlusal, firstPress.A * buccal, placedPoint,
            &placedOrigin );
        for ( const MR::Vector3f& toothPoint : { buccalPoint, origin } )
            EXPECT_NEAR( ( secondPress( toothPoint ) - firstPress( toothPoint ) ).length(), 0.f, 1e-3f ) << "t = " << t;
    }
}

TEST( SmileInspectorTests_ArchFormPolynomial4, TheToolArchHoldsTheTeethOnEveryFixture )
{
    for ( const bool symmetric : { true, false } )
        for ( const auto& fixture : toolArchFixtures() )
        {
            const ArchUtils::ArchFitter fitter = [&]( const std::vector<MR::Vector3f>& points )
            {
                return createPolynomial4Arch( buildDualArchInputForTest( points, fixture.rightCentralIdx ), symmetric );
            };
            const std::vector<bool> allMovable( fixture.centers.size(), true );
            const auto arch = ArchUtils::fitArchHoldingPoints( fixture.centers, allMovable, fitter );
            ASSERT_TRUE( arch ) << fixture.centers.size() << " teeth";
            const auto teethOnArch = pointsPutOnArch( *arch, fixture.centers );

            const auto nextArch = ArchUtils::fitArchHoldingPoints( teethOnArch, allMovable, fitter );
            ASSERT_TRUE( nextArch ) << fixture.centers.size() << " teeth";
            EXPECT_LE( maxDistance( teethOnArch, pointsPutOnArch( *nextArch, teethOnArch ) ), 0.02f )
                << fixture.centers.size() << " teeth, " << ( symmetric ? "symmetric" : "asymmetric" );
        }
}

#endif
