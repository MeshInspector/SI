#pragma once

#include "ConsoleArgs.h"

namespace SmileInspectorConsole
{

// -save: ML pack of --case, or of each *.zip of --cases-root; usage checked by the caller
RunResult exportForMl( Args& args );

} // namespace SmileInspectorConsole
