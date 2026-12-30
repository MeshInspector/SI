// Desktop only: wasm runs steps from their dialogs alone
#ifndef __EMSCRIPTEN__

#include "FastForwardRun.h"

#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/Workflow/WorkflowAvailability.h"

#include "DataModel/DataModelUtils.h"
#include "DataModel/JawPair.h"

#include "Utils/Logs.h"

#include <fmt/ranges.h>
#include <magic_enum/magic_enum.hpp>

namespace
{

constexpr int cLibrariesPollPeriodMs = 1000;
constexpr auto cLibrariesTimeout = std::chrono::minutes( 5 );

} // namespace

namespace ConsoleTask
{

MR::Expected<void> checkTargetIsAutomatic(
    const std::optional<WorkflowType> requested, const std::string_view argumentName )
{
    if ( requested && !Workflow::isAutomaticStep( *requested ) )
        return MR::unexpected(
            fmt::format(
                "{} {} has no automatic part: a run cannot do it", argumentName,
                magic_enum::enum_name( *requested ) ) );
    return {};
}

MR::Expected<WorkflowType> resolveFastForwardTarget(
    const std::optional<WorkflowType> requested, const std::shared_ptr<DataModel::JawPair>& jawPair,
    const std::string_view argumentName )
{
    const Utils::CaseType caseType = jawPair->getCaseType();
    if ( !requested )
    {
        const WorkflowType last = Workflow::getFastForwardLastAutomaticStep( caseType, jawPair );
        if ( last == WorkflowType::None )
            return MR::unexpected(
                fmt::format(
                    "no step of technical.Workflow.FastForward.Enabled.{} on the path of the case runs on its own",
                    magic_enum::enum_name( caseType ) ) );
        return last;
    }
    const auto path = Workflow::getWorkflowPath( caseType, jawPair );
    if ( !Workflow::canBeInRun( path, *requested ) )
        return MR::unexpected(
            fmt::format( "{} {} is not on the path of the case", argumentName, magic_enum::enum_name( *requested ) ) );
    const auto listed = Workflow::getFastForwardSteps( caseType );
    if ( std::find( listed.begin(), listed.end(), *requested ) == listed.end() )
        return MR::unexpected(
            fmt::format(
                "{} {} is not in technical.Workflow.FastForward.Enabled.{}: a run never does it", argumentName,
                magic_enum::enum_name( *requested ), magic_enum::enum_name( caseType ) ) );
    if ( !Workflow::checkStepPermission( *requested ) )
        return MR::unexpected(
            fmt::format(
                "{} {}: the user has no right to run it", argumentName, magic_enum::enum_name( *requested ) ) );
    return *requested;
}

std::vector<WorkflowType> fastForwardStepsAhead(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const WorkflowType stopAfter )
{
    std::vector<WorkflowType> stepsAhead;
    if ( !jawPair )
        return stepsAhead;
    const auto path = Workflow::getWorkflowPath( jawPair->getCaseType(), jawPair );
    for ( const auto workflowType : Workflow::getFastForwardSteps( jawPair->getCaseType() ) )
    {
        if ( !Workflow::canBeInRun( path, workflowType ) || Workflow::isStepPast( jawPair, workflowType, stopAfter ) )
            continue;
        const auto step = Workflow::getStep( workflowType );
        // step not available yet gets its work from steps before it
        if ( step && ( !step->isAvailable() || step->hasWork( jawPair ).hasWork ) )
            stepsAhead.push_back( workflowType );
    }
    return stepsAhead;
}

bool asksCloudAi( const WorkflowType workflowType )
{
    return workflowType == WorkflowType::Segmentation || workflowType == WorkflowType::Articulation ||
        workflowType == WorkflowType::FinalPos;
}

FastForwardRun::FastForwardRun( BeforeSteps beforeSteps ) : beforeSteps_( std::move( beforeSteps ) )
{}

void FastForwardRun::start( const WorkflowType stopAfter, std::function<void( MR::Expected<void> )> onDone )
{
    stopAfter_ = stopAfter;
    stepsAsked_ = false;
    stopRequested_ = false;
    onDone_ = std::move( onDone );
    librariesWaitStart_ = std::chrono::steady_clock::now();
    waitForLibraries_();
}

// Matching and attachments take libraries on disk when they come: run waits till those it needs are fetched
void FastForwardRun::waitForLibraries_()
{
    const auto jawPair = DataModel::getActiveJawPair();
    const auto pending = jawPair ? Workflow::librariesDownloadingForRun( jawPair->getCaseType(), stopAfter_ )
                                 : std::vector<std::string>{};
    if ( pending.empty() )
    {
        librariesPoll_.stop();
        askToStartSteps_();
        return;
    }
    if ( std::chrono::steady_clock::now() - librariesWaitStart_ > cLibrariesTimeout )
    {
        librariesPoll_.stop();
        deliver_(
            MR::unexpected(
                fmt::format(
                    "libraries did not download in {} min: {}", cLibrariesTimeout.count(),
                    fmt::join( pending, ", " ) ) ) );
        return;
    }
    if ( librariesPoll_.isStarted() )
        return;
    Logs::info( "Fast Forward: waiting for libraries {}.", fmt::join( pending, ", " ) );
    librariesPoll_.start(
        [this]()
        {
            if ( !librariesCheckPosted_.exchange( true ) )
                Threading::MainThread::post(
                    [this]()
                    {
                        librariesCheckPosted_ = false;
                        waitForLibraries_();
                    } );
            return true;
        },
        cLibrariesPollPeriodMs );
}

void FastForwardRun::askToStartSteps_()
{
    // once: stale check of libraries queued before poll stopped must not start steps again
    if ( stepsAsked_ )
        return;
    stepsAsked_ = true;
    if ( beforeSteps_ )
        beforeSteps_( [this]() { startSteps_(); } );
    else
        startSteps_();
}

// Step that has dialog only ends run: it is to be moved below plugins, not handed to its dialog
void FastForwardRun::startSteps_()
{
    Logs::info( "Fast Forward: running workflow steps (stop after {}).", magic_enum::enum_name( stopAfter_ ) );
    Workflow::HeadlessRun run;
    run.chargeMeteredAction = true;
    run.stopRequested = [this]()
    {
        return stopRequested_.load();
    };
    Workflow::runSteps(
        DataModel::getActiveJawPair(), stopAfter_, run,
        [this]( Workflow::IWorkflowState* const step )
        {
            deliver_(
                MR::unexpected( fmt::format( "step {} has dialog only: a run cannot do it", step->stepName() ) ) );
        },
        [this]( MR::Expected<void> result ) { deliver_( std::move( result ) ); } );
}

void FastForwardRun::deliver_( MR::Expected<void> result )
{
    if ( !onDone_ )
        return;
    auto onDone = std::move( onDone_ );
    onDone_ = {};
    onDone( std::move( result ) );
}

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
