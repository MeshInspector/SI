#pragma once

// default version for manual builds outside github
#define APP_VERSION "0.0.0.1"
#define SOURCE_BASE "local"

#if __has_include( "si_generated_version.h" )
// here is redefinition for APP_VERSION macros
#include "si_generated_version.h"
#endif
