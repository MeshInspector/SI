#pragma once

#include "DataModelUtils/Console/ConsoleRun.h"

namespace SmileInspectorConsole
{

// Scenarios of workflow this application runs: fast-forward, matching-service
void registerScenarios();

// --run <scenario> or --task naming one: signs in, takes configuration of account, runs scenario on own loop. Run
// writes report itself
ConsoleTask::ExitCode runScenario( ConsoleTask::RunRequest request );

} // namespace SmileInspectorConsole
