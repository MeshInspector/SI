#pragma once

// Desktop only: wasm has no command line to ask for run
#ifndef __EMSCRIPTEN__

#include <optional>
#include <string>

namespace Json
{
class Value;
}

namespace Threading
{
class MainThread;
}

namespace SmileInspectorApp
{

// Headless `--run <scenario>` console runner. Usage / scenarios / auth / config: see README.md.

/// Parse `--run <scenario>` and its flags, or `--task <task.json>`, out of argv; on invalid use sets `err` and returns
/// false.
bool consumeConsoleRunArgs( int& argc, char** argv, std::string& err );

/// True if `--run` was seen by consumeConsoleRunArgs (stays true for the whole process lifetime).
bool hasConsoleRunRequest();

/// Whether the run asked for a visible window (--window-mode show); hidden otherwise. The window is the application's
/// to set up, the run only says what it asked for
bool consoleRunShowsWindow();

/// Where the run comes back to from its workers and timers: the viewer's loop in the window application, the own queue
/// in a console. Handed over by the application before scheduleConsoleRunIfNeeded
void setConsoleRunMainThread( const Threading::MainThread& mainThread );

/// Queue the scenario to start once the app is initialized. Call before launchDefaultViewer.
void scheduleConsoleRunIfNeeded();

/// Config from the `--task` file. Command-line -config.<key> values override it.
const Json::Value& consoleRunConfig();

/// Exit code of the console run (empty if none ran); main() returns it when a `--run` was requested.
std::optional<int> consoleRunExitCode();

} // namespace SmileInspectorApp

#endif // !__EMSCRIPTEN__
