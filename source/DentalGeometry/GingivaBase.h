#pragma once

// NB: do NOT include "exports.h" here -- this header sits on GenerateGingiva.h's include chain,
// which is consumed outside DentalGeometry.dll. See the note at the top of
// FakeGingivaAdditionalProcessing.h for what re-entering exports.h from that path breaks.

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRVector2.h"
#include "MRMesh/MRVector3.h"

#include <functional>
#include <vector>

// Construction of the gingiva base -- the bottom ring the wall descends to. Kept apart from the
// wall generator so a different gingiva model can reuse it: the base only needs the arch anchors
// and the top ring, and knows nothing about how the wall between them is built.
namespace GingivaBase
{

// The flat ring of guide curves the base and the wall are laid out on: front, back and the two jaw-corner sides.
struct RingLayout
{
    // clang-format off
    int toothCount{};                       // number of margins (N)
    MR::Vector2i marginGridResolution{};    // per-tooth grid resolution, x = rx, y = ry
    int teethGapGridXResolution{};          // gap resolution between adjacent teeth (gx)
    int totalCurves{};                      // curves in the ring
    // clang-format on

    // The layout of that many teeth, every resolution held at 2 at least.
    static RingLayout make( int toothCount, const MR::Vector2i& marginGridResolution, int teethGapGridXResolution );

    int blockSize() const { return marginGridResolution.x + teethGapGridXResolution - 2; }
    int numFrontVerts() const
    {
        return toothCount * marginGridResolution.x + ( toothCount - 1 ) * ( teethGapGridXResolution - 2 );
    }
    // The first slice of the back side: the corner it shares with the jaw-corner side before it.
    int backStart() const { return numFrontVerts() + marginGridResolution.y - 2; }
    // The grid getGridPointsFromContour lays the ring out on: the front side by the jaw-corner side.
    MR::Vector2i gridResolution() const { return { numFrontVerts(), marginGridResolution.y }; }
    // Points of the ring, each corner counted once.
    int ringSize() const { return 2 * numFrontVerts() + 2 * marginGridResolution.y - 4; }
    // The fake generator's rule for a margin slice, counted by position; the jaw-corner sides count as margins.
    bool isMarginSlice( const int sliceIdx ) const
    {
        const int frontSize = numFrontVerts();
        if ( sliceIdx < frontSize )
            return sliceIdx % blockSize() < marginGridResolution.x;
        const int backIdx = sliceIdx - backStart();
        if ( backIdx >= 0 && backIdx < frontSize )
            return backIdx % blockSize() < marginGridResolution.x;
        return true;
    }
};

// The cubic Bezier a wall slice descends along from the margin to the base, as its two inner control points.
struct ProfileRatios
{
    float firstDepthRatio = 1.f / 3.f; // the first control point's share of the way from the margin to the base
    float firstOffsetRatio = 0.f; // its distance outwards from that way, in parts of the way's length
    float secondDepthRatio = 2.f / 3.f;
    float secondOffsetRatio = 0.f;
};

inline ProfileRatios lerp( const ProfileRatios& from, const ProfileRatios& to, const float share )
{
    return {
        .firstDepthRatio = MR::lerp( from.firstDepthRatio, to.firstDepthRatio, share ),
        .firstOffsetRatio = MR::lerp( from.firstOffsetRatio, to.firstOffsetRatio, share ),
        .secondDepthRatio = MR::lerp( from.secondDepthRatio, to.secondDepthRatio, share ),
        .secondOffsetRatio = MR::lerp( from.secondOffsetRatio, to.secondOffsetRatio, share ) };
}

// A gap slice eases the margin profile towards the straight way by 1 - gapSmoothingRate; a margin slice keeps it.
inline ProfileRatios profileOfSlice(
    const ProfileRatios& marginProfile, const float gapSmoothingRate, const bool isMarginSlice )
{
    return isMarginSlice ? marginProfile : lerp( ProfileRatios{}, marginProfile, gapSmoothingRate );
}

// The inner control points of the profile from top to bottom, bulging along outwards.
inline std::pair<MR::Vector3f, MR::Vector3f> makeProfileControls(
    const MR::Vector3f& top, const MR::Vector3f& bottom, const MR::Vector3f& outwards, const ProfileRatios& profile )
{
    const float height = MR::distance( top, bottom );
    // multiplied in the order the fake gingiva always used, so its points stay bit for bit
    return {
        MR::lerp( top, bottom, profile.firstDepthRatio ) + outwards * height * profile.firstOffsetRatio,
        MR::lerp( top, bottom, profile.secondDepthRatio ) + outwards * height * profile.secondOffsetRatio };
}

// One entry per margin grid, in arch order (left to right in top view, from the occlusal
// direction).
struct ToothAnchor
{
    MR::Vector3f center;
    MR::Vector3f buccalDir;
    // At least one side of this tooth was taken out of the wall shaping by the crowding pass.
    bool crowded = false;
};

struct Params
{
    float occlusalShift = 0.f; // base level along the occlusal direction
    float width = 0.f; // width of the base shape, must be positive
    float lingualShift = 0.f; // amount of base shift in the lingual direction
    float terminalTaperedShift = 0.f; // added to lingualShift, but fading out to none at the first and the last tooth
    MR::Vector2i marginGridResolution = MR::Vector2i( 6, 6 );
    int teethGapGridXResolution = 6;
    // Heavy-crowding corrections. Both are no-ops while no tooth is marked crowded, and both
    // must run here rather than on the finished ring: GingivaGenerator derives the guide-curve
    // radial normals from the base points, so a kink left in place propagates into the walls.
    bool relaxCrowdedCenters = false;
    bool evenOutCrowdedSpans = false;
};

// Builds the base ring: one point per ring slice, in the same order as ringTopPoints.
// skipCurve marks the ring slices the crowding pass bridges over; it may be empty when there is
// nothing to correct. Returns an empty contour when the inputs do not line up.
MR::Contour3f buildBaseRing(
    const std::vector<ToothAnchor>& teethAlongArch, const std::vector<MR::Vector3f>& ringTopPoints,
    const std::vector<bool>& skipCurve, const Params& params, const MR::AffineXf3f& toOccPlaneXf,
    const MR::AffineXf3f& fromOccPlaneXf );

// Pulls the arch-order tooth centers of crowded teeth onto the chord between their nearest
// unflagged neighbours. The base contour is an offset shell around this polyline, so a tooth
// displaced out of the arch puts a corner in it that no amount of respacing can remove.
// Exposed for reuse and testing; buildBaseRing applies it on its own copy of the centers, so the
// caller's per-tooth buccal directions stay untouched.
void relaxCrowdedBaseCenters( MR::Contour2f& centers, const std::vector<bool>& crowdedTooth );

// Evens out the per-segment top-ring spacings inside every bridged span, preserving each span's
// total so the four sides still add up. The base grid inherits its spacing from these values, so
// inside a notch the base points bunch up and the base ring kinks.
void evenOutBridgedSpanSpacings( std::vector<float>& segmentLengths, const std::vector<bool>& skipCurve );

// Frame the base is built in: occlusal direction along z, origin at the given point.
MR::AffineXf3f makeFromOccPlaneXf( const MR::Vector3f& occlusalDir, const MR::Vector3f& occlusalPlanePoint );

// The contour points hit by rays from the first and last tooth: buccal first, buccal last, lingual last, lingual first.
std::array<int, 4> findArchPivots(
    const MR::Polyline2& contour, const MR::Vector2f& firstCenter, const MR::Vector2f& firstBuccalDir,
    const MR::Vector2f& lastCenter, const MR::Vector2f& lastBuccalDir );

// The direction along the arch, projected onto the occlusal plane and turned by +90 degrees in it; unit length.
MR::Vector3f turnInOcclusalPlane(
    const MR::Vector3f& alongArch, const MR::AffineXf3f& toOccPlaneXf, const MR::AffineXf3f& fromOccPlaneXf );

// Per tooth of an arch-ordered run, the local run of the arch turned by +90 degrees about the occlusal
// direction: buccal or lingual depends only on which way the run is ordered.
std::vector<MR::Vector3f> computeBuccalDirections(
    const std::vector<MR::Vector3f>& orderedCenters, const MR::AffineXf3f& toOccPlaneXf,
    const MR::AffineXf3f& fromOccPlaneXf );

// One anchor per centre of an arch-ordered run of teeth, buccal by computeBuccalDirections; none crowded.
std::vector<ToothAnchor> makeToothAnchors(
    const std::vector<MR::Vector3f>& orderedCenters, const MR::AffineXf3f& toOccPlaneXf,
    const MR::AffineXf3f& fromOccPlaneXf );

// Walks a closed contour between four pivot indices and lays out a resolution.x by resolution.y
// ring of points on it. stepRatio optionally scales the step taken at each position, which is how
// the base ring inherits the spacing of the ring above it. Also used to prepare the margin grids.
std::vector<MR::Vector3f> getGridPointsFromContour(
    const MR::Contour3f& contour, const int* pivotIds, const MR::Vector2i& resolution,
    const std::function<float( int pos )>& stepRatio = {} );

} // namespace GingivaBase
