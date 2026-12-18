#include "WorkflowStepRealGingivaGenerator.h"

#include "WorkflowAvailability.h"

#include "DataModelUtils/MainThread.h"

#include "DentalGeometry/GingivaData.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/GingivaScan.h"
#include "DataModel/RealGingiva.h"

namespace Workflow::RealGingivaGenerator
{

Step::Step() : WorkflowStateWithProgress( WorkflowType::RealGingiva )
{}

void Step::setStartWork( std::optional<std::function<void()>> startWork )
{
    const std::lock_guard lock( startWorkMutex_ );
    startWork_ = std::move( startWork );
}

bool Step::isAvailable() const
{
    return permissionDisabledReason().empty();
}

const std::string& Step::stepName() const
{
    static const std::string name = "Real Gingiva";
    return name;
}

IWorkflowState::Work Step::hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    Work work;
    if ( !jawPair || !checkWorkflowTypeAvailable( jawPair->getCaseType(), workflowType_, jawPair ) )
        return work;
    if ( RealGingiva::jawsNeedingZeroStage( jawPair ).empty() )
        return work;

    work.hasWork = true;
    // callback only from open dialog and for permitted user, else run calls runHeadless; locked: Fast Forward asks
    // from its worker while dialog sets it on main thread
    std::optional<std::function<void()>> startWork;
    {
        const std::lock_guard lock( startWorkMutex_ );
        startWork = startWork_;
    }
    if ( startWork && permissionDisabledReason().empty() )
    {
        work.callback = std::move( *startWork );
        work.callbackDefinition = "Build the real gingiva of this jaw and go on to the next.";
        // after one jaw dialog stays: on next jaw, or showing both once none is left
        work.stayInPluginAfterWorkFinished = true;
    }
    return work;
}

void Step::runHeadless(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const HeadlessRun& run,
    std::function<void( MR::Expected<void> )> onDone )
{
    // held until scene is changed, so walk and fast forward see step busy till then; let go before onDone
    auto progressHolder = std::make_shared<ProgressHolder>( startProgressHolding_() );
    const BuildParams params = loadBuildParams();
    const std::vector<JawType> jawTypes = RealGingiva::jawsNeedingZeroStage( jawPair );
    Threading::runInBackground(
        run.mainThread,
        [jawPair, jawTypes, savedTrimlines = RealGingiva::collectSavedTrimlines( jawPair, jawTypes ), params,
         progressCb = Threading::stoppable( {} )]()
        {
            return RealGingiva::buildZeroStages(
                jawPair, jawTypes, {}, savedTrimlines, params.initialTrimline, params.zeroStage, progressCb );
        },
        [this, jawPair, deformerType = params.deformation.deformer, progressHolder,
         onDone = std::move( onDone )]( std::vector<RealGingiva::BuiltJaw> builtJaws )
        {
            auto result = applyBuiltJaws( jawPair, std::move( builtJaws ), deformerType );
            // walk asking again would build same jaws again
            if ( result && hasWork( jawPair ).hasWork )
                result =
                    MR::unexpected( std::string( "Real gingiva: a jaw still needs its zero stage after the build" ) );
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

BuildParams loadBuildParams()
{
    return {
        .initialTrimline =
            MLHelpers::getConfig<RealGingiva::InitialTrimlineParams, "technical.Plugins.RealGingiva.initialTrimline">(),
        .zeroStage = MLHelpers::getConfig<RealGingiva::ZeroStageParams, "technical.Plugins.RealGingiva.zeroStage">(),
        .deformation =
            MLHelpers::getConfig<RealGingiva::DeformationParams, "technical.Plugins.RealGingiva.deformation">(),
    };
}

MR::Expected<void> applyBuiltJaws(
    const std::shared_ptr<DataModel::JawPair>& jawPair, std::vector<RealGingiva::BuiltJaw> builtJaws,
    const DataModel::GingivaDeformerType deformerType )
{
    std::string errors;
    bool canceled = false;
    for ( RealGingiva::BuiltJaw& builtJaw : builtJaws )
    {
        const JawType jawType = builtJaw.jawType;
        if ( !builtJaw.geometry && builtJaw.geometry.error() == MR::stringOperationCanceled() )
        {
            Logs::info( "Real gingiva of the {} jaw: the build was canceled", toString( jawType ) );
            canceled = true;
            continue;
        }
        if ( !builtJaw.geometry )
        {
            Logs::error( "Real gingiva of the {} jaw: {}", toString( jawType ), builtJaw.geometry.error() );
            errors += fmt::format(
                "{}{} jaw: {}", errors.empty() ? "" : "; ", toString( jawType ), builtJaw.geometry.error() );
            continue;
        }
        const auto realGingiva = DataModel::makeRealGingiva(
            std::move( *builtJaw.geometry ), RealGingiva::chooseDeformerType( jawPair, jawType, deformerType ),
            RealGingiva::loadDeformerParams() );
        if ( !DataModel::addRealGingiva( jawPair, jawType, realGingiva ) )
        {
            // old real gingiva is gone already, so jaw goes back to fake one
            Logs::error( "Real gingiva of the {} jaw: the jaw did not take it", toString( jawType ) );
            DataModel::setJawGingivaType( jawPair, jawType, DataModel::GingivaType::FakeGingiva );
            errors += fmt::format( "{}{} jaw: not taken", errors.empty() ? "" : "; ", toString( jawType ) );
            continue;
        }
        DataModel::setJawGingivaType( jawPair, jawType, DataModel::GingivaType::RealGingiva );
        if ( const auto gingivaScan = DataModel::getGingivaScan( jawPair, jawType );
             gingivaScan && gingivaScan->meshPtr() )
            DataModel::setRealGingivaTrimline(
                jawPair, jawType, RealGingiva::makeSavedTrimline( *gingivaScan->meshPtr(), builtJaw.trimline ) );
        // stages of real gingiva are built by whoever keeps prepared deformers; with none, here
        if ( !realGingiva->hasThreadSafeGingivaDeformer() )
            installStageGingivaBuilder( jawPair, DataModel::GingivaType::RealGingiva );
        Logs::info( "Real gingiva of the {} jaw built", toString( jawType ) );
    }

    if ( !errors.empty() )
        return MR::unexpected( "Real gingiva: " + errors );
    if ( canceled )
        return MR::unexpectedOperationCanceled();
    return {};
}

} // namespace Workflow::RealGingivaGenerator
