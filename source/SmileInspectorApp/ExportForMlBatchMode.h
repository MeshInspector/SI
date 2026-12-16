#pragma once

#include <string>

namespace Threading
{
class MainThread;
} // namespace Threading

namespace SmileInspectorApp
{

/// If argv contains `--export-for-ml <folder>` (optionally `--staging-only`), strips the tokens and records a
/// deferred batch run. On invalid use sets `err` and returns false; absent flag returns true.
bool consumeExportForMlBatchArgs( int& argc, char** argv, std::string& err );
bool hasExportForMlBatchRequest();

/// Once application is initialized, for each `*.zip` SI case: open it, run the ML export
/// (`exportForFinalPosModelLearning`) into `<folder>/ml-export/<case-stem>/`, normalised into the ML-model basis,
/// then close. `--staging-only` writes only the staging JSON; a "no FinalPos signal" case is SKIP, not a failure.
void scheduleExportForMlBatchIfNeeded( const Threading::MainThread& mainThread );

} // namespace SmileInspectorApp
