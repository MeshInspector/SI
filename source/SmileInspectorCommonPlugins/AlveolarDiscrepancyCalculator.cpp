#include "AlveolarDiscrepancyCalculator.h"

#include "SmileInspectorBasicUtils/AppUtils.h"

AlveolarDiscrepancyCalculator::AlveolarDiscrepancyCalculator()
{
    alveolarDataMap_ = AlveolarDiscrepancy::collectLandmarks( DataModel::getActiveJawPair() );
    calculate_();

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
        calculate_();
        needUpdate_ = false;
    }
}

const std::map<JawType, AlveolarDiscrepancyCalculator::AlveolarData>& AlveolarDiscrepancyCalculator::getCalculatedData()
    const
{
    return alveolarDataMap_;
}

void AlveolarDiscrepancyCalculator::calculate_()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    const int stage = AppUtils::getCurrentStage();
    // teeth where they stand on screen, so lines follow a drag before its keyframe is written
    AlveolarDiscrepancy::calculate(
        jawPair, stage,
        DataModel::calcTeethStageOrCurrentTransforms(
            jawPair, DataModel::getTeethIdsPresented( jawPair, stage ), std::nullopt ),
        alveolarDataMap_ );
}
