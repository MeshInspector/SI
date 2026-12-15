#include "AlveolarDiscrepancy.h"

#include "ToothLandmarkUtils.h"

#include "MRMesh/MRParallelFor.h"

namespace
{

void sUpdateAlveolarData(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const int stage,
    const DentalContainer<MR::AffineXf3f>& teethXfs, AlveolarDiscrepancy::Data& data )
{
    const auto presentedIds = DataModel::getTeethIdsPresented( jawPair, stage );

    data[JawType::Upper].landmarksMap.clear();
    data[JawType::Lower].landmarksMap.clear();

    // tooth in its jaw: lengths depend on nothing else
    for ( const auto tid : presentedIds )
    {
        if ( DataModel::getTooth( jawPair, tid ) )
        {
            auto& alveolarData = data[tid.jawType()];
            const auto& landmark = alveolarData.landmarksMapNoXf[tid];
            const auto& xf = teethXfs[tid];
            alveolarData.landmarksMap[tid] =
                std::make_shared<AlveolarDiscrepancy::LandmarksPair>( AlveolarDiscrepancy::LandmarksPair{
                    .mesialPoint = xf( landmark.mesialPoint ), .distalPoint = xf( landmark.distalPoint ) } );
        }
    }
}

void sReprojectRequiredPointsOntoPlane(
    const std::shared_ptr<DataModel::JawPair>& jawPair, AlveolarDiscrepancy::Data& data )
{
    for ( auto& [jawType, jawData] : data )
    {
        jawData.requiredLength = 0.f;

        if ( DataModel::getJaw( jawPair, jawType ) )
        {
            // landmarks are in jaw's frame, so is this direction
            const MR::Vector3f occlusalDir = DataModel::getJawOcclusalDirectionLocal( jawPair, jawType );

            // The map is refilled from the teeth presented at the stage, so a jaw can end up without any:
            // begin() would then be end() and the pivot point a dangling reference.
            const auto firstValid = std::ranges::find_if(
                jawData.landmarksMap, []( const auto& tidAndPair ) { return bool( tidAndPair.second ); } );
            if ( firstValid == jawData.landmarksMap.end() )
                continue;

            const MR::Vector3f& firstPoint = firstValid->second->distalPoint;
            const MR::Plane3f pivotPlane = MR::Plane3f::fromDirAndPt( occlusalDir, firstPoint );
            for ( auto& [tid, pair] : jawData.landmarksMap )
            {
                if ( !pair )
                {
                    Logs::error( "Weird pair of landmarks already defined." );
                    continue;
                }

                pair->mesialPoint = pivotPlane.project( pair->mesialPoint );
                pair->distalPoint = pivotPlane.project( pair->distalPoint );

                jawData.requiredLength += ( pair->mesialPoint - pair->distalPoint ).length();
            }
        }
    }
}

void sCalculateAvailablePoints( AlveolarDiscrepancy::Data& data )
{
    for ( auto& [jawType, jawData] : data )
    {
        jawData.availableLength = 0.f;
        jawData.pointsToCompareWith.clear();

        jawData.measured = jawData.landmarksMap.size() > 3;
        if ( !jawData.measured )
            continue;

        // first point (distal)
        jawData.pointsToCompareWith.emplace_back( jawData.landmarksMap.begin()->second->distalPoint );

        for ( auto it = std::next( jawData.landmarksMap.begin() ); std::next( it ) != jawData.landmarksMap.end(); ++it )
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
                // intermediate calculated point
                const MR::Vector3f& pointToAdd = *maybePointToAdd;
                jawData.availableLength += ( jawData.pointsToCompareWith.back() - pointToAdd ).length();
                jawData.pointsToCompareWith.emplace_back( pointToAdd );
            }
        }

        // last point (distal)
        const MR::Vector3f& lastPoint = jawData.landmarksMap.rbegin()->second->distalPoint;
        jawData.availableLength += ( jawData.pointsToCompareWith.back() - lastPoint ).length();
        jawData.pointsToCompareWith.emplace_back( lastPoint );
    }
}

void sClassify( AlveolarDiscrepancy::Data& data )
{
    const auto& limitsMap = MLHelpers::getConfig<
        std::map<std::string, std::pair<float, float>>, "clinical.AlveolarDiscrepancy.ClassificationLimits">();
    for ( auto& [_, jawData] : data )
    {
        jawData.delta = jawData.availableLength - jawData.requiredLength;
        jawData.diagnosis.clear();
        if ( !jawData.measured )
            continue;

        for ( const auto& [diagnosis, limits] : limitsMap )
        {
            if ( jawData.delta >= limits.first && jawData.delta <= limits.second )
            {
                jawData.diagnosis = diagnosis;
                break;
            }
        }
    }
}

} // namespace

namespace AlveolarDiscrepancy
{

Data collectLandmarks( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    std::vector<ToothID> ids;
    for ( const ToothID tid : DataModel::getTeethIds( jawPair ) )
        ids.push_back( tid );
    std::vector<LandmarksPair> pairs( ids.size() );
    MR::ParallelFor(
        ids,
        [&]( const size_t i )
        {
            const auto tooth = DataModel::getTooth( jawPair, ids[i] );
            const auto crown = DataModel::getCrown( jawPair, ids[i] );
            const auto [mip, dip] = ToothLandmarkUtils::calculateMipAndDipLandmarks( tooth, crown );
            pairs[i] = { .mesialPoint = mip, .distalPoint = dip };
        } );

    Data data;
    for ( size_t i = 0; i < ids.size(); ++i )
        data[ids[i].jawType()].landmarksMapNoXf[ids[i]] = pairs[i];
    return data;
}

void calculate(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const int stage,
    const DentalContainer<MR::AffineXf3f>& teethXfs, Data& data )
{
    sUpdateAlveolarData( jawPair, stage, teethXfs, data );
    sReprojectRequiredPointsOntoPlane( jawPair, data );
    sCalculateAvailablePoints( data );
    sClassify( data );
}

Data calculate( const std::shared_ptr<DataModel::JawPair>& jawPair, const int stage )
{
    auto data = collectLandmarks( jawPair );
    calculate(
        jawPair, stage,
        DataModel::calcTeethStageOrCurrentTransforms(
            jawPair, DataModel::getTeethIdsPresented( jawPair, stage ), stage ),
        data );
    return data;
}

} // namespace AlveolarDiscrepancy
