#pragma once

#include <string>

namespace Threading
{
class MainThread;
} // namespace Threading

namespace SmileInspectorApp
{

/// If argv contains `--screenshots <folder>`, strips the tokens and records the folder for a deferred batch run.
/// On invalid use (missing path, not a directory) sets `err` and returns false; absent flag returns true.
bool consumeScreenshotsBatchArgs( int& argc, char** argv, std::string& err );
bool hasScreenshotsBatchRequest();

/// Queues processing on @p mainThread once application is initialized and OpenGL is ready.
void scheduleScreenshotsBatchIfNeeded( const Threading::MainThread& mainThread );

} // namespace SmileInspectorApp
