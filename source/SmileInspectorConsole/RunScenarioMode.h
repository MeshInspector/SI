#pragma once

#include "DataModelUtils/Console/ConsoleRun.h"

namespace SmileInspectorConsole
{

// Checked request of scenario, on own loop: one that needs account signs in and takes its configuration first. Run
// writes report itself
ConsoleTask::ExitCode runScenario( ConsoleTask::RunRequest request );

} // namespace SmileInspectorConsole
