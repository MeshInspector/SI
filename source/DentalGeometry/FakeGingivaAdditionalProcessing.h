#pragma once

// NB: do NOT include "exports.h" here. This header is pulled in by GenerateGingiva.h which
// is consumed outside DentalGeometry.dll; re-entering exports.h from that path makes MSVS
// drop DENTALGEOMETRY_EXPORTS and every exported symbol in this DLL flips to dllimport,
// triggering C4273 "inconsistent dll linkage" across the whole library. The heuristic
// functions below are only called from GingivaGenerator inside the same DLL, so no API
// macro is needed on them. Same reasoning as the local redefinition in GenerateGingiva.h.

#include "GingivaBase.h"

#include "DataModel/FakeGingivaHeuristicsSettings.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRBezier.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRVector2.h"
#include "MRMesh/MRVector3.h"

#include <memory>

class IArchForm;

namespace FakeGingivaAdditionalProcessing
{

// Crowded-slice bridging parameters. See bridgeCrowdedSlices(). Unlike the two structs above
// these do not live in the heuristics config key: they are part of the shared
// DataModel::CrowdingGingivaSettings, which the gingiva params carry.
struct CrowdedSliceBridgeParams
{
    bool useHardBridge = false;
    float bridgeRampEndT = 0.35f;
};

using RingLayout = GingivaBase::RingLayout;

// Per-curve snapshot of the Bezier offsets taken right after the generator built the
// control points. enforceArchMonotonicProjections() uses the radial direction plus the
// scalar offset lengths to recompute p[1] and p[2] as
//     dir(theta)   = cos(theta) * radial + sin(theta) * tangent
//     p[k]         = center_k + dir(theta) * len_k * alpha
// where `tangent` is derived from the occlusal-plane normal and the archForm tangent at
// runtime. `alpha` starts at 1 and shrinks, `theta` starts at 0 and rotates.
struct CurveBaseline
{
    MR::Vector3f center1; // lerp(p[0], p[3], z-ratio used for p[1])
    MR::Vector3f center2; // lerp(p[0], p[3], z-ratio used for p[2])
    MR::Vector3f radial; // unit outward direction in occlusal plane (same as the original `normal`)
    float len1 = 0.0f; // signed scalar offset of p[1] along `radial`
    float len2 = 0.0f; // signed scalar offset of p[2] along `radial`
};

// ============================================================================
// smoothLayerRings
// ----------------------------------------------------------------------------
// Applies Laplacian-like lateral smoothing to each intermediate wall layer ring.
// For every vertex j of an intermediate ring the update rule is
//     layer[j] := lerp( layer[j], 0.5 * ( layer[prev] + layer[next] ), factor )
// and is applied `iterations` times. The first (margin, t=0) and last (base, t=1)
// rings are always pinned. The caller decides whether to invoke the function at
// all (gated by Toggles::smoothLayerRings).
//
// Parameter effects:
//   iterations    More iterations produce a smoother ring but flatten features
//                 (sharp tooth-gap transitions) more aggressively.
//   factor        Step weight per iteration in [0, 1]. 1.0 moves each vertex
//                 fully to the midpoint of its neighbours, 0.5 halves the
//                 displacement, 0.0 is a no-op.
//   skipLastTeeth When true the entire "around-the-last-tooth" corner ring is
//                 held fixed. The corner ring spans the margin curves of the
//                 first and last physical teeth on both front and back plus
//                 the jaw-side (right and left) curves that connect buccal and
//                 lingual behind them. This prevents the smoothing from
//                 dragging the terminal-tooth outline sideways.
//   keepVolume    Volume-preserving variant (analogue of MR::relaxKeepVolume).
//                 After computing the per-vertex displacement D_j = smooth(j)
//                 - p_j from the original neighbours, each vertex also
//                 receives a back-correction -(D_prev + D_next) / 2 from its
//                 two horizontal neighbours. This cancels the average drift
//                 toward the ring's centroid that plain laplacian smoothing
//                 introduces, so the ring keeps its overall size and only
//                 local bumps flatten out. Skipped vertices do not emit or
//                 receive a correction. The back-correction turns the
//                 iteration into a bi-laplacian whose highest-frequency mode
//                 stops dying out monotonically for `factor > 0.25` and
//                 diverges past 0.5; smoothLayerRings clamps the effective
//                 factor at 0.25 when keepVolume is on.
// ============================================================================
void smoothLayerRings(
    std::vector<std::vector<MR::Vector3f>>& layerSamples, const SmoothLayerRingsParams& params,
    const RingLayout& layout );

// ============================================================================
// enforceArchMonotonicProjections
// ----------------------------------------------------------------------------
// Iteratively nudges the lateral Bezier offsets of every guide curve so that
// the occlusal-plane projection of the curves advances monotonically along
// the archForm scalar coordinate on the front and back sides. The caller
// decides whether to invoke the function at all (gated by
// Toggles::archMonotonic).
//
// For each side (front, back), each iteration samples every curve at
// `numTSamples` intermediate parameter values, computes
//     s_i(t) = archForm->getClosestPoint( projectOntoOccPlane( curve_i(t) ) )
// and checks, for each neighbouring pair (i, i+1), that s advances in the
// expected direction -- strictly increasing along the front (which is
// indexed left-to-right along the arch) and strictly decreasing along the
// back (which is indexed right-to-left). Pairs whose base endpoints p[3]
// coincide within `mergedEps` are skipped so curves that were intentionally
// merged near the base can still cross there.
//
// For each offending curve the algorithm applies two moves per iteration,
// each of which can be disabled independently:
//
//   SHRINK -- alpha[i] (initially 1) is multiplied by `shrinkFactor`
//             (clamped from below by `minAlpha`). This linearly pulls p[1]
//             and p[2] back toward the straight p[0]-p[3] line. Setting
//             shrinkFactor = 1 turns shrinking off.
//
//   ROTATE -- theta[i] (initially 0) is incremented by `rotationStepDeg`
//             with a sign chosen so that the curve is pushed along the arch
//             toward the direction its neighbour expects it to be. The
//             curve is then rebuilt with
//                 dir = cos(theta) * radial + sin(theta) * tangent
//                 p[1,2] = center + dir * len * alpha
//             theta is clamped to +-`maxRotationDeg`. Setting
//             rotationStepDeg = 0 turns rotation off; at theta = +-90 deg
//             the curve's bulge lies along the arch rather than away from
//             it, so the sensible range is roughly 30..70 deg.
//
// When the same curve is marked as "too far forward" by one neighbour and
// "too far backward" by the other, the two rotation nudges cancel -- it
// stays put and the neighbours move around it. The shrink move, being a
// scalar, still applies.
//
// Cascading falls out of the iterative loop: if rotating curve i breaks its
// pair with i-1 on the next iteration, i-1 is marked as a violator and
// nudged in turn, and so on along the arch.
//
// No-op when archForm is null, baselines.size() mismatches guideLines.size(),
// or the ring layout is degenerate.
// ============================================================================
void enforceArchMonotonicProjections(
    std::vector<MR::CubicBezierCurve3f>& guideLines, const std::vector<CurveBaseline>& baselines,
    const MR::Vector3f& occlusalDirection, const MR::AffineXf3f& toOccPlaneXf, const MR::AffineXf3f& fromOccPlaneXf,
    const std::shared_ptr<IArchForm>& archForm, const ArchMonotonicParams& params, const RingLayout& layout );

// ============================================================================
// bridgeCrowdedSlices
// ----------------------------------------------------------------------------
// Takes a flagged tooth side out of the wall shaping entirely: on heavy crowding cases the
// margin of a tooth pushed out of the arch sits far too deep on its notched side, and every
// wall slice growing out of it drags the gingiva surface into the notch. For such a side the
// tooth is treated as ABSENT -- its slices, together with the interproximal slices on both
// sides of it, are replaced by a bridge between the nearest kept slices of the same side.
//
// The ring topology is fixed (slice 0 of every column is a margin-cap vertex glued to the
// crown), so a slice is not removed but re-shaped: for a bridged column j inside a run whose
// kept neighbours are `left` and `right`,
//     bridged_i = lerp( layer_i[left], layer_i[right], (j - left) / (right - left) )
//     layer_i[j] = lerp( layer_i[j], bridged_i, w(t) )
// with t = i / (numLayers - 1) the wall-height fraction. The weight is pinned to 0 at both
// ends -- at t = 0 so the gingiva stays glued to the crown margin, at t = 1 so it lands on
// the (already smooth) base ring and the bottom keeps no crease:
//     w(t) = up(t) * down(t),  down(t) = clamp( (1 - t) / bridgeRampEndT, 0, 1 )
//     up(t) = clamp( t / bridgeRampEndT, 0, 1 )   -- ramped bridge
//     up(t) = 1 for t > 0                         -- hard bridge (useHardBridge)
// The hard bridge leaves the notch in a single step right below the margin, which smooths the
// most but shows a visible ledge there; the ramped bridge trades some of that for a soft
// transition.
//
// The base ring itself is left alone here: it is already built kink-free by GingivaBase, which
// applies the same crowding corrections before the radial normals are derived from it. Fixing
// the bottom at this point would be too late for the walls.
//
// The caller passes the ring mask produced by markCrowdedSlices(); the generator needs the same
// mask earlier, while building the base, so it is built once and shared.
// ============================================================================
void bridgeCrowdedSlices(
    std::vector<std::vector<MR::Vector3f>>& layerSamples, const std::vector<bool>& skipCurve,
    const CrowdedSliceBridgeParams& params, const RingLayout& layout );

// Marks the ring indices that a flagged tooth side occupies: its own margin block, the
// interproximal blocks on either side of it, and `neighbourSlicesToSkip` further margin slices
// into each neighbour -- the slices closest to a flagged tooth sit on the shoulder of the notch
// and are often nearly as deep as the flagged ones. 0 stops at the interproximal blocks. The
// reach is clamped so at least one margin slice survives on each neighbour to anchor the bridge.
//
// skipBuccalTooth / skipLingualTooth are per-tooth flags in front-index order (left to right in
// top view), i.e. the same order as the margin grids handed to the generator.
std::vector<bool> markCrowdedSlices(
    const std::vector<bool>& skipBuccalTooth, const std::vector<bool>& skipLingualTooth, int neighbourSlicesToSkip,
    const RingLayout& layout );

} // namespace FakeGingivaAdditionalProcessing
