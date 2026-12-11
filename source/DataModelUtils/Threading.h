#pragma once
#include "exports.h"

// Which thread the caller is on. It lives here rather than in Utils, where it used to, because the
// answer comes from MR::CommandLoop and Utils is below MRViewer. Not to be confused with
// Utils::Multithread, which is about synchronizing between threads rather than telling them apart.
namespace Threading
{

// True on the thread the viewer runs its command loop on - the one the scene and ImGui belong to.
DATAMODELUTILS_API bool isMainThread();

// For a process that runs no viewer, the console: the calling thread becomes the main one, and the queue of the
// viewer's loop is closed - nothing drains it there, so a command left in it is refused and logged, not kept waiting
DATAMODELUTILS_API void setMainThreadWithoutLoop();

// Only the wasm build without pthreads is single threaded; everywhere else these are compile time
// constants, and every `-mt` target is multithreaded.
DATAMODELUTILS_API bool isSingleThread();
DATAMODELUTILS_API bool isMultiThread();

} // namespace Threading
