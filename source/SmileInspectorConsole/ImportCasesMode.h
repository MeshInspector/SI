#pragma once

#include "ConsoleArgs.h"

namespace SmileInspectorConsole
{

// -import-cases: signs in, takes the configuration of the account, then --case or each *.zip of --cases-root into its
// CMS
RunResult importCases( Args& args );

} // namespace SmileInspectorConsole
