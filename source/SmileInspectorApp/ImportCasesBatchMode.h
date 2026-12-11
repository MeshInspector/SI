#pragma once

#include <string>

namespace SmileInspectorApp
{

/// If argv contains `--import-cases <folder>`, strips the tokens and records the folder for a deferred batch run.
/// On invalid use (missing path, not a directory) sets `err` and returns false; absent flag returns true.
bool consumeImportCasesBatchArgs( int& argc, char** argv, std::string& err );
bool hasImportCasesBatchRequest();

/// If a batch folder was set by `consumeImportCasesBatchArgs`, queues processing after the window is ready, web preload
/// finished, and OpenGL is initialized (avoids racing autosave restore / first open).
void scheduleImportCasesBatchIfNeeded();

} // namespace SmileInspectorApp
