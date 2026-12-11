#include "GingivaBase.h"

#include "MRMesh/MR2to3.h"
#include "MRMesh/MRContour.h"
#include "MRMesh/MRLine.h"
#include "MRMesh/MROffsetContours.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRPolyline2Intersect.h"
#include "MRMesh/MRPolylineProject.h"

#include <algorithm>

namespace GingivaBase
{

namespace
{

// mm per mm of shift over which it fades out towards a terminal tooth: no tooth is shifted past the terminal one
constexpr float cTerminalTaperPerShift = 2.f;

std::vector<float> computeTaperedShiftShares( const MR::Contour2f& centers, const Params& params )
{
    std::vector<float> shiftShares( centers.size(), 1.f );
    const float taperLength = cTerminalTaperPerShift * std::abs( params.terminalTaperedShift );
    if ( centers.empty() || taperLength <= 0.f )
        return shiftShares;
    for ( size_t i = 0; i < centers.size(); ++i )
    {
        const float distanceToTerminalTooth =
            std::min( MR::distance( centers[i], centers.front() ), MR::distance( centers[i], centers.back() ) );
        shiftShares[i] = std::min( distanceToTerminalTooth / taperLength, 1.f );
    }
    return shiftShares;
}

} // namespace

MR::AffineXf3f makeFromOccPlaneXf( const MR::Vector3f& occlusalDir, const MR::Vector3f& occlusalPlanePoint )
{
    const MR::Vector3f occlusalDirNorm = occlusalDir.normalized();
    const auto [x, y] = occlusalDirNorm.perpendicular();
    return { MR::Matrix3f::fromColumns( x, y, occlusalDirNorm ), occlusalPlanePoint };
}

RingLayout RingLayout::make(
    const int toothCount, const MR::Vector2i& marginGridResolution, const int teethGapGridXResolution )
{
    RingLayout layout{
        .toothCount = toothCount,
        .marginGridResolution = { std::max( marginGridResolution.x, 2 ), std::max( marginGridResolution.y, 2 ) },
        .teethGapGridXResolution = std::max( teethGapGridXResolution, 2 ) };
    layout.totalCurves = layout.ringSize();
    return layout;
}

std::vector<ToothAnchor> makeToothAnchors(
    const std::vector<MR::Vector3f>& orderedCenters, const MR::AffineXf3f& toOccPlaneXf,
    const MR::AffineXf3f& fromOccPlaneXf )
{
    const std::vector<MR::Vector3f> buccalDirs =
        computeBuccalDirections( orderedCenters, toOccPlaneXf, fromOccPlaneXf );
    std::vector<ToothAnchor> anchors( orderedCenters.size() );
    for ( size_t i = 0; i < orderedCenters.size(); ++i )
    {
        anchors[i].center = orderedCenters[i];
        anchors[i].buccalDir = buccalDirs[i];
    }
    return anchors;
}

std::array<int, 4> findArchPivots(
    const MR::Polyline2& contour, const MR::Vector2f& firstCenter, const MR::Vector2f& firstBuccalDir,
    const MR::Vector2f& lastCenter, const MR::Vector2f& lastBuccalDir )
{
    std::array<int, 4> pivots{ 0, 0, 0, 0 };
    for ( int i = 0; i < 4; ++i )
    {
        const bool fromFirstTooth = i == 0 || i == 3;
        MR::Line2f ray;
        ray.p = fromFirstTooth ? firstCenter : lastCenter;
        ray.d = fromFirstTooth ? firstBuccalDir : lastBuccalDir;
        if ( i >= 2 )
            ray.d = -ray.d;
        const auto hit = MR::rayPolylineIntersect( contour, ray, 0.f, FLT_MAX );
        if ( !hit )
        {
            Logs::warn( "Gingiva base: arch pivot {} missed the contour, falling back to its first point", i );
            continue;
        }
        pivots[i] = hit->edgePoint.a < 0.5f ? contour.topology.org( hit->edgePoint.e ).get()
                                            : contour.topology.dest( hit->edgePoint.e ).get();
    }
    return pivots;
}

MR::Vector3f turnInOcclusalPlane(
    const MR::Vector3f& alongArch, const MR::AffineXf3f& toOccPlaneXf, const MR::AffineXf3f& fromOccPlaneXf )
{
    const MR::Vector2f alongArch2d = to2dim( toOccPlaneXf.A * alongArch );
    const MR::Vector2f turned2d( -alongArch2d.y, alongArch2d.x );
    return ( fromOccPlaneXf.A * to3dim( turned2d ) ).normalized();
}

std::vector<MR::Vector3f> computeBuccalDirections(
    const std::vector<MR::Vector3f>& orderedCenters, const MR::AffineXf3f& toOccPlaneXf,
    const MR::AffineXf3f& fromOccPlaneXf )
{
    const size_t count = orderedCenters.size();
    std::vector<MR::Vector3f> buccalDirs( count );
    for ( size_t i = 0; i < count; ++i )
    {
        MR::Vector3f alongArch;
        if ( count < 2 )
            alongArch = MR::Vector3f::plusX();
        else if ( i == 0 )
            alongArch = orderedCenters[1] - orderedCenters[0];
        else if ( i + 1 == count )
            alongArch = orderedCenters[i] - orderedCenters[i - 1];
        else
            alongArch = orderedCenters[i + 1] - orderedCenters[i - 1];
        buccalDirs[i] = turnInOcclusalPlane( alongArch, toOccPlaneXf, fromOccPlaneXf );
    }
    return buccalDirs;
}

std::vector<MR::Vector3f> getGridPointsFromContour(
    const MR::Contour3f& cont, const int* refIds, const MR::Vector2i& resolution,
    const std::function<float( int pos )>& stepRatio )
{
    std::vector<MR::Vector3f> result( 2 * resolution.x + 2 * resolution.y - 4 );
    for ( int i = 0; i < 4; ++i )
    {
        int startI = refIds[i];
        int endI = refIds[( i + 1 ) % 4];
        float length = 0.0f;
        for ( int j = startI;; )
        {
            int nextJ = ( j + 1 ) % ( cont.size() - 1 );
            length += distance( cont[nextJ], cont[j] );
            j = nextJ;
            if ( nextJ == endI )
                break;
        }
        float step = length / ( resolution[i % 2] - 1 );

        int globalIndexShift = 0;
        if ( i > 0 )
            globalIndexShift += resolution.x - 1;
        if ( i > 1 )
            globalIndexShift += resolution.y - 1;
        if ( i > 2 )
            globalIndexShift += resolution.x - 1;

        length = 0.0f;
        int prevI = startI;
        int nextI = prevI;
        float nextLength = 0.0f;
        float reqLength = 0.0f;
        for ( int j = 0; j + 1 < resolution[i % 2]; ++j )
        {
            if ( j == 0 )
            {
                result[globalIndexShift + j] = cont[startI];
                continue;
            }
            reqLength += ( stepRatio ? stepRatio( globalIndexShift + j - 1 ) : 1.0f ) * step;
            for ( ;; )
            {
                nextI = ( prevI + 1 ) % ( cont.size() - 1 );
                nextLength = length + distance( cont[prevI], cont[nextI] );
                if ( nextLength >= reqLength )
                    break;
                prevI = nextI;
                length = nextLength;
            }
            float ratio = ( reqLength - length ) / ( nextLength - length );
            result[globalIndexShift + j] = lerp( cont[prevI], cont[nextI], ratio );
        }
    }
    return result;
}

void relaxCrowdedBaseCenters( MR::Contour2f& centers, const std::vector<bool>& crowdedTooth )
{
    const int count = (int)centers.size();
    if ( count < 3 || (int)crowdedTooth.size() != count )
        return;

    const MR::Contour2f originalCenters = centers;
    int runStart = 0;
    while ( runStart < count )
    {
        if ( !crowdedTooth[runStart] )
        {
            ++runStart;
            continue;
        }
        int runEnd = runStart;
        while ( runEnd + 1 < count && crowdedTooth[runEnd + 1] )
            ++runEnd;

        const int left = runStart - 1;
        const int right = runEnd + 1;
        // a flagged tooth is never terminal, so both anchors exist; bail out rather than guess
        if ( left >= 0 && right < count )
        {
            for ( int i = runStart; i <= runEnd; ++i )
            {
                const float ratio = float( i - left ) / float( right - left );
                centers[i] = lerp( originalCenters[left], originalCenters[right], ratio );
            }
        }
        else
        {
            Logs::warn(
                "relaxCrowdedBaseCenters: flagged run [{}, {}] reaches the arch end, left as is", runStart, runEnd );
        }
        runStart = runEnd + 1;
    }
}
void evenOutBridgedSpanSpacings( std::vector<float>& segmentLengths, const std::vector<bool>& skipCurve )
{
    const int count = (int)segmentLengths.size();
    if ( count == 0 || (int)skipCurve.size() != count )
        return;

    int runStart = 0;
    while ( runStart < count )
    {
        if ( !skipCurve[runStart] )
        {
            ++runStart;
            continue;
        }
        int runEnd = runStart;
        while ( runEnd + 1 < count && skipCurve[runEnd + 1] )
            ++runEnd;

        // segment i spans slices i and i+1, so the span between the two anchors is [runStart-1, runEnd]
        const int firstSegment = std::max( runStart - 1, 0 );
        const int lastSegment = std::min( runEnd, count - 1 );
        const int segmentCount = lastSegment - firstSegment + 1;
        float spanLength = 0.f;
        for ( int i = firstSegment; i <= lastSegment; ++i )
            spanLength += segmentLengths[i];
        if ( spanLength <= 0.f )
        {
            // a zero-length span would hand getGridPointsFromContour a zero step and collapse
            // every base point of the span onto one spot
            Logs::warn(
                "evenOutBridgedSpanSpacings: span [{}, {}] has zero length, left as is", firstSegment, lastSegment );
            runStart = runEnd + 1;
            continue;
        }
        const float evenLength = spanLength / float( segmentCount );
        for ( int i = firstSegment; i <= lastSegment; ++i )
            segmentLengths[i] = evenLength;

        runStart = runEnd + 1;
    }
}

MR::Contour3f buildBaseRing(
    const std::vector<ToothAnchor>& teethAlongArch, const std::vector<MR::Vector3f>& ringTopPoints,
    const std::vector<bool>& skipCurve, const Params& params, const MR::AffineXf3f& toOccPlaneXf,
    const MR::AffineXf3f& fromOccPlaneXf )
{
    const int toothCount = (int)teethAlongArch.size();
    const int ringSize = (int)ringTopPoints.size();
    if ( toothCount < 2 || ringSize < 4 )
    {
        Logs::error( "buildBaseRing: {} teeth and {} ring slices, nothing to build", toothCount, ringSize );
        return {};
    }
    if ( !skipCurve.empty() && (int)skipCurve.size() != ringSize )
    {
        Logs::error( "buildBaseRing: skip mask of {} against {} ring slices", skipCurve.size(), ringSize );
        return {};
    }

    // the generator clamps these too, but the base is reusable and does not lean on the caller having done it
    const MR::Vector2i resolution =
        RingLayout::make( toothCount, params.marginGridResolution, params.teethGapGridXResolution ).gridResolution();
    if ( params.width <= 0.f )
    {
        Logs::error( "buildBaseRing: base width {} is not positive", params.width );
        return {};
    }

    MR::Vector2f avgBuccal;
    MR::Contour2f centers( toothCount );
    for ( int i = 0; i < toothCount; ++i )
    {
        centers[i] = to2dim( toOccPlaneXf( teethAlongArch[i].center ) );
        avgBuccal += to2dim( toOccPlaneXf.A * teethAlongArch[i].buccalDir );
    }
    avgBuccal = avgBuccal.normalized();
    const std::vector<float> taperedShiftShares = computeTaperedShiftShares( centers, params );
    for ( int i = 0; i < toothCount; ++i )
        centers[i] -= avgBuccal * ( params.lingualShift + params.terminalTaperedShift * taperedShiftShares[i] );

    if ( params.relaxCrowdedCenters )
    {
        std::vector<bool> crowdedTooth( toothCount, false );
        for ( int i = 0; i < toothCount; ++i )
            crowdedTooth[i] = teethAlongArch[i].crowded;
        relaxCrowdedBaseCenters( centers, crowdedTooth );
    }

    const auto offsetResult =
        MR::offsetContours( { centers }, params.width, { .type = MR::OffsetContoursParams::Type::Shell } );
    // Relaxing crowded centers can collapse near-duplicate points, so the shell is not assumed
    // to come back usable. getGridPointsFromContour walks it modulo size() - 1 and would divide
    // by zero on a single-point contour.
    if ( offsetResult.empty() || offsetResult[0].size() < 4 )
    {
        Logs::error(
            "buildBaseRing: offset shell came back with {} contours, first of {} points", offsetResult.size(),
            offsetResult.empty() ? size_t( 0 ) : offsetResult[0].size() );
        return {};
    }
    const auto& res = offsetResult[0];

    const std::array<int, 4> pivots = findArchPivots(
        MR::Polyline2( { res } ), centers.front(), to2dim( toOccPlaneXf.A * teethAlongArch.front().buccalDir ),
        centers.back(), to2dim( toOccPlaneXf.A * teethAlongArch.back().buccalDir ) );

    MR::Contour3f base( res.size() );
    for ( int i = 0; i < base.size(); ++i )
        base[i] = fromOccPlaneXf( MR::Vector3f( res[i].x, res[i].y, params.occlusalShift ) );
    base.back() = base.front();

    std::vector<float> projectionLengths( ringSize );
    for ( int i = 0; i < ringSize; ++i )
    {
        const int nextI = ( i + 1 ) % ringSize;
        projectionLengths[i] =
            distance( to2dim( toOccPlaneXf( ringTopPoints[i] ) ), to2dim( toOccPlaneXf( ringTopPoints[nextI] ) ) );
    }

    if ( params.evenOutCrowdedSpans && !skipCurve.empty() )
        evenOutBridgedSpanSpacings( projectionLengths, skipCurve );

    int pivotInd = 0;
    float avgLength[4] = { 0, 0, 0, 0 };
    for ( int i = 0; i < ringSize; ++i )
    {
        const int nextI = ( i + 1 ) % ringSize;
        avgLength[pivotInd] += projectionLengths[i];
        if ( nextI + 1 == resolution.x || nextI + 1 == resolution.x + resolution.y - 1 ||
             nextI + 1 == 2 * resolution.x + resolution.y - 2 )
            ++pivotInd;
    }
    for ( int i = 0; i < 4; ++i )
    {
        avgLength[i] /= ( resolution[i % 2] - 1.0f );
        if ( !( avgLength[i] > 0.f ) )
        {
            // a side of zero total length would turn every step ratio into inf or nan
            Logs::warn( "buildBaseRing: side {} has no length, falling back to uniform steps", i );
            avgLength[i] = 1.f;
        }
    }

    return getGridPointsFromContour(
        base, pivots.data(), resolution,
        [&]( int prevI ) -> float
        {
            if ( prevI < 0 || prevI >= (int)projectionLengths.size() )
                return 1.f;
            if ( prevI + 1 < resolution.x )
                return projectionLengths[prevI] / avgLength[0];
            else if ( prevI + 1 < resolution.x + resolution.y - 1 )
                return projectionLengths[prevI] / avgLength[1];
            else if ( prevI + 1 < 2 * resolution.x + resolution.y - 2 )
                return projectionLengths[prevI] / avgLength[2];
            else
                return projectionLengths[prevI] / avgLength[3];
        } );
}

} // namespace GingivaBase
