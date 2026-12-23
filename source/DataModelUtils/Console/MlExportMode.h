#pragma once

// Desktop only: wasm has no command line to run a mode
#ifndef __EMSCRIPTEN__

#include "ConsoleModeArgs.h"
#include "ConsoleScenario.h"
#include "ConsoleTask.h"

#include "MRMesh/MRExpected.h"

namespace ConsoleTask
{

// -save: ML pack of each case of run, opened by @p ctx; usage checked by caller. Ends with @p done
void exportForMl( const ModeArgs& args, ConsoleScenarioContext& ctx, std::function<void( MR::Expected<void> )> done );

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
