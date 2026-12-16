#pragma once

#include <string>

namespace Threading
{
class MainThread;
} // namespace Threading

namespace SmileInspectorApp
{

/// If argv contains `--import-cases <folder>`, strips the tokens and records the folder for a deferred batch run.
/// On invalid use (missing path, not a directory) sets `err` and returns false; absent flag returns true.
bool consumeImportCasesBatchArgs( int& argc, char** argv, std::string& err );
bool hasImportCasesBatchRequest();

/// If a batch folder was set by `consumeImportCasesBatchArgs`, queues processing on @p mainThread once application is
/// initialized (avoids racing autosave restore / first open).
void scheduleImportCasesBatchIfNeeded( const Threading::MainThread& mainThread );

} // namespace SmileInspectorApp
