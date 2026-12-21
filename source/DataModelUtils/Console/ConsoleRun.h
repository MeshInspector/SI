#pragma once
#include "../exports.h"

// Desktop only: wasm has no command line to ask for run
#ifndef __EMSCRIPTEN__

#include "ConsoleScenario.h"
#include "ConsoleTask.h"

#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"

#include "MRMesh/MRExpected.h"

#include <json/value.h>

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <vector>

// Run of console scenario, one per process: request read from flags or task, checked, started once account is ready

namespace ConsoleTask
{

// Scenario run asked for
struct RunRequest
{
    std::string scenario;
    // name of WorkflowType, parsed into params by checkRunRequest
    std::string stopAfter;
    WebServices::StartupSession session;
    ConsoleScenarioParams params;
};

// What command line asked of run
struct RunArgs
{
    RunRequest request;
    std::filesystem::path taskPath;
    // --run given
    bool runGiven = false;
    // flag that task carries instead was given
    bool scenarioFlagGiven = false;
    // any flag of run was given, --task included
    bool anyGiven = false;
};

// What application running scenario gives it
struct RunHost
{
    // where results of workers come back to
    Threading::MainThread mainThread;
    // Asked once before workflow steps, which start when @p next is called; empty - they start at once
    std::function<void( std::function<void()> next )> beforeWorkflow;
    // ends process with @p code, report written already
    std::function<void( ExitCode code )> exit;
};

// Flags of scenario and of session; those not flagOnly are what task carries instead
DATAMODELUTILS_API const std::vector<Option<RunRequest>>& runOptions();

// Takes argv[@p i], with its value, if it is flag of run: --run, --task, switches, runOptions. False - not flag of run
DATAMODELUTILS_API MR::Expected<bool> takeRunArg( int argc, char** argv, int& i, RunArgs& args );

// Whether command line asks for run: --run or --task
DATAMODELUTILS_API bool isRunAsked( const RunArgs& args );

// Request of @p args made whole: task read, flags of scenario beside it refused, request checked. Refusal is written
// into report too, where task names one
DATAMODELUTILS_API MR::Expected<void> finishRunArgs( RunArgs& args );

// Whether application runs request: stop_after parsed into params, scenario registered, its params and session valid
DATAMODELUTILS_API MR::Expected<void> checkRunRequest( RunRequest& request );

// Host of run, set before it starts or fails
DATAMODELUTILS_API void setRunHost( RunHost host );

// Once account is ready: signs in, starts scenario of checked @p request
DATAMODELUTILS_API void startRun( RunRequest request );

// Run ends before scenario does: logged, reported, host exits
DATAMODELUTILS_API void endRun( const ExitCode code, const std::string& message );

// Configuration from task file
DATAMODELUTILS_API const Json::Value& runConfig();

// Code run ended with, empty while it goes on
DATAMODELUTILS_API std::optional<ExitCode> runExitCode();

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
