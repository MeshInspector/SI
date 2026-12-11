#pragma once
#include "exports.h"

#include "IGingivaDeformer.h"

#include "Geometry/GingivaWallBuilder.h"

#include "Utils/Reflection.h"

namespace DataModel
{

// How the hole under a crown is triangulated before it is split and smoothed.
enum class UnderToothFillMetric
{
    Circumscribed,
    Universal,
    ComplexFill,
    MaxDihedral
};

// How the patch under a crown is shaped once split.
enum class UnderToothSmoothing
{
    Harmonic, // a membrane pulled tight over the hole, then relaxed
    Curvature, // the curvature carried on from the surface around, then relaxed
    RelaxOnly
};

struct UnderToothParams
{
    float maxEdgeLen = 0.7f; // mm; the patch under a crown is split until no edge is longer; 0 off
    int maxEdgeSplits = 1000; // cap on the splits of one patch
    int relaxIterations = 20; // smoothing of the patch freshly filled under a crown
    UnderToothFillMetric fillMetric = UnderToothFillMetric::MaxDihedral; // triangulation of the hole
    UnderToothSmoothing smoothing = UnderToothSmoothing::Harmonic; // shaping of the split patch

    MLHELPERS_REFLECTED( ( maxEdgeLen )( maxEdgeSplits )( relaxIterations )( fillMetric )( smoothing ) )
};

// How a cut is filled anew; the rim of the cut never moves, whatever is set here.
struct CutFillParams
{
    UnderToothFillMetric metric = UnderToothFillMetric::Universal; // triangulation of the hole
    float edgeLength =
        1.f; // mm the fill is split down to; a cut mostly under a crown takes the patches' edge if longer
    bool splitsRim = true; // the rim edges are split too, where the face behind them is in the zone or a crown
    bool harmonic = false; // a membrane is pulled over the hole before the relax
    float flipDeviationFactor = 0.1f; // a flip may lift the fill by at most this many target edges
    float flipAngleDeg = 30.f; // a flip may turn the fill by at most this many degrees
    bool followsCurvature = false; // the fill continues the curvature round the cut instead of being relaxed flat

    bool operator==( const CutFillParams& ) const = default;

    MLHELPERS_REFLECTED( ( metric )( edgeLength )( splitsRim )( harmonic )( flipDeviationFactor )( flipAngleDeg )(
        followsCurvature ) )
};

struct SaddleParams
{
    float crownClearance = 0.3f; // mm the middle of the saddle keeps from both teeth
    float minSag = 0.2f; // mm the middle hangs at least below the straight line between the papilla tips
    float maxSag = 0.75f; // mm it hangs at most

    MLHELPERS_REFLECTED( ( crownClearance )( minSag )( maxSag ) )
};

// The scan where the ring of one crown passes into the next one's, which the scanner barely sees.
struct ScanCleanupParams
{
    bool enabled = true; // clean the scan around each such place
    float radius = 1.5f; // mm around each such place that gets cleaned
    bool removeSelfIntersections = true; // drop the self-intersecting faces there
    int openingHops = 2; // shrink and expand there by this many hops; what was thinner does not come back
    float papillaTrimWidth = 0.2f; // mm; the scan narrower than this between two crown rings is cut off; 0 off

    MLHELPERS_REFLECTED( ( enabled )( radius )( removeSelfIntersections )( openingHops )( papillaTrimWidth ) )
};

struct SpikeRemovalParams
{
    bool enabled = true; // relax the tips of spikes on the scan before anything is filled
    float minSumAngleDeg = 300.f; // angles at a vertex add up to less: a spike tip; 360 is flat
    int iterations = 10; // rounds of finding the tips and relaxing them
    bool everywhere = false; // the whole scan, not only within the cleanup radius of the gaps

    MLHELPERS_REFLECTED( ( enabled )( minSumAngleDeg )( iterations )( everywhere ) )
};

// The bridges that split a hole two crowns share, so that each crown's hole is filled on its own.
struct BridgeParams
{
    bool enabled = true; // bridge the black triangle between two touching crowns
    bool saddles = true; // hang the bridge as a saddle between the two teeth instead of a straight line
    bool junctions = true; // a hole three crowns share is split by two saddles from the papilla between
    SaddleParams saddle;

    MLHELPERS_REFLECTED( ( enabled )( saddles )( junctions )( saddle ) )
};

// Where the part built behind a terminal tooth meets the scan.
struct TerminalSeamParams
{
    int smoothHops = 5; // hops either side of the seam that get smoothed; 0 off
    int relaxIterations = 10; // relax iterations over that band
    float capEndBlend = 2.5f; // mm along the cap over which its ends are bent onto the ends of the crown ring; 0 off

    MLHELPERS_REFLECTED( ( smoothHops )( relaxIterations )( capEndBlend ) )
};

// Pushes the wall of the zero stage off the roots it stands in: the wall is built, so nothing of the scan is lost.
struct WallRootClearanceParams
{
    bool enabled = true;
    float minClearance = 0.4f; // mm of wall kept over a root
    float rimTaper = 1.f; // mm from the wall's rims, which stay put, over which that clearance grows from nothing
    float spreadRadius = 2.f; // mm along the wall a push is spread over
    int iterations = 3; // push-and-spread rounds
    float edgeLength = 0.5f; // mm the wall is split to where it is pushed, so it bends round a root, not in facets

    MLHELPERS_REFLECTED( ( enabled )( minClearance )( rimTaper )( spreadRadius )( iterations )( edgeLength ) )
};

struct WallShapeParams
{
    float emergenceBlendWidth = 4.f; // mm from a margin over which the wall turns from the fake profile
    float tangentScale = 0.6f; // the wall's starting tangent against its height; 0 gives a straight wall
    float tangentSmoothRadius = 3.f; // mm along the trimline over which the wall's starting directions are averaged
    GingivaWallBuilder::WallParams grid{
        .verticalResolution = 16,
        .smoothingPasses = 2,
        .ringSmoothing = { .iterations = 6, .factor = 0.5f, .keepVolume = false } };
    float edgeLengthRatio = 2.f; // wall edges up to this many times the scan's average; 0 keeps the grid
    float decimationMaxError = 0.1f; // mm the decimated wall may depart from the grid
    float baseCutClearance = 0.01f; // mm above the base plane the scan running lower is cut off at
    float automaticBaseShiftReach = 4.f; // mm either way the base's extra lingual shift is fitted within; 0 adds none
    bool keepTerminalTeethUnshifted = true; // that extra shift fades out to none at the first and the last tooth
    WallRootClearanceParams rootClearance;

    MLHELPERS_REFLECTED( ( emergenceBlendWidth )( tangentScale )( tangentSmoothRadius )( grid )( edgeLengthRatio )(
        decimationMaxError )( baseCutClearance )( automaticBaseShiftReach )( keepTerminalTeethUnshifted )( rootClearance ) )
};

// How the zero stage of a real gingiva is built: everything but the base ring, which comes from the fake gingiva so
// that both models print the same bottom.
// The whole scan repaired before it is cut, the crown rings kept.
struct ScanRepairParams
{
    bool enabled = true; // cut out the scan's tunnels and self-intersections and fill the holes they leave
    float maxTunnelLength = 5.f; // mm; a tunnel whose shortest loop round it is shorter is cut through; 0 none
    int expandHops = 1; // hops the self-intersecting faces are widened by before they are cut out

    MLHELPERS_REFLECTED( ( enabled )( maxTunnelLength )( expandHops ) )
};

// How the crown rings on the scan are smoothed and set back into their teeth before anything is filled.
struct MarginCorrectionParams
{
    bool enabled = true; // smooth the rings
    int smoothIterations = 20; // Taubin passes along each ring, which smooth it without shrinking it
    float maxShift = 0.3f; // mm a ring vertex moves at most
    float blendRadius = 1.5f; // mm along the scan from the ring over which its shift fades out
    float toothClearance = 0.05f; // mm the ring is set into its tooth, and the gingiva round it kept outside
    float neighbourFade = 1.f; // mm from another tooth's ring over which a ring's shift grows from none; 0 off

    MLHELPERS_REFLECTED( ( enabled )( smoothIterations )( maxShift )( blendRadius )( toothClearance )(
        neighbourFade ) )
};

struct ZeroStageParams
{
    ScanRepairParams repair;
    ScanCleanupParams cleanup;
    SpikeRemovalParams spikes;
    BridgeParams bridges;
    UnderToothParams underTooth;
    TerminalSeamParams terminalSeam;
    WallShapeParams wall;
    int interproximalOverlapHops = 8; // expansion at which two tooth areas count as touching
    float socketRadius = 3.f; // mm from its ring the gingiva smoothed for a missing tooth reaches; 0 its patch alone
    int surfaceRelaxIterations = 0; // relax passes over the cut scan, its margins and cut edge held; 0 off
    MarginCorrectionParams marginCorrection;

    MLHELPERS_REFLECTED( ( repair )( cleanup )( spikes )( bridges )( underTooth )( terminalSeam )( wall )(
        interproximalOverlapHops )( socketRadius )( surfaceRelaxIterations )( marginCorrection ) )
};

// Tuning of the deformers that follow the teeth, and of what is done to every stage they give.
struct DeformerParams
{
    // Re-solves where the deformation folded or stretched the gingiva.
    struct Untangle
    {
        bool enabled = true;
        float maxTurnDeg = 90.f; // a face turned further than this from its zero-stage normal is folded
        float maxStretch = 3.f; // an edge longer or shorter than this many times its zero-stage length is bad
        int expandHops = 3; // hops the bad faces are widened by before the re-solve
        int relaxIterations = 5; // relax iterations after the re-solve

        bool operator==( const Untangle& ) const = default;

        MLHELPERS_REFLECTED( ( enabled )( maxTurnDeg )( maxStretch )( expandHops )( relaxIterations ) )
    };

    // Pushes the gingiva back off the roots the teeth carried into it.
    struct RootClearance
    {
        bool enabled = true;
        float minClearance = 0.4f; // mm of gingiva kept over a root, unless the zero stage had less
        float marginTaper = 1.f; // mm from a crown margin over which that clearance grows from nothing
        float spreadRadius = 2.f; // mm along the surface a push is spread over
        int iterations = 3; // push-and-spread rounds

        bool operator==( const RootClearance& ) const = default;

        MLHELPERS_REFLECTED( ( enabled )( minClearance )( marginTaper )( spreadRadius )( iterations ) )
    };

    // Lifts what the deformation carried under the base plane back above it.
    struct BaseClearance
    {
        bool enabled = true;
        float clearance = 0.01f; // mm above the base plane a sunk vertex is lifted to
        float spreadRadius = 1.5f; // mm along the surface the lift fades out over
        int smoothingIterations = 20; // relax iterations over the lifted region

        bool operator==( const BaseClearance& ) const = default;

        MLHELPERS_REFLECTED( ( enabled )( clearance )( spreadRadius )( smoothingIterations ) )
    };

    // Cuts out what the deformation spoilt around the teeth and fills the holes anew.
    struct Cleanup
    {
        bool refillLongEdges = true; // cut the faces the deformation stretched far out of the collar
        float longEdgeFactor = 3.f; // an edge this many times its zero-stage length and the collar's mean edge
        bool fixSelfIntersections = true; // cut the collar faces the deformation made cross others
        bool leaveSelfIntersectionCutsOpen = false; // debugging: on screen those cuts stay holes, not filled anew
        int expandHops = 2; // hops the cut-out faces are widened by before they are filled anew
        int stripHops = 2; // a strip narrower than twice this many hops left beside a cut goes with it
        bool cutLongStripsAtMissingTeeth = true; // at a tooth the stage has not got, a thin strip goes however long
        int passes = 3; // with fixSelfIntersections: passes while the fills still cross the gingiva
        float spikeAngle = 120.f; // with fixSelfIntersections: faces newly turned further apart, deg; 0 off
        CutFillParams cutFill;
        int refillRelaxIterations = 20; // smoothing of a cut filled anew and of a patch under a crown filled anew
        bool keepsMargin = true; // a cut is split at the crown rings and each side filled on its own, the rings kept
        bool cutsOuterGingiva = true; // a crossing or a spike cuts the outer surface too, not only what is behind it

        bool operator==( const Cleanup& ) const = default;

        MLHELPERS_REFLECTED( ( refillLongEdges )( longEdgeFactor )( fixSelfIntersections )(
            leaveSelfIntersectionCutsOpen )( expandHops )( stripHops )( cutLongStripsAtMissingTeeth )( passes )(
            spikeAngle )( cutFill )( refillRelaxIterations )( keepsMargin )( cutsOuterGingiva ) )
    };

    // Smooths the gingiva an extracted tooth leaves, on the stages it is missing from.
    struct Sockets
    {
        bool enabled = true;
        float blendWidth = 2.f; // mm from the gingiva that stays over which that smoothing fades in
        int relaxIterations = 25; // relax iterations over a smoothed socket
        bool smoothCutLine = true; // that smoothing crosses the cutting line; the wall is laid anew under it
        float wallReach = 2.f; // mm down the wall from the cutting line its membrane is free

        bool operator==( const Sockets& ) const = default;

        MLHELPERS_REFLECTED( ( enabled )( blendWidth )( relaxIterations )( smoothCutLine )( wallReach ) )
    };

    float distalAnchorOffset = 2.5f; // mm behind the last tooth's margin where the gingiva held in place begins
    bool cutLineFollowsTeeth = true; // the surface is solved down the wall to the base, so the cutting line moves too
    int arapRounds = 3; // rounds of the arap deformer, each fitting the rotations and then solving the positions
    float baseSmoothingRadius = 4.f; // mm along the base ring the teeth's pull on it is blended over; 0 off
    bool relayUnderTooth = true; // lay each patch under a crown out again over its moved ring, topology kept
    UnderToothFill underToothFill = UnderToothFill::Moved; // what a stage has under the crowns
    Untangle untangle;
    RootClearance rootClearance;
    BaseClearance baseClearance;
    Cleanup cleanup;
    Sockets sockets;

    bool operator==( const DeformerParams& ) const = default;

    MLHELPERS_REFLECTED( ( distalAnchorOffset )( cutLineFollowsTeeth )( arapRounds )( baseSmoothingRadius )(
        relayUnderTooth )( underToothFill )( untangle )( rootClearance )( baseClearance )( cleanup )( sockets ) )
};

// The zero stage settings of technical.Plugins.RealGingiva.zeroStage.
[[nodiscard]] DATAMODEL_API ZeroStageParams loadZeroStageParams();
// The deformers' tuning of technical.Plugins.RealGingiva.deformation.tuning.
[[nodiscard]] DATAMODEL_API DeformerParams loadDeformerParams();

} // namespace DataModel
