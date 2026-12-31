#pragma once
#include "../exports.h"

// Desktop only: wasm has no command line to ask for run
#ifndef __EMSCRIPTEN__

#include "ConsoleScenario.h"
#include "ConsoleTask.h"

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
    // name of CaseManagement::CaseStatus, parsed into params by checkRunRequest
    std::string caseStatus;
    // name of Utils::CaseType of case made of scans, parsed into params by checkRunRequest
    std::string caseType;
    // case of withCaseOptions, checked against scenario by checkRunRequest
    std::filesystem::path casePath;
    std::filesystem::path casesRoot;
    std::string caseId;
    std::vector<std::string> caseIds;
    JawScans scans;
    // keys over settings of scenario, applied by checkRunRequest; not given - as scenario does by itself
    std::optional<bool> lockCase;
    std::optional<bool> createCmsCase;
    std::optional<bool> uploadResult;
    std::optional<bool> chargeExport;
    WebServices::StartupSession session;
    // web authorization turned off for process: scenario that needs account is refused
    bool noSignIn = false;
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
    // asked for, found by findRunScenario: its own flags are taken
    IConsoleScenario* scenario = nullptr;
};

// What application running scenario gives it
struct RunHost
{
    // Asked once before scene of run is drawn - workflow steps, screenshots - which starts when @p next is called;
    // empty - it starts at once
    std::function<void( std::function<void()> next )> beforeWorkflow;
    // ends process with @p code, report written already
    std::function<void( ExitCode code )> exit;
};

// Flags of scenario and of session; those not flagOnly are what task carries instead
DATAMODELUTILS_API const std::vector<Option<RunRequest>>& runOptions();

// Scenario command line asks for, before its flags are taken: of --run, of -<name>, or "scenario" of task. Task that
// does not read is left to finishRunArgs
DATAMODELUTILS_API void findRunScenario( int argc, char** argv, RunArgs& args );

// Takes argv[@p i], with its value, if it is flag of run: --run, --task, -<name> of scenario, flags of session and of
// case, of result where scenario stores case, of scenario itself. False - not flag of run
DATAMODELUTILS_API MR::Expected<bool> takeRunArg( int argc, char** argv, int& i, RunArgs& args );

// Whether command line asks for run: --run or --task
DATAMODELUTILS_API bool isRunAsked( const RunArgs& args );

// Keys of task the application itself reads, as --log-level of console; names read go to @p known
using ReadHostTask = std::function<void( Reader& task, std::vector<std::string>& known )>;

// Request of @p args made whole: task read, flags of scenario beside it refused, request checked, web authorization
// turned off for --no-sign-in, old report removed and folder of result made. Refusal is written into report too, where
// task names one
DATAMODELUTILS_API MR::Expected<void> finishRunArgs( RunArgs& args, const ReadHostTask& readHostTask = {} );

// Whether application runs request: scenario registered, its settings with keys over them and cases put into params,
// which are valid, as session is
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

// Whether run that ended left work that hangs: host ends process waiting neither for it nor for teardown
DATAMODELUTILS_API bool runLeftHungWork();

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
