#pragma once

#include "exports.h"

namespace Utils
{

// While one lives, the main loop of a hidden browser tab keeps its pace; outside the browser it does nothing
class UTILS_CLASS MainLoopKeepAwake
{
public:
    UTILS_API MainLoopKeepAwake();
    UTILS_API ~MainLoopKeepAwake();

    MainLoopKeepAwake( const MainLoopKeepAwake& ) = delete;
    MainLoopKeepAwake& operator=( const MainLoopKeepAwake& ) = delete;
};

} // namespace Utils
