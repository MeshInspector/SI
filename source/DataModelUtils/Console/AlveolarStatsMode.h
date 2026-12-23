#pragma once

// Desktop only: wasm has no command line to run a mode
#ifndef __EMSCRIPTEN__

#include "ConsoleModeArgs.h"
#include "ConsoleScenario.h"
#include "ConsoleTask.h"

#include "MRMesh/MRExpected.h"

namespace ConsoleTask
{

// -alveolar-stats: each case of run, opened by @p ctx, measured at its initial stage, into one json. Ends with @p done
void alveolarStats( const ModeArgs& args, ConsoleScenarioContext& ctx, std::function<void( MR::Expected<void> )> done );

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
