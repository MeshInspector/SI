#include "FakeGingivaAdditionalProcessing.h"

#include "Geometry/ArchFormApproximation.h"
#include "Geometry/LayerRingsSmoothing.h"

#include "MRMesh/MR2to3.h"
#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRBezier.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace FakeGingivaAdditionalProcessing
{

namespace
{

// Marks [from, to) of a ring mask, clamped to it, so callers can name a block by its bounds
// without repeating the clamp. Both mask builders below hand it ranges that can start before the
// ring or run past its end.
void markRingRange( std::vector<bool>& mask, const int from, const int to )
{
    const int begin = std::max( from, 0 );
    const int end = std::min( to, (int)mask.size() );
    for ( int idx = begin; idx < end; ++idx )
        mask[idx] = true;
}

} // namespace

void smoothLayerRings(
    std::vector<std::vector<MR::Vector3f>>& layerSamples, const SmoothLayerRingsParams& params,
    const RingLayout& layout )
{
    const int numCurves = layerSamples.empty() ? 0 : (int)layerSamples[0].size();
    // the corner behind each terminal tooth stays put: smoothing across it drags the tooth's outline sideways
    std::vector<bool> skip( numCurves, false );
    if ( params.skipLastTeeth )
    {
        const int N = layout.toothCount;
        const int rx = layout.marginGridResolution.x;
        const int blockSize = layout.blockSize();
        const int numFrontVerts = layout.numFrontVerts();
        const int backStart = layout.backStart();

        if ( N >= 1 )
        {
            // clang-format off
            const int frontLastToothStart = ( N - 1 ) * blockSize;
            const int backLastToothStart = backStart;
            const int backFirstToothStart = backStart + ( N - 1 ) * blockSize;
            const int leftSideStart = backStart + numFrontVerts;

            // Right corner (behind physical tooth N-1).
            markRingRange( skip, frontLastToothStart, frontLastToothStart + rx ); // front tooth N-1 margin
            markRingRange( skip, numFrontVerts, backStart );                      // right-side curves
            markRingRange( skip, backLastToothStart, backLastToothStart + rx );   // back tooth N-1 margin

            // Left corner (behind physical tooth 0).
            markRingRange( skip, backFirstToothStart, backFirstToothStart + rx ); // back tooth 0 margin
            markRingRange( skip, leftSideStart, numCurves );                      // left-side curves
            markRingRange( skip, 0, rx );                                         // front tooth 0 margin
            // clang-format on
        }
    }

    LayerRingsSmoothing::smoothLayerRings(
        layerSamples, { .iterations = params.iterations, .factor = params.factor, .keepVolume = params.keepVolume },
        skip );
}

void enforceArchMonotonicProjections(
    std::vector<MR::CubicBezierCurve3f>& guideLines, const std::vector<CurveBaseline>& baselines,
    const MR::Vector3f& occlusalDirection, const MR::AffineXf3f& toOccPlaneXf, const MR::AffineXf3f& fromOccPlaneXf,
    const std::shared_ptr<IArchForm>& archForm, const ArchMonotonicParams& params, const RingLayout& layout )
{
    if ( !archForm )
    {
        Logs::warn( "enforceArchMonotonicProjections: archForm is null, skipping" );
        return;
    }
    if ( guideLines.empty() || baselines.size() != guideLines.size() )
    {
        Logs::error(
            "enforceArchMonotonicProjections: baselines/guideLines size mismatch ({} vs {})", baselines.size(),
            guideLines.size() );
        return;
    }

    const int N = layout.toothCount;
    if ( N < 2 )
    {
        Logs::warn( "enforceArchMonotonicProjections: need >= 2 teeth, got {}", N );
        return;
    }

    const int numFrontVerts = layout.numFrontVerts();
    const int backStart = layout.backStart();
    const int numCurves = (int)guideLines.size();
    if ( backStart + numFrontVerts > numCurves )
    {
        Logs::error(
            "enforceArchMonotonicProjections: unexpected ring structure (backStart={} + numFrontVerts={} > "
            "numCurves={})",
            backStart, numFrontVerts, numCurves );
        return;
    }

    const int numTSamples = std::max( 1, params.numTSamples );
    const int maxIterations = std::max( 0, params.maxIterations );
    const float shrinkFactor = std::clamp( params.shrinkFactor, 0.0f, 1.0f );
    const float minAlpha = std::max( 0.0f, params.minAlpha );
    const float mergedEps = std::max( 0.0f, params.mergedEps );
    const float rotationStepRad = params.rotationStepDeg * ( MR::PI_F / 180.0f );
    const float maxRotationRad = std::max( 0.0f, params.maxRotationDeg ) * ( MR::PI_F / 180.0f );

    const bool shrinkOn = shrinkFactor < 1.0f;
    const bool rotateOn = std::abs( rotationStepRad ) > 1e-7f && maxRotationRad > 0.0f;
    if ( !shrinkOn && !rotateOn )
    {
        Logs::warn(
            "enforceArchMonotonicProjections: both shrink and rotate moves are disabled (shrinkFactor={}, "
            "rotationStepDeg={}), nothing to do",
            shrinkFactor, params.rotationStepDeg );
        return;
    }

    // Per-curve `tangent` is the in-plane perpendicular to `radial`, aligned with the
    // direction of the arch scalar growth at the curve's p[0]. Pre-computing it once keeps
    // the per-iteration inner loop cheap and guarantees a stable sign.
    const MR::Vector3f occNorm =
        occlusalDirection.lengthSq() > 0.0f ? occlusalDirection.normalized() : MR::Vector3f( 0.0f, 0.0f, 1.0f );
    constexpr float kDirEps = 1e-6f;
    std::vector<MR::Vector3f> tangent( numCurves );
    for ( int i = 0; i < numCurves; ++i )
    {
        MR::Vector3f t = MR::cross( occNorm, baselines[i].radial );
        const float lenSq = t.lengthSq();
        if ( lenSq > kDirEps * kDirEps )
        {
            t /= std::sqrt( lenSq );
            // tangentNorm may return a degenerate (0) vector near arch endpoints; only
            // orient by it when it actually has a direction to compare against.
            const MR::Vector3f archTan = archForm->tangentNorm( archForm->getClosestPoint( guideLines[i].p[0] ) );
            if ( archTan.lengthSq() > kDirEps * kDirEps && MR::dot( t, archTan ) < 0.0f )
                t = -t;
        }
        tangent[i] = t;
    }

    // Per-curve SHRINK scale (1.0 = unchanged, 0.0 = flat p[0]-p[3] segment) and ROTATE
    // angle in radians. Named with plural/suffix so the fact that they are per-curve
    // vectors, not scalars, is visible at the call sites.
    std::vector<float> alphaScales( numCurves, 1.0f );
    std::vector<float> thetaAngles( numCurves, 0.0f );

    auto apply = [&]( int i )
    {
        const float c = std::cos( thetaAngles[i] );
        const float s = std::sin( thetaAngles[i] );
        const MR::Vector3f dir = baselines[i].radial * c + tangent[i] * s;
        guideLines[i].p[1] = baselines[i].center1 + dir * ( baselines[i].len1 * alphaScales[i] );
        guideLines[i].p[2] = baselines[i].center2 + dir * ( baselines[i].len2 * alphaScales[i] );
    };

    auto archCoordOfProjected = [&]( const MR::Vector3f& pt ) -> float
    {
        auto in2d = to2dim( toOccPlaneXf( pt ) );
        MR::Vector3f onPlane = fromOccPlaneXf( MR::Vector3f( in2d.x, in2d.y, 0.0f ) );
        return archForm->getClosestPoint( onPlane );
    };

    // Reusable per-iteration buffers. S[k][t] = archCoord of sample at intermediate t for
    // curve `begin + k`. sumDelta[i] accumulates (actualRank - expectedRank) over all
    // t samples and is the signed, multi-neighbour-aware nudge direction for curve i:
    // positive means the curve is too far toward +s (push backward), negative toward -s.
    std::vector<std::vector<float>> S( numFrontVerts, std::vector<float>( numTSamples, 0.0f ) );
    std::vector<int> sumDelta( numCurves, 0 );

    // Scratch storage for rank detection, reused every iteration/side.
    std::vector<int> active;
    std::vector<int> order;
    std::vector<int> rankOf;
    std::vector<float> activeS;

    for ( int iter = 0; iter < maxIterations; ++iter )
    {
        std::fill( sumDelta.begin(), sumDelta.end(), 0 );
        bool anyViolation = false;

        for ( int side = 0; side < 2; ++side )
        {
            const int begin = ( side == 0 ) ? 0 : backStart;
            const bool isFront = ( side == 0 );

            // Sample s(t) for every curve on this side at intermediate parameter values.
            for ( int k = 0; k < numFrontVerts; ++k )
            {
                const int ci = begin + k;
                for ( int ti = 0; ti < numTSamples; ++ti )
                {
                    const float t = float( ti + 1 ) / float( numTSamples + 1 );
                    S[k][ti] = archCoordOfProjected( guideLines[ci].getPoint( t ) );
                }
            }

            // Build list of "active" representatives. When two neighbouring curves share
            // their base endpoint p[3] within mergedEps we treat them as one merged
            // cluster and keep only the leftmost one; the rest are allowed to crowd
            // freely near that merge point without counting as monotonicity violators.
            active.clear();
            for ( int k = 0; k < numFrontVerts; ++k )
            {
                if ( k > 0 )
                {
                    const int ci = begin + k;
                    const int ciPrev = begin + k - 1;
                    if ( ( guideLines[ci].p[3] - guideLines[ciPrev].p[3] ).length() < mergedEps )
                        continue;
                }
                active.push_back( k );
            }
            const int nActive = (int)active.size();
            if ( nActive < 2 )
                continue;

            order.resize( nActive );
            rankOf.resize( nActive );
            activeS.resize( nActive );

            // For every intermediate t: sort active curves by s, compare each curve's
            // actual rank to the expected one (= its position in the active list for
            // front, reversed for back). The signed delta tells us by how many neighbours
            // the curve overshot/undershot, so the cascade moves all affected curves at
            // once instead of only the (i, i+1) pair that happens to be adjacent.
            for ( int ti = 0; ti < numTSamples; ++ti )
            {
                for ( int a = 0; a < nActive; ++a )
                    activeS[a] = S[active[a]][ti];

                std::iota( order.begin(), order.end(), 0 );
                // stable_sort so that curves with identical arch coords keep their
                // original index order -- otherwise ties would be assigned arbitrary
                // ranks and flagged as phantom violators with delta = +-1.
                std::stable_sort( order.begin(), order.end(), [&]( int a, int b ) { return activeS[a] < activeS[b]; } );

                for ( int r = 0; r < nActive; ++r )
                    rankOf[order[r]] = r;

                for ( int a = 0; a < nActive; ++a )
                {
                    const int expected = isFront ? a : ( nActive - 1 - a );
                    const int delta = rankOf[a] - expected;
                    if ( delta != 0 )
                    {
                        const int ci = begin + active[a];
                        sumDelta[ci] += delta;
                        anyViolation = true;
                    }
                }
            }
        }

        if ( !anyViolation )
            break;

        bool anyAdjusted = false;
        // Magnitude of the rotation nudge grows with the number of neighbours the curve
        // has overshot -- a single pair violation gives sumDelta ~= numTSamples, hence the
        // normalization. Capped so one pass cannot swing through more than ~3 steps.
        const float deltaNorm = 1.0f / float( numTSamples );
        constexpr float magnitudeCap = 3.0f;
        for ( int i = 0; i < numCurves; ++i )
        {
            if ( sumDelta[i] == 0 )
                continue;

            bool changed = false;

            if ( shrinkOn && alphaScales[i] > minAlpha )
            {
                const float newAlpha = std::max( minAlpha, alphaScales[i] * shrinkFactor );
                if ( newAlpha != alphaScales[i] )
                {
                    alphaScales[i] = newAlpha;
                    changed = true;
                }
            }

            if ( rotateOn )
            {
                // sumDelta > 0 means rank > expected, i.e. the curve slid too far in +s
                // along the arch -- push it back toward -s, i.e. decrement theta.
                const float sgn = sumDelta[i] > 0 ? -1.0f : +1.0f;
                const float mag =
                    std::min( magnitudeCap, std::max( 1.0f, std::abs( float( sumDelta[i] ) ) * deltaNorm ) );
                const float proposed = thetaAngles[i] + sgn * rotationStepRad * mag;
                const float clamped = std::clamp( proposed, -maxRotationRad, maxRotationRad );
                if ( clamped != thetaAngles[i] )
                {
                    thetaAngles[i] = clamped;
                    changed = true;
                }
            }

            // Skip the Bezier re-eval when both knobs are already clamped -- the result
            // would be identical to the current p[1]/p[2].
            if ( changed )
            {
                apply( i );
                anyAdjusted = true;
            }
        }

        // Nothing movable left (every offender already at minAlpha and/or at max |theta|):
        // further iterations cannot reduce the conflict, let downstream smoothing handle it.
        if ( !anyAdjusted )
            break;
    }
}

namespace
{

// Ring indices a tooth occupies on one side: its own margin block plus the interproximal
// blocks on either side of it. "Absent tooth" means the gap slices that lean on its margin go
// away with it, so the bridge runs from neighbour margin to neighbour margin. neighbourReach
// pushes the span that many margin slices further into each neighbour.
void markToothWithAdjacentGaps(
    std::vector<bool>& skipCurve, const int marginBlockStart, const int sideBegin, const int sideEnd,
    const int neighbourReach, const RingLayout& layout )
{
    const int gapSize = layout.teethGapGridXResolution - 2;
    // clamped to the side as well as to the ring: a span must not leak onto the other traversal
    markRingRange(
        skipCurve, std::max( sideBegin, marginBlockStart - gapSize - neighbourReach ),
        std::min( sideEnd, marginBlockStart + layout.marginGridResolution.x + gapSize + neighbourReach ) );
}

} // namespace

std::vector<bool> markCrowdedSlices(
    const std::vector<bool>& skipBuccalTooth, const std::vector<bool>& skipLingualTooth,
    const int neighbourSlicesToSkip, const RingLayout& layout )
{
    const int toothCount = layout.toothCount;
    std::vector<bool> skipCurve( std::max( layout.totalCurves, 0 ), false );
    if ( (int)skipBuccalTooth.size() != toothCount || (int)skipLingualTooth.size() != toothCount )
    {
        Logs::warn(
            "markCrowdedSlices: flags {}/{} do not match {} teeth", skipBuccalTooth.size(), skipLingualTooth.size(),
            toothCount );
        return skipCurve;
    }

    // Leave at least one margin slice on each neighbour: it is the anchor the bridge runs to.
    const int neighbourReach = std::clamp( neighbourSlicesToSkip, 0, layout.marginGridResolution.x - 1 );
    if ( neighbourReach != neighbourSlicesToSkip )
    {
        Logs::warn(
            "markCrowdedSlices: neighbourSlicesToSkip {} exceeds the margin block, clamped to {}",
            neighbourSlicesToSkip, neighbourReach );
    }

    const int blockSize = layout.blockSize();
    const int numFrontVerts = layout.numFrontVerts();
    const int backStart = layout.backStart();
    for ( int tooth = 0; tooth < toothCount; ++tooth )
    {
        if ( skipBuccalTooth[tooth] )
            markToothWithAdjacentGaps( skipCurve, tooth * blockSize, 0, numFrontVerts, neighbourReach, layout );
        if ( skipLingualTooth[tooth] )
        {
            // the back side is indexed right to left, so tooth `t` sits at back position N-1-t
            const int backBlockStart = backStart + ( toothCount - 1 - tooth ) * blockSize;
            markToothWithAdjacentGaps(
                skipCurve, backBlockStart, backStart, backStart + numFrontVerts, neighbourReach, layout );
        }
    }
    return skipCurve;
}

void bridgeCrowdedSlices(
    std::vector<std::vector<MR::Vector3f>>& layerSamples, const std::vector<bool>& skipCurve,
    const CrowdedSliceBridgeParams& params, const RingLayout& layout )
{
    if ( layerSamples.size() < 3 )
    {
        Logs::warn( "bridgeCrowdedSlices: {} layers, need at least 3 to bridge", layerSamples.size() );
        return;
    }

    const int numLayers = (int)layerSamples.size();
    const int numCurves = (int)layerSamples[0].size();
    if ( numCurves != layout.totalCurves || (int)skipCurve.size() != numCurves )
    {
        Logs::warn(
            "bridgeCrowdedSlices: layout mismatch, curves {} vs {}, mask {}", numCurves, layout.totalCurves,
            skipCurve.size() );
        return;
    }

    const float rampEndT = std::max( params.bridgeRampEndT, 1e-3f );

    int runStart = 0;
    while ( runStart < numCurves )
    {
        if ( !skipCurve[runStart] )
        {
            ++runStart;
            continue;
        }
        int runEnd = runStart;
        while ( runEnd + 1 < numCurves && skipCurve[runEnd + 1] )
            ++runEnd;

        const int left = runStart - 1;
        const int right = runEnd + 1;
        // A flagged tooth is never the first or the last one, so a run always has kept slices on
        // both sides; bail out rather than wrapping the ring if that ever stops holding.
        if ( left < 0 || right >= numCurves )
        {
            Logs::warn(
                "bridgeCrowdedSlices: skipped run [{}, {}] touches the ring seam, left as is", runStart, runEnd );
            runStart = runEnd + 1;
            continue;
        }

        Logs::debug(
            "bridgeCrowdedSlices: bridging slices [{}, {}] between {} and {} ({})", runStart, runEnd, left, right,
            params.useHardBridge ? "hard" : "ramped" );

        for ( int layer = 1; layer + 1 < numLayers; ++layer )
        {
            const float t = float( layer ) / float( numLayers - 1 );
            const float upWeight = params.useHardBridge ? 1.f : std::clamp( t / rampEndT, 0.f, 1.f );
            const float downWeight = std::clamp( ( 1.f - t ) / rampEndT, 0.f, 1.f );
            const float weight = upWeight * downWeight;
            if ( weight <= 0.f )
                continue;

            std::vector<MR::Vector3f>& ring = layerSamples[layer];
            for ( int idx = runStart; idx <= runEnd; ++idx )
            {
                const float ratio = float( idx - left ) / float( right - left );
                const MR::Vector3f bridged = lerp( ring[left], ring[right], ratio );
                ring[idx] = lerp( ring[idx], bridged, weight );
            }
        }

        runStart = runEnd + 1;
    }
}

} // namespace FakeGingivaAdditionalProcessing
