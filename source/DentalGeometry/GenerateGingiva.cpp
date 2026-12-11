#include "GenerateGingiva.h"

#include "CrowdingDetection.h"
#include "GingivaBase.h"

#include "Geometry/ArchFormApproximation.h"
#include "Geometry/ContourUtils.h"

#include "MRMesh/MR2to3.h"
#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRBezier.h"
#include "MRMesh/MRContour.h"
#include "MRMesh/MRExpected.h"
#include "MRMesh/MRFillContours2D.h"
#include "MRMesh/MRLine.h"
#include "MRMesh/MRMeshFillHole.h"
#include "MRMesh/MRMeshRelax.h"
#include "MRMesh/MROffsetContours.h"
#include "MRMesh/MRParallelFor.h"
#include "MRMesh/MRPointsSave.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRPolyline2Intersect.h"
#include "MRMesh/MRPolylineProject.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRegularGridMesh.h"
#include "MRMesh/MRRingIterator.h"
#include "MRMesh/MRVector2.h"

#include <fmt/ranges.h>
#include <magic_enum/magic_enum.hpp>

#include <array>
#include <cmath>

static void uniformizeMarginGridsDensity(
    MR::Contours3f& marginGrids, const MR::Contours3f& marginContours, const std::vector<size_t>& sourceIndices,
    int numIterations )
{
    if ( marginGrids.size() != sourceIndices.size() || numIterations <= 0 )
        return;

    constexpr float maxProjDistSq = 1e6f; // squared mm, avoid projecting onto distant contour parts
    std::vector<MR::Polyline3> srcPolylines( marginGrids.size() );
    for ( size_t i = 0; i < marginGrids.size(); ++i )
    {
        const size_t srcIdx = sourceIndices[i];
        if ( srcIdx < marginContours.size() && marginContours[srcIdx].size() >= 2 )
            srcPolylines[i] = MR::Polyline3( marginContours[srcIdx] );
        // makePolylineFromContour() ??
    }
    for ( int iter = 0; iter < numIterations; ++iter )
    {
        for ( size_t g = 0; g < marginGrids.size(); ++g )
        {
            auto& grid = marginGrids[g];
            if ( grid.size() < 3 || srcPolylines[g].points.size() < 2 )
                continue;
            MR::Polyline3& srcPolyline = srcPolylines[g];
            const int n = int( grid.size() );
            MR::Contour3f smoothed( n );
            for ( int i = 0; i < n; ++i )
            {
                const int prev = ( i + n - 1 ) % n;
                const int next = ( i + 1 ) % n;
                smoothed[i] = 0.5f * ( grid[prev] + grid[next] );
            }
            for ( int i = 0; i < n; ++i )
            {
                const auto proj = MR::findProjectionOnPolyline( smoothed[i], srcPolyline, maxProjDistSq );
                if ( proj.valid() )
                    grid[i] = proj.point;
            }
        }
    }
}

namespace DentalUtils
{

// reverse contour if it is ordered in a wrong way
static void orientContourToOccl( MR::Contour3f& cont, const MR::Vector3f& occlDir )
{
    if ( dot( calcOrientedArea( cont ), occlDir ) > 0 )
        std::reverse( cont.begin(), cont.end() );
}

// Builds the compact RingLayout description consumed by FakeGingivaAdditionalProcessing
// helpers. Kept as a free function to avoid cluttering the GingivaGenerator class surface.
static GingivaBase::RingLayout makeRingLayout(
    size_t toothCount, const GingivaGeneratorParams& params, size_t numCurves )
{
    return { (int)toothCount, params.marginGridResolution, params.teethGapGridXResolution, (int)numCurves };
}

class GingivaGenerator
{
public:
    GingivaGenerator(
        const MR::Contours3f& marginGrids, const GingivaGeneratorParams& params,
        const std::shared_ptr<IArchForm>& archForm )
      : marginGrids_{ marginGrids }, params_{ params }, archForm_{ archForm },
        fromOccPlaneXf_( GingivaBase::makeFromOccPlaneXf( params_.occlusalDirection, params_.occlusalPlanePoint ) ),
        toOccPlaneXf_( fromOccPlaneXf_.inverse() )
    {
        params_.occlusalDirection = params_.occlusalDirection.normalized();

        params_.marginGridResolution.x = std::max( params_.marginGridResolution.x, 2 );
        params_.marginGridResolution.y = std::max( params_.marginGridResolution.y, 2 );
        params_.teethGapGridXResolution = std::max( params_.teethGapGridXResolution, 2 );
        params_.gingivaGridZResolution = std::max( params_.gingivaGridZResolution, 2 );
    }

    // triangulate margins' areas
    void triangulateCaps();

    // triangulate interproximal areas
    void connectCaps();

    // create walls between margins/IPA and the base plane
    // false when the base could not be built
    bool buildWalls();

    // apply optional relax and filling the bottom
    void postProcessMesh();

    MR::Mesh&& takeMesh() { return std::move( gingiva_ ); }
private:
    MR::Contours3f marginGrids_;
    GingivaGeneratorParams params_;
    std::shared_ptr<IArchForm> archForm_;

    MR::AffineXf3f fromOccPlaneXf_;
    MR::AffineXf3f toOccPlaneXf_;

    MR::Mesh gingiva_;

    struct ToothData
    {
        MR::Vector3f center;
        MR::Vector3f buccalDir;
    };
    std::vector<ToothData> teethData_;
    // Per-tooth crowding results, in margin-grid order. Empty until prepareTeethData_ runs.
    std::vector<bool> skipBuccalTooth_;
    std::vector<bool> skipLingualTooth_;
    void prepareTeethData_();
    void detectCrowdedToothSides_();
    void triangulateMargins_();

    std::vector<MR::CubicBezierCurve3f> guideLines_;
    // Ring indices taken out of the wall shaping by the crowding pass. Built once in
    // setupControlPoints_ because buildBase_ needs it before the radial normals are derived.
    std::vector<bool> skipCurve_;
    bool crowdingSkipEnabled_() const;
    bool setupControlPoints_();
    void triangulateWalls_();
    bool buildBase_();
};

void GingivaGenerator::triangulateCaps()
{
    prepareTeethData_();
    triangulateMargins_();

    if ( params_.optOutCrownsAreaFaces )
        *params_.optOutCrownsAreaFaces = gingiva_.topology.getValidFaces();
}

void GingivaGenerator::connectCaps()
{
    const size_t oldFaceSize = gingiva_.topology.faceSize();

    MR::Contour3f cacheNewVerts( params_.marginGridResolution.y );
    for ( int i = 0; i + 1 < marginGrids_.size(); ++i )
    {
        MR::VertId lbv = MR::VertId( i * params_.marginGridResolution.x * params_.marginGridResolution.y );
        MR::VertId lbvn = MR::VertId( lbv + params_.marginGridResolution.x );
        auto lbe = gingiva_.topology.findEdge( lbv, lbvn );
        assert( lbe );

        MR::VertId rbv = MR::VertId(
            ( i + 1 ) * params_.marginGridResolution.x * params_.marginGridResolution.y +
            params_.marginGridResolution.x - 1 );
        MR::VertId rbvn = MR::VertId( rbv - 1 );
        auto rbe = gingiva_.topology.findEdge( rbv, rbvn );
        assert( rbe );

        auto currentRbe = rbe;
        auto currentLbe = lbe;
        for ( int j = 1; j + 1 < params_.teethGapGridXResolution; ++j )
        {
            currentRbe = rbe;
            currentLbe = lbe;
            float ratio = 1.0f / ( params_.teethGapGridXResolution - j );
            for ( int p = 0; p < params_.marginGridResolution.y; ++p )
            {
                const auto& lp = gingiva_.orgPnt( currentLbe );
                const auto& rp = gingiva_.orgPnt( currentRbe );
                currentLbe = gingiva_.topology.prev( currentLbe.sym() );
                currentRbe = gingiva_.topology.next( currentRbe ).sym();
                cacheNewVerts[p] = lerp( lp, rp, ratio );
            }
            currentLbe = lbe;
            lbe = gingiva_.addSeparateContours( { cacheNewVerts } );
            currentRbe = lbe;
            makeBridgeEdge( gingiva_.topology, currentLbe, currentRbe );
            for ( int p = 0; p + 1 < params_.marginGridResolution.y; ++p )
            {
                auto nextL = gingiva_.topology.prev( currentLbe.sym() );
                auto nextR = gingiva_.topology.prev( currentRbe.sym() );
                auto e = makeBridgeEdge( gingiva_.topology, nextL, currentRbe.sym() );
                gingiva_.topology.setLeft( e, gingiva_.topology.addFaceId() );
                splitQuad( gingiva_.topology, e );
                currentLbe = nextL;
                currentRbe = nextR;
            }
        }
        currentLbe = lbe;
        currentRbe = gingiva_.topology.next( rbe );
        makeBridgeEdge( gingiva_.topology, currentLbe, rbe );
        for ( int p = 0; p + 1 < params_.marginGridResolution.y; ++p )
        {
            auto nextL = gingiva_.topology.prev( currentLbe.sym() );
            auto nextR = gingiva_.topology.next( currentRbe.sym() );
            auto e = makeBridgeEdge( gingiva_.topology, nextL, currentRbe.sym() );
            gingiva_.topology.setLeft( e, gingiva_.topology.addFaceId() );
            splitQuad( gingiva_.topology, e );
            currentLbe = nextL;
            currentRbe = nextR;
        }
    }

    if ( params_.optOutInterproximalAreaFaces )
    {
        *params_.optOutInterproximalAreaFaces = MR::FaceBitSet( gingiva_.topology.faceSize(), true );
        params_.optOutInterproximalAreaFaces->reset( MR::FaceId{ (int)0 }, oldFaceSize );
    }
}

bool GingivaGenerator::buildWalls()
{
    const size_t oldFaceSize = gingiva_.topology.faceSize();

    if ( !setupControlPoints_() )
        return false;
    triangulateWalls_();

    if ( params_.optOutWallsFaces )
    {
        *params_.optOutWallsFaces = MR::FaceBitSet( gingiva_.topology.faceSize(), true );
        params_.optOutWallsFaces->reset( MR::FaceId{ (int)0 }, oldFaceSize );
    }
    return true;
}

void GingivaGenerator::postProcessMesh()
{
    if ( params_.optOutBottomEdges )
    {
        auto bdEdges = gingiva_.topology.findLeftBdEdges();
        params_.optOutBottomEdges->resize( bdEdges.size() / 2 );
        params_.optOutBottomEdges->reset();
        for ( auto e : bdEdges )
            params_.optOutBottomEdges->set( e.undirected() );
    }

    if ( params_.closeBottom )
    {
        auto holeRepEdges = gingiva_.topology.findHoleRepresentiveEdges();
        assert( !holeRepEdges.empty() );
        MR::EdgeId e = holeRepEdges[0];
        fillHole(
            gingiva_, e, { .metric = getPlaneFillMetric( gingiva_, e ), .outNewFaces = params_.optOutBottomFaces } );
    }
}

void GingivaGenerator::prepareTeethData_()
{
    std::vector<MR::Vector3f> centers( marginGrids_.size() );
    for ( size_t i = 0; i < marginGrids_.size(); ++i )
    {
        for ( const MR::Vector3f& p : marginGrids_[i] )
            centers[i] += p;
        centers[i] /= float( marginGrids_[i].size() );
    }
    const std::vector<GingivaBase::ToothAnchor> anchors =
        GingivaBase::makeToothAnchors( centers, toOccPlaneXf_, fromOccPlaneXf_ );
    teethData_.resize( anchors.size() );
    for ( size_t i = 0; i < anchors.size(); ++i )
    {
        teethData_[i].center = anchors[i].center;
        teethData_[i].buccalDir = anchors[i].buccalDir;
    }

    detectCrowdedToothSides_();
}

bool GingivaGenerator::crowdingSkipEnabled_() const
{
    return params_.crowdingGingiva.skipWallSlices;
}

void GingivaGenerator::detectCrowdedToothSides_()
{
    skipBuccalTooth_.assign( teethData_.size(), false );
    skipLingualTooth_.assign( teethData_.size(), false );

    if ( !crowdingSkipEnabled_() )
        return;

    // Both the center and the buccal direction go into occlusal-plane coordinates first, so the
    // angle test measures arch position only and is not tilted by the margins' occlusal height.
    std::vector<SI::ToothCrowdingInput> crowdingInputs( teethData_.size() );
    for ( size_t i = 0; i < teethData_.size(); ++i )
    {
        crowdingInputs[i].label = (int)i;
        crowdingInputs[i].center = to3dim( to2dim( toOccPlaneXf_( teethData_[i].center ) ) );
        const MR::Vector2f buccalInPlane = to2dim( toOccPlaneXf_.A * teethData_[i].buccalDir );
        // normalized() on a zero vector yields NaNs, which would silently poison the angle test
        if ( buccalInPlane.lengthSq() > 1e-12f )
            crowdingInputs[i].outwardDir = to3dim( buccalInPlane.normalized() );
    }

    const auto results = SI::detectCrowdedToothSides( crowdingInputs, params_.crowdingDetection, "Gingiva][crowding" );

    for ( size_t i = 0; i < results.size(); ++i )
    {
        const SI::ToothCrowdingResult& result = results[i];
        skipBuccalTooth_[i] = result.skipBuccal;
        skipLingualTooth_[i] = result.skipLingual;
        if ( !result.skipBuccal && !result.skipLingual )
            continue;
        Logs::info(
            "[Gingiva][crowding] margin #{} theta={:.1f}deg dev={:.3f}mm -> skip {} slices", i,
            result.centerTriangleAngle * 180.f / MR::PI_F, result.deviationAlongOutwardDirMm,
            result.skipBuccal && result.skipLingual ? "both" : ( result.skipBuccal ? "buccal" : "lingual" ) );
    }
}

void GingivaGenerator::triangulateMargins_()
{
    auto vertSize = marginGrids_.size() * params_.marginGridResolution.x * params_.marginGridResolution.y;
    gingiva_.topology.vertReserve( 2 * vertSize );
    gingiva_.points.reserve( 2 * vertSize );

    for ( int i = 0; i < marginGrids_.size(); ++i ) // lets suggest it is always cw if look from occlusal direction
    {
        const auto& refs = marginGrids_[i];
        auto mesh = MR::makeRegularGridMesh(
            params_.marginGridResolution.x, params_.marginGridResolution.y,
            []( size_t, size_t ) -> bool { return true; },
            [&]( size_t x, size_t y ) -> MR::Vector3f
            {
                const auto& px0 = refs[params_.marginGridResolution.x - x - 1];
                const auto& px1 = refs[params_.marginGridResolution.x + params_.marginGridResolution.y + x - 2];
                const auto& py0 = refs[params_.marginGridResolution.x + y - 1];
                const auto& py1 = refs
                    [( 2 * params_.marginGridResolution.x + 2 * params_.marginGridResolution.y - y - 1 - 3 ) %
                     refs.size()];

                float rx = float( y ) / ( params_.marginGridResolution.y - 1 );
                float ry = float( x ) / ( params_.marginGridResolution.x - 1 );

                const auto px = lerp( px0, px1, rx );
                const auto py = lerp( py0, py1, ry );

                rx = MR::sqr( rx - 0.5f );
                ry = MR::sqr( ry - 0.5f );

                const float ratio = std::clamp( 2 * ( ry - rx ) + 0.5f, 0.0f, 1.0f );
                return lerp( px, py, ratio );
            } );
        gingiva_.addMesh( *mesh );
    }
}

bool GingivaGenerator::setupControlPoints_()
{
    auto numFrontVerts = marginGrids_.size() * params_.marginGridResolution.x +
        ( marginGrids_.size() - 1 ) * ( params_.teethGapGridXResolution - 2 );
    auto numSideVerts = params_.marginGridResolution.y;
    guideLines_.resize( 2 * numFrontVerts + 2 * numSideVerts - 4 ); // -4 - corner vertices that were counted twice

    auto startE = gingiva_.topology.findEdge(
        MR::VertId( params_.marginGridResolution.x - 1 ), MR::VertId( params_.marginGridResolution.x - 2 ) );
    assert( !gingiva_.topology.left( startE ) );
    auto hole = trackRightBoundaryLoop( gingiva_.topology, startE );
    assert( hole.size() == guideLines_.size() );

    for ( int i = 0; i < hole.size(); ++i )
    {
        guideLines_[i].p[0] = gingiva_.orgPnt( hole[i] );
    }

    const GingivaBase::RingLayout ringLayout = makeRingLayout( marginGrids_.size(), params_, guideLines_.size() );
    skipCurve_.assign( guideLines_.size(), false );
    if ( crowdingSkipEnabled_() )
    {
        skipCurve_ = FakeGingivaAdditionalProcessing::markCrowdedSlices(
            skipBuccalTooth_, skipLingualTooth_, params_.crowdingGingiva.neighbourSlicesToSkip, ringLayout );
    }

    // Must not continue on failure: p[3] would stay at the origin and the wall would be built
    // down to it, then relaxed and hole-filled into a mangled mesh instead of reporting an error.
    if ( !buildBase_() ) // setup base control points
        return false;

    const GingivaBase::ProfileRatios marginProfile = makeMarginProfile( params_ );
    std::vector<FakeGingivaAdditionalProcessing::CurveBaseline> baselines( hole.size() );
    for ( int i = 0; i < hole.size(); ++i )
    {
        int prevI = int( ( i - 1 + hole.size() ) % hole.size() );
        int nextI = ( i + 1 ) % hole.size();
        const MR::Vector3f normal = GingivaBase::turnInOcclusalPlane(
            guideLines_[nextI].p[3] - guideLines_[prevI].p[3], toOccPlaneXf_, fromOccPlaneXf_ );

        const GingivaBase::ProfileRatios profile =
            GingivaBase::profileOfSlice( marginProfile, params_.gapSmoothingRate_, ringLayout.isMarginSlice( i ) );
        std::tie( guideLines_[i].p[1], guideLines_[i].p[2] ) =
            GingivaBase::makeProfileControls( guideLines_[i].p[0], guideLines_[i].p[3], normal, profile );

        const float height = distance( guideLines_[i].p[0], guideLines_[i].p[3] );
        baselines[i].radial = normal;
        baselines[i].center1 = MR::lerp( guideLines_[i].p[0], guideLines_[i].p[3], profile.firstDepthRatio );
        baselines[i].len1 = height * profile.firstOffsetRatio;
        baselines[i].center2 = MR::lerp( guideLines_[i].p[0], guideLines_[i].p[3], profile.secondDepthRatio );
        baselines[i].len2 = height * profile.secondOffsetRatio;
    }

    if ( params_.heuristics.toggles.archMonotonic )
    {
        FakeGingivaAdditionalProcessing::enforceArchMonotonicProjections(
            guideLines_, baselines, params_.occlusalDirection, toOccPlaneXf_, fromOccPlaneXf_, archForm_,
            params_.heuristics.settings.archMonotonic, ringLayout );
    }
    return true;
}

void GingivaGenerator::triangulateWalls_()
{
    // Pre-compute every layer ring so smoothLayerRings can post-process them as a single
    // bundle before triangulation writes them into the mesh.
    const int numCurves = (int)guideLines_.size();
    std::vector<std::vector<MR::Vector3f>> layerSamples( params_.gingivaGridZResolution );
    for ( int i = 0; i < params_.gingivaGridZResolution; ++i )
    {
        const float t = float( i ) / ( params_.gingivaGridZResolution - 1 );
        layerSamples[i].resize( numCurves );
        for ( int j = 0; j < numCurves; ++j )
            layerSamples[i][j] = guideLines_[j].getPoint( t );
    }
    // Bridge first, smooth after: bridging removes the notch, the laplacian then softens the
    // junctions it leaves behind. The other way round the smoothing would work on samples that
    // are about to be replaced.
    const DataModel::CrowdingGingivaSettings& crowdingSettings = params_.crowdingGingiva;
    if ( crowdingSkipEnabled_() )
    {
        const FakeGingivaAdditionalProcessing::CrowdedSliceBridgeParams bridgeParams{
            .useHardBridge = crowdingSettings.useHardSliceBridge,
            .bridgeRampEndT = crowdingSettings.sliceBridgeRampEndT };
        FakeGingivaAdditionalProcessing::bridgeCrowdedSlices(
            layerSamples, skipCurve_, bridgeParams,
            makeRingLayout( marginGrids_.size(), params_, guideLines_.size() ) );
    }

    if ( params_.heuristics.toggles.smoothLayerRings )
    {
        FakeGingivaAdditionalProcessing::smoothLayerRings(
            layerSamples, params_.heuristics.settings.smoothLayerRings,
            makeRingLayout( marginGrids_.size(), params_, guideLines_.size() ) );
    }

    auto startE = gingiva_.topology.findEdge(
        MR::VertId( params_.marginGridResolution.x - 1 ), MR::VertId( params_.marginGridResolution.x - 2 ) );
    for ( int i = 1; i < params_.gingivaGridZResolution; ++i )
    {
        auto e = makeDegenerateBandAroundHole( gingiva_, startE );
        int j = 0;
        for ( auto e0 : leftRing( gingiva_.topology, e ) )
        {
            auto& pt = gingiva_.points[gingiva_.topology.org( e0 )];
            pt = layerSamples[i][j++];
        }
        startE = e;
    }
}

bool GingivaGenerator::buildBase_()
{
    std::vector<GingivaBase::ToothAnchor> teethAlongArch( teethData_.size() );
    for ( size_t i = 0; i < teethData_.size(); ++i )
    {
        teethAlongArch[i].center = teethData_[i].center;
        teethAlongArch[i].buccalDir = teethData_[i].buccalDir;
        teethAlongArch[i].crowded = crowdingSkipEnabled_() && ( skipBuccalTooth_[i] || skipLingualTooth_[i] );
    }

    std::vector<MR::Vector3f> ringTopPoints( guideLines_.size() );
    for ( size_t i = 0; i < guideLines_.size(); ++i )
        ringTopPoints[i] = guideLines_[i].p[0];

    const bool correctCrowding = crowdingSkipEnabled_() && params_.crowdingGingiva.keepBottomMonotonic;
    const GingivaBase::Params baseParams = makeBaseParams( params_, correctCrowding );

    const MR::Contour3f baseRing = GingivaBase::buildBaseRing(
        teethAlongArch, ringTopPoints, skipCurve_, baseParams, toOccPlaneXf_, fromOccPlaneXf_ );
    if ( baseRing.size() != guideLines_.size() )
    {
        Logs::error(
            "buildBase_: base ring of {} points against {} guide curves", baseRing.size(), guideLines_.size() );
        return false;
    }

    for ( size_t i = 0; i < guideLines_.size(); ++i )
        guideLines_[i].p[3] = baseRing[i];
    return true;
}

MR::Expected<MR::Mesh> generateGingivaMesh(
    const MR::Contours3f& marginGrids, const GingivaGeneratorParams& params,
    const std::shared_ptr<IArchForm>& archForm )
{
    if ( marginGrids.size() < 2 )
        return MR::unexpected( "Too low number of margins" );

    if ( params.occlusalDirection.lengthSq() == 0 )
        return MR::unexpected( "Occlusal direction is not determined" );

    if ( params.baseWidth <= 0 )
        return MR::unexpected( "Cannot build gingiva with zero width base" );

    GingivaGenerator g( marginGrids, params, archForm );
    g.triangulateCaps();
    g.connectCaps();
    if ( !g.buildWalls() )
        return MR::unexpected( "Failed to build the gingiva base" );
    g.postProcessMesh();

    return g.takeMesh();
}

std::vector<std::pair<float, int>> orderCentersAlongArch(
    const std::vector<MR::Vector3f>& centers, const IArchForm* archForm, const ArchPointOrdering ordering,
    ArchPointOrdering& effectiveOrdering )
{
    std::vector<std::pair<float, int>> arrivalOrder;
    arrivalOrder.reserve( centers.size() );
    for ( size_t i = 0; i < centers.size(); ++i )
        arrivalOrder.emplace_back( float( i ), int( i ) );
    effectiveOrdering = ArchPointOrdering::ByToothIndex;

    if ( ordering == ArchPointOrdering::ByToothIndex )
        return arrivalOrder;

    if ( !archForm )
    {
        Logs::warn(
            "Ordering along the arch: {} needs an arch form, keeping the anatomical order",
            magic_enum::enum_name( ordering ) );
        return arrivalOrder;
    }

    if ( ordering == ArchPointOrdering::ByArchProjectionBezier3 )
    {
        auto alongArch = ArchUtils::orderPointsAlongArch( *archForm, centers );
        if ( !alongArch )
        {
            Logs::warn( "Ordering along the arch: a point has no arch coordinate, keeping the anatomical order" );
            return arrivalOrder;
        }
        effectiveOrdering = ArchPointOrdering::ByArchProjectionBezier3;
        return std::move( *alongArch );
    }

    const MR::Plane3f archBasePlane = archForm->getBasePlane();
    const MR::Matrix3f archBasis = archForm->getBasis();
    // Arch coordinate 0 is the midline, and the side split below is taken about it.
    const MR::Vector3f archOrigin = archBasePlane.project( ( *archForm )( 0.f ) );

    std::vector<MR::Vector2f> archBasisCenters;
    archBasisCenters.reserve( centers.size() );
    for ( const MR::Vector3f& center : centers )
    {
        const MR::Vector3f delta = archBasePlane.project( center ) - archOrigin;
        archBasisCenters.emplace_back( dot( delta, archBasis.x ), dot( delta, archBasis.y ) );
    }
    return orderArchPointsByWalkKey( archBasisCenters, ordering, &effectiveOrdering );
}

GingivaBase::Params makeBaseParams( const GingivaGeneratorParams& params, const bool correctCrowding )
{
    return {
        .occlusalShift = params.baseOcclusalShift,
        .width = params.baseWidth,
        .lingualShift = params.baseLingualShift,
        .marginGridResolution = params.marginGridResolution,
        .teethGapGridXResolution = params.teethGapGridXResolution,
        .relaxCrowdedCenters = correctCrowding,
        .evenOutCrowdedSpans = correctCrowding };
}

GingivaBase::ProfileRatios makeMarginProfile( const GingivaGeneratorParams& params )
{
    return {
        .firstDepthRatio = params.bezier1ZRatio_,
        .firstOffsetRatio = params.bezier1OffsetRatio_,
        .secondDepthRatio = params.bezier2ZRatio_,
        .secondOffsetRatio = params.bezier2OffsetRatio_ };
}

// A pivot is the argmax over the margin vertices, so it jumps to another peak as soon as that one overtakes it.
static void sLogPivotRivals(
    const int marginIdx, const MR::Contour3f& margin, const MR::Vector3f* pivotDirs, const int* pivots )
{
    const int vertCount = int( margin.size() ) - 1;
    if ( vertCount < 5 )
        return;

    std::string pivotsInfo;
    for ( int k = 0; k < 4; ++k )
    {
        const MR::Vector3f pivotDir = pivotDirs[k].normalized();
        const auto heightAt = [&]( const int vert )
        {
            return dot( margin[( vert + vertCount ) % vertCount], pivotDir );
        };
        const float pivotHeight = heightAt( pivots[k] );

        int rivalVert = -1;
        int rivalSeparation = 0;
        float rivalHeight = -FLT_MAX;
        for ( int vert = 0; vert < vertCount; ++vert )
        {
            const int indexDistance = std::abs( vert - pivots[k] );
            const int separation = std::min( indexDistance, vertCount - indexDistance );
            if ( separation < 3 )
                continue;
            const float height = heightAt( vert );
            const bool isPeak = height >= heightAt( vert - 1 ) && height >= heightAt( vert + 1 ) &&
                height >= heightAt( vert - 2 ) && height >= heightAt( vert + 2 );
            if ( isPeak && height > rivalHeight )
            {
                rivalVert = vert;
                rivalSeparation = separation;
                rivalHeight = height;
            }
        }

        if ( rivalVert < 0 )
            pivotsInfo += fmt::format( " [{}: vert {}, no rival peak]", k, pivots[k] );
        else
            pivotsInfo += fmt::format(
                " [{}: vert {}, rival vert {} ({} verts away) {:.3f} mm behind]", k, pivots[k], rivalVert,
                rivalSeparation, pivotHeight - rivalHeight );
    }
    Logs::debug( "[Gingiva][pivots] margin idx={} of {} verts:{}", marginIdx, vertCount, pivotsInfo );
}

static std::vector<float> sArcLengths( const MR::Contour3f& closedContour )
{
    std::vector<float> arcLengths( closedContour.size(), 0.f );
    for ( size_t i = 1; i < closedContour.size(); ++i )
        arcLengths[i] = arcLengths[i - 1] + distance( closedContour[i - 1], closedContour[i] );
    return arcLengths;
}

static float sShortestArcOffset( const float offset, const float perimeter )
{
    if ( offset > 0.5f * perimeter )
        return offset - perimeter;
    if ( offset <= -0.5f * perimeter )
        return offset + perimeter;
    return offset;
}

static float sSoftPivotArcPosition(
    const MR::Contour3f& margin, const std::vector<float>& arcLengths, const MR::Vector3f& pivotDir,
    const int extremeVert, const float softness )
{
    constexpr float cMaxDeficitInSoftness = 3.f;
    const int vertCount = int( margin.size() ) - 1;
    const float perimeter = arcLengths.back();
    const MR::Vector3f unitDir = pivotDir.normalized();
    const float maxHeight = dot( margin[extremeVert], unitDir );

    // the cut-off weight is subtracted so a vertex enters the window at zero weight, and the position does not jump
    const double cutOffWeight = std::exp( -double( cMaxDeficitInSoftness ) );
    double weightSum = 0.;
    double weightedOffsetSum = 0.;
    for ( int vert = 0; vert < vertCount; ++vert )
    {
        const float heightDeficit = maxHeight - dot( margin[vert], unitDir );
        if ( heightDeficit >= cMaxDeficitInSoftness * softness )
            continue;
        const float prevEdgeLength =
            vert > 0 ? arcLengths[vert] - arcLengths[vert - 1] : perimeter - arcLengths[vertCount - 1];
        const float arcShare = 0.5f * ( prevEdgeLength + arcLengths[vert + 1] - arcLengths[vert] );
        const float offset = sShortestArcOffset( arcLengths[vert] - arcLengths[extremeVert], perimeter );
        const double weight = ( std::exp( -heightDeficit / softness ) - cutOffWeight ) * arcShare;
        weightSum += weight;
        weightedOffsetSum += weight * offset;
    }
    if ( weightSum <= 0. )
        return arcLengths[extremeVert];

    float position = arcLengths[extremeVert] + float( weightedOffsetSum / weightSum );
    position = std::fmod( position, perimeter );
    return position < 0.f ? position + perimeter : position;
}

static bool sGoAroundOnce( const std::array<float, 4>& arcPositions, const float perimeter )
{
    float forwardSum = 0.f;
    for ( int k = 0; k < 4; ++k )
    {
        float forwardGap = arcPositions[( k + 1 ) % 4] - arcPositions[k];
        if ( forwardGap < 0.f )
            forwardGap += perimeter;
        if ( forwardGap <= 0.f )
            return false;
        forwardSum += forwardGap;
    }
    return std::abs( forwardSum - perimeter ) < 0.5f * perimeter;
}

static MR::Contour3f sWithVertsAt(
    const MR::Contour3f& closedContour, const std::vector<float>& arcLengths, const std::array<float, 4>& arcPositions,
    const float snapDistance, std::array<int, 4>& vertsAtPositions )
{
    std::array<int, 4> order{ 0, 1, 2, 3 };
    std::sort( order.begin(), order.end(), [&]( int a, int b ) { return arcPositions[a] < arcPositions[b]; } );

    const int vertCount = int( closedContour.size() ) - 1;
    MR::Contour3f result;
    result.reserve( closedContour.size() + 4 );
    std::vector<int> waitingForNextVert;
    size_t nextInOrder = 0;
    for ( int vert = 0; vert < vertCount; ++vert )
    {
        for ( const int k : waitingForNextVert )
            vertsAtPositions[k] = int( result.size() );
        waitingForNextVert.clear();
        result.push_back( closedContour[vert] );

        const float edgeStart = arcLengths[vert];
        const float edgeLength = arcLengths[vert + 1] - edgeStart;
        while ( nextInOrder < order.size() && arcPositions[order[nextInOrder]] < arcLengths[vert + 1] )
        {
            const int k = order[nextInOrder++];
            const float alongEdge = arcPositions[k] - edgeStart;
            if ( alongEdge < snapDistance )
                vertsAtPositions[k] = int( result.size() ) - 1;
            else if ( edgeLength - alongEdge < snapDistance )
                waitingForNextVert.push_back( k );
            else
            {
                vertsAtPositions[k] = int( result.size() );
                result.push_back( lerp( closedContour[vert], closedContour[vert + 1], alongEdge / edgeLength ) );
            }
        }
    }
    for ( const int k : waitingForNextVert )
        vertsAtPositions[k] = 0;
    result.push_back( result.front() );
    return result;
}

// The argmax pivot flips between two near-equal peaks; a weighted mean of them moves continuously instead.
static void sSoftenPivots(
    const int marginIdx, MR::Contour3f& margin, const MR::Vector3f* pivotDirs, int* pivots, const float softness )
{
    constexpr float cSnapDistance = 1e-3f; // mm
    const std::vector<float> arcLengths = sArcLengths( margin );
    const float perimeter = arcLengths.back();
    if ( perimeter <= 0.f )
        return;

    std::array<float, 4> extremePositions;
    std::array<float, 4> softPositions;
    for ( int k = 0; k < 4; ++k )
    {
        extremePositions[k] = arcLengths[pivots[k]];
        softPositions[k] = sSoftPivotArcPosition( margin, arcLengths, pivotDirs[k], pivots[k], softness );
    }
    if ( !sGoAroundOnce( extremePositions, perimeter ) || !sGoAroundOnce( softPositions, perimeter ) )
    {
        Logs::debug(
            "[Gingiva][pivots] margin idx={}: soft pivots out of order, the extreme vertices kept", marginIdx );
        return;
    }

    std::array<int, 4> softPivots{};
    MR::Contour3f softenedMargin = sWithVertsAt( margin, arcLengths, softPositions, cSnapDistance, softPivots );
    for ( int k = 0; k < 4; ++k )
    {
        if ( softPivots[k] == softPivots[( k + 1 ) % 4] )
        {
            Logs::debug(
                "[Gingiva][pivots] margin idx={}: soft pivots coincide, the extreme vertices kept", marginIdx );
            return;
        }
    }

    if ( Logs::isLevelEnabled( spdlog::level::level_enum::debug ) )
    {
        std::string shiftsInfo;
        for ( int k = 0; k < 4; ++k )
        {
            const float shift = sShortestArcOffset( softPositions[k] - extremePositions[k], perimeter );
            shiftsInfo += fmt::format( " [{}: vert {} moved {:+.3f} mm]", k, pivots[k], shift );
        }
        Logs::debug( "[Gingiva][pivots] margin idx={} softened by {} mm:{}", marginIdx, softness, shiftsInfo );
    }

    margin = std::move( softenedMargin );
    std::copy( softPivots.begin(), softPivots.end(), pivots );
}

MR::Expected<MR::Contours3f> prepareMarginGrids(
    const MR::Contours3f& margins, const MR::Vector2i& gridResolution, const MR::Vector3f& occlusalDir,
    bool uniformizeDensity, const std::shared_ptr<IArchForm>& archForm, const ArchPointOrdering ordering,
    const float pivotSoftness )
{
    if ( margins.size() < 2 )
        return MR::unexpected( "Required minimum two teeth to build margin grids" );

    if ( gridResolution.x < 2 || gridResolution.y < 2 )
        return MR::unexpected( "Minimum grid resolution is 2x2" );

    const auto time0 = std::chrono::system_clock::now();

    std::vector<std::pair<MR::Vector3f, int>> centers( margins.size() );
    ParallelFor(
        margins,
        [&]( size_t i )
        {
            if ( margins[i].size() < 4 || margins[i].front() != margins[i].back() )
            {
                centers[i].second = -1;
                return;
            }
            centers[i].first = ContourUtils::getClosedContourCenter( margins[i] );
            centers[i].second = int( i );
        } );

    std::vector<int> marginIds;
    for ( const auto& [center, id] : centers )
    {
        if ( id >= 0 )
            marginIds.push_back( id );
    }
    if ( marginIds.empty() )
        return {};

    const MR::AffineXf3f fromOccPlaneXf =
        GingivaBase::makeFromOccPlaneXf( occlusalDir, {} ); // no need in a translation part
    const MR::AffineXf3f toOccPlaneXf = fromOccPlaneXf.inverse();

    std::vector<MR::Vector3f> marginCenters;
    marginCenters.reserve( marginIds.size() );
    for ( const int id : marginIds )
        marginCenters.push_back( centers[id].first );
    ArchPointOrdering effectiveOrdering = ArchPointOrdering::ByToothIndex;
    std::vector<std::pair<float, int>> archOrderKeys =
        orderCentersAlongArch( marginCenters, archForm.get(), ordering, effectiveOrdering );
    for ( auto& [archOrderKey, index] : archOrderKeys )
        index = marginIds[index];

    if ( Logs::isLevelEnabled( spdlog::level::level_enum::debug ) )
    {
        std::vector<int> orderedMarginIds;
        for ( const auto& [walkKey, id] : archOrderKeys )
            orderedMarginIds.push_back( id );
        Logs::debug(
            "[CRWD_DBG] prepareMarginGrids: {} margins ordered by {} (requested {}); order by marginIdx: [{}]",
            archOrderKeys.size(), magic_enum::enum_name( effectiveOrdering ), magic_enum::enum_name( ordering ),
            fmt::join( orderedMarginIds, " " ) );

        // Only ByParabolaProjection puts both sides on one scale, so only there is this gap comparable.
        for ( size_t i = 0; i < archOrderKeys.size(); ++i )
        {
            const float gapToPrev = i == 0 ? 0.f : archOrderKeys[i].first - archOrderKeys[i - 1].first;
            Logs::debug(
                "[CRWD_DBG]   i={} marginIdx={} key={:.4f} gapToPrev={:.4f}", i, archOrderKeys[i].second,
                archOrderKeys[i].first, gapToPrev );
        }
    }

    MR::Contours3f result( archOrderKeys.size() );
    MR::ParallelFor(
        result,
        [&]( size_t i )
        {
            bool hasNext = i + 1 != archOrderKeys.size();
            bool hasPrev = i != 0;
            int id = archOrderKeys[i].second;
            MR::Vector3f nextVec, prevVec;
            if ( hasNext )
                nextVec = centers[archOrderKeys[i + 1].second].first - centers[id].first;
            if ( hasPrev )
                prevVec = centers[archOrderKeys[i - 1].second].first - centers[id].first;
            if ( !hasNext )
                nextVec = -prevVec;
            if ( !hasPrev )
                prevVec = -nextVec;

            const MR::Vector3f buccal3 =
                GingivaBase::turnInOcclusalPlane( nextVec - prevVec, toOccPlaneXf, fromOccPlaneXf );

            auto margin = margins[id];
            orientContourToOccl( margin, occlusalDir );

            nextVec = nextVec.normalized();
            prevVec = prevVec.normalized();
            // find control points
            MR::Vector3f vecs[4];
            vecs[0] = prevVec + buccal3; // left buccal
            vecs[1] = nextVec + buccal3; // right buccal
            vecs[2] = nextVec - buccal3; // right lingual
            vecs[3] = prevVec - buccal3; // left lingual

            int pivots[4] = { 0, 0, 0, 0 };
            float temp[4] = { -FLT_MAX, -FLT_MAX, -FLT_MAX, -FLT_MAX };
            for ( int j = 0; j + 1 < margin.size(); ++j )
            {
                const auto& p = margin[j];
                for ( int k = 0; k < 4; ++k )
                {
                    auto d = dot( p, vecs[k] );
                    if ( d > temp[k] )
                    {
                        temp[k] = d;
                        pivots[k] = j;
                    }
                }
            }

            auto checkAllDiffer = [&]()
            {
                bool ok = true;
                ok &= pivots[0] != pivots[1];
                ok &= pivots[0] != pivots[2];
                ok &= pivots[0] != pivots[3];
                ok &= pivots[1] != pivots[2];
                ok &= pivots[1] != pivots[3];
                ok &= pivots[2] != pivots[3];
                return ok;
            };

            // In some bad margin shapes pivots may be not unique and break algorithm later, creating some incorrect
            // topology
            bool allPivotsDiffer = checkAllDiffer();
            bool recoveredViaFallback = false;

            // Lazy fallback: when single-best argmax picks the same contour vertex for two
            // direction vectors (typical on crowded teeth whose buccal/lingual protrusion
            // dominates both "left" and "right" directions), re-scan the margin for the
            // direction with the lower dot product, excluding already-taken indices. The
            // good path is untouched; extra work only fires on colliding margins.
            if ( !allPivotsDiffer )
            {
                auto secondBestExcluding = [&]( const MR::Vector3f& v, const int excluded[4] )
                {
                    float best = -FLT_MAX;
                    int chosen = -1;
                    for ( int j = 0; j + 1 < (int)margin.size(); ++j )
                    {
                        bool skip = false;
                        for ( int e = 0; e < 4; ++e )
                            if ( j == excluded[e] )
                            {
                                skip = true;
                                break;
                            }
                        if ( skip )
                            continue;
                        float d = dot( margin[j], v );
                        if ( d > best )
                        {
                            best = d;
                            chosen = j;
                        }
                    }
                    return std::pair<int, float>{ chosen, best };
                };

                for ( int iter = 0; iter < 6 && !allPivotsDiffer; ++iter )
                {
                    int ka = -1, kb = -1;
                    for ( int a = 0; a < 4 && ka < 0; ++a )
                        for ( int b = a + 1; b < 4; ++b )
                            if ( pivots[a] == pivots[b] )
                            {
                                ka = a;
                                kb = b;
                                break;
                            }
                    if ( ka < 0 )
                        break;
                    const int loser = ( temp[ka] < temp[kb] ) ? ka : kb;
                    auto [newPivot, newDot] = secondBestExcluding( vecs[loser], pivots );
                    if ( newPivot < 0 )
                        break;
                    pivots[loser] = newPivot;
                    temp[loser] = newDot;
                    allPivotsDiffer = checkAllDiffer();
                }
                recoveredViaFallback = allPivotsDiffer;
            }

            if ( Logs::isLevelEnabled( spdlog::level::level_enum::debug ) )
            {
                // [CRWD_DBG] Log the four pivot-selection vectors and the resulting pivots
                // for every margin. The four vecs are (prev+buccal), (next+buccal),
                // (next-buccal), (prev-buccal): "bad" configurations are usually ones where
                // prevVec and nextVec end up near-collinear (i.e. the tooth sits between two
                // very tightly packed neighbours), which makes vecs[0]~vecs[3] and
                // vecs[1]~vecs[2] pick the same contour point.
                auto angleDeg = []( const MR::Vector3f& a, const MR::Vector3f& b )
                {
                    float la = a.length();
                    float lb = b.length();
                    if ( la < 1e-6f || lb < 1e-6f )
                        return 0.0f;
                    float c = std::clamp( dot( a, b ) / ( la * lb ), -1.0f, 1.0f );
                    return std::acos( c ) * 180.0f / MR::PI_F;
                };
                Logs::debug(
                    "[CRWD_DBG] margin idx={} (ring pos={}): marginPts={} prevVec.len={:.3f} "
                    "nextVec.len={:.3f} angle(prev,next)={:.1f}deg pivots=[{},{},{},{}] "
                    "allDiffer={} recoveredViaFallback={}",
                    id, i, margin.size(), prevVec.length(), nextVec.length(), angleDeg( prevVec, nextVec ), pivots[0],
                    pivots[1], pivots[2], pivots[3], allPivotsDiffer, recoveredViaFallback );
                sLogPivotRivals( id, margin, vecs, pivots );
            }

            if ( allPivotsDiffer && !recoveredViaFallback && pivotSoftness > 0.f )
                sSoftenPivots( id, margin, vecs, pivots, pivotSoftness );

            if ( allPivotsDiffer )
            {
                result[i] = GingivaBase::getGridPointsFromContour( margin, pivots, gridResolution );
            }
            else
            {
                // [CRWD_DBG] Detailed diagnosis of which pivot collisions occurred so the
                // failing margin can be identified by eye in the log chain above.
                Logs::warn(
                    "[CRWD_DBG] margin idx={} (ring pos={}) rejected: pivots collide "
                    "[01={} 02={} 03={} 12={} 13={} 23={}]",
                    id, i, pivots[0] == pivots[1], pivots[0] == pivots[2], pivots[0] == pivots[3],
                    pivots[1] == pivots[2], pivots[1] == pivots[3], pivots[2] == pivots[3] );
            }
        } );

    for ( size_t i = 0; i < result.size(); ++i )
    {
        if ( result[i].empty() )
        {
            // [CRWD_DBG] Translate ring-position i back to the original margin index so
            // the failing tooth is easy to spot when cross-referencing the [CRWD_DBG]
            // dump lines emitted above.
            const int originalMarginIdx = i < archOrderKeys.size() ? archOrderKeys[i].second : -1;
            Logs::error(
                "[CRWD_DBG] prepareMarginGrids: ring pos={} (original marginIdx={}) produced empty grid -- "
                "see [CRWD_DBG] margin idx={} above for pivot details",
                i, originalMarginIdx, originalMarginIdx );
            return MR::unexpected( fmt::format( "Pivots equal for margin with idx {}", i ) );
        }
    }

    const auto time1 = std::chrono::system_clock::now();
    const auto dt1 = std::chrono::duration_cast<std::chrono::milliseconds>( time1 - time0 );
    Logs::debug( "prepareMarginGrids(): dt1: {}", dt1 );

    // EK: probably to actually do it only when some margins' points have been filtered out
    if ( uniformizeDensity )
    {
        std::vector<size_t> sourceIndices( archOrderKeys.size() );
        for ( size_t i = 0; i < archOrderKeys.size(); ++i )
            sourceIndices[i] = archOrderKeys[i].second;
        uniformizeMarginGridsDensity( result, margins, sourceIndices, 10 );

        const auto time2 = std::chrono::system_clock::now();
        const auto dt2 = std::chrono::duration_cast<std::chrono::milliseconds>( time2 - time1 );
        Logs::debug( "uniformizeMarginGridsDensity(): dt2: {}", dt2 );
    }

    return result;
}

} // namespace DentalUtils
