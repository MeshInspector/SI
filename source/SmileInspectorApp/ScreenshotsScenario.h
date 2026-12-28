#pragma once

// Desktop only: wasm has no command line to ask for run
#ifndef __EMSCRIPTEN__

#include "DataModelUtils/Console/ConsoleScenario.h"

#include <memory>

namespace SmileInspectorApp
{

/// Flag short for `--run screenshots --cases-root <dir>`
inline constexpr const char* SCREENSHOTS_FLAG = "--screenshots";

/// screenshots: PreviewScreenshots of each case of run into output_directory, <cases_root>/screenshots by default, and
/// with upload_result into its case of CMS
std::unique_ptr<ConsoleTask::IConsoleScenario> makeScreenshotsScenario();

} // namespace SmileInspectorApp

#endif // !__EMSCRIPTEN__
