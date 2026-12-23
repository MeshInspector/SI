#include "WorkflowStepStaging.h"

#include "../MainThread.h"
#include "../ToothChartUtils.h"
#include "WorkflowAvailability.h"

#include "DataModel/StagingStrategies.h"

namespace Workflow::Staging
{

Step::Step() : WorkflowStateWithProgress( WorkflowType::Staging )
{}

void Step::setStartWork( std::function<void()> startWork )
{
    startWork_ = std::move( startWork );
}

bool Step::isAvailable() const
{
    return permissionDisabledReason().empty();
}

const std::string& Step::stepName() const
{
    static const std::string name = "Staging";
    return name;
}

IWorkflowState::Work Step::hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    Work work;
    if ( !jawPair )
        return work;

    if ( !checkWorkflowTypeAvailable( jawPair->getCaseType(), workflowType_, jawPair ) )
        return work;

    // locked revision is not staged, by run or by dialog
    if ( jawPair->isRevisionLocked() || !isStagingRequired( jawPair ) )
        return work;

    work.hasWork = true;
    work.callback = startWork_;
    return work;
}

void Step::runHeadless(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const HeadlessRun& /*run*/,
    std::function<void( MR::Expected<void> )> onDone )
{
    // held until scene is changed, so walk and fast forward see step busy till then
    auto progressHolder = startProgressHolding_();
    Threading::MainThread::post(
        [this, jawPair, progressHolder, onDone = std::move( onDone )]()
        {
            auto staged = stage( jawPair );
            if ( !staged )
                failProgress_( staged.error() );
            onDone( std::move( staged ) );
        } );
}

MR::Expected<void> Step::stage( const std::shared_ptr<DataModel::JawPair>& jawPair ) const
{
    if ( !jawPair )
        return MR::unexpected( std::string( "no jaw pair to stage" ) );
    if ( jawPair->isRevisionLocked() )
        return MR::unexpected( std::string( "revision is locked, it is not staged" ) );

    Logs::info( "Staging step: Simple strategy on both jaws" );
    const DentalBitset changedIds = DataModel::getTeethIds( jawPair );
    const StagingStrategies::CommonStrategyParams params;
    StagingStrategies::applySimpleStrategy( jawPair, JawType::Upper, params );
    StagingStrategies::applySimpleStrategy( jawPair, JawType::Lower, params );
    ToothChartUtils::correctExtractedOnStageTeethStatus(
        jawPair, DataModel::StageController::instance().getFinal().index );

    EventDataTeethChanged eventData{ changedIds };
    DataModel::signal()( { Event::Type::TeethStagingChanged, &eventData } );

    // strategy counts stages its own way: where it left pair as it was, step would be asked again, and again
    if ( isStagingRequired( jawPair ) )
        return MR::unexpected( std::string( "Simple strategy left setup not staged" ) );
    return {};
}

bool isStagingRequired( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !jawPair )
        return false;

    // presented on any stage: tooth treatment does not carry has nothing to stage
    const auto teeth = DataModel::getTeethPresented( jawPair, INT_MAX );
    for ( const std::shared_ptr<DataModel::Tooth>& tooth : teeth )
    {
        // plan staged already, by strategy or by hand, is not run's to redo
        if ( tooth->getStages().isStaged() )
            return false;
    }

    // teeth and limits strategy itself counts stages by: where one stage is enough, it leaves plan as it is
    const auto& restrictions = jawPair->getStageRestrictions();
    for ( const std::shared_ptr<DataModel::Tooth>& tooth : teeth )
    {
        const ToothID toothId = tooth->getToothID();
        if ( !tooth->getStages().isStagingRequired() || !restrictions.index()[toothId] ||
             !DataModel::isToothMovable( jawPair, toothId ) )
            continue;
        if ( DataModel::findStageNumberRequirementForTooth( tooth, restrictions[toothId] ) > 1.f )
            return true;
    }
    return false;
}

} // namespace Workflow::Staging
