#pragma once
#include "../exports.h"

#if defined( __APPLE__ ) && !defined( VIEWER_ONLY )

#include <functional>

namespace WebServices
{

// macOS hands a link to the running application by Apple Event, never to a process of its own, and launches the
// application first when none runs. Called in main, before the window: the link that launches the application comes
// while it finishes launching, and is kept till runDeepLinkListener. An interactive run only, as on Windows
DATAMODELUTILS_API void receiveDeepLinks();

// What a link does, on the main thread: sign-in saves the token and calls @p afterObtainRefreshToken, "case" sets the
// open case request and calls @p afterTakeCaseRequest, an action this version does not know calls @p afterUnknownLink -
// the user is told a newer version is needed, as on Windows. A link that came earlier is kept and taken here, but the
// one that launches the application comes later, once the window is made: a sign-in link that launches it shows the
// sign-in form for a moment before its token signs in. A link to another case goes the way of "ThisWindow"
// (linkToAnotherOpenCaseMac)
DATAMODELUTILS_API void runDeepLinkListener(
    std::function<void()> afterObtainRefreshToken, std::function<void()> afterTakeCaseRequest,
    std::function<void()> afterUnknownLink );

} // namespace WebServices

#endif
