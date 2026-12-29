#pragma once

#include "DataModelUtils/Console/ConsoleRun.h"
#include "DataModelUtils/Console/ConsoleTask.h"

namespace SmileInspectorConsole
{

// Checked request of scenario, on @p loop: one that needs account signs in and takes its configuration first. Run
// writes report itself
ConsoleTask::ExitCode runScenario( ConsoleTask::RunRequest request, ConsoleTask::Loop& loop );

} // namespace SmileInspectorConsole
