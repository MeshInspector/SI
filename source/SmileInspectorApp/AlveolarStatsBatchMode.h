#pragma once

#include <string>

namespace SmileInspectorApp
{

/// If argv contains `--alveolar-stats <folder>` (optionally `--out <file.json>` and/or `--all-jaw-pairs`), strips
/// the tokens and records a deferred batch run. On invalid use sets `err` and returns false; absent flag returns true.
bool consumeAlveolarStatsBatchArgs( int& argc, char** argv, std::string& err );
bool hasAlveolarStatsBatchRequest();

/// Once the window, web preload and GL are ready, for each `*.zip` SI case: open it, measure alveolar discrepancy per
/// jaw at the INITIAL stage (diagnosis describes the untreated arch), and append to one JSON at
/// `<folder>/alveolar-stats.json` (or `--out <file>`). Main jaw pair only unless `--all-jaw-pairs`.
void scheduleAlveolarStatsBatchIfNeeded();

} // namespace SmileInspectorApp
