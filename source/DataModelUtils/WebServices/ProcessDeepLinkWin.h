#pragma once
#if defined( _WIN32 ) && !defined( VIEWER_ONLY )

#include "../exports.h"

namespace WebServices
{

// Name of the shared memory through which the processes of @p appName hand a sign-in and a case link to each other
DATAMODELUTILS_API std::string deepLinkSharedMemoryName( const std::string& appName );

// A process started by a deep link ("-url <link>") does its part: true - done, the process exits; false - the
// application starts as usual. Sign-in ("smileinspector:///?…") hands the token to the running instance;
// "case" is handed to the running instance that takes case links, or, when none runs, goes on starting and
// parseOpenCaseArgs reads the request from -url; an action this version does not know asks for a newer one
DATAMODELUTILS_API bool processDeepLink(
    int argc, char** argv, const std::string& sharedMemoryName, const std::string& appName );

// An interactive run says so; a batch run does not, so a link never lands in it. The first to run takes case links:
// one started while it runs hands its request over instead of starting another instance. The others only mark the
// case they open (markOpenCase)
DATAMODELUTILS_API void acceptCaseLinks( const std::string& sharedMemoryName );

// A link handed to this instance while another case is open here, opened in a window of its own: this application
// started again with the link. false when it could not be started
DATAMODELUTILS_API bool openLinkInNewWindow( const std::string& url );

// The case this process opens or has open, with its @p window (an HWND): a link to it started later brings the
// window forward and goes no further. Marked from CasePreload on, so a second click during the opening finds it; a
// batch run marks nothing. Any thread
DATAMODELUTILS_API void markOpenCase( const std::string& caseCode, void* const window );
// The case is closed: its links go the usual way again
DATAMODELUTILS_API void unmarkOpenCase();

// Listens for links handed over by processes started later; only in process that takes case links.
// Callbacks run on listener thread: layer has no window, so reaction comes from above
DATAMODELUTILS_API void runDeepLinkListener(
    std::function<void()> afterObtainRefreshToken, std::function<void()> afterTakeCaseRequest );

// Stops listener and joins its thread; called before main returns: at static destruction Boost.Interprocess is gone
DATAMODELUTILS_API void stopDeepLinkListener();

} // namespace WebServices

#endif
