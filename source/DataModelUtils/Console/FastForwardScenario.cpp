// Desktop only: wasm has no command line to ask for run
#ifndef __EMSCRIPTEN__

#include "ConsoleScenario.h"

#include "DataModelUtils/Workflow/WorkflowAvailability.h"

#include "DataModel/JawPair.h"

#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <memory>
#include <optional>
#include <string>

// Scenarios of workflow: case from scans, case file or case of CMS, steps of technical.Workflow.FastForward.Enabled
// that run on their own up to target, result into folder and, if asked, to CMS. Target run cannot reach fails it
// before any work

namespace
{

// Target checked before any work, else AI is paid for run that fails: on path, listed and permitted
MR::Expected<WorkflowType> sResolveTarget(
    const std::optional<WorkflowType> requestedStop, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    const Utils::CaseType caseType = jawPair->getCaseType();
    if ( !requestedStop )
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
    if ( !Workflow::canBeInRun( path, *requestedStop ) )
        return MR::unexpected(
            fmt::format( "stop_after {} is not on the path of the case", magic_enum::enum_name( *requestedStop ) ) );
    const auto& listed = Workflow::getFastForwardSteps( caseType );
    if ( std::find( listed.begin(), listed.end(), *requestedStop ) == listed.end() )
        return MR::unexpected(
            fmt::format(
                "stop_after {} is not in technical.Workflow.FastForward.Enabled.{}: a run never does it",
                magic_enum::enum_name( *requestedStop ), magic_enum::enum_name( caseType ) ) );
    if ( !Workflow::checkStepPermission( *requestedStop ) )
        return MR::unexpected(
            fmt::format( "stop_after {}: the user has no right to run it", magic_enum::enum_name( *requestedStop ) ) );
    return *requestedStop;
}

// Needs no case, so goes before case_id case is opened
MR::Expected<void> sCheckTargetIsAutomatic( const std::optional<WorkflowType> requestedStop )
{
    if ( requestedStop && !Workflow::isAutomaticStep( *requestedStop ) )
        return MR::unexpected(
            fmt::format(
                "stop_after {} has no automatic part: a run cannot do it", magic_enum::enum_name( *requestedStop ) ) );
    return {};
}

// Step run of open case goes up to and including, into @p target
MR::Expected<void> sFindTarget( const std::optional<WorkflowType> requestedStop, WorkflowType& target )
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return MR::unexpected( std::string( "no jaw pair in the prepared case" ) );
    const auto resolved = sResolveTarget( requestedStop, jawPair );
    if ( !resolved )
        return MR::unexpected( resolved.error() );
    target = *resolved;
    return {};
}

// case is handed over DONE unless keys say otherwise; CMS is left alone unless asked
constexpr ConsoleTask::RunSettings cFastForward{
    .storesCase = true, .runsWorkflow = true, .lockCases = true, .caseStatus = CaseManagement::CaseStatus::DONE };
// matching-service: case created in CMS and result saved there unless task says otherwise; folder stays untouched
constexpr ConsoleTask::RunSettings cMatchingService{
    .storesCase = true,
    .runsWorkflow = true,
    .createCmsCase = true,
    .uploadResult = true,
    .copyUploadedToFolder = false,
    .lockCases = true,
    .caseStatus = CaseManagement::CaseStatus::DONE };

// Target is stop_after of task, or @p fixedStop scenario always stops after
class WorkflowScenario : public ConsoleTask::IConsoleScenario
{
public:
    WorkflowScenario(
        std::string name, const std::optional<WorkflowType> fixedStop, const ConsoleTask::RunSettings& settings )
      : name_( std::move( name ) ), fixedStop_( fixedStop ), settings_( settings )
    {}

    std::string name() const override { return name_; }

    ConsoleTask::RunSettings settings() const override { return settings_; }

    MR::Expected<void> validate( const ConsoleTask::ConsoleScenarioParams& params ) const override
    {
        if ( fixedStop_ && params.stopAfter && *params.stopAfter != *fixedStop_ )
            return MR::unexpected(
                name_ + " stops after " + std::string( magic_enum::enum_name( *fixedStop_ ) ) +
                ": for another step run fast-forward." );
        return {};
    }

    void run( ConsoleTask::ConsoleScenarioContext& ctx ) override
    {
        const auto stopAfter = fixedStop_ ? fixedStop_ : ctx.params().stopAfter;
        if ( const auto automatic = sCheckTargetIsAutomatic( stopAfter ); !automatic )
            return ctx.fail( automatic.error() );
        // rest of target needs case type and jaws: found for each case before it goes to CMS
        const auto target = std::make_shared<WorkflowType>( WorkflowType::None );
        ConsoleTask::workOnCases(
            ctx, [stopAfter, target]() { return sFindTarget( stopAfter, *target ); },
            [&ctx, target]( const ConsoleTask::CaseSource&, std::function<void( MR::Expected<void> )> done )
            {
                Logs::info( "Console run: target step {}.", magic_enum::enum_name( *target ) );
                ctx.runFastForwardUntil( *target, std::move( done ) );
            },
            [&ctx, target]( const MR::Expected<void>& result )
            {
                if ( !result )
                    return ctx.fail( result.error() );
                ctx.succeed(
                    fmt::format(
                        "FastForward completed (workflow advanced up to {})", magic_enum::enum_name( *target ) ) );
            } );
    }
private:
    std::string name_;
    std::optional<WorkflowType> fixedStop_;
    ConsoleTask::RunSettings settings_;
};

} // namespace

namespace ConsoleTask
{

std::unique_ptr<IConsoleScenario> makeFastForwardScenario()
{
    return std::make_unique<WorkflowScenario>( "fast-forward", std::nullopt, cFastForward );
}

std::unique_ptr<IConsoleScenario> makeMatchingServiceScenario()
{
    return std::make_unique<WorkflowScenario>( "matching-service", WorkflowType::MatchTeeth, cMatchingService );
}

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
