#pragma once

#include "../exports.h"

#include "DataModel/DentalBitset.h"
#include "DataModel/DentalContainer.h"
#include "DataModel/Tooth.h"
#include "DataModel/ToothId.h"

#include <functional>
#include <memory>
#include <optional>

namespace DataModel
{
class JawPair;
}

namespace IPContactsRedistribution
{
enum class DirectionType;
}

// Tools of final position below plugins: they change final stage of setup of @p jawPair and xf of its teeth.
// History is caller's: @p beforeChange is called with teeth about to change, before they do
namespace FinalPos
{

struct ToolParams
{
    bool fixMidLine = true;
    std::optional<DentalBitset> teethRegion; // only these teeth move; in redistribute the rest bound the intervals
    std::function<void( const DentalBitset& tids )> beforeChange;
};

// Teeth of jaw a tool may move: movable ones of setup, cut down to region when there is one
DATAMODELUTILS_API DentalBitset
movableTeeth( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const ToolParams& params );

// Final stage xf of every tooth
DATAMODELUTILS_API DentalContainer<MR::AffineXf3f> finalTransforms(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth );
// Initial stage xf of every tooth
DATAMODELUTILS_API DentalContainer<MR::AffineXf3f> initialTransforms(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth );

// Evens overlaps between neighbouring teeth
DATAMODELUTILS_API void redistribute(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const IPContactsRedistribution::DirectionType& directionType,
    const JawType jawType, const ToolParams& params );
DATAMODELUTILS_API void redistribute(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const IPContactsRedistribution::DirectionType& directionType,
    const ToolParams& params );

DATAMODELUTILS_API void closeDiastema(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const ToolParams& params );
DATAMODELUTILS_API void closeDiastema( const std::shared_ptr<DataModel::JawPair>& jawPair, const ToolParams& params );

DATAMODELUTILS_API void levelingCentralIncisors(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToolParams& params );

// Keeps height of teeth by "clinical.automationTools.leveling.teethLevels" of config
DATAMODELUTILS_API void leveling(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID id, const ToolParams& params );

// Xf of movable teeth set to their final stage; data model is not changed
DATAMODELUTILS_API void updateTeethXf( const std::shared_ptr<DataModel::JawPair>& jawPair );

} // namespace FinalPos
