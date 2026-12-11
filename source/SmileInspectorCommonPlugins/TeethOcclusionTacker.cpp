#include "TeethOcclusionTacker.h"

#include "SmileInspectorBasicUtils/PaletteColoringUtils.h"

#include "DataModel/DentalBitsetThreadSafe.h"
#include "DataModel/ToothOcclusion.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRViewer/MRPalette.h"

#include "tbb/parallel_for_each.h"

// Utils
namespace
{

DentalBitset sGetIdsByBBoxIntersection(
    TeethOcclusion::WorldBBoxes& worldBBoxes, const ToothID tid, const DentalBitset& teethIds,
    const float bboxExpansion )
{
    if ( !teethIds[tid] )
        return {};

    const MR::Vector3f bboxExpansionDiag = MR::Vector3f::diagonal( bboxExpansion );

    const MR::Box3f bbox = worldBBoxes.getWorldBBox( tid );
    const MR::Box3f bboxExpanded = MR::Box3f( bbox.min - bboxExpansionDiag, bbox.max + bboxExpansionDiag );

    DentalBitset possibleOpposites;
    for ( const auto it : teethIds )
    {
        if ( it.jawType() != tid.jawType() )
            possibleOpposites.insert( it );
    }

    DentalBitset result;
    DentalBitsetThreadSafe resultThreadSafe( result );

    tbb::parallel_for_each(
        possibleOpposites.begin(), possibleOpposites.end(),
        [&]( const ToothID oppTid )
        {
            const auto oppositeBbox = worldBBoxes.getWorldBBox( oppTid );
            const auto oppositeBboxExpanded =
                MR::Box3f( oppositeBbox.min - bboxExpansionDiag, oppositeBbox.max + bboxExpansionDiag );
            const bool bboxesIntersect =
                bboxExpanded.intersects( oppositeBboxExpanded ) || oppositeBboxExpanded.intersects( bboxExpanded );

            if ( bboxesIntersect )
                resultThreadSafe.insert( oppTid );
        } );

    return result;
}

} // namespace

namespace TeethOcclusion
{

WorldBBoxes::WorldBBoxes() : worldBBoxesThreadSafe_( worldBBoxes_ )
{}

void WorldBBoxes::setJawPair( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    jawPair_ = jawPair;
    resetWorldBBoxes();
}

void WorldBBoxes::resetWorldBBoxes()
{
    worldBBoxesThreadSafe_.clear();
}
void WorldBBoxes::resetWorldBBox( const ToothID tid )
{
    worldBBoxesThreadSafe_.set( tid, {} );
}
const MR::Box3f WorldBBoxes::getWorldBBox( const ToothID tid )
{
    const std::optional<Data>& data = worldBBoxesThreadSafe_.get( tid );

    const auto tooth = DataModel::getTooth( jawPair_, tid );
    const MR::AffineXf3f worldXf = DataModel::getGlobalFacialOcclusalBasisToWorldBasisTransform() * tooth->worldXf();
    if ( !data || data->xf != worldXf )
    {
        Data dataNew;
        dataNew.bbox = tooth->meshPtr()->computeBoundingBox( &worldXf );
        dataNew.xf = worldXf;
        worldBBoxesThreadSafe_.set( tid, dataNew );
        return dataNew.bbox;
    }
    return data->bbox;
}

void WorldBBoxes::calculateWorldBBoxes( const JawType jawType, const DataModel::ExactToothType toothType )
{
    const auto teethIds = DataModel::getTeethIds( jawPair_, jawType, toothType );
    tbb::parallel_for_each( teethIds.begin(), teethIds.end(), [this]( const ToothID tid ) { getWorldBBox( tid ); } );
}

CachedTeethOcclusionTacker::CachedTeethOcclusionTacker() : occlusionsThreadSafe_( occlusions_ )
{}

CachedTeethOcclusionTacker& CachedTeethOcclusionTacker::instanceRef()
{
    static CachedTeethOcclusionTacker value;
    return value;
}

void CachedTeethOcclusionTacker::updateSettings( const float depthCalculationLimit, const float coloringLimit )
{
    maxOcclusionDepthSq_ = depthCalculationLimit * depthCalculationLimit;
    positiveDistanceLimit_ = coloringLimit < 0.f ? 0.f : coloringLimit;
    positiveDistanceLimitSq_ = coloringLimit * coloringLimit;
}

void CachedTeethOcclusionTacker::start( const DataModel::ExactToothType toothType )
{
    stop();

    std::unique_lock lock( mutex_ );

    toothType_ = toothType;
    jawPair_ = DataModel::getActiveJawPair();

    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::TeethXfChanged || event.type() == Event::Type::PonticsXfChanged ||
                 event.type() == Event::Type::TeethMeshChanged )
            {
                if ( const auto eventData = reinterpret_cast<EventDataTeethChanged*>( event.data() ) )
                {
                    if ( eventData->toothIds.empty() )
                        return;
                    {
                        std::unique_lock lock( mutex_ );
                        for ( auto tid : eventData->toothIds )
                        {
                            // dirty this
                            if ( occlusions_[tid] )
                                occlusions_[tid]->dirty = true;
                            worldBBoxes_.resetWorldBBox( tid );
                        }
                    }
                    DataModel::signal()( { Event::Type::TeethOcclusalContactsChanged, event.data() } );
                }
            }
            else if ( event.type() == Event::Type::JawXfChanged )
            {
                if ( const auto eventDataJawXf = reinterpret_cast<EventDataJawXfChanged*>( event.data() ) )
                {
                    const int currentStageIndex = DataModel::getActiveStageIndex();
                    EventDataTeethChanged eventChangeXf;
                    eventChangeXf.toothIds = DataModel::getTeethIdsPresented(
                        DataModel::getActiveJawPair(), currentStageIndex, eventDataJawXf->jawType, toothType_ );
                    {
                        std::unique_lock lock( mutex_ );
                        for ( auto tid : eventChangeXf.toothIds )
                        {
                            // dirty this
                            if ( occlusions_[tid] )
                                occlusions_[tid]->dirty = true;
                            worldBBoxes_.resetWorldBBox( tid );
                        }
                    }
                    DataModel::signal()( { Event::Type::TeethOcclusalContactsChanged, &eventChangeXf } );
                }
            }
            else if ( event.type() == Event::Type::StageChanged || event.type() == Event::Type::TeethStatusChanged )
            {
                // collect added or removed teeth
                const int currentStageIndex = DataModel::getActiveStageIndex();
                DentalBitset changedIds;
                if ( event.type() == Event::Type::StageChanged )
                {
                    if ( const auto data = reinterpret_cast<EventDataStageChanged*>( event.data() ) )
                        changedIds = DataModel::getChangedPresentedStatusTeethIds(
                            jawPair_, currentStageIndex, *data, toothType_ );
                }
                else if ( const auto data = reinterpret_cast<EventDataTeethStatusChanged*>( event.data() ) )
                {
                    changedIds = DataModel::getChangedPresentedStatusTeethIds( jawPair_, currentStageIndex, *data );
                }
                if ( !changedIds.empty() )
                {
                    {
                        std::unique_lock lock( mutex_ );
                        for ( const auto it : changedIds )
                        {
                            if ( occlusions_[it] )
                                occlusions_[it]->dirty = true;
                        }
                    }

                    EventDataTeethChanged eventDataTeethChanged;
                    eventDataTeethChanged.toothIds = changedIds;
                    DataModel::signal()( { Event::Type::TeethOcclusalContactsChanged, &eventDataTeethChanged } );
                }
            }
        } );

    // create occlusions data
    occlusions_.clear();
    for ( auto tid : DataModel::getTeethIds( jawPair_, JawType::Unknown, toothType_ ) )
    {
        occlusions_[tid] = std::make_shared<DataModel::ToothOcclusion>();
    }

    // prepare world bounding boxes
    worldBBoxes_.setJawPair( jawPair_ );
    worldBBoxes_.calculateWorldBBoxes( JawType::Unknown, toothType_ );
}

void CachedTeethOcclusionTacker::stop()
{
    std::unique_lock lock( mutex_ );
    dataConnection_.disconnect();
    occlusions_.clear();
    worldBBoxes_.resetWorldBBoxes();
}

std::optional<DataModel::ToothOcclusion> CachedTeethOcclusionTacker::getOcclusion( const ToothID tid ) const
{
    std::shared_lock lock( mutex_ );
    if ( !occlusions_[tid] )
        return {};
    return *occlusions_[tid];
}

DentalBitset CachedTeethOcclusionTacker::updateOcclusions(
    const DentalBitset& teethForUpdateIds, const DentalBitset& teethIds, const bool force )
{
    std::unique_lock lock( mutex_ );

    Logs::debug(
        "DentalBitset CachedTeethOcclusionTacker::updateOcclusions teethForUpdateIds count {}",
        teethForUpdateIds.count() );
    DentalBitset teethChanged;
    for ( auto tid : teethForUpdateIds )
    {
        Logs::debug( "DentalBitset CachedTeethOcclusionTacker::updateOcclusions try tid {}", tid.fdi() );
        if ( const auto& occ = occlusions_[tid] )
        {
            if ( force || occ->isDirty() )
            {
                teethChanged.insert( tid );
            }
        }
    }

    const DentalBitset teethForComputing = collectTeethForComputing_( teethChanged, teethIds );
    compute_( teethForComputing, teethIds );
    return teethForComputing;
}

DentalBitset CachedTeethOcclusionTacker::collectTeethForComputing_(
    const DentalBitset& teethForUpdateIds, const DentalBitset& teethIds )
{
    DentalBitset teethForComputing;
    for ( const auto tid : teethForUpdateIds )
    {
        if ( auto& occlusion = occlusions_[tid] )
        {
            teethForComputing.set( tid, true );

            // collect all old and current opposite teeth for updating computing
            const DentalBitset oldOpposites = occlusion->oppositeJawTeethWithExpandedBBoxIntersection;
            const DentalBitset currentOpposites =
                sGetIdsByBBoxIntersection( worldBBoxes_, tid, teethIds, positiveDistanceLimit_ );
            const DentalBitset oldAndCurrentOpposites = oldOpposites | currentOpposites;
            for ( const ToothID oppTid : oldAndCurrentOpposites )
            {
                teethForComputing.set( oppTid, true );
            }
            occlusion->oppositeJawTeethWithExpandedBBoxIntersection = currentOpposites;
        }
    }
    return teethForComputing;
}

void CachedTeethOcclusionTacker::compute_(
    const DentalBitset& teethForUpdateIds, const DentalBitset& teethIds, const bool parallel /*= true*/ )
{
    if ( parallel )
    {
        tbb::parallel_for_each(
            teethForUpdateIds.begin(), teethForUpdateIds.end(),
            [this, &teethIds]( const ToothID tid ) { updateSingleOcclusion_( tid, teethIds ); } );
    }
    else
    {
        for ( const auto tid : teethForUpdateIds )
        {
            updateSingleOcclusion_( tid, teethIds );
        }
    }
}

// Works inside tbb::parallel, should be safe for concurrency
void CachedTeethOcclusionTacker::updateSingleOcclusion_( const ToothID tid, const DentalBitset& teethIds )
{
    const auto tooth = DataModel::getTooth( jawPair_, tid );

    const auto& occlusion = occlusionsThreadSafe_.get( tid );

    occlusion->distanceLimit = positiveDistanceLimit_;
    occlusion->dirty = false;
    occlusion->vertDistances.clear();

    const auto oppositeJawTeethWithExpandedBBoxIntersection =
        sGetIdsByBBoxIntersection( worldBBoxes_, tid, teethIds, positiveDistanceLimit_ );

    // If no bbox-es cross bbox of tid, nothing to calculate and color
    if ( oppositeJawTeethWithExpandedBBoxIntersection.empty() )
        return;

    const MR::Vector3f bboxExpansionDiag = MR::Vector3f::diagonal( positiveDistanceLimit_ );

    const MR::AffineXf3f worldXf = DataModel::getGlobalFacialOcclusalBasisToWorldBasisTransform() * tooth->worldXf();

    MR::Vector<float, MR::VertId> vertDistances(
        tooth->meshPtr()->topology.vertSize(), positiveDistanceLimit_ + 1.f ); // so they are not colored

    for ( const ToothID oppTid : oppositeJawTeethWithExpandedBBoxIntersection )
    {
        const auto oppositeTooth = DataModel::getTooth( jawPair_, oppTid );
        const MR::AffineXf3f oppositeWorldXf =
            DataModel::getGlobalFacialOcclusalBasisToWorldBasisTransform() * oppositeTooth->worldXf();
        const auto oppositeBbox = worldBBoxes_.getWorldBBox( oppTid );
        const auto oppositeBboxExpanded =
            MR::Box3f( oppositeBbox.min - bboxExpansionDiag, oppositeBbox.max + bboxExpansionDiag );
        const MR::AffineXf3f rigidA2BXf = oppositeWorldXf.inverse() * worldXf;

        // Every vert may be inside several teeth, so here find its deepest position by using minimal from all
        // distances for that vert
        MR::BitSetParallelFor(
            tooth->meshPtr()->topology.getValidVerts(),
            [this, &vertDistances, &oppositeBbox, &oppositeBboxExpanded, &worldXf, &tooth, &oppositeTooth,
             &rigidA2BXf]( const MR::VertId v )
            {
                const MR::Vector3f ptInWorld = worldXf( tooth->meshPtr()->points[v] );
                if ( !oppositeBboxExpanded.contains( ptInWorld ) )
                {
                    // Should not be colored here, but should not stop from being colored by other
                    vertDistances[v] = std::fminf( vertDistances[v], positiveDistanceLimit_ + 1.f );
                    return;
                }

                if ( !oppositeBbox.contains( ptInWorld ) )
                {
                    const MR::MeshProjectionResult positiveOnlyDistanceResult = MR::findProjection(
                        rigidA2BXf( tooth->meshPtr()->points[v] ), *oppositeTooth->meshPtr(),
                        positiveDistanceLimitSq_ );
                    if ( positiveOnlyDistanceResult )
                    {
                        vertDistances[v] = std::fminf( vertDistances[v], sqrt( positiveOnlyDistanceResult.distSq ) );
                        return;
                    }
                }

                if ( const auto anySignDistanceResult = MR::findSignedDistance(
                         rigidA2BXf( tooth->meshPtr()->points[v] ), *oppositeTooth->meshPtr(), maxOcclusionDepthSq_ ) )
                {
                    vertDistances[v] = std::fminf( vertDistances[v], anySignDistanceResult.value().dist );
                }
                else
                {
                    // Should not be colored by current intersection, but should not stop from being colored by
                    // other
                    vertDistances[v] = std::fminf( vertDistances[v], positiveDistanceLimit_ + 1.f );
                }
            } );
    }

    // get VertScalars for texture
    occlusion->vertDistances = std::move( vertDistances );
}

} // namespace TeethOcclusion
