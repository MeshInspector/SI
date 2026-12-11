#pragma once
#include "exports.h"

#include "SmileInspectorCommonPlugins/HistoryActions.h"

#include "Geometry/ArchFormApproximation.h"

namespace IPContactsRedistribution
{
enum class DirectionType;
}

namespace ArchUtils
{
enum class MovementType;
}

namespace TeethPositioning
{
enum class ArchExpansionMode;
}

// The final position tools of the teeth: they read and write the final stage of the setup and record it in the history
namespace FinalPosTools
{
class User
{
public:
    virtual void updateAfterHistory( const DentalBitset* tids = nullptr ) = 0;
};

struct FinalPosToolsParams
{
    bool writeHistory = true;
    bool fixMidLine = true;
    std::optional<DentalBitset> teethRegion; // only these teeth move; in redistribute the rest bound the intervals
};

// The teeth of the jaw a tool may move: the movable ones of the setup, cut down to the region when there is one
SMILEINSPECTORPLUGINS_API DentalBitset movableTeeth( JawType jawType, const FinalPosToolsParams& params );

// The final stage xf of every tooth
SMILEINSPECTORPLUGINS_API DentalContainer<MR::AffineXf3f> finalTransforms(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth );
// The initial stage xf of every tooth
SMILEINSPECTORPLUGINS_API DentalContainer<MR::AffineXf3f> initialTransforms(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth );

// Redistribute teeth overlaping between teeth to make it same as possible
SMILEINSPECTORPLUGINS_API void redistribute(
    const IPContactsRedistribution::DirectionType& directionType, const JawType jawType, User& plugin,
    const FinalPosToolsParams& params = {} );
SMILEINSPECTORPLUGINS_API void redistribute(
    const IPContactsRedistribution::DirectionType& directionType, User& plugin,
    const FinalPosToolsParams& params = {} );

SMILEINSPECTORPLUGINS_API void closeDiastema(
    const JawType jawType, User& plugin, const FinalPosToolsParams& params = {} );
SMILEINSPECTORPLUGINS_API void closeDiastema( User& plugin, const FinalPosToolsParams& params = {} );

SMILEINSPECTORPLUGINS_API void levelingCentralIncisors( User& plugin, const FinalPosToolsParams& params );

// Maintain height position of teeth using "clinical.automationTools.leveling.teethLevels" parameters in config
SMILEINSPECTORPLUGINS_API void leveling( User& plugin, ToothID id, const FinalPosToolsParams& params );

// Arch tools
// Depending on movement type moves teeth to archwire and set on it
// or rotate to make buccal direction the same as arch shape normal
// or both in case of Complex movement type

SMILEINSPECTORPLUGINS_API void placeTeethByArch(
    User& plugin, const std::shared_ptr<DataModel::JawPair>& jawPair, const std::shared_ptr<IArchForm>& archForm,
    const ArchUtils::MovementType movementType, const FinalPosToolsParams& params = {} );
SMILEINSPECTORPLUGINS_API void placeTeethByArch(
    User& plugin, const std::shared_ptr<DataModel::JawPair>& jawPair, const std::shared_ptr<IArchForm>& archForm,
    const JawType jawType, const ArchUtils::MovementType movementType, const FinalPosToolsParams& params );

// Moves the movable teeth of the jaw across the arch in the occlusal plane; a negative distance shrinks the arch
SMILEINSPECTORPLUGINS_API void expandArch(
    User& plugin, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const float distance,
    const TeethPositioning::ArchExpansionMode mode, const FinalPosToolsParams& params );

class HistoryActionFinePos : public SI::HistoryActions::TeethFinalXfChanged
{
public:
    HistoryActionFinePos( FinalPosTools::User& plugin, const DentalBitset& tids )
      : SI::HistoryActions::TeethFinalXfChanged( tids ), plugin_( plugin ) {};

    SMILEINSPECTORPLUGINS_API virtual void action( Type actionType ) override;
protected:
    FinalPosTools::User& plugin_;
};

// update teeth xf ( it do not change data model )
SMILEINSPECTORPLUGINS_API void updateTeethXf();

} // namespace FinalPosTools
