#include "WebAuthorization.h"

#include "../MainThread.h"
#include "../Threading.h"
#include "AuthTokenFile.h"
#include "LCSCommunication.h"
#include "Request.h"
#include "RequestSending.h"
#include "WebSettings.h"

#include "Utils/EncryptionBase64.h"
#include "Utils/FatalErrors.h"
#include "Utils/PlatformDepended.h"
#include "Utils/SensitiveLogger.h"

#include "MRMesh/MRConfig.h"
#include "MRMesh/MRSystem.h"

#ifndef EMSCRIPTEN
#if defined( _WIN32 ) || defined( __APPLE__ )
#ifdef _MSC_VER
#pragma warning( push )
#pragma warning( disable : 5204 )
#endif
#include <boost/url/url.hpp>
#include <boost/url/url_view.hpp>
#ifdef _MSC_VER
#pragma warning( pop )
#endif
#endif

#else
#include <emscripten.h>
#endif // EMSCRIPTEN

#include <atomic>

namespace
{

constexpr int cCountOfRequestsAttempts = 3;

// Attempts of a request without waiting. Its answer comes to the main thread, which makes the next one itself in wasm:
// once there. On the desktop each attempt is made on a worker, with its pause
#ifdef __EMSCRIPTEN__
constexpr int cAttemptsWithoutWaiting = 1;
#else
constexpr int cAttemptsWithoutWaiting = cCountOfRequestsAttempts;
#endif

const std::string& getDeepLinkUrl()
{
    return WebServices::getWebAuthorizationParams().DeepLinkUrl;
}

void openBrowserForWebAuth(
    const std::string& subPath, const std::initializer_list<std::pair<std::string, std::string>>& params )
{
#ifdef EMSCRIPTEN
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdollar-in-identifier-extension"
    EM_ASM( window.location.replace( UTF8ToString( $0 ) ), ( "/" + subPath ).c_str() );
#pragma clang diagnostic pop
#elif defined( _WIN32 ) || defined( __APPLE__ )
    namespace urls = boost::urls;

    urls::url url( WebServices::getWebAuthorizationParams().BrowserAuthorizationUrl );
    url.set_path( subPath );
    for ( auto& [name, value] : params )
    {
        if ( value.empty() )
            url.params().append( { name.c_str(), urls::no_value } );
        else
            url.params().append( { name.c_str(), value.c_str() } );
    }
    MR::OpenLink( url.c_str() );
#endif
}

// Token refresh runs every few minutes with nobody at the screen: its frames are not user's activity,
// or a case left alone would never reach the inactivity that closes it
WebServices::RequestWaitSettings sAuthWaitSettings()
{
    return { .wakeViewer = false };
}

// A request the caller waits for on the spot: a synchronous one runs on the main thread in wasm,
// where it freezes the browser, gets no timeout at all and, when the network drops, leaves its task
// unfinished - the thread that sent it then waits forever. sendRequestAndWait goes asynchronously
// there and gives up on its own deadline; on the desktop it stays synchronous, as it always was
void sSendAuthRequest( WebServices::Request request, const WebServices::ResponseCallback& cb, const bool async )
{
    if ( async )
    {
        WebServices::sendRequestWithoutWaiting( std::move( request ), sAuthWaitSettings(), cb );
        return;
    }

    cb( WebServices::sendRequestAndWait( std::move( request ), sAuthWaitSettings() ) );
}

// How many times a request of a sign-in is tried on the thread that asks. The thread that draws a window tries once:
// it may not pause, and attempts with no pause between them fail together. A worker tries cCountOfRequestsAttempts
// times with a pause between, and so does a console, which has no window to hold still
int sAttemptsHere()
{
#ifdef __EMSCRIPTEN__
    const bool drawsWindow = Threading::isSingleThread() || Threading::isMainThread();
#else
    const bool drawsWindow = Threading::MainThread::drawsWindow() && Threading::isMainThread();
#endif
    return drawsWindow ? 1 : cCountOfRequestsAttempts;
}

// The pause before the next attempt; false, with no pause, when the application is ending and no attempt is to follow.
// Asked only where another attempt follows, so never on the thread that draws a window
bool sleepAfterAttempt( const int attempt )
{
    if ( Threading::stopRequested() )
        return false;
    std::this_thread::sleep_for( std::chrono::seconds( attempt == 0 ? 1 : 3 ) );
    return true;
}

// The errors of all attempts, each told once
void sAddError( std::string& errors, const std::string& error )
{
    if ( error.empty() )
        return;
    if ( errors.empty() )
        errors = error;
    else if ( errors.find( error ) == std::string::npos )
        errors += "\n" + error;
}

std::string sPrintPermissions( const WebServices::WebAuthorization::Permissions& permissions )
{
    std::string res;
    for ( const auto& permission : permissions.permissions )
    {
        if ( !res.empty() )
            res += ", ";
        res += permission.code;
    }
    return "[ " + res + " ]";
}

// The request of the permissions of the account @p accessToken signs in to - the one body of the waiting and the
// asynchronous ask
WebServices::Request sPermissionsRequest( const std::string& accessToken )
{
    WebServices::Request request( WebServices::getEnvironment().webPermissionsUrl );
    request.setLogName( "Get Permissions" );
    request.setMethod( WebServices::Request::Method::Get );
    request.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken } } );
    return request;
}

// What a response to sPermissionsRequest holds. Without permissions, answered says whether the server answered at
// all: one that did answers the same again, one that did not is worth asking once more
struct PermissionsAnswer
{
    MR::Expected<WebServices::WebAuthorization::Permissions> permissions;
    bool answered = false;
};

PermissionsAnswer sParsePermissions( const WebServices::Response& response )
{
    const auto parseRes = WebServices::parseResponse( response );
    if ( !parseRes )
        return { .permissions = MR::unexpected( parseRes.error() ) };
    if ( !parseRes->isObject() )
        return { .permissions = MR::unexpected( "Invalid json format" ), .answered = true };
    Logs::Sensitive::debug( "{}", parseRes->toStyledString() );
    WebServices::WebAuthorization::Permissions permissions;
    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
        permissions, *parseRes );
    // accountUid marks valid permissions payload, same as in isAuthorized()
    if ( permissions.accountUid.empty() )
        return { .permissions = MR::unexpected( "No account in the response" ), .answered = true };
    return { .permissions = std::move( permissions ), .answered = true };
}

MR::Expected<void> requestPermissions(
    const std::string& accessToken, WebServices::WebAuthorization::Permissions& permissions )
{
    permissions = {};
    if ( accessToken.empty() )
        return MR::unexpected( "No access token" );

    std::string errorMessage;
    const int attempts = sAttemptsHere();
    for ( int attempt = 0; attempt < attempts; ++attempt )
    {
        auto answer = sParsePermissions(
            WebServices::sendRequestAndWait( sPermissionsRequest( accessToken ), sAuthWaitSettings() ) );
        if ( answer.permissions )
        {
            permissions = std::move( *answer.permissions );
            Logs::info(
                "Permissions have been successfully obtained. Environment: {}. Permissions: {}",
                WebServices::getEnvironment().name, sPrintPermissions( permissions ) );
            return {};
        }
        const auto& error = answer.permissions.error();
        Logs::error( "Get permissions error: \"{}\" ( attempt {})", error, attempt + 1 );
        sAddError( errorMessage, error );
        if ( answer.answered || attempt + 1 >= attempts || !sleepAfterAttempt( attempt ) )
            break;
    }

    return MR::unexpected( errorMessage.empty() ? std::string( "Error get permissions" ) : errorMessage );
}

using PermissionsRequestMaker = std::function<MR::Expected<WebServices::Request>( int attempt )>;
using PermissionsDone = std::function<void( MR::Expected<WebServices::WebAuthorization::Permissions> permissions )>;

// requestPermissions without waiting - the one ask of the sign-in, of a link's token and of an update; @p what heads
// the log of a failed attempt, so that they are told apart. An attempt is made by @p makeRequest where
// sendRequestWithoutWaiting makes it: on a worker on the desktop, after the pause before a retry; in place in wasm,
// with no worker - a sign-in of the main thread may be awaited by every worker there is, and would never get one. So
// @p makeRequest only builds its request, and waits for nothing. On the desktop the next attempt is asked from the
// callback while the server has not answered; wasm tries once (cAttemptsWithoutWaiting). @p onDone on the main thread
void sRequestPermissionsAsync(
    const char* const what, PermissionsRequestMaker makeRequest, PermissionsDone onDone, const int attempt = 0,
    std::string errors = {} )
{
    auto onResponse = [what, makeRequest, attempt, errors = std::move( errors ),
                       onDone = std::move( onDone )]( const WebServices::Response& response ) mutable
    {
        auto answer = sParsePermissions( response );
        if ( answer.permissions )
        {
            onDone( std::move( answer.permissions ) );
            return;
        }
        const auto& error = answer.permissions.error();
        Logs::error( "{}: \"{}\" ( attempt {})", what, error, attempt + 1 );
        sAddError( errors, error );
        // a server that answered answers the same again; the waiting ask gives up on it as well
        if ( !answer.answered && attempt + 1 < cAttemptsWithoutWaiting && !Threading::stopRequested() )
        {
            sRequestPermissionsAsync(
                what, std::move( makeRequest ), std::move( onDone ), attempt + 1, std::move( errors ) );
            return;
        }
        onDone( MR::unexpected( errors.empty() ? std::string( "Error get permissions" ) : errors ) );
    };
    WebServices::sendRequestWithoutWaiting(
        [makeRequest, attempt]() -> MR::Expected<WebServices::Request>
        {
#ifndef __EMSCRIPTEN__
            // on the worker that makes the request; in wasm it is made on the main thread, which never pauses
            if ( attempt > 0 && !sleepAfterAttempt( attempt - 1 ) )
                return MR::unexpected( MR::stringOperationCanceled() );
#endif
            return makeRequest( attempt );
        },
        sAuthWaitSettings(), std::move( onResponse ) );
}

// What a response to the sign-in by a refresh token holds: the tokens, or the error and what it means - the session is
// over (sessionExpired), the server was not reached (networkError)
struct SignInAnswer
{
    MR::Expected<WebServices::SignInTokens> tokens;
    bool sessionExpired = false;
    bool networkError = false;
};

SignInAnswer sParseSignInAnswer( const WebServices::Response& response )
{
    SignInAnswer answer{ .tokens = WebServices::parseSignInResponse( response ) };
    answer.networkError = response.code == 0;
    if ( !answer.tokens )
        answer.sessionExpired = WebServices::isSessionExpiredError( answer.tokens.error() );
    return answer;
}

// Handed over before the application starts and taken by its start, both on the main thread
std::optional<WebServices::StartupSession>& sStartupSession()
{
    static std::optional<WebServices::StartupSession> session;
    return session;
}

// Set by run that needs no account, before services start: configuration no longer decides
std::atomic<bool>& sWebAuthorizationTurnedOff()
{
    static std::atomic<bool> turnedOff = false;
    return turnedOff;
}

} // namespace

namespace AuthApi
{

namespace
{

WebServices::Request sJsonRequest( const std::string& path, const Json::Value& body, const char* logName )
{
    WebServices::Request req( WebServices::getEnvironment().webApiUrl + path );
    req.setLogName( logName );
    req.setMethod( WebServices::Request::Method::Post );
    req.setBody( body.toStyledString() );
    req.setHeaders( { { "Content-Type", "application/json" } } );
    return req;
}

void sendJsonRequest(
    const std::string& path, const Json::Value& body, const char* const logName,
    const WebServices::ResponseCallback& cb, const bool async )
{
    sSendAuthRequest( sJsonRequest( path, body, logName ), cb, async );
}

} // namespace

// The sign-in by a refresh token - the one body of the waiting and the asynchronous ask
WebServices::Request signInTokenRequest( const std::string& refreshToken, const std::string& clientId )
{
    Json::Value body;
    body["refreshToken"] = refreshToken;
    if ( !clientId.empty() )
        body["clientId"] = clientId;

    return sJsonRequest( "/auth/refresh", body, "signInToken" );
}

void signInEmail(
    const std::string& email, const std::string& password, const WebServices::ResponseCallback& cb, const bool async )
{
    Json::Value body;
    body["login"] = email;
    body["password"] = password;

    sendJsonRequest( "/auth/login", body, "signInEmail", cb, async );
}

void signOut( const std::string& refreshToken, const std::string& clientId )
{
    if ( refreshToken.empty() )
        return;

    Json::Value body;
    body["refreshToken"] = refreshToken;
    if ( !clientId.empty() )
        body["clientId"] = clientId;

    auto settings = sAuthWaitSettings();
    settings.sentAtExit = true;
    WebServices::sendRequestWithoutWaiting(
        sJsonRequest( "/auth/logout", body, "signOut" ), std::move( settings ), {} );
}

void signUp(
    const std::string& email, const std::string& password, const WebServices::ResponseCallback& cb, const bool async )
{
    Json::Value body;
    body["login"] = email;
    body["password"] = password;

    sendJsonRequest( "/auth/signup", body, "signUp", cb, async );
}

void confirmSignUp(
    const std::string& email, const std::string& code, const WebServices::ResponseCallback& cb, const bool async )
{
    Json::Value body;
    body["login"] = email;
    body["code"] = code;

    sendJsonRequest( "/auth/signup/confirm", body, "confirmSignUp", cb, async );
}

void resendConfirmationCode( const std::string& email, const WebServices::ResponseCallback& cb, const bool async )
{
    Json::Value body;
    body["login"] = email;

    sendJsonRequest( "/auth/signup/resend", body, "resendConfirmationCode", cb, async );
}

void forget( const std::string& email, const WebServices::ResponseCallback& cb, const bool async )
{
    Json::Value body;
    body["login"] = email;

    sendJsonRequest( "/auth/forgot", body, "forget", cb, async );
}

void confirmForget(
    const std::string& email, const std::string& password, const std::string& code,
    const WebServices::ResponseCallback& cb, const bool async )
{
    Json::Value body;
    body["login"] = email;
    body["password"] = password;
    body["code"] = code;

    sendJsonRequest( "/auth/forgot/confirm", body, "confirmForget", cb, async );
}

} // namespace AuthApi

namespace WebServices
{

MR::Expected<SignInTokens> parseSignInResponse( const WebServices::Response& response )
{
    const auto parseRes = parseResponse( response );
    if ( !parseRes.has_value() )
        return MR::unexpected( parseRes.error() );

    const auto& root = parseRes.value();
    if ( !root["accessToken"].isString() )
        return MR::unexpected( "Unknown error." );

    return SignInTokens{
        .accessToken = root["accessToken"].asString(), .refreshToken = root["refreshToken"].asString() };
}

bool isSessionExpiredError( const std::string& error )
{
    return error.find( "Invalid refresh token" ) != std::string::npos;
}

bool isWebAuthorizationEnabled()
{
    if ( sWebAuthorizationTurnedOff() )
        return false;
#ifdef EMSCRIPTEN
    return getWebAuthorizationParams().UseWebAuthorizationInWasm;
#else
    return getWebAuthorizationParams().UseWebAuthorizationInDesktop;
#endif
}

void turnOffWebAuthorization()
{
    sWebAuthorizationTurnedOff() = true;
}

void setStartupSession( StartupSession session )
{
    sStartupSession() = std::move( session );
}

WebAuthorization& WebAuthorization::instance()
{
    static WebAuthorization manager;
    return manager;
}

void WebAuthorization::obtainSavedAuthData_()
{
#ifdef EMSCRIPTEN
    authData_.email = Utils::Platform::getLocalStorageItem( "email" );
    authData_.refreshToken.jwtValue = Utils::Platform::getLocalStorageItem( "refresh_token" );
    authData_.refreshToken.expired = false;
    authData_.clientId = Utils::Platform::getLocalStorageItem( "client_id" );
#else
    const auto savedAuthData = loadAuthToken();
    authData_.email = savedAuthData.login;
    authData_.refreshToken.jwtValue = savedAuthData.token;
    authData_.refreshToken.expired = false;
#endif
}

WebAuthorization::WebAuthorization()
{
    obtainSavedAuthData_();
}

void WebAuthorization::setUnattended( const bool unattended )
{
    unattended_ = unattended;
}

bool WebAuthorization::isUnattended() const
{
    return unattended_;
}

void WebAuthorization::startAuthorization()
{
    auto& handedOver = sStartupSession();
    if ( !handedOver )
    {
        runAuthorizationTask();
        return;
    }
    const StartupSession session = std::move( *handedOver );
    handedOver.reset();
    setUnattended( true );

    // the refresh token renews the access one mid-run, a bare access token lives five minutes
    if ( !session.refreshToken.empty() && !session.email.empty() )
    {
        {
            // The token handed over may be a wrong or a dead one while a live one of the same account is saved: the
            // saved token is the second try - of that account only, never signing in to somebody else's
            std::unique_lock guard( mutex_ );
            savedLogin_ = authData_.refreshToken.isEmpty() ? std::string{} : authData_.email;
            if ( !authData_.refreshToken.isEmpty() && authData_.refreshToken.jwtValue != session.refreshToken )
            {
                if ( authData_.email == session.email )
                    fallbackRefreshToken_ = authData_.refreshToken.jwtValue;
                else
                    Logs::info( "Startup session: the saved token is of another account, it is not tried" );
            }
        }
        Logs::info( "Startup session: signing in with the refresh token handed over" );
        authorizeWithEmail( session.email, session.refreshToken );
        return;
    }
    if ( !session.serviceToken.empty() )
    {
        if ( const auto r = authorizeWithPublicToken( session.serviceToken ); r )
            Logs::info( "Startup session: signed in with the service token handed over" );
        else
            rejectStartupSession_( "service token rejected: " + r.error() );
        return;
    }
    if ( !session.accessToken.empty() )
    {
        if ( const auto r = setAccessTokenHeadless( session.accessToken ); r )
            Logs::warn( "Startup session: access token only, the session ends with it in five minutes" );
        else
            rejectStartupSession_( "access token rejected: " + r.error() );
        return;
    }
    // handed over without a token: the saved one, still with nobody to sign in by hand
    runAuthorizationTask();
}

void WebAuthorization::rejectStartupSession_( const std::string& reason )
{
    Logs::warn( "Startup session: {}", reason );
    std::unique_lock guard( mutex_ );
    startupSessionError_ = reason;
}

std::string WebAuthorization::startupSessionError() const
{
    std::shared_lock guard( mutex_ );
    return startupSessionError_;
}

bool WebAuthorization::acceptSavedAuthData()
{
    {
        std::unique_lock guard( mutex_ );
        const auto email = authData_.email;
        const auto refreshToken = authData_.refreshToken;
        obtainSavedAuthData_();
        if ( authData_.isNoRefreshToken() || authData_.refreshToken.jwtValue == refreshToken.jwtValue )
        {
            // same token restarts nothing on any provider; keep held one, its expired mark included. Nothing new was
            // handed over - a call meant for another instance, a case link: false, so the window stays where it is
            authData_.email = email;
            authData_.refreshToken = refreshToken;
            return false;
        }
        // a token handed over starts a session of its own: the answers for the tokens of the one before are not of it
        forgetEarlierSessionLocked_();
    }
    // each of the three takes the lock itself
    stopAuthorizationTask();
    resetAccessToken();
    runAuthorizationTask();
    return true;
}

WebAuthorization::~WebAuthorization()
{
    stopAuthorizationTask();
}

bool WebAuthorization::isAuthorized() const
{
    if ( !isWebAuthorizationEnabled() )
        return false;

    std::shared_lock guard( mutex_ );
    if ( !authData_.isNoPublicToken() )
        return true;

    // Headless mode: authorized while the injected access token is valid (no refresh token).
    if ( headlessAccessTokenMode_ )
        return !authData_.isNoAccsessToken() && !authData_.permissions.accountUid.empty();

    if ( authData_.isNoRefreshToken() || authData_.isNoAccsessToken() || authData_.permissions.accountUid.empty() )
    {
        return false;
    }
    return true;
}

bool WebAuthorization::checkAccessTokenValid() const
{
    std::shared_lock guard( mutex_ );
    return !authData_.isNoAccsessToken();
}

bool WebAuthorization::checkPublicTokenValid() const
{
    std::shared_lock guard( mutex_ );
    return !authData_.isNoPublicToken();
}

bool WebAuthorization::checkTokenValid() const
{
    // both under one lock: the two tokens as they were together
    std::shared_lock guard( mutex_ );
    return !authData_.isNoPublicToken() || !authData_.isNoAccsessToken();
}

bool WebAuthorization::checkRefreshTokenValid() const
{
    std::shared_lock guard( mutex_ );
    return !authData_.isNoRefreshToken();
}

bool WebAuthorization::checkRefreshTokenExists() const
{
    std::shared_lock guard( mutex_ );
    return !authData_.refreshToken.isEmpty();
}

bool WebAuthorization::checkRefreshTokenExpired() const
{
    std::shared_lock guard( mutex_ );
    return authData_.refreshToken.isExpired();
}

MR::Expected<void> WebAuthorization::authorize( const bool spawnBrowser, const bool force )
{
    if ( !isWebAuthorizationEnabled() )
    {
        Logs::error( "{}", ERROR_WEB_AUTH_NOT_ENABLED );
        return MR::unexpected( ERROR_WEB_AUTH_NOT_ENABLED );
    }

    if ( force || !isAuthorized() )
    {
        if ( !checkRefreshTokenValid() )
        {
            if ( spawnBrowser )
            {
#ifdef __APPLE__
                constexpr auto platform = "macOS";
#else
                constexpr auto platform = "Windows";
#endif
                // callback_url does not work with Google authorization
                openBrowserForWebAuth(
                    getWebAuthorizationParams().OidcDesktopSignInPath,
                    { std::make_pair( "source", "desktop-application" ), std::make_pair( "platform", platform ),
                      std::make_pair( "version", "1.0.0" ), std::make_pair( "callback_url", getDeepLinkUrl() ) } );
            }
            constexpr char warn[] = "Sign In via browser to get refresh token";
            Logs::warn( "{}", warn );
            return MR::unexpected( warn );
        }
        Logs::Sensitive::info( "Request access token..." );
        return signInOnce_();
    }
    return {};
}

bool WebAuthorization::isSessionTokenLocked_( const std::string& refreshToken ) const
{
    return authData_.refreshToken.jwtValue == refreshToken ||
        std::ranges::find( earlierRefreshTokens_, refreshToken ) != earlierRefreshTokens_.end();
}

bool WebAuthorization::isSessionToken_( const std::string& refreshToken ) const
{
    std::shared_lock guard( mutex_ );
    return isSessionTokenLocked_( refreshToken );
}

bool WebAuthorization::isCurrentRefreshToken_( const std::string& refreshToken ) const
{
    std::shared_lock guard( mutex_ );
    return authData_.refreshToken.jwtValue == refreshToken;
}

void WebAuthorization::startSessionLocked_( const std::string& email, const std::string& refreshToken )
{
    authData_.email = email;
    authData_.refreshToken.jwtValue = refreshToken;
    authData_.refreshToken.expired = false;
    // the saved token a startup session falls back on is kept: startAuthorization sets it just before this
    earlierRefreshTokens_.clear();
}

void WebAuthorization::forgetEarlierSessionLocked_()
{
    earlierRefreshTokens_.clear();
    // the saved token of the account a startup session signs in to is not of a session started since
    fallbackRefreshToken_.clear();
}

void WebAuthorization::replaceRefreshTokenLocked_( const std::string& refreshToken )
{
    // the one replaced stays the session's for the answers still on their way; the last few are enough for those
    constexpr size_t cEarlierRefreshTokensKept = 3;
    if ( !authData_.refreshToken.jwtValue.empty() )
    {
        earlierRefreshTokens_.push_back( authData_.refreshToken.jwtValue );
        if ( earlierRefreshTokens_.size() > cEarlierRefreshTokensKept )
            earlierRefreshTokens_.erase( earlierRefreshTokens_.begin() );
    }
    authData_.refreshToken.jwtValue = refreshToken;
    authData_.refreshToken.expired = false;
}

WebAuthorization::JoinedSignIn WebAuthorization::joinSignIn_( SignedIn waiting )
{
    std::unique_lock lock( signInMutex_ );
    std::string refreshToken;
    bool owner = true;
    {
        std::shared_lock guard( mutex_ );
        refreshToken = authData_.refreshToken.jwtValue;
        // the one under way is joined while it is of the session - its token renewed by its own answer meanwhile
        // included; one of a session left - signed out or in as somebody else since - is dropped when it ends
        owner = !currentSignIn_ || !isSessionTokenLocked_( currentSignIn_->refreshToken );
    }
    if ( owner )
    {
        currentSignIn_ = std::make_shared<SignInInFlight>();
        currentSignIn_->refreshToken = refreshToken;
        currentSignIn_->ownerThread = std::this_thread::get_id();
        currentSignIn_->result = currentSignIn_->promise.get_future().share();
    }
    if ( waiting )
        currentSignIn_->waiting.push_back( std::move( waiting ) );
    return { .signIn = currentSignIn_, .owner = owner };
}

void WebAuthorization::finishSignIn_( const std::shared_ptr<SignInInFlight>& signIn, const MR::Expected<void>& res )
{
    std::vector<SignedIn> waiting;
    {
        std::unique_lock lock( signInMutex_ );
        if ( currentSignIn_ == signIn )
            currentSignIn_.reset();
        waiting = std::move( signIn->waiting );
    }
    signIn->promise.set_value( res );
    for ( auto& done : waiting )
    {
        if ( Threading::isMainThread() )
            done( res );
        else
            Threading::MainThread::post( [done = std::move( done ), res]() { done( res ); } );
    }
}

MR::Expected<void> WebAuthorization::signInOnce_()
{
    const auto joined = joinSignIn_();
    if ( !joined.owner )
    {
        // the thread signing in, asked again from within - a handler of AccessTokenReceived -, would wait for itself
        if ( !Threading::isMainThread() && joined.signIn->ownerThread != std::this_thread::get_id() )
        {
            Logs::info( "Sign in: one is under way already, its result is awaited" );
            // Asynchronous one of main thread (wasm) is handed no answer once application is ending, and never
            // ends: no waiting for it then
            while ( joined.signIn->result.wait_for( std::chrono::milliseconds( 100 ) ) != std::future_status::ready )
            {
                if ( Threading::stopRequested() )
                    return MR::unexpected( MR::stringOperationCanceled() );
            }
            return joined.signIn->result.get();
        }
        // the one under way may need the loop of this thread to get its answer (wasm)
        Logs::warn( "Sign in: one is under way, this thread may not wait for it and sends its own" );
        return signIn_();
    }

    auto res = signIn_();
    finishSignIn_( joined.signIn, res );
    return res;
}

MR::Expected<void> WebAuthorization::signIn_()
{
    const auto signedIn = requestAccessToken_();
    if ( !signedIn )
    {
        Logs::error( "{}", signedIn.error() );
        return MR::unexpected( signedIn.error() );
    }
    // the session holds another refresh token meanwhile, and nothing of this answer is taken: another sign-in has
    // renewed it - the main thread's own, sent while a worker's was under way - and its access token serves the caller;
    // or a sign-out has cleared it
    if ( !*signedIn )
    {
        if ( checkAccessTokenValid() )
            return {};
        return MR::unexpected( MR::stringOperationCanceled() );
    }
    Logs::info( "Authorization confirmed" );
    return {};
}

void WebAuthorization::authorizeAsync_( std::function<void( const MR::Expected<void>& signedIn )> onDone )
{
    if ( !isWebAuthorizationEnabled() )
    {
        Logs::error( "{}", ERROR_WEB_AUTH_NOT_ENABLED );
        onDone( MR::unexpected( std::string( ERROR_WEB_AUTH_NOT_ENABLED ) ) );
        return;
    }
    if ( isAuthorized() )
    {
        onDone( {} );
        return;
    }
    if ( !checkRefreshTokenValid() )
    {
        constexpr char warn[] = "Sign In via browser to get refresh token";
        Logs::warn( "{}", warn );
        onDone( MR::unexpected( std::string( warn ) ) );
        return;
    }

    const auto joined = joinSignIn_( std::move( onDone ) );
    if ( !joined.owner )
    {
        Logs::info( "Sign in: one is under way already, its result is awaited" );
        return;
    }
    const auto signIn = joined.signIn;
    // whoever waits for this sign-in, @p onDone among them, is told by its end
    const auto finish = [this, signIn]( const MR::Expected<void>& res )
    {
        finishSignIn_( signIn, res );
    };

    SignInAttempt state;
    {
        std::shared_lock guard( mutex_ );
        state.email = authData_.email;
        state.refreshToken = authData_.refreshToken.jwtValue;
        state.clientId = authData_.clientId;
    }
    Logs::Sensitive::info( "Request access token..." );
    Logs::info( "User {} is trying to Sign In...", state.email );

    const auto sentRefreshToken = state.refreshToken;
    // logged here once, as authorize() logs it; signed out, in as somebody else or with the token of a link meanwhile
    // is no error
    const auto failed = [this]( const std::string& refreshToken, const std::string& error, const auto& done )
    {
        if ( isSessionToken_( refreshToken ) && !checkPublicTokenValid() )
            Logs::error( "Sign in failed: {}", error );
        done( MR::unexpected( error ) );
    };
    requestAccessTokenAsync_(
        std::move( state ),
        [this, sentRefreshToken, failed, finish]( const MR::Expected<std::string>& accessToken )
        {
            if ( !accessToken )
            {
                // the token sent is not the session's current one any more - another sign-in has renewed it meanwhile,
                // and this answer is dropped or refused: the session's access token serves
                if ( !isCurrentRefreshToken_( sentRefreshToken ) && checkAccessTokenValid() )
                {
                    finish( {} );
                    return;
                }
                failed( sentRefreshToken, accessToken.error(), finish );
                return;
            }
            // the token sent stays the session's after the server has renewed it
            sRequestPermissionsAsync(
                "Get permissions error", [accessToken = *accessToken]( int ) -> MR::Expected<WebServices::Request>
                { return sPermissionsRequest( accessToken ); },
                [this, refreshToken = sentRefreshToken, failed, finish]( MR::Expected<Permissions> permissions )
                {
                    MR::Expected<void> requested;
                    if ( permissions )
                        Logs::info(
                            "Permissions have been successfully obtained. Environment: {}. Permissions: {}",
                            WebServices::getEnvironment().name, sPrintPermissions( *permissions ) );
                    else
                        requested = MR::unexpected( permissions.error() );
                    const auto res = takeSignInPermissions_(
                        refreshToken, requested, permissions ? std::move( *permissions ) : Permissions{} );
                    if ( !res )
                    {
                        failed( refreshToken, res.error(), finish );
                        return;
                    }
                    // no Local Cache Service: the single threaded build is wasm, which has none
                    Logs::info( "Authorization confirmed" );
                    finish( {} );
                } );
        } );
}

void WebAuthorization::authorizeWithEmail( const std::string& email, const std::string& refreshToken )
{
    if ( email.empty() || refreshToken.empty() )
        return;

    {
        std::unique_lock guard( mutex_ );
        startSessionLocked_( email, refreshToken );
    }
    WebServices::WebAuthorization::instance().stopAuthorizationTask();
    WebServices::WebAuthorization::instance().resetAccessToken();
    WebServices::WebAuthorization::instance().runAuthorizationTask();
}

void WebAuthorization::signOut()
{
    if ( !isWebAuthorizationEnabled() )
        return;
    // the form that asks for it lives on the main thread, and in wasm the saved token is in localStorage, reached from
    // JS
    if ( !Threading::isMainThread() )
        MLHelpers::fatalError( "WebAuthorization::signOut is called off the main thread" );

#ifndef EMSCRIPTEN
    // In wasm the session belongs to the page: the web viewer ends it with a redirect to the provider,
    // the embedded viewer leaves it to the embedder
    {
        std::string refreshToken;
        std::string clientId;
        {
            std::shared_lock readGuard( mutex_ );
            refreshToken = authData_.refreshToken.jwtValue;
            clientId = authData_.clientId;
        }
        AuthApi::signOut( refreshToken, clientId );
    }
#endif

    // the refresh tokens first: a sign-in under way takes its answer only while the token it was sent with is of the
    // session, so nothing of it comes back after this
    std::unique_lock guard( mutex_ );
    authData_.refreshToken = {};
    forgetEarlierSessionLocked_();
    authData_.authToken.jwtValue = {};
    authData_.permissions = {};
    headlessAccessTokenMode_ = false;

#ifdef EMSCRIPTEN
    Utils::Platform::removeLocalStorageItem( "refresh_token" );
#else
    saveAuthToken( { .login = authData_.email, .token = authData_.refreshToken.jwtValue } );
#endif
}

WebAuthorization::Credentials WebAuthorization::getCredentials() const
{
    std::shared_lock guard( mutex_ );
    return Credentials{
        authData_.email, authData_.refreshToken.jwtValue, authData_.authToken.jwtValue,
        authData_.authToken.expiredInMs(), authData_.permissions };
}

std::string WebAuthorization::signedInEmail() const
{
    std::shared_lock guard( mutex_ );
    // sign-out clears tokens, not e-mail
    if ( authData_.refreshToken.jwtValue.empty() && authData_.authToken.jwtValue.empty() )
        return {};
    return authData_.email.empty() ? authData_.permissions.userEmail : authData_.email;
}

std::string WebAuthorization::accountName() const
{
    std::shared_lock guard( mutex_ );
    return authData_.permissions.accountName;
}

std::string WebAuthorization::getAccessToken() const
{
    std::shared_lock guard( mutex_ );
    return authData_.publicToken.value.empty() ? authData_.authToken.jwtValue : authData_.publicToken.value;
}

bool WebAuthorization::hasPermissions() const
{
    // accountUid marks valid permissions payload, same as in isAuthorized()
    std::shared_lock guard( mutex_ );
    return !authData_.permissions.accountUid.empty();
}

bool WebAuthorization::isPermissionGranted( const std::string& permissionCode ) const
{
    std::shared_lock guard( mutex_ );
    const auto& granted = authData_.permissions.permissions;
    return std::find_if(
               granted.begin(), granted.end(), [&permissionCode]( const Permission& permission )
               { return permission.code == permissionCode; } ) != granted.end();
}

void WebAuthorization::updatePermissionsAsync()
{
    // not isAuthorized(): it is false once the access token has expired, the case the renewal below is for
    if ( !isWebAuthorizationEnabled() || !hasPermissions() )
        return;

    if ( permissionsUpdateInFlight_.exchange( true ) )
        return;

    // the session they are asked for: renewing the access token keeps the refresh token of now the session's
    std::string refreshToken;
    {
        std::shared_lock guard( mutex_ );
        refreshToken = authData_.refreshToken.jwtValue;
    }
    // not getAccessToken(): a token that expired during a long session would 401 and keep the rights stale. Renewed
    // without waiting - asynchronously in wasm, on a worker on the desktop
    getAccessTokenAsync(
        [this, refreshToken]( const MR::Expected<std::string>& accessToken )
        {
            if ( !accessToken )
            {
                permissionsUpdateInFlight_ = false;
                Logs::warn( "Permissions were not updated, previous ones are kept: {}", accessToken.error() );
                return;
            }
            sRequestPermissionsAsync(
                "Failed to update permissions",
                [accessToken = *accessToken]( int ) -> MR::Expected<WebServices::Request>
                { return sPermissionsRequest( accessToken ); },
                [this, refreshToken]( MR::Expected<Permissions> permissions )
                {
                    permissionsUpdateInFlight_ = false;
                    if ( !permissions )
                    {
                        Logs::warn( "Permissions were not updated, previous ones are kept: {}", permissions.error() );
                        return;
                    }
                    Logs::info(
                        "Permissions have been updated. Balance: {}. Permissions: {}",
                        permissions->billingState.balanceSnapshot, sPrintPermissions( *permissions ) );
                    setUpdatedPermissions_( refreshToken, std::move( *permissions ) );
                } );
        } );
}

void WebAuthorization::updatePermissionsSync()
{
    // not isAuthorized(): it is false once the access token has expired, the case the renewal below is for
    if ( !isWebAuthorizationEnabled() || !hasPermissions() )
        return;

    // the session they are asked for: renewing the access token keeps the refresh token of now the session's
    std::string refreshToken;
    {
        std::shared_lock guard( mutex_ );
        refreshToken = authData_.refreshToken.jwtValue;
    }
    // not getAccessToken(): a token that expired during a long session would 401 and keep the rights stale
    const auto accessToken = getAccessTokenRefreshIfNeeded();
    if ( !accessToken )
    {
        Logs::error( "Failed to update permissions: {}", accessToken.error() );
        return;
    }

    Permissions permissions;
    if ( const auto res = requestPermissions( accessToken.value(), permissions ); !res )
    {
        Logs::warn( "Permissions were not updated, previous ones are kept: {}", res.error() );
        return;
    }
    setUpdatedPermissions_( refreshToken, std::move( permissions ) );
}

void WebAuthorization::setUpdatedPermissions_( const std::string& refreshToken, Permissions permissions )
{
    std::unique_lock lock( mutex_ );
    // signed out or in as somebody else while they were asked for: they are not of this session
    if ( !isSessionTokenLocked_( refreshToken ) )
        return;
    authData_.permissions = std::move( permissions );
}

std::optional<MR::Expected<std::string>> WebAuthorization::tokenWithoutSignIn_() const
{
    if ( !isWebAuthorizationEnabled() )
    {
        Logs::error( "{}", ERROR_WEB_AUTH_NOT_ENABLED );
        return MR::unexpected( ERROR_WEB_AUTH_NOT_ENABLED );
    }
    std::shared_lock guard( mutex_ );
    if ( !authData_.isNoPublicToken() )
        return authData_.publicToken.value;
    if ( headlessAccessTokenMode_ )
    {
        if ( authData_.authToken.isExpired() )
            return MR::unexpected( "Headless access token expired (no refresh token to renew it)." );
        return authData_.authToken.jwtValue;
    }
    if ( authData_.isNoRefreshToken() )
        return MR::unexpected( "Invalid Refresh Token" );
    if ( !authData_.isNoAccsessToken() )
        return authData_.authToken.jwtValue;
    return std::nullopt;
}

MR::Expected<std::string> WebAuthorization::getAccessTokenRefreshIfNeeded()
{
    if ( auto token = tokenWithoutSignIn_() )
        return std::move( *token );
    if ( const auto res = authorize(); !res )
        return MR::unexpected( res.error() );
    std::shared_lock guard( mutex_ );
    return authData_.authToken.jwtValue;
}

void WebAuthorization::getAccessTokenAsync(
    std::function<void( const MR::Expected<std::string>& accessToken )> onToken )
{
    if ( auto token = tokenWithoutSignIn_() )
    {
        onToken( *token );
        return;
    }
#ifndef __EMSCRIPTEN__
    // the desktop sends its requests from a worker anyway: one waits for the sign-in, joining one under way
    Threading::runInBackground( [this]() { return getAccessTokenRefreshIfNeeded(); }, std::move( onToken ) );
#else
    // the browser sends the sign-in without a thread, both builds: no worker is held to wait for /auth/refresh, nor
    // for the rights asked after it; one under way on a worker is joined, its end told on the main thread
    authorizeAsync_(
        [this, onToken = std::move( onToken )]( const MR::Expected<void>& signedIn )
        {
            if ( !signedIn )
            {
                onToken( MR::unexpected( signedIn.error() ) );
                return;
            }
            std::string accessToken;
            {
                std::shared_lock guard( mutex_ );
                accessToken = authData_.authToken.jwtValue;
            }
            onToken( accessToken );
        } );
#endif
}

void WebAuthorization::resetAccessToken()
{
    std::unique_lock lock( mutex_ );
    authData_.authToken.jwtValue = {};
    authData_.permissions = {};
    headlessAccessTokenMode_ = false;
}

void WebAuthorization::setPublicToken( const std::string& token )
{
    std::unique_lock lock( mutex_ );
    authData_.publicToken.value = token;
    if ( !token.empty() )
        DataModel::signal()( Event::Type::AccessTokenReceived );
}

MR::Expected<void> WebAuthorization::authorizeWithPublicToken( const std::string& token )
{
    if ( !isWebAuthorizationEnabled() )
        return MR::unexpected( std::string( ERROR_WEB_AUTH_NOT_ENABLED ) );

    // a session saved in this browser must not put its rights over the token's once both are in
    stopAuthorizationTask();

    Permissions permissions;
    if ( const auto res = requestPermissions( token, permissions ); !res )
        return MR::unexpected( res.error() );

    signInWithPublicToken_( token, std::move( permissions ) );
    return {};
}

void WebAuthorization::authorizeWithPublicTokenAsync(
    const std::string& token, std::function<void( const MR::Expected<void>& signedIn )> onDone )
{
    if ( !isWebAuthorizationEnabled() )
    {
        onDone( MR::unexpected( std::string( ERROR_WEB_AUTH_NOT_ENABLED ) ) );
        return;
    }
    if ( Threading::isMultiThread() )
    {
        // The whole sign-in on a worker: the stop of the task of a saved session waits there for a sign-in under way,
        // and the rights are tried there three times with their pauses - a first sign-in, which nobody repeats
        Threading::runInBackground(
            [this, token]() { return authorizeWithPublicToken( token ); }, std::move( onDone ) );
        return;
    }
    // The single threaded build has no worker, and no sign-in to wait for: its task is stopped in place - a session
    // saved in this browser must not put its rights over the token's -, and the rights are asked once
    stopAuthorizationTask();
    sRequestPermissionsAsync(
        "Get permissions error",
        [token]( const int ) -> MR::Expected<WebServices::Request> { return sPermissionsRequest( token ); },
        [this, token, onDone = std::move( onDone )]( MR::Expected<Permissions> permissions )
        {
            if ( !permissions )
            {
                onDone( MR::unexpected( permissions.error() ) );
                return;
            }
            signInWithPublicToken_( token, std::move( *permissions ) );
            onDone( {} );
        } );
}

void WebAuthorization::signInWithPublicToken_( const std::string& token, Permissions permissions )
{
    Logs::info( "Signed in with the token of the link. Permissions: {}", sPrintPermissions( permissions ) );
    {
        std::unique_lock lock( mutex_ );
        authData_.publicToken.value = token;
        authData_.permissions = std::move( permissions );
    }

    DataModel::signal()( Event::Type::AccessTokenReceived );
    Threading::MainThread::post( []() { DataModel::signal()( Event::Type::Authorized ); } );
}

MR::Expected<void> WebAuthorization::decodeAccessToken_( const std::string& accessToken, Token& authToken )
{
    if ( !isWebAuthorizationEnabled() )
        return MR::unexpected( std::string( ERROR_WEB_AUTH_NOT_ENABLED ) );
    if ( accessToken.empty() )
        return MR::unexpected( std::string( "Empty access token." ) );

    // Parse exp/iat from the JWT and treat the token as issued now.
    const auto decoded = MLHelpers::Base64::decodeJWT( accessToken );
    if ( !decoded )
        return MR::unexpected( decoded.error() );

    const auto payload = MR::deserializeJsonValue( *decoded );
    if ( !payload )
        return MR::unexpected( "Cannot decode access token: " + payload.error() );

    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
        authToken, payload.value() );

    authToken.jwtValue = accessToken;
    authToken.auth_time_machine = std::chrono::steady_clock::now();
    if ( authToken.isExpired() )
        return MR::unexpected( std::string( "Access token is already expired." ) );

    return {};
}

MR::Expected<void> WebAuthorization::setAccessTokenHeadless( const std::string& accessToken )
{
    Token authToken;
    if ( const auto res = decodeAccessToken_( accessToken, authToken ); !res )
        return MR::unexpected( res.error() );

    // Validate the token against the server and obtain permissions (accountUid is required by isAuthorized()).
    Permissions permissions;
    if ( const auto res = requestPermissions( accessToken, permissions ); !res )
        return MR::unexpected( res.error() );

    {
        std::unique_lock lock( mutex_ );
        authData_.authToken = std::move( authToken );
        authData_.permissions = std::move( permissions );
        headlessAccessTokenMode_ = true;
    }

    DataModel::signal()( Event::Type::AccessTokenReceived );
    Threading::MainThread::post( []() { DataModel::signal()( Event::Type::Authorized ); } );
    Logs::info( "Headless access token accepted (account {}).", authData_.permissions.accountUid );
    return {};
}

void WebAuthorization::runAuthorizationTask()
{
    if ( !isWebAuthorizationEnabled() )
        return;
    if ( isAuthorized() )
        return;
    if ( !checkRefreshTokenValid() )
        return;

    stopAuthorizationTask();

    if ( Threading::isSingleThread() )
    {
        // its only thread may not wait: a tick starts a sign-in or joins the one under way, and a tick after a failed
        // one starts the next
        const auto task = [this]()
        {
            if ( isAuthorized() || !checkRefreshTokenValid() )
                return false; // stop task
            authorizeAsync_(
                [this]( const MR::Expected<void>& res )
                {
                    // a failure is logged by authorizeAsync_; the next tick tries again
                    if ( res )
                        asyncAuthorizationTask_.stop();
                } );
            return true;
        };
        asyncAuthorizationTask_.start( task, 30000 );
        return;
    }

    const auto task = [this]()
    {
        if ( !checkRefreshTokenValid() )
            return false; // stop task

        const auto res = authorize();
        if ( res )
            return false; // stop task

        Logs::error( "{}", res.error() );
        return true; // continue task
    };

    asyncAuthorizationTask_.start( task, 30000 );
}

void WebAuthorization::stopAuthorizationTask()
{
    asyncAuthorizationTask_.stop();
}

MR::Expected<bool> WebAuthorization::requestAccessToken_()
{
    std::string refreshToken;
    std::string clientId;
    std::string email;
    {
        std::shared_lock guard( mutex_ );
        assert( !authData_.refreshToken.isEmpty() );
        refreshToken = authData_.refreshToken.jwtValue;
        clientId = authData_.clientId;
        email = authData_.email;
    }
    // signed out, in as somebody else or with the token of a link meanwhile: the answer is not of the session
    const auto dropped = [this, &refreshToken]()
    {
        if ( isSessionToken_( refreshToken ) && !checkPublicTokenValid() )
            return false;
        Logs::info( "Sign in: the session is another one now, the answer for its refresh token is dropped" );
        return true;
    };

    Logs::info( "User {} is trying to Sign In...", email );

    std::string errorMessage;
    std::optional<SignInTokens> tokens;
    bool networkError = false;
    const int attempts = sAttemptsHere();
    for ( int attempt = 0; attempt < attempts; ++attempt )
    {
        auto answer = sParseSignInAnswer(
            WebServices::sendRequestAndWait(
                AuthApi::signInTokenRequest( refreshToken, clientId ), sAuthWaitSettings() ) );
        // before anything is taken from the answer: neither its refusal nor its network error is of the new session
        if ( dropped() )
            return false;
        networkError = answer.networkError;
        if ( answer.tokens && !answer.tokens->accessToken.empty() )
        {
            tokens = std::move( *answer.tokens );
            break;
        }

        const std::string error = answer.tokens ? std::string{} : answer.tokens.error();
        sAddError( errorMessage, error );

        Logs::error( "Sign in error: \"{}\" ( attempt {})", error, attempt + 1 );
        if ( answer.sessionExpired )
        {
            // an earlier token of the session refused - renewed by another sign-in meanwhile: this request came late,
            // the session goes on with its current one
            if ( !isCurrentRefreshToken_( refreshToken ) )
                return false;
            if ( auto fallback = takeFallbackRefreshToken_( refreshToken ) )
            {
                refreshToken = std::move( *fallback );
                // the saved token gets its attempts of its own, a refusal on the last one included
                --attempt;
                continue;
            }
            return MR::unexpected( "Session expired. Please sign in again." );
        }
        if ( attempt + 1 >= attempts || !sleepAfterAttempt( attempt ) )
            break;
    }

    if ( !tokens )
    {
        if ( networkError )
            Threading::MainThread::post( []() { DataModel::signal()( Event::Type::AuthorizationNetworkError ); } );
        return MR::unexpected( errorMessage.empty() ? "Error get access token" : errorMessage );
    }

    const auto accessToken = acceptSignInTokens_( email, refreshToken, *tokens );
    if ( !accessToken )
    {
        if ( dropped() )
            return false;
        return MR::unexpected( accessToken.error() );
    }
    Permissions permissions;
    const auto requested = requestPermissions( *accessToken, permissions );
    if ( const auto res = takeSignInPermissions_( refreshToken, requested, std::move( permissions ) ); !res )
    {
        if ( dropped() )
            return false;
        return MR::unexpected( res.error() );
    }

#ifndef EMSCRIPTEN
    // LCS turned off, with no address, or not initialized yet - sign-in at start - is told by LCS::init
    if ( !LCS::getLCSUrl().empty() )
    {
        const auto resLCS = LCS::bootstrapToken();
        if ( resLCS )
            Logs::info( "Local Cache Service is running..." );
        else
            Logs::warn( "Local Cache Service is not running: {}", resLCS.error() );
    }
#endif
    return true;
}

void WebAuthorization::requestAccessTokenAsync_( SignInAttempt state, AccessTokenDone onDone )
{
    auto request = AuthApi::signInTokenRequest( state.refreshToken, state.clientId );
    WebServices::sendRequestWithoutWaiting(
        std::move( request ), sAuthWaitSettings(),
        [this, state = std::move( state ),
         onDone = std::move( onDone )]( const WebServices::Response& response ) mutable
        {
            // signed out or in as somebody else meanwhile: neither its refusal nor its network error is of the session
            if ( !isSessionToken_( state.refreshToken ) )
            {
                Logs::info(
                    "Sign in: the session has another refresh token now, the answer for the old one is dropped" );
                onDone( MR::unexpected( MR::stringOperationCanceled() ) );
                return;
            }
            auto answer = sParseSignInAnswer( response );
            if ( answer.tokens && !answer.tokens->accessToken.empty() )
            {
                onDone( acceptSignInTokens_( state.email, state.refreshToken, *answer.tokens ) );
                return;
            }

            const std::string error = answer.tokens ? std::string{} : answer.tokens.error();
            sAddError( state.errors, error );
            Logs::error( "Sign in error: \"{}\" ( attempt {})", error, ++state.attempt );
            if ( answer.sessionExpired )
            {
                // an earlier token of the session refused - renewed by another sign-in meanwhile: this request came
                // late, the session goes on with its current one
                if ( !isCurrentRefreshToken_( state.refreshToken ) )
                {
                    onDone( MR::unexpected( MR::stringOperationCanceled() ) );
                    return;
                }
                auto fallback = takeFallbackRefreshToken_( state.refreshToken );
                if ( !fallback )
                {
                    onDone( MR::unexpected( "Session expired. Please sign in again." ) );
                    return;
                }
                state.refreshToken = std::move( *fallback );
                // the saved token gets its attempts of its own, a refusal on the last one included
                --state.attempt;
            }
            if ( state.attempt < cAttemptsWithoutWaiting && !Threading::stopRequested() )
            {
                requestAccessTokenAsync_( std::move( state ), std::move( onDone ) );
                return;
            }
            if ( answer.networkError )
                Threading::MainThread::post( []() { DataModel::signal()( Event::Type::AuthorizationNetworkError ); } );
            onDone( MR::unexpected( state.errors.empty() ? "Error get access token" : state.errors ) );
        } );
}

std::optional<std::string> WebAuthorization::takeFallbackRefreshToken_( const std::string& refused )
{
    std::unique_lock lock( mutex_ );
    // the session holds another token now - signed out or in as somebody else: the refusal is not of it
    if ( authData_.refreshToken.jwtValue != refused )
        return {};
    if ( !fallbackRefreshToken_.empty() )
    {
        Logs::warn( "Sign in: the refresh token handed over is refused, the saved one of the same account is tried" );
        auto refreshToken = std::exchange( fallbackRefreshToken_, {} );
        // the refused one stays the session's: a sign-in sent with it takes the answer of the one sent with this
        replaceRefreshTokenLocked_( refreshToken );
        return refreshToken;
    }
    authData_.refreshToken.expired = true;
    return {};
}

MR::Expected<std::string> WebAuthorization::acceptSignInTokens_(
    const std::string& email, const std::string& refreshToken, const SignInTokens& tokens )
{
    Token authToken;
    if ( const auto res = decodeAccessToken_( tokens.accessToken, authToken ); !res )
        return MR::unexpected( res.error() );

    {
        std::unique_lock lock( mutex_ );
        // signed out or in as somebody else while the answer was on its way, or signed in with the token of a link,
        // whose rights a session saved in this browser must not override: nothing of it is taken. A token of the
        // session renewed meanwhile by another sign-in is still of it - the server keeps the earlier ones valid
        if ( !isSessionTokenLocked_( refreshToken ) || !authData_.isNoPublicToken() )
            return MR::unexpected( MR::stringOperationCanceled() );
        // the server renews the refresh token on use
        if ( !tokens.refreshToken.empty() && tokens.refreshToken != authData_.refreshToken.jwtValue )
        {
            replaceRefreshTokenLocked_( tokens.refreshToken );
#ifndef EMSCRIPTEN
            // under the lock: a sign-out right after must not find its empty token overwritten on the disk. A session
            // handed over to a run of another account is not the user's: the session the GUI saved stays as it was
            if ( !unattended_ || email == savedLogin_ )
                saveAuthToken( { .login = email, .token = tokens.refreshToken } );
#endif
        }
        authData_.authToken = authToken;
    }

    Logs::info( "User {} signed in. Environment: {}.", email, WebServices::getEnvironment().name );

    // from the calling thread at once: whoever waits for the token goes on
    DataModel::signal()( Event::Type::AccessTokenReceived );
    return tokens.accessToken;
}

MR::Expected<void> WebAuthorization::takeSignInPermissions_(
    const std::string& refreshToken, const MR::Expected<void>& requested, Permissions permissions )
{
    {
        std::unique_lock lock( mutex_ );
        // signed out or in as somebody else while they were asked for, or signed in with the token of a link meanwhile:
        // neither they nor Authorized are of this session
        if ( !isSessionTokenLocked_( refreshToken ) || !authData_.isNoPublicToken() )
            return MR::unexpected( MR::stringOperationCanceled() );
        if ( requested )
            authData_.permissions = std::move( permissions );
        // Refresh keeps rights session already has: losing them disables every button behind them
        else if ( authData_.permissions.accountUid.empty() )
            return MR::unexpected( requested.error() );
    }
    if ( !requested )
        Logs::warn( "Permissions were not refreshed, previous ones are kept: {}", requested.error() );

    // a refresh comes here too, every few minutes with nobody at the case: its frame is no activity
    Threading::MainThread::postOwn( []() { DataModel::signal()( Event::Type::Authorized ); } );
    return {};
}

bool WebAuthorization::Token::isEmpty() const
{
    return jwtValue.empty();
}

bool WebAuthorization::Token::isExpired() const
{
    if ( isEmpty() )
        return true;

    const auto duration = std::chrono::steady_clock::now() - auth_time_machine;
    const auto sec = std::chrono::duration_cast<std::chrono::seconds>( duration );
    const auto liveDuration = std::chrono::seconds( exp - iat - 30 );
    if ( sec > liveDuration )
    {
        Logs::debug( "Access token expired" );
        return true;
    }
    return false;
}

int WebAuthorization::Token::expiredInMs() const
{
    if ( isExpired() )
        return 0;

    const auto liveDuration = std::chrono::seconds( exp - iat );
    const auto duration = std::chrono::steady_clock::now() - auth_time_machine;
    const auto sec = std::chrono::duration_cast<std::chrono::seconds>( duration );
    return static_cast<int>( ( liveDuration - sec ).count() * 1000 );
}

void signInEmail(
    const std::string& email, const std::string& password, const WebServices::ResponseCallback& cb, const bool async )
{
    AuthApi::signInEmail( email, password, cb, async );
}

void signUp(
    const std::string& email, const std::string& password, const WebServices::ResponseCallback& cb, const bool async )
{
    AuthApi::signUp( email, password, cb, async );
}

void confirmSignUp(
    const std::string& email, const std::string& code, const WebServices::ResponseCallback& cb, const bool async )
{
    AuthApi::confirmSignUp( email, code, cb, async );
}

void resendConfirmationCode( const std::string& email, const WebServices::ResponseCallback& cb, const bool async )
{
    AuthApi::resendConfirmationCode( email, cb, async );
}

void forget( const std::string& email, const WebServices::ResponseCallback& cb, const bool async )
{
    AuthApi::forget( email, cb, async );
}

void confirmForget(
    const std::string& email, const std::string& password, const std::string& code,
    const WebServices::ResponseCallback& cb, const bool async )
{
    AuthApi::confirmForget( email, password, code, cb, async );
}

} // namespace WebServices
