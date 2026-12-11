#pragma once
#include "exports.h"

namespace ConfigServiceManager
{

DATAMODELUTILS_API void loadDataFromServer();

// Manifest is on its way: from fetch queued till every library manager has read it, or fetch has failed. Till then
// no download of library is queued, so whoever waits for libraries waits for this first
DATAMODELUTILS_API bool isManifestPending();

} // namespace ConfigServiceManager
