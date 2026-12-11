#include "StageNavigation.h"

#include "AnimationPlugin.h"
#include "MechanicalArticulator/VirtualBiteController.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "DataModel/StageController.h"

#include <cmath>

namespace
{

// The position a step lands on. Between two stages it goes to the nearer one in that direction,
// on a stage it goes a whole one further
float sNextAnimationPos( const float current )
{
    return std::floor( current ) == current ? std::floor( current ) + 1 : std::ceil( current );
}

float sPreviousAnimationPos( const float current )
{
    return std::floor( current ) == current ? std::floor( current ) - 1 : std::floor( current );
}

} // namespace

namespace StageNavigation
{

std::string disableReason()
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();

    // The animation walks the stages it recorded when it started, so a tool holding the controller
    // does not stop it - only a step that would really change the active stage is blocked
    if ( !isAnimatingMode() && DataModel::StageController::instance().isBlocked() )
        return s_tr( "Stages are being changed by another tool" );

    return {};
}

bool isAvailable()
{
    return disableReason().empty();
}

bool hasStagesToStep()
{
    // Hiding the player is agreed in principle, not in detail: whether a case with a single stage
    // should lose it, and whether a config key, the case type or both decide. Until that is settled
    // the answer stays yes and nothing disappears - the caller is already wired, so turning it on is
    // uncommenting the body below.
    return true;

    // if ( !DataModel::checkCaseOpened() )
    //     return false;
    //
    // const auto& controller = DataModel::StageController::instance();
    // return controller.getFinal().index > controller.getInitial().index;
}

bool isAnimatingMode()
{
    const auto animationPlugin = AnimationPlugin::instance();
    return animationPlugin && animationPlugin->isActive();
}

bool canGoNext()
{
    if ( !isAvailable() )
        return false;

    if ( isAnimatingMode() )
        return sNextAnimationPos( AnimationPlugin::instance()->getPos() ) <=
            AnimationPlugin::instance()->range().second;

    const auto& controller = DataModel::StageController::instance();
    if ( controller.getActive().index < controller.getFinal().index )
        return true;
    // Bite jump stage follows final
    const auto& biteJump = VirtualBiteController::instance();
    return biteJump.hasBiteJumpStage() && !biteJump.isOnBiteJumpStage();
}

bool canGoPrevious()
{
    if ( !isAvailable() )
        return false;

    if ( isAnimatingMode() )
        return sPreviousAnimationPos( AnimationPlugin::instance()->getPos() ) >=
            AnimationPlugin::instance()->range().first;

    const auto& controller = DataModel::StageController::instance();
    return controller.getActive().index > controller.getInitial().index ||
        VirtualBiteController::instance().isOnBiteJumpStage();
}

void goNext()
{
    if ( !canGoNext() )
        return;

    if ( isAnimatingMode() )
    {
        AnimationPlugin::instance()->setPos( sNextAnimationPos( AnimationPlugin::instance()->getPos() ) );
        return;
    }

    auto& controller = DataModel::StageController::instance();
    if ( controller.getActive().index == controller.getFinal().index )
    {
        VirtualBiteController::instance().enterBiteJumpStage();
        return;
    }
    (void)controller.switchTo( { controller.getActive().index + 1 } );
}

void goPrevious()
{
    if ( !canGoPrevious() )
        return;

    if ( isAnimatingMode() )
    {
        AnimationPlugin::instance()->setPos( sPreviousAnimationPos( AnimationPlugin::instance()->getPos() ) );
        return;
    }

    auto& biteJump = VirtualBiteController::instance();
    if ( biteJump.isOnBiteJumpStage() )
    {
        biteJump.leaveBiteJumpStage();
        return;
    }
    const int indexPrevious = DataModel::StageController::instance().getActive().index - 1;
    (void)DataModel::StageController::instance().switchTo( { indexPrevious } );
}

void goInitial()
{
    if ( !isAvailable() )
        return;

    if ( isAnimatingMode() )
    {
        AnimationPlugin::instance()->setPos( AnimationPlugin::instance()->range().first );
        return;
    }

    auto& controller = DataModel::StageController::instance();
    (void)controller.switchTo( controller.getInitial() );
}

void goFinal()
{
    if ( !isAvailable() )
        return;

    if ( isAnimatingMode() )
    {
        AnimationPlugin::instance()->setPos( AnimationPlugin::instance()->range().second );
        return;
    }

    // Bite jump stage, when there is one, is the last
    (void)DataModel::StageController::instance().switchToFinal( true );
}

} // namespace StageNavigation
