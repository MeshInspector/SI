#pragma once
#include "exports.h"

// The fake and the real gingiva deform plugins together; each one takes only the jaws set to its model.
namespace GingivaDeformPlugins
{

// True when either plugin switched; switching on skips a plugin that is not available, such as one with no jaw.
COREPLUGINS_API bool enable( const bool on );

// Drains the rebuild queues of both, for callers needing the meshes outside the render loop. Main thread only.
COREPLUGINS_API void flushPendingUpdates();

} // namespace GingivaDeformPlugins
