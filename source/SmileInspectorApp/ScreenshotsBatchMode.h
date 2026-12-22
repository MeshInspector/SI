#pragma once

// Desktop only: wasm has no command line to ask for a batch
#ifndef __EMSCRIPTEN__

#include <optional>
#include <string>

namespace Threading
{
class MainThread;
} // namespace Threading

namespace SmileInspectorApp
{

/// Takes `--screenshots <folder>`, or `--task` of a "screenshots" task, out of argv for a deferred batch run; a task of
/// another scenario stays for --run, and so does --no-sign-in when no batch is asked for. Invalid use sets `err` and
/// returns false; none asked for returns true.
bool consumeScreenshotsBatchArgs( int& argc, char** argv, std::string& err );
bool hasScreenshotsBatchRequest();
/// How the batch ended: 0 - well, 1 - it failed; none - no batch ended
std::optional<int> screenshotsBatchExitCode();

/// Queues processing on @p mainThread once application is initialized and the window has appeared.
void scheduleScreenshotsBatchIfNeeded( const Threading::MainThread& mainThread );

} // namespace SmileInspectorApp

#endif // !__EMSCRIPTEN__
