#pragma once

// Desktop only: wasm has no command line to run a mode
#ifndef __EMSCRIPTEN__

#include "ConsoleModeArgs.h"
#include "ConsoleTask.h"

#include "MRMesh/MRExpected.h"

namespace ConsoleTask
{

// -alveolar-stats: --case or each *.zip of --cases-root measured at its initial stage, into one json
MR::Expected<void> alveolarStats( const ModeArgs& args, Report& report );

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
