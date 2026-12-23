#include "Threading.h"

namespace Threading
{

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
