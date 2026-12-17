#pragma once
#include "exports.h"

#include "SmileInspectorCommonPlugins/HistoryActions.h"

#include "DentalGeometry/AutoIPR.h"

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

// Tools of DataModelUtils/FinalPos/FinalPosTools, with history written when params ask for it
SMILEINSPECTORPLUGINS_API void redistribute(
    const IPContactsRedistribution::DirectionType& directionType, const JawType jawType, User& plugin,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const FinalPosToolsParams& params = {} );
SMILEINSPECTORPLUGINS_API void redistribute(
    const IPContactsRedistribution::DirectionType& directionType, User& plugin,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const FinalPosToolsParams& params = {} );

SMILEINSPECTORPLUGINS_API void closeDiastema(
    const JawType jawType, User& plugin, const std::shared_ptr<DataModel::JawPair>& jawPair,
    const FinalPosToolsParams& params = {} );
SMILEINSPECTORPLUGINS_API void closeDiastema(
    User& plugin, const std::shared_ptr<DataModel::JawPair>& jawPair, const FinalPosToolsParams& params = {} );

SMILEINSPECTORPLUGINS_API void levelingCentralIncisors(
    User& plugin, const std::shared_ptr<DataModel::JawPair>& jawPair, const FinalPosToolsParams& params );

// Maintain height position of teeth using "clinical.automationTools.leveling.teethLevels" parameters in config
SMILEINSPECTORPLUGINS_API void leveling(
    User& plugin, const std::shared_ptr<DataModel::JawPair>& jawPair, ToothID id, const FinalPosToolsParams& params );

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

// What Auto IPR added over the jaws it went through
struct AutoIPRSummary
{
    float addedTotal = 0.f; // mm
    int contactCount = 0; // the contacts IPR was added to
    int shortOfNeedCount = 0; // the contacts left overlapping deeper than maxUncompensatedOverlap
    std::vector<AutoIPR::ShortContact> shortContacts; // of the last pass, with the limit that kept each one short
};

// Adds IPR on stage 0 to every overlapping final contact with a tooth in the region, within the limits
SMILEINSPECTORPLUGINS_API AutoIPRSummary autoIPR(
    const std::vector<JawType>& jawTypes, const AutoIPR::Limits& limits,
    const std::optional<DentalBitset>& teethRegion = std::nullopt,
    const AutoIPR::Allocation allocation = AutoIPR::Allocation::PerContact, const bool writeHistory = true );

// Redistributes the jaws, then gives each the sum of its overlaps and redistributes again, as many times as the config
// says, so the IPR is no more than the redistribution needs; a last pass per contact covers what is left
SMILEINSPECTORPLUGINS_API AutoIPRSummary autoIPRWithRedistribution(
    User& plugin, const IPContactsRedistribution::DirectionType& directionType, const std::vector<JawType>& jawTypes,
    const AutoIPR::Limits& limits, const FinalPosToolsParams& params );

// Removes every planned IPR of the jaws, on every stage; returns how much was removed, mm
SMILEINSPECTORPLUGINS_API float resetIPR( const std::vector<JawType>& jawTypes, const bool writeHistory = true );

class HistoryActionFinePos : public SI::HistoryActions::TeethFinalXfChanged
{
public:
    HistoryActionFinePos( FinalPosTools::User& plugin, const DentalBitset& tids )
      : SI::HistoryActions::TeethFinalXfChanged( tids ), plugin_( plugin ) {};

    SMILEINSPECTORPLUGINS_API virtual void action( Type actionType ) override;
protected:
    FinalPosTools::User& plugin_;
};

} // namespace FinalPosTools
