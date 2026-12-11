#include "StageController.h"

#include "DataModelUtils.h"
#include "Event.h"
#include "JawPair.h"
#include "Tooth.h"

#include "Utils/Logs.h"

namespace DataModel
{

StageController::StageController() : initial_{ 0 }, upperFinal_{ 1 }, lowerFinal_{ 1 }, active_{ 0 }
{}

StageController& StageController::instance()
{
    static StageController player_;
    return player_;
}

MR::Expected<void> StageController::setFinal( const StageID stage, JawType jawType /* = JawType::Unknown */ )
{
    assert( !isBlocked_ );
    assert( stage.index >= 0 );
    if ( isBlocked_ )
    {
        const std::string error = fmt::format(
            "Failed to change final stage because stage controller is blocked; finalStage: {}, newFinalStage: {}",
            getFinal().index, stage.index );
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }
    if ( stage.index < 0 )
    {
        const std::string error =
            fmt::format( "Failed to set negative stage as final; newFinalStage: {}", stage.index );
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    if ( jawType == JawType::Upper )
    {
        upperFinal_ = stage;
    }
    else if ( jawType == JawType::Lower )
    {
        lowerFinal_ = stage;
    }
    else if ( jawType == JawType::Unknown )
    {
        upperFinal_ = stage;
        lowerFinal_ = stage;
    }

    return {};
}

void StageController::keepOnlyInitialAndFinal()
{
    (void)setFinal( { 1 } ); // TODO: process potential error
}

MR::Expected<void> StageController::switchTo( const StageID stage, const bool sendSignal )
{
    return switchTo_( stage, sendSignal, false );
}

MR::Expected<void> StageController::switchToFinal( const bool withBiteJump )
{
    const bool onBiteJumpStage = withBiteJump && hasBiteJumpStage( getActiveJawPair() );
    return switchTo_( getFinal(), true, onBiteJumpStage );
}

MR::Expected<void> StageController::switchTo_( const StageID stage, const bool sendSignal, const bool onBiteJumpStage )
{
    assert( !isBlocked_ );

    if ( isBlocked_ )
    {
        const std::string error = fmt::format(
            "Failed to activate stage because stage controller is blocked; activeStage: {}, newActiveStage: {}",
            active_.index, stage.index );
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    if ( stage.index < 0 )
    {
        const std::string error = fmt::format(
            "Failed to activate stage with negative index; activeStage: {}, newActiveStage: {}", active_.index,
            stage.index );
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    if ( stage.index > getFinal().index )
    {
        const std::string error = fmt::format(
            "Failed activate stage out of range; newActiveStage: {}, maxActiveStage: {}", stage.index,
            getFinal().index );
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    if ( sendSignal )
    {
        // Set before signal, so jaws are placed for it at once
        if ( const auto& jawPair = getActiveJawPair() )
            jawPair->setOnBiteJumpStage( onBiteJumpStage );
        EventDataStageChanged eventData{ active_ };
        active_ = stage;
        DataModel::signal()( { Event::Type::StageChanged, &eventData } );
    }
    return {};
}

StageID StageController::getInitial() const
{
    return initial_;
}

StageID StageController::getFinal( JawType jawType /* = JawType::Unknown */ ) const
{
    if ( jawType == JawType::Upper )
    {
        return upperFinal_;
    }
    else if ( jawType == JawType::Lower )
    {
        return lowerFinal_;
    }
    else /* if ( jawType == JawType::Unknown ) */
    {
        return std::max( upperFinal_, lowerFinal_ );
    }
}

StageID StageController::getActive() const
{
    return active_;
}

bool StageController::isInitialActive() const
{
    return active_ == initial_;
}

bool StageController::isFinalActive( JawType jawType /* = JawType::Unknown */ ) const
{
    return active_ == getFinal( jawType );
}

int StageController::count( JawType jawType /* = JawType::Unknown */ ) const
{
    return getFinal( jawType ).index - getInitial().index + 1;
}

} // namespace DataModel
