#pragma once

#include "exports.h"

#include "JawType.h"

#include "MRMesh/MRExpected.h"

#include <memory>
#include <vector>

namespace DataModel
{

class JawPair;

struct StageID
{
    int index = 0;

    bool operator==( const StageID& other ) const = default;
    bool operator<( const StageID& other ) const { return index < other.index; };
};

class StageController
{
    StageController();
public:
    StageController( const StageController& ) = delete;
    StageController& operator=( const StageController& ) = delete;
    StageController( StageController&& ) = delete;
    StageController& operator=( StageController&& ) = delete;

    DATAMODEL_API static StageController& instance();

    DATAMODEL_API MR::Expected<void> setFinal( const StageID stage, JawType jawType = JawType::Unknown );
    DATAMODEL_API void keepOnlyInitialAndFinal();
    // Leaves bite jump stage of active pair, see hasBiteJumpStage()
    DATAMODEL_API MR::Expected<void> switchTo( const StageID stage, const bool sendSignal = true );
    // withBiteJump lands on bite jump stage after final when active pair has one
    DATAMODEL_API MR::Expected<void> switchToFinal( const bool withBiteJump );
    DATAMODEL_API StageID getInitial() const;
    DATAMODEL_API StageID getFinal( JawType jawType = JawType::Unknown ) const;
    DATAMODEL_API StageID getActive() const;
    DATAMODEL_API bool isInitialActive() const;
    DATAMODEL_API bool isFinalActive( JawType jawType = JawType::Unknown ) const;
    DATAMODEL_API int count( JawType jawType = JawType::Unknown ) const;
    void setBlocked( const bool isBlocked ) { isBlocked_ = isBlocked; }
    bool isBlocked() const { return isBlocked_; }
    void setPlaying( const bool isPlaying ) { isPlaying_ = isPlaying; }
    bool isPlaying() const { return isPlaying_; }
private:
    MR::Expected<void> switchTo_( const StageID stage, const bool sendSignal, const bool onBiteJumpStage );
    StageID initial_;

    StageID upperFinal_;
    StageID lowerFinal_;

    StageID active_;
    bool isBlocked_ = false;
    bool isPlaying_ = false;
};

} // namespace DataModel
