#pragma once

#include "../exports.h"

#include <string>

namespace WebServices
{

// Clients keep case files in their own S3 storages, whose certificates may chain to a root the Windows store
// does not have yet (starsmile: GlobalSign Root R46). curl here is built with OpenSSL, not Schannel,
// and OpenSSL only reads the store, never fetches a missing root. One WinHTTP connection makes Windows fetch it.
DATAMODELUTILS_API void fetchMissingWindowsRootCertificate( const std::string& url );

} // namespace WebServices
