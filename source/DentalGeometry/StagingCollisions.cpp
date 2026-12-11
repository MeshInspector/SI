#include "StagingCollisions.h"

#include "TeethContacts.h"

#include "DataModel/JawPair.h"
#include "DataModel/TeethContact.h"

#include <tbb/parallel_for.h>

namespace
{

struct NeighborPair
{
    DataModel::ToothPairId toothPair;
    std::shared_ptr<DataModel::Tooth> tooth;
    std::shared_ptr<DataModel::Tooth> nextTooth;
    MR::AffineXf3f toothXf;
    MR::AffineXf3f nextToothXf;
};

// Same order as TeethContacts::calculateTeethContacts pairs teeth up: consecutive in container order, same jaw.
std::vector<NeighborPair> collectNeighborPairs(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalContainer<MR::AffineXf3f>& transforms )
{
    std::vector<NeighborPair> pairs;
    for ( auto it = teeth.begin(); it != teeth.end(); ++it )
    {
        const auto next = std::next( it );
        if ( next == teeth.end() || ( *it ).id().jawType() != ( *next ).id().jawType() )
        {
            continue;
        }

        const ToothID toothId = ( *it ).id();
        const ToothID nextToothId = ( *next ).id();
        pairs.push_back(
            NeighborPair{
                DataModel::ToothPairId{ toothId, nextToothId }, ( *it ).value(), ( *next ).value(), transforms[toothId],
                transforms[nextToothId] } );
    }
    return pairs;
}

struct PreviousStageResult
{
    MR::AffineXf3f toothXf;
    MR::AffineXf3f nextToothXf;
    float geometry = 0.f; // before any IPR, so the two poses are all it depends on
    bool valid = false;
};

} // namespace

namespace StagingCollisions
{

std::optional<float> cachedContactGeometry(
    ContactCache& cache, const std::shared_ptr<DataModel::Tooth>& tooth,
    const std::shared_ptr<DataModel::Tooth>& nextTooth, const MR::AffineXf3f& toothXf,
    const MR::AffineXf3f& nextToothXf )
{
    const ContactCache::Key key{ tooth->getToothID(), nextTooth->getToothID(), toothXf, nextToothXf };
    if ( const auto it = cache.distances.find( key ); it != cache.distances.end() )
    {
        return it->second;
    }

    const auto contact = TeethContacts::ContactMeasurer::ofGeometry()( tooth, nextTooth, toothXf, nextToothXf );
    if ( !contact )
    {
        return std::nullopt;
    }
    cache.distances.emplace( key, contact->distance );
    return contact->distance;
}

float collisionThreshold()
{
    return MLHelpers::getConfig<float, "clinical.ValidIPContactLevel">();
}

ContactCache::Key cacheKeyOf( const NeighborPair& pair )
{
    return ContactCache::Key{ pair.tooth->getToothID(), pair.nextTooth->getToothID(), pair.toothXf, pair.nextToothXf };
}

// A search's cache misses are few and spread over the plan, so they are gathered first and measured together.
std::vector<StageCollision> detectStageCollisionsCached(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DetectParams& params, ContactCache& cache )
{
    const float threshold = collisionThreshold();
    const int stageCount = DataModel::StageController::instance().count( params.jawType );

    struct StageWork
    {
        std::vector<NeighborPair> pairs;
        std::vector<float> iprs;
        std::vector<float> geometries;
        std::vector<char> known;
    };
    std::vector<StageWork> byStage( std::max( 0, stageCount ) );

    // one entry per pose pair still to measure: an arrived tooth repeats its pose on many stages, measured once
    struct PairWaitingForAMeasurement
    {
        size_t measurementIndex = 0;
        int stage = 0;
        size_t pairIndex = 0;
    };
    std::vector<const NeighborPair*> toMeasure;
    std::unordered_map<ContactCache::Key, size_t, ContactCache::KeyHash> measurementOf;
    std::vector<PairWaitingForAMeasurement> waiting;

    for ( int stage = 0; stage < stageCount; ++stage )
    {
        StageWork& work = byStage[stage];
        const auto teeth = DataModel::getTeethPresented( jawPair, stage, params.jawType );
        const auto transforms = DataModel::calcTeethStageTransform( jawPair, stage, params.jawType );
        work.pairs = collectNeighborPairs( teeth, transforms );
        work.geometries.assign( work.pairs.size(), 0.f );
        work.known.assign( work.pairs.size(), 0 );
        work.iprs.resize( work.pairs.size(), 0.f );

        for ( size_t i = 0; i < work.pairs.size(); ++i )
        {
            work.iprs[i] = TeethContacts::totalStageIPR( *jawPair, work.pairs[i].toothPair, stage ).value_or( 0.f );

            const ContactCache::Key key = cacheKeyOf( work.pairs[i] );
            if ( const auto cached = cache.distances.find( key ); cached != cache.distances.end() )
            {
                work.geometries[i] = cached->second;
                work.known[i] = 1;
                continue;
            }

            const auto [it, inserted] = measurementOf.emplace( key, toMeasure.size() );
            if ( inserted )
            {
                toMeasure.push_back( &work.pairs[i] );
            }
            waiting.push_back( PairWaitingForAMeasurement{ it->second, stage, i } );
        }
    }

    std::vector<std::optional<float>> measured( toMeasure.size() );
    tbb::parallel_for(
        tbb::blocked_range<size_t>( 0, toMeasure.size() ),
        [&]( const tbb::blocked_range<size_t>& range )
        {
            for ( size_t m = range.begin(); m != range.end(); ++m )
            {
                const NeighborPair& pair = *toMeasure[m];
                if ( const auto contact = TeethContacts::ContactMeasurer::ofGeometry()(
                         pair.tooth, pair.nextTooth, pair.toothXf, pair.nextToothXf ) )
                {
                    measured[m] = contact->distance;
                }
            }
        } );

    for ( size_t m = 0; m < toMeasure.size(); ++m )
    {
        if ( measured[m] )
        {
            cache.distances.emplace( cacheKeyOf( *toMeasure[m] ), *measured[m] );
        }
    }
    for ( const PairWaitingForAMeasurement& pair : waiting )
    {
        if ( !measured[pair.measurementIndex] )
        {
            continue;
        }
        StageWork& work = byStage[pair.stage];
        work.geometries[pair.pairIndex] = *measured[pair.measurementIndex];
        work.known[pair.pairIndex] = 1;
    }

    std::vector<StageCollision> collisions;
    for ( int stage = 0; stage < stageCount; ++stage )
    {
        const StageWork& work = byStage[stage];
        for ( size_t i = 0; i < work.pairs.size(); ++i )
        {
            if ( !work.known[i] )
            {
                continue;
            }
            // the IPR planned up to this stage is what the teeth no longer have to pass through
            const float distance = work.geometries[i] + work.iprs[i];
            if ( distance < threshold )
            {
                collisions.push_back(
                    StageCollision{ work.pairs[i].toothPair, stage, distance, threshold - distance } );
            }
        }
    }
    return collisions;
}

std::vector<StageCollision> detectStageCollisions(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DetectParams& params, ContactCache* cache )
{
    std::vector<StageCollision> collisions;
    if ( !jawPair )
    {
        return collisions;
    }
    if ( cache )
    {
        return detectStageCollisionsCached( jawPair, params, *cache );
    }

    const float threshold = collisionThreshold();
    const int stageCount = DataModel::StageController::instance().count( params.jawType );

    std::map<DataModel::ToothPairId, PreviousStageResult> previousResults;

    for ( int stage = 0; stage < stageCount; ++stage )
    {
        const auto teeth = DataModel::getTeethPresented( jawPair, stage, params.jawType );
        const auto transforms = DataModel::calcTeethStageTransform( jawPair, stage, params.jawType );
        const std::vector<NeighborPair> pairs = collectNeighborPairs( teeth, transforms );

        std::vector<float> geometries( pairs.size(), 0.f );
        std::vector<char> geometryKnown( pairs.size(), 0 );

        std::vector<float> iprs( pairs.size(), 0.f );
        for ( size_t i = 0; i < pairs.size(); ++i )
        {
            iprs[i] = TeethContacts::totalStageIPR( *jawPair, pairs[i].toothPair, stage ).value_or( 0.f );
        }

        std::vector<size_t> pairsToCompute;
        for ( size_t i = 0; i < pairs.size(); ++i )
        {
            const auto previousIt = previousResults.find( pairs[i].toothPair );
            if ( previousIt != previousResults.end() && previousIt->second.valid &&
                 previousIt->second.toothXf == pairs[i].toothXf &&
                 previousIt->second.nextToothXf == pairs[i].nextToothXf )
            {
                geometries[i] = previousIt->second.geometry;
                geometryKnown[i] = 1;
                continue;
            }
            pairsToCompute.push_back( i );
        }

        const auto computeGeometry = [&]( size_t pairIndex )
        {
            const NeighborPair& pair = pairs[pairIndex];
            const auto contact = TeethContacts::ContactMeasurer::ofGeometry()(
                pair.tooth, pair.nextTooth, pair.toothXf, pair.nextToothXf );
            if ( contact )
            {
                geometries[pairIndex] = contact->distance;
                geometryKnown[pairIndex] = 1;
            }
        };

        if ( params.parallel )
        {
            tbb::parallel_for(
                tbb::blocked_range<size_t>( 0, pairsToCompute.size() ),
                [&]( const tbb::blocked_range<size_t>& range )
                {
                    for ( size_t i = range.begin(); i != range.end(); ++i )
                    {
                        computeGeometry( pairsToCompute[i] );
                    }
                } );
        }
        else
        {
            for ( const size_t pairIndex : pairsToCompute )
            {
                computeGeometry( pairIndex );
            }
        }

        for ( size_t i = 0; i < pairs.size(); ++i )
        {
            if ( !geometryKnown[i] )
            {
                previousResults[pairs[i].toothPair] = PreviousStageResult{};
                continue;
            }

            previousResults[pairs[i].toothPair] =
                PreviousStageResult{ pairs[i].toothXf, pairs[i].nextToothXf, geometries[i], true };

            // the IPR planned up to this stage is what the teeth no longer have to pass through
            const float distance = geometries[i] + iprs[i];
            if ( distance < threshold )
            {
                collisions.push_back( StageCollision{ pairs[i].toothPair, stage, distance, threshold - distance } );
            }
        }
    }

    return collisions;
}

// Colliding neighbour pairs at one fixed stage, counting the IPR done by that stage. The initial and the final
// position are this with the stage at the two ends - totalStageIPR at the final stage is the whole of it.
static std::vector<StageCollision> collisionsAtStage(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DetectParams& params, int stage )
{
    std::vector<StageCollision> collisions;
    if ( !jawPair )
    {
        return collisions;
    }

    const float threshold = collisionThreshold();
    const auto teeth = DataModel::getTeethPresented( jawPair, stage, params.jawType );
    const auto transforms = DataModel::calcTeethStageTransform( jawPair, stage, params.jawType );
    for ( const NeighborPair& pair : collectNeighborPairs( teeth, transforms ) )
    {
        const auto contact =
            TeethContacts::ContactMeasurer::ofGeometry()( pair.tooth, pair.nextTooth, pair.toothXf, pair.nextToothXf );
        if ( !contact )
        {
            continue;
        }
        const float plannedIPR = TeethContacts::totalStageIPR( *jawPair, pair.toothPair, stage ).value_or( 0.f );
        const float distance = contact->distance + plannedIPR;
        if ( distance >= threshold )
        {
            continue;
        }
        collisions.push_back( StageCollision{ pair.toothPair, stage, distance, threshold - distance } );
    }
    return collisions;
}

std::vector<StageCollision> detectFinalPositionCollisions(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DetectParams& params )
{
    return collisionsAtStage(
        jawPair, params, DataModel::StageController::instance().getFinal( params.jawType ).index );
}

std::vector<StageCollision> detectInitialPositionCollisions(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DetectParams& params )
{
    return collisionsAtStage( jawPair, params, DataModel::StageController::instance().getInitial().index );
}

std::vector<std::map<ToothID, bool>> collisionFlagsByStage(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DetectParams& params )
{
    const int stageCount = jawPair ? DataModel::StageController::instance().count( params.jawType ) : 0;
    std::vector<std::map<ToothID, bool>> flagsByStage( stageCount );

    for ( const StageCollision& collision : detectStageCollisions( jawPair, params ) )
    {
        const ToothID toothId = collision.toothPair.toothId;
        const ToothID nextToothId = collision.toothPair.nextToothId;
        if ( !toothId.isValid() || !nextToothId.isValid() )
        {
            continue;
        }
        // the table lists the lower arch in the reverse of the container order, so the mesial cell differs by jaw
        flagsByStage[collision.stage][toothId.isUpper() ? toothId : nextToothId] = true;
    }

    return flagsByStage;
}

} // namespace StagingCollisions
