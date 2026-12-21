#include "RunScenarioMode.h"

#include "DataModelUtils/Workflow/WorkflowState.h"

namespace SmileInspectorConsole
{

void registerScenarios()
{
    static const bool registered = []()
    {
        ConsoleTask::registerConsoleScenario( ConsoleTask::makeFastForwardScenario() );
        ConsoleTask::registerConsoleScenario( ConsoleTask::makeMatchingServiceScenario() );
        return true;
    }();
    (void)registered;
}

ConsoleTask::ExitCode runScenario( ConsoleTask::RunRequest request )
{
    // steps below plugins; application registers them at its start
    Workflow::registerDefaultSteps();
    ConsoleTask::Loop loop;
    const auto& mainThread = loop.mainThread();
    // no window to settle; code is kept by run, loop below ends on it
    ConsoleTask::setRunHost( { .mainThread = mainThread, .exit = []( const ConsoleTask::ExitCode ) {} } );

    bool started = false;
    // configuration applied once scenario started: late failure of file ends nothing
    const auto onRequiredFailed = [&started]( const std::string& error )
    {
        if ( !started && !ConsoleTask::runExitCode() )
            ConsoleTask::endRun(
                ConsoleTask::ExitCode::Failure, "the configuration of the account could not be fetched: " + error );
    };
    ConsoleTask::startSignInWithConfiguration( request.session, loop, onRequiredFailed );
    ConsoleTask::whenAccountReady(
        mainThread,
        [&started, &request]()
        {
            if ( ConsoleTask::runExitCode() )
                return;
            started = true;
            ConsoleTask::startRun( std::move( request ) );
        },
        ConsoleTask::endRun, []() { return !ConsoleTask::runExitCode(); } );
    (void)loop.runUntil( []() { return ConsoleTask::runExitCode().has_value(); } );
    ConsoleTask::stopBackground( loop );
    return *ConsoleTask::runExitCode();
}

} // namespace SmileInspectorConsole
