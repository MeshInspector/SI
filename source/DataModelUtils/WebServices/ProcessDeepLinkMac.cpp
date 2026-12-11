#if defined( __APPLE__ ) && !defined( VIEWER_ONLY )

#include "ProcessDeepLinkMac.h"

#include "../CaseManagementOpenRequest.h"
#include "AuthTokenFile.h"
#include "SignInLink.h"

// DeepLinkReceiverMac.mm: the Objective-C side, kept out of this file so it is compiled without our headers
extern "C" void siInstallDeepLinkReceiver();

namespace
{

// main thread only: the Apple Event comes on it, and the listener starts on it
std::function<void()> afterObtainRefreshToken_;
std::function<void()> afterTakeCaseRequest_;
std::function<void()> afterUnknownLink_;
bool listening_ = false;
std::vector<std::string> keptLinks_;

void sTakeLink( const std::string& url )
{
    const auto action = CaseManagement::deepLinkAction( url );
    if ( action.empty() )
    {
        const auto signIn = WebServices::parseSignInLink( url );
        if ( !signIn )
        {
            Logs::warn( "Deep link: no refresh token, nothing to sign in with" );
            return;
        }
        Logs::info( "Deep link: a sign-in token is handed over" );
        WebServices::saveAuthToken( { .login = signIn->email, .token = signIn->refreshToken } );
        if ( afterObtainRefreshToken_ )
            afterObtainRefreshToken_();
        return;
    }

    if ( action == "case" )
    {
        auto request = CaseManagement::parseOpenCaseLink( url );
        if ( !request || request->caseCode.empty() )
        {
            Logs::warn( "Deep link: the link names no case" );
            return;
        }
        request->deepLink = url;
        Logs::info( "Deep link: case {} is asked for", request->caseCode );
        CaseManagement::setOpenCaseRequest( *request );
        if ( afterTakeCaseRequest_ )
            afterTakeCaseRequest_();
        return;
    }

    Logs::warn( "Deep link: action '{}' is unknown to this version", action );
    if ( afterUnknownLink_ )
        afterUnknownLink_();
}

} // namespace

// called by DeepLinkReceiverMac.mm on the main thread; the link is not logged, it may carry a token
extern "C" void siDeepLinkReceived( const char* url )
{
    if ( !url || !*url )
        return;
    if ( !listening_ )
    {
        keptLinks_.emplace_back( url );
        return;
    }
    sTakeLink( url );
}

namespace WebServices
{

void receiveDeepLinks()
{
    siInstallDeepLinkReceiver();
}

void runDeepLinkListener(
    std::function<void()> afterObtainRefreshToken, std::function<void()> afterTakeCaseRequest,
    std::function<void()> afterUnknownLink )
{
    if ( listening_ )
        return;
    afterObtainRefreshToken_ = std::move( afterObtainRefreshToken );
    afterTakeCaseRequest_ = std::move( afterTakeCaseRequest );
    afterUnknownLink_ = std::move( afterUnknownLink );
    listening_ = true;
    for ( const auto& url : std::exchange( keptLinks_, {} ) )
        sTakeLink( url );
}

} // namespace WebServices

#endif
