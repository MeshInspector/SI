#include "Threading.h"

#include "MRViewer/MRCommandLoop.h"

#if defined( __EMSCRIPTEN__ ) && defined( __EMSCRIPTEN_PTHREADS__ )
#include <emscripten/threading.h>
#endif

#include <thread>

namespace Threading
{

bool isMainThread()
{
#if defined( __EMSCRIPTEN__ ) && defined( __EMSCRIPTEN_PTHREADS__ )
    // Not getMainThreadId: it locks the mutex of CommandLoop, and a frame asking it under the lock of the event queue
    // deadlocks with a worker posting a command (SI-4442). The loop runs on the browser thread, no PROXY_TO_PTHREAD
    return emscripten_is_main_browser_thread();
#elif defined( __EMSCRIPTEN__ )
    return true;
#else
    return MR::CommandLoop::getMainThreadId() == std::this_thread::get_id();
#endif
}

void setMainThreadWithoutLoop()
{
    MR::CommandLoop::setMainThreadId( std::this_thread::get_id() );
    MR::CommandLoop::removeCommands( /*closeLoop=*/true );
}

bool isSingleThread()
{
#if defined( __EMSCRIPTEN__ ) && !defined( __EMSCRIPTEN_PTHREADS__ )
    return true;
#else
    return false;
#endif
}

bool isMultiThread()
{
    return !isSingleThread();
}

} // namespace Threading
