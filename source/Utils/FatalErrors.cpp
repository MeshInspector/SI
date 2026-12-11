#include "FatalErrors.h"

#ifdef _MSC_VER
#include <windows.h>
#endif

#include <functional>
#include <exception>
#include <iostream>
#include "Logs.h"

namespace MLHelpers
{
void fatalError( const std::string& message )
{
    Logs::error( "{}", message );
#ifdef _MSC_VER
    if ( IsDebuggerPresent() )
        __debugbreak(); // MSVC debugger has a problem with catching `std::terminate`, so we help it.
#endif
    std::terminate();
}

} // namespace MLHelpers
