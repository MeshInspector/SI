#pragma once

// Desktop only: wasm has no command line to run a mode
#ifndef __EMSCRIPTEN__

#include "ConsoleModeArgs.h"
#include "ConsoleTask.h"

#include "MRMesh/MRExpected.h"

namespace ConsoleTask
{

// -save: ML pack of --case, or of each *.zip of --cases-root; usage checked by the caller
MR::Expected<void> exportForMl( const ModeArgs& args, Report& report );

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
