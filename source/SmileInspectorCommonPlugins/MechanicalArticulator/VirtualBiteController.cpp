#include "VirtualBiteController.h"

#include "SmileInspectorCommonPlugins/AppStatePlugin.h"

#include "DentalGeometry/VirtualBiteJump.h"

#include "DataModelUtils/VirtualBiteUtils.h"

#include "MRViewer/MRAppendHistory.h"

namespace
{

DataModel::VirtualBiteXfs sVirtualBiteXfs( const DataModel::JawPair& jawPair )
{
    return {
        jawPair.getVirtualBite(), jawPair.getVirtualBiteNumStages(), jawPair.getVirtualBiteFinal(),
        jawPair.getVirtualBiteModeField() };
}

} // namespace

VirtualBiteController& VirtualBiteController::instance()
{
    static VirtualBiteController biteJumpController_;
    return biteJumpController_;
}

void VirtualBiteController::calcVirtualBite( const std::optional<DataModel::VirtualBiteMode> mode )
{
    const auto& jawPair = DataModel::getActiveJawPair();
    // Mode is read from data, so before clearing it
    const VirtualBiteJump::Params params{ .mode = mode.value_or( DataModel::getVirtualBiteMode( jawPair ) ) };

    clearVirtualBite();
    jawPair->setVirtualBite( VirtualBiteJump::calcVirtualBite( jawPair, params ) );
}

void VirtualBiteController::setVirtualBiteMode( const DataModel::VirtualBiteMode mode )
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !isVirtualBiteComputed() || DataModel::getVirtualBiteMode( jawPair ) == mode )
        return;

    jawPair->setVirtualBite( VirtualBiteJump::changeVirtualBiteMode( jawPair, mode ) );
    jawPair->setOnBiteJumpStage( false );
    // Jaws take new jump of active stage
    setVirtualBiteOn( isVirtualBiteOn() );
}

void VirtualBiteController::initVirtualBite( const DataModel::VirtualBiteMode mode )
{
    DataModel::VirtualBiteXfs xfs;
    if ( DataModel::hasVirtualBiteStages( mode ) )
    {
        // Initial entry puts map in effect, see getJawVirtualBiteXf()
        xfs.stages[0] = MR::AffineXf3f();
        xfs.numStages = DataModel::StageController::instance().count();
    }
    if ( mode != DataModel::VirtualBiteMode::PerStageWithoutFinal )
        xfs.final = MR::AffineXf3f();
    xfs.mode = mode;
    DataModel::getActiveJawPair()->setVirtualBite( std::move( xfs ) );
}

void VirtualBiteController::setVirtualBiteOn( bool on )
{
    if ( const auto& jawPair = DataModel::getActiveJawPair() )
    {
        jawPair->enableVirtualBiteJump( on );
        // Hidden jump has no stage of its own
        if ( !on )
            jawPair->setOnBiteJumpStage( false );

        const int activeStageIndex = DataModel::getActiveStageIndex();

        for ( const auto jawType : { JawType::Upper, JawType::Lower } )
        {
            const auto jawTransform =
                getJawTransform( jawPair, jawType, activeStageIndex, DataModel::isVirtualBiteApplied( jawPair ) );
            AppState::changeJawXf( DataModel::getJaw( jawPair, jawType ), jawTransform );
        }
        DataModel::signal()( { Event::Type::VirtualBiteJumpOnOff } );
    }
}

void VirtualBiteController::showVirtualBite( const bool on )
{
    setVirtualBiteOn( on );
    if ( on && DataModel::StageController::instance().isFinalActive() )
        enterBiteJumpStage();
}

void VirtualBiteController::applyOnCaseOpen()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return;

    const bool show = DataModel::isVirtualBiteShownOnCaseOpen( jawPair );

    // Nothing to show and nothing to hide: jaws keep xfs the case was loaded with
    if ( !show && !isVirtualBiteOn() )
        return;
    showVirtualBite( show );
}

bool VirtualBiteController::isVirtualBiteOn() const
{
    if ( const auto& jawPair = DataModel::getActiveJawPair() )
        return jawPair->isVirtualBiteJumpEnabled();
    return false;
}

bool VirtualBiteController::isVirtualBiteComputed() const
{
    const auto& jawPair = DataModel::getActiveJawPair();
    return !jawPair->getVirtualBite().empty() || jawPair->getVirtualBiteFinal();
}

void VirtualBiteController::clearVirtualBite()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    jawPair->clearVirtualBite();
    setVirtualBiteOn( false );
}

bool VirtualBiteController::hasBiteJumpStage() const
{
    return DataModel::hasBiteJumpStage( DataModel::getActiveJawPair() );
}

bool VirtualBiteController::isOnBiteJumpStage() const
{
    const auto& jawPair = DataModel::getActiveJawPair();
    return jawPair && jawPair->isOnBiteJumpStage();
}

void VirtualBiteController::enterBiteJumpStage()
{
    if ( !hasBiteJumpStage() || isOnBiteJumpStage() )
        return;

    auto& stageController = DataModel::StageController::instance();
    if ( !stageController.isBlocked() )
        (void)stageController.switchToFinal( true );
}

void VirtualBiteController::leaveBiteJumpStage()
{
    if ( !isOnBiteJumpStage() )
        return;

    DataModel::getActiveJawPair()->setOnBiteJumpStage( false );
    setVirtualBiteOn( isVirtualBiteOn() );
}

void VirtualBiteController::toggleResetOnStagingChange( bool on )
{
    doResetOnStagingChanges_ = on;
}

bool VirtualBiteController::resetVirtualBiteIfNeeded()
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !isVirtualBiteComputed() )
        return false;

    // Final positions do not depend on staging, and final jump is read wherever final stage goes
    if ( !DataModel::hasVirtualBiteStages( DataModel::getVirtualBiteMode( jawPair ) ) )
        return false;

    // Kept while final position is edited, not to recompute bite on each move
    if ( !doResetOnStagingChanges_ )
        return false;

    jawPair->resetVirtualBiteStages();
    return true;
}

VirtualBiteChanged::VirtualBiteChanged( const std::string& name, const std::shared_ptr<DataModel::JawPair>& jawPair )
  : name_( name ), jawPair_( jawPair )
{
    if ( jawPair_ )
        xfs_ = sVirtualBiteXfs( *jawPair_ );
}

void VirtualBiteChanged::action( Type )
{
    if ( !jawPair_ )
        return;

    auto present = sVirtualBiteXfs( *jawPair_ );
    jawPair_->setVirtualBite( std::move( xfs_ ) );
    xfs_ = std::move( present );

    // Jaws take restored jump, shown as before
    auto& controller = VirtualBiteController::instance();
    if ( jawPair_ == DataModel::getActiveJawPair() )
        controller.setVirtualBiteOn( controller.isVirtualBiteOn() );
}

size_t VirtualBiteChanged::heapBytes() const
{
    // Map node: key, xf and tree links
    return name_.capacity() + xfs_.stages.size() * ( sizeof( int ) + sizeof( MR::AffineXf3f ) + 4 * sizeof( void* ) );
}

void VirtualBiteChanged::filterHistory()
{
    MR::FilterHistoryByCondition( []( const std::shared_ptr<MR::HistoryAction>& action )
                                  { return bool( std::dynamic_pointer_cast<VirtualBiteChanged>( action ) ); } );
}
