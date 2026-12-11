#pragma once

#include "exports.h"

#include "DataModel/JawType.h"
#include "DataModel/ToothPairId.h"

// AffineXf3f is used complete below, so not MRAffineXf.h, which forward-declares the matrix and the vector
#include "MRMesh/MRAffineXf3.h"

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace DataModel
{
class JawPair;
class Tooth;
} // namespace DataModel

namespace StagingCollisions
{

struct StageCollision
{
    DataModel::ToothPairId toothPair;
    int stage = 0;
    float signedDistance = 0.f; // interproximal signed distance on the stage, IPR of the stage already subtracted
    float depth = 0.f; // how much deeper than the threshold the teeth penetrate, always positive
};

struct DetectParams
{
    JawType jawType = JawType::Unknown; // Unknown - both jaws
    bool parallel = true; // the cached path measures what it misses in parallel regardless
};

// mixes one hash value into the running seed (the boost hash_combine step)
inline void hashCombine( size_t& seed, size_t value )
{
    seed ^= value + 0x9e3779b97f4a7c15ull + ( seed << 6 ) + ( seed >> 2 );
}

// mixes the twelve components of an affine transform into the running seed
inline void hashCombine( size_t& seed, const MR::AffineXf3f& xf )
{
    for ( const float component :
          { xf.A.x.x, xf.A.x.y, xf.A.x.z, xf.A.y.x, xf.A.y.y, xf.A.y.z, xf.A.z.x, xf.A.z.y, xf.A.z.z, xf.b.x, xf.b.y,
            xf.b.z } )
        hashCombine( seed, std::hash<float>{}( component ) );
}

// Interproximal geometry already measured, keyed by the pair and the two poses, which is everything it depends on.
// The IPR is deliberately not in here: it is added where a distance is read, so no change to the IPR can leave an
// entry stale and no caller ever has to invalidate. Meant to live for one search, where the same poses are measured
// over and over while one tooth at a time moves.
struct ContactCache
{
    // the two teeth by identity, then the pose of each; ToothID stays unique for pontics and supernumerary teeth,
    // where the count is not bounded by the sixteen FDI positions of a jaw
    using Key = std::tuple<ToothID, ToothID, MR::AffineXf3f, MR::AffineXf3f>;

    struct KeyHash
    {
        size_t operator()( const Key& key ) const
        {
            size_t seed = 0;
            hashCombine( seed, std::hash<ToothID>{}( std::get<0>( key ) ) );
            hashCombine( seed, std::hash<ToothID>{}( std::get<1>( key ) ) );
            hashCombine( seed, std::get<2>( key ) );
            hashCombine( seed, std::get<3>( key ) );
            return seed;
        }
    };

    std::unordered_map<Key, float, KeyHash> distances;
};

// Signed distance between the two teeth in the two poses, before any IPR, taken from @p cache when it is there and
// stored when it is not. Add the IPR planned up to the stage you are asking about: TeethContacts::totalStageIPR.
// Empty when the distance could not be measured.
DENTALGEOMETRY_API std::optional<float> cachedContactGeometry(
    ContactCache& cache, const std::shared_ptr<DataModel::Tooth>& tooth,
    const std::shared_ptr<DataModel::Tooth>& nextTooth, const MR::AffineXf3f& toothXf,
    const MR::AffineXf3f& nextToothXf );

// Signed distance at or below which an interproximal contact counts as a collision (clinical.ValidIPContactLevel).
DENTALGEOMETRY_API float collisionThreshold();

// All colliding neighbor pairs over all stages, ordered by stage then by arch order.
// Uses the same pair set and the same criterion as the red cells of the staging table.
// @p jawPair supplies the geometry and the staging, but the IPR always comes from the active case, so these
// functions only mean anything for the jaw pair that is currently active.
DENTALGEOMETRY_API std::vector<StageCollision> detectStageCollisions(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DetectParams& params = {},
    ContactCache* cache = nullptr );

// Colliding neighbour pairs in the final position of the jaw. These come from the final position itself rather than
// from the staging, so no strategy and no resolving can clear them - the target the teeth are driven to is the one
// that overlaps.
DENTALGEOMETRY_API std::vector<StageCollision> detectFinalPositionCollisions(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DetectParams& params = {} );

// Colliding neighbour pairs in the initial position of the jaw. Like the final position these come from the teeth
// themselves, where they start before any movement, so no staging and no strategy can clear them.
DENTALGEOMETRY_API std::vector<StageCollision> detectInitialPositionCollisions(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DetectParams& params = {} );

// Per-stage collision flags keyed by the mesial tooth of each colliding pair, indexed by stage.
DENTALGEOMETRY_API std::vector<std::map<ToothID, bool>> collisionFlagsByStage(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DetectParams& params = {} );

} // namespace StagingCollisions
