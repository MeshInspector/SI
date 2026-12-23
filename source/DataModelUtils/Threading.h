#pragma once
#include "exports.h"

// Which thread the caller is on. It lives here rather than in Utils, where it used to, because the
// answer comes from loop of main thread (installMainLoop, MainThread.h), which Utils does not know. Not to be
// confused with Utils::Multithread, which is about synchronizing between threads rather than telling them apart.
namespace Threading
{

// True on the thread the viewer runs its command loop on - the one the scene and ImGui belong to.
DATAMODELUTILS_API bool isMainThread();

// For process that runs no loop of main thread - tests reading case with no window: calling thread becomes main one,
// and command posted to MainThread::viewer() is dropped and logged, not kept waiting
DATAMODELUTILS_API void setMainThreadWithoutLoop();

// Only the wasm build without pthreads is single threaded; everywhere else these are compile time
// constants, and every `-mt` target is multithreaded.
DATAMODELUTILS_API bool isSingleThread();
DATAMODELUTILS_API bool isMultiThread();

} // namespace Threading
