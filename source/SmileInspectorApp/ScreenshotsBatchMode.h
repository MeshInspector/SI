#pragma once

#include <string>

namespace SmileInspectorApp
{

/// If argv contains `--screenshots <folder>`, strips the tokens and records the folder for a deferred batch run.
/// On invalid use (missing path, not a directory) sets `err` and returns false; absent flag returns true.
bool consumeScreenshotsBatchArgs( int& argc, char** argv, std::string& err );
bool hasScreenshotsBatchRequest();

/// Queues processing once the window, web preload (`PreloadPlugin`) and OpenGL are ready (same ordering as
/// import batch / open-case paths).
void scheduleScreenshotsBatchIfNeeded();

} // namespace SmileInspectorApp
