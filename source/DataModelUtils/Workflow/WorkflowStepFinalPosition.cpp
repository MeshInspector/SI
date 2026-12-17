#include "WorkflowStepFinalPosition.h"

#include "WorkflowAvailability.h"

#include "DataModelUtils/FinalPos/FinalPosPredictor.h"
#include "DataModelUtils/FinalPos/FinalPosTools.h"
#include "DataModelUtils/MainThread.h"

#include "DentalGeometry/IPContactsRedistribution.h"

#include "DataModel/CaseObjects.h"

namespace
{

// Tools that finish predicted arrangement, as the dialog applies them, with no history
void sFinishPrediction( const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalBitset& region )
{
    if ( !MLHelpers::getConfig<bool, "technical.FinalPosPlugin.AIPrediction.applyFinalPosAIPostProcessing">() )
        return;
    const auto directionType = static_cast<IPContactsRedistribution::DirectionType>(
        MLHelpers::getConfig<int, "technical.IPContactsRedistribution.defaultDirections">() );
    const FinalPos::ToolParams params{ .teethRegion = region };
    FinalPos::levelingCentralIncisors( jawPair, params );
    FinalPos::closeDiastema( jawPair, params );
    FinalPos::redistribute( jawPair, directionType, params );
}

} // namespace

namespace Workflow::FinalPosition
{

Step::Step() : WorkflowStateWithProgress( WorkflowType::FinalPos )
{}

void Step::setStartWork( std::optional<std::function<void()>> startWork )
{
    startWork_ = std::move( startWork );
}

bool Step::isAvailable() const
{
    return permissionDisabledReason().empty();
}

const std::string& Step::stepName() const
{
    static const std::string name = "Final Position";
    return name;
}

IWorkflowState::Work Step::hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    Work work;
    if ( !jawPair )
        return work;
    if ( !checkWorkflowTypeAvailable( jawPair->getCaseType(), workflowType_, jawPair ) )
        return work;

    // a movable tooth with final xf of its own is a final position already made; with no tooth movable in final
    // position the prediction has nothing to move
    bool anyToPredict = false;
    for ( const std::shared_ptr<DataModel::Tooth>& tooth :
          DataModel::getTeeth( jawPair, JawType::Unknown, DataModel::ExactToothType::Tooth ) )
    {
        const ToothID tid = tooth->getToothID();
        if ( !DataModel::isToothMovable( jawPair, tid ) )
            continue;
        const auto& stages = tooth->getStages();
        if ( stages.getFinalXf() != stages.getInitialXf() )
            return work;
        anyToPredict = anyToPredict || DataModel::isToothMovableInFinePos( jawPair, tid );
    }
    if ( !anyToPredict )
        return work;

    work.hasWork = true;
    // only an open dialog works when told to, and only for a user allowed to; with none, a window opens it, and a
    // run calls runHeadless
    if ( startWork_ && permissionDisabledReason().empty() )
    {
        work.callback = *startWork_;
        work.callbackDefinition = "Run AI Final Position.";
    }
    return work;
}

void Step::runHeadless(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const HeadlessRun& run,
    std::function<void( MR::Expected<void> )> onDone )
{
    // held until scene is changed, so walk and fast forward see step busy till then; let go before onDone
    auto progressHolder = std::make_shared<ProgressHolder>( startProgressHolding_() );
    predictAndApply(
        jawPair,
        { .predictFromCurrent =
              MLHelpers::getConfig<bool, "technical.FinalPosPlugin.AIPrediction.doPredictFromCurrentToothPosition">(),
          .chargeMeteredAction = run.chargeMeteredAction && DataModel::Case::instance().isFromCMS() },
        run.mainThread,
        [this, jawPair, progressHolder, onDone = std::move( onDone )]( MR::Expected<void> result )
        {
            // a walk asking again would predict and charge again
            if ( result && hasWork( jawPair ).hasWork )
                result = MR::unexpected( std::string( "AI Final Position: prediction changed no tooth" ) );
            if ( !result )
            {
                if ( result.error() == MR::stringOperationCanceled() )
                    cancelProgress_();
                else
                    failProgress_( result.error() );
            }
            progressHolder->reset();
            onDone( std::move( result ) );
        } );
}

void predictAndApply(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const FinalPos::PredictionOptions& options,
    const Threading::MainThread& mainThread, std::function<void( MR::Expected<void> )> onDone )
{
    const DentalBitset region = DataModel::getTeethIdsMovableInFinePos( jawPair );
    auto request = FinalPos::makePredictionRequest( jawPair, region, options );
    if ( !request )
        return onDone( MR::unexpected( request.error() ) );

    // Scene part, on main thread
    auto finish =
        [jawPair, region, onDone = std::move( onDone )]( const MR::Expected<FinalPos::Prediction>& prediction )
    {
        if ( !prediction )
            return onDone( MR::unexpected( prediction.error() ) );
        if ( prediction->applied > 0 )
        {
            FinalPos::applyPrediction( jawPair, *prediction );
            sFinishPrediction( jawPair, region );
        }
        else if ( prediction->responseTransformsCount > 0 )
        {
            Logs::warn(
                "AI Final Position: response had {} transform entries, but none were applied.",
                prediction->responseTransformsCount );
        }
        Logs::info(
            "AI Final Position: prepared {} tooth clouds in {} and applied {} transforms.",
            prediction->preparedTeethCount, prediction->tempRootStr, prediction->applied );
        onDone( {} );
    };

    Threading::runInBackground(
        mainThread, [request = std::move( *request ), progressCb = Threading::stoppable( {} )]()
        { return FinalPos::predict( request, progressCb ); }, std::move( finish ) );
}

} // namespace Workflow::FinalPosition
