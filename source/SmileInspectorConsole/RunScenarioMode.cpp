#include "RunScenarioMode.h"

#include "DataModelUtils/Console/ConsoleScenario.h"
#include "DataModelUtils/Workflow/WorkflowState.h"

#ifdef _WIN32
#include <windows.h>
#endif

#include <cstdlib>

namespace
{

// Signs in and takes configuration of account on @p loop, then starts run of @p request; @p started is set then
void sStartWithAccount( ConsoleTask::RunRequest& request, ConsoleTask::Loop& loop, bool& started )
{
    // configuration applied once scenario started: late failure of file ends nothing
    const auto onRequiredFailed = [&started]( const std::string& error )
    {
        if ( !started && !ConsoleTask::runExitCode() )
            ConsoleTask::endRun(
                ConsoleTask::ExitCode::Failure, "the configuration of the account could not be fetched: " + error );
    };
    ConsoleTask::startSignInWithConfiguration( request.session, loop, onRequiredFailed );
    ConsoleTask::whenAccountReady(
        loop.mainThread(),
        [&started, &request]()
        {
            if ( ConsoleTask::runExitCode() )
                return;
            started = true;
            ConsoleTask::startRun( std::move( request ) );
        },
        ConsoleTask::endRun, []() { return !ConsoleTask::runExitCode(); } );
}

} // namespace

namespace SmileInspectorConsole
{

ConsoleTask::ExitCode runScenario( ConsoleTask::RunRequest request )
{
    // steps below plugins; application registers them at its start
    Workflow::registerDefaultSteps();
    ConsoleTask::Loop loop;
    // no window to settle; code is kept by run, loop below ends on it
    ConsoleTask::setRunHost( { .mainThread = loop.mainThread(), .exit = []( const ConsoleTask::ExitCode ) {} } );

    const bool signIn = !request.noSignIn;
    bool started = false;
    if ( signIn )
        sStartWithAccount( request, loop, started );
    else
        loop.mainThread().post( [&request]() { ConsoleTask::startRun( std::move( request ) ); } );
    (void)loop.runUntil( []() { return ConsoleTask::runExitCode().has_value(); } );
    const auto code = *ConsoleTask::runExitCode();
    if ( ConsoleTask::runLeftHungWork() )
    {
        // nothing waits for work that hangs, neither teardown nor statics
        Logs::flush();
#ifdef _WIN32
        TerminateProcess( GetCurrentProcess(), static_cast<UINT>( code ) );
#endif
        std::_Exit( static_cast<int>( code ) );
    }
    ConsoleTask::stopBackground( loop );
    return code;
}

} // namespace SmileInspectorConsole
