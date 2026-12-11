#pragma once

#include "exports.h"

#include "MRMesh/MRParabola.h"
#include "MRMesh/MRVector2.h"

#include <utility>
#include <vector>

// Key the arch approximation uses to recover the order its guide points walk along the arch.
enum class ArchPointOrdering
{
    ByDepth, // depth along the arch's back direction; degenerate on the front, where incisors share a depth
    ByPolarAngle, // angle off the back direction about a pole inside the arch
    ByToothIndex, // anatomical order as received, no geometry involved
    ByParabolaProjection, // arc length to the nearest point of a least-squares parabola fitted to all the points
    ByArchProjectionBezier3, // arc coordinate of an arch already fitted; unavailable while fitting one
};

// Orders the arch sides by one key, computed once over all the points of both sides.
// Not exported: it holds MeshLib types by value, and it is only used inside this library.
class ArchPointOrderer
{
public:
    ArchPointOrderer( ArchPointOrdering requested, const std::vector<MR::Vector2f>& allPoints );

    // Key actually in use: one the point set cannot support is downgraded to ByToothIndex.
    ArchPointOrdering effective() const { return effective_; }

    // Value a side sorts by, ascending; backToMedial says whether it walks from the back molar inwards.
    float walkKey( const MR::Vector2f& point, bool backToMedial ) const;
private:
    // One setup per key: true when the point set supports it, having stored what the key needs.
    bool setUpDepth_( const std::vector<MR::Vector2f>& allPoints );
    bool setUpPolarAngle_( const std::vector<MR::Vector2f>& allPoints );
    bool setUpToothIndex_( const std::vector<MR::Vector2f>& allPoints );
    bool setUpParabolaProjection_( const std::vector<MR::Vector2f>& allPoints );
    bool setUp_( ArchPointOrdering requested, const std::vector<MR::Vector2f>& allPoints );

    // One key per ordering, all growing along the walk direction so that every side sorts ascending.
    float depthKey_( const MR::Vector2f& point, bool backToMedial ) const;
    float polarAngleKey_( const MR::Vector2f& point, bool backToMedial ) const;
    float parabolaProjectionKey_( const MR::Vector2f& point, bool backToMedial ) const;
    // x of the point of parabola_ nearest to the given point, i.e. the foot of its normal.
    float parabolaFootX_( const MR::Vector2f& point ) const;

    ArchPointOrdering effective_ = ArchPointOrdering::ByToothIndex;
    MR::Vector2f pole_;
    MR::Parabola<float> parabola_;
};

// Walk order of arch-basis points as (key, input index), x < 0 side first; as given when the key does not apply.
GEOMETRY_API std::vector<std::pair<float, int>> orderArchPointsByWalkKey(
    const std::vector<MR::Vector2f>& archBasisPoints, ArchPointOrdering requested,
    ArchPointOrdering* outEffective = nullptr );
