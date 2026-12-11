#include "AlveolarDiscrepancyCalculator.h"

#include "SmileInspectorBasicUtils/AppUtils.h"

#include "DataModelUtils/ToothLandmarkUtils.h"

#include "MRPch/MRAsyncLaunchType.h"

namespace
{

AlveolarDiscrepancyCalculator::LandmarksPair sCalculateLandmarksPair( const ToothID toothId )
{
    const auto& jawPair = DataModel::getActiveJawPair();
    const auto tooth = DataModel::getTooth( jawPair, toothId );
    const auto crown = DataModel::getCrown( jawPair, toothId );

    auto [mip, dip] = ToothLandmarkUtils::calculateMipAndDipLandmarks( tooth, crown );
    return { .mesialPoint = mip, .distalPoint = dip };
}

} // namespace

AlveolarDiscrepancyCalculator::AlveolarDiscrepancyCalculator()
{
    limitsMap_ = MLHelpers::getConfig<
        std::map<std::string, std::pair<float, float>>, "clinical.AlveolarDiscrepancy.ClassificationLimits">();

    collectLandmarks_();
    calculateAndClassify_();

    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::TeethXfChanged || event.type() == Event::Type::TeethMeshChanged ||
                 event.type() == Event::Type::TeethCrownChanged )
            {
                if ( const auto eventData = reinterpret_cast<EventDataTeethChanged*>( event.data() ) )
                {
                    if ( !eventData->toothIds.empty() )
                        needUpdate_ = true;
                }
            }
            else if ( event.type() == Event::Type::JawXfChanged )
            {
                needUpdate_ = true;
            }
            else if ( event.type() == Event::Type::AnimationDataChanged )
            {
                needUpdate_ = true;
            }
        } );
}

AlveolarDiscrepancyCalculator::~AlveolarDiscrepancyCalculator()
{
    dataConnection_.disconnect();
    alveolarDataMap_.clear();
}

std::shared_ptr<AlveolarDiscrepancyCalculator> AlveolarDiscrepancyCalculator::getSharedCalculator()
{
    static std::weak_ptr<AlveolarDiscrepancyCalculator> weak;
    static std::mutex mutex;

    std::shared_ptr<AlveolarDiscrepancyCalculator> result;

    { // synchronized block (actually it is hardly required but simple implement)
        std::lock_guard lock( mutex );

        result = weak.lock();
        if ( !result )
        {
            // Users dropped all shared pointers we have to create new object
            result = std::make_shared<AlveolarDiscrepancyCalculator>();
            weak = result;
        }
    }

    return result;
}

void AlveolarDiscrepancyCalculator::processQueuedChanges()
{
    if ( needUpdate_ )
    {
        // already checked for validity
        reclassify_();
        needUpdate_ = false;
    }
}

const std::map<JawType, AlveolarDiscrepancyCalculator::AlveolarData>& AlveolarDiscrepancyCalculator::getCalculatedData()
    const
{
    return alveolarDataMap_;
}

void AlveolarDiscrepancyCalculator::reprojectRequiredPointsOntoPlane_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    for ( auto& [jawType, data] : alveolarDataMap_ )
    {
        data.requiredLength = 0.f; // reset

        if ( const auto jaw = DataModel::getJaw( jawPair, jawType ) )
        {
            // landmarks in global coordinates !!!
            const MR::Vector3f occlusalDir =
                jaw->worldXf().linearOnly( DataModel::getJawOcclusalDirectionLocal( jawPair, jawType ) );

            // The map is refilled from the teeth presented at the current stage, so a jaw can end up
            // without any: begin() would then be end() and the pivot point a dangling reference.
            const auto firstValid = std::ranges::find_if(
                data.landmarksMap, []( const auto& tidAndPair ) { return bool( tidAndPair.second ); } );
            if ( firstValid == data.landmarksMap.end() )
                continue;

            const MR::Vector3f& firstPoint = firstValid->second->distalPoint;
            const MR::Plane3f pivotPlane = MR::Plane3f::fromDirAndPt( occlusalDir, firstPoint );
            for ( auto& [tid, pair] : data.landmarksMap )
            {
                if ( !pair )
                {
                    Logs::error( "Weird pair of landmarks already defined." );
                    continue;
                }

                pair->mesialPoint = pivotPlane.project( pair->mesialPoint );
                pair->distalPoint = pivotPlane.project( pair->distalPoint );

                data.requiredLength += ( pair->mesialPoint - pair->distalPoint ).length();
            }
        }
    }
}

void AlveolarDiscrepancyCalculator::calculateAvailablePoints_()
{
    for ( auto& [jawType, data] : alveolarDataMap_ )
    {
        // reset
        data.availableLength = 0.f;
        data.pointsToCompareWith.clear();

        data.measured = data.landmarksMap.size() > 3;
        if ( !data.measured )
            continue;

        // add first point (distal)
        data.pointsToCompareWith.emplace_back( data.landmarksMap.begin()->second->distalPoint );

        for ( auto it = std::next( data.landmarksMap.begin() ); std::next( it ) != data.landmarksMap.end(); ++it )
        {
            const auto& [currTid, currLandmarksPair] = *it;
            const auto& [nextTid, nextLandmarksPair] = *std::next( it );

            std::optional<MR::Vector3f> maybePointToAdd;

            if ( ( currTid.isCanine() && nextTid.isIncisor() ) || ( currTid.isPremolar() && nextTid.isIncisor() ) )
                maybePointToAdd = 0.5f * ( currLandmarksPair->mesialPoint + nextLandmarksPair->distalPoint );
            else if ( ( nextTid.isCanine() && currTid.isIncisor() ) || ( nextTid.isPremolar() && currTid.isIncisor() ) )
                maybePointToAdd = 0.5f * ( nextLandmarksPair->mesialPoint + currLandmarksPair->distalPoint );
            else if (
                ( nextTid.isLeftSide() && currTid.isRightSide() ) || ( nextTid.isRightSide() && currTid.isLeftSide() ) )
                maybePointToAdd = 0.5f * ( nextLandmarksPair->mesialPoint + currLandmarksPair->mesialPoint );

            if ( maybePointToAdd )
            {
                // add intermediate calculated point
                const MR::Vector3f& pointToAdd = *maybePointToAdd;
                data.availableLength += ( data.pointsToCompareWith.back() - pointToAdd ).length();
                data.pointsToCompareWith.emplace_back( pointToAdd );
            }
        }

        // add last point (distal)
        const MR::Vector3f& lastPoint = data.landmarksMap.rbegin()->second->distalPoint;
        data.availableLength += ( data.pointsToCompareWith.back() - lastPoint ).length();
        data.pointsToCompareWith.emplace_back( lastPoint );
    }
}

void AlveolarDiscrepancyCalculator::updateAlveolarData_()
{
    // update xf
    const auto& jawPair = DataModel::getActiveJawPair();
    const auto presentedIds = DataModel::getTeethIdsPresented( jawPair, AppUtils::getCurrentStage() );

    // clear data
    alveolarDataMap_[JawType::Upper].landmarksMap.clear();
    alveolarDataMap_[JawType::Lower].landmarksMap.clear();

    for ( const auto tid : presentedIds )
    {
        if ( const auto tooth = DataModel::getTooth( jawPair, tid ) )
        {
            AlveolarData& alveolarData = alveolarDataMap_[tid.jawType()]; // add jaw-data or get
            const auto& landmark = alveolarData.landmarksMapNoXf[tid];
            const auto xf = tooth->worldXf();
            alveolarData.landmarksMap[tid] = std::make_shared<LandmarksPair>(
                LandmarksPair{ .mesialPoint = xf( landmark.mesialPoint ), .distalPoint = xf( landmark.distalPoint ) } );
        }
    }
}

void AlveolarDiscrepancyCalculator::collectLandmarks_()
{
    // collect landmarks for all teeth
    const auto& jawPair = DataModel::getActiveJawPair();
    std::map<ToothID, std::future<LandmarksPair>> futures;
    for ( const ToothID& toothId : DataModel::getTeethIds( jawPair ) )
    {
        futures.emplace(
            toothId, std::async( MR::getAsyncLaunchType(), [toothId] { return sCalculateLandmarksPair( toothId ); } ) );
    }

    for ( auto& [toothId, f] : futures )
    {
        auto pair = f.get();

        AlveolarData& alveolarData = alveolarDataMap_[toothId.jawType()]; // add jaw-data or get
        alveolarData.landmarksMapNoXf[toothId] = pair;
    }
}

void AlveolarDiscrepancyCalculator::calculateAndClassify_()
{
    updateAlveolarData_();
    reprojectRequiredPointsOntoPlane_();
    calculateAvailablePoints_();

    classify_();
}

void AlveolarDiscrepancyCalculator::reclassify_()
{
    calculateAndClassify_();
}

void AlveolarDiscrepancyCalculator::classify_()
{
    for ( auto& [_, alveolarData] : alveolarDataMap_ )
    {
        alveolarData.delta = alveolarData.availableLength - alveolarData.requiredLength;
        alveolarData.diagnosis.clear();
        if ( !alveolarData.measured )
            continue;

        for ( const auto& [diagnosis, limits] : limitsMap_ )
        {
            if ( alveolarData.delta >= limits.first && alveolarData.delta <= limits.second )
            {
                alveolarData.diagnosis = diagnosis;
                break;
            }
        }
    }
}
