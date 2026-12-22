#pragma once
#include "../exports.h"

#include "../MainThread.h"

#include "Utils/PlatformDepended.h"

#include <atomic>
#include <functional>
#include <future>
#include <mutex>
#include <optional>
#include <thread>

namespace WebServices
{

// What configuration says, unless turnOffWebAuthorization was called
DATAMODELUTILS_API bool isWebAuthorizationEnabled();
// For whole process, before services start: run asked for --no-sign-in works on local configuration
DATAMODELUTILS_API void turnOffWebAuthorization();

// A session handed over before the application starts, as a console run takes it from its arguments. Kept until
// WebAuthorization::startAuthorization, which signs in with it: nobody is there to do it by hand
struct StartupSession
{
    std::string email;
    std::string refreshToken;
    std::string accessToken; // lives five minutes and cannot be renewed: used only without a refresh token
    std::string serviceToken;
};
DATAMODELUTILS_API void setStartupSession( StartupSession session );

struct SignInTokens
{
    std::string accessToken;
    std::string refreshToken;
};

DATAMODELUTILS_API MR::Expected<SignInTokens> parseSignInResponse( const Json::Value& response );

DATAMODELUTILS_API bool isSessionExpiredError( const std::string& error );

class WebAuthorization
{
public:
    struct Permission
    {
        std::string code;
        std::string uid;
        MLHELPERS_REFLECTED( ("permissionCode", code)("permissionUid", uid) )
    };
    struct BillingState
    {
        std::string accessStatus;
        int balanceSnapshot = 0;
        std::string billingPlanStatus;
        bool canPerformBillableOperations = false;
        std::string planCode;
        std::optional<std::string> planExpiryDate;
        std::string planName;
        MLHELPERS_REFLECTED( (accessStatus)(balanceSnapshot)(billingPlanStatus)(canPerformBillableOperations)(planCode)(planExpiryDate)(planName) )
    };
    struct Permissions
    {
        std::string accountName;
        std::string accountUid;
        std::string userEmail;
        std::string userUid;
        BillingState billingState;
        std::vector<Permission> permissions;
        MLHELPERS_REFLECTED( (accountName)(accountUid)(billingState)(userEmail)(userUid)(permissions) )
    };
    struct Credentials
    {
        std::string userEmail;
        std::string refreshToken;
        std::string authToken;
        int authTokenExpiredInMs;
        Permissions permissions;
    };

    ~WebAuthorization();

    DATAMODELUTILS_API static WebAuthorization& instance();

    // Where Authorized and AuthorizationNetworkError are told: the viewer's loop by default. Set before authorization
    // starts, as the other services take theirs; a console waits for neither event and leaves the default
    DATAMODELUTILS_API void setMainThread( const Threading::MainThread& mainThread );

    DATAMODELUTILS_API bool isAuthorized() const;
    DATAMODELUTILS_API MR::Expected<void> authorize( const bool spawnBrowser = false, const bool force = false );
    DATAMODELUTILS_API void authorizeWithEmail( const std::string& email, const std::string& refreshToken );
    // main thread only: the form that asks for it lives there, and in wasm the saved token is in localStorage
    DATAMODELUTILS_API void signOut();
    DATAMODELUTILS_API bool checkAccessTokenValid() const;
    DATAMODELUTILS_API bool checkPublicTokenValid() const;
    // a token requests can go with: of a link, or an access one not expired; the rights may not be here yet
    DATAMODELUTILS_API bool checkTokenValid() const;
    DATAMODELUTILS_API bool checkRefreshTokenValid() const;
    DATAMODELUTILS_API bool checkRefreshTokenExists() const;
    DATAMODELUTILS_API bool checkRefreshTokenExpired() const;
    DATAMODELUTILS_API Credentials getCredentials() const;
    // who is signed in: e-mail of sign-in, or of permissions with headless token; empty when signed out
    DATAMODELUTILS_API std::string signedInEmail() const;
    // account of signed-in user, from permissions; empty before they arrive
    DATAMODELUTILS_API std::string accountName() const;
    DATAMODELUTILS_API std::string getAccessToken() const;

    /// true if the permissions of the session have been received; says nothing about freshness of access token
    DATAMODELUTILS_API bool hasPermissions() const;
    /// true if the permission code is present in the permissions obtained last
    DATAMODELUTILS_API bool isPermissionGranted( const std::string& permissionCode ) const;

    /// re-requests permissions (they carry the credit balance) with the current access token, returning at once; no-op
    /// if not authorized or while an update is under way. Sent by sendRequestWithoutWaiting: a worker waits for it, so
    /// the main thread neither waits nor renews the token for it - but in the single threaded build, which has no other
    /// thread
    DATAMODELUTILS_API void updatePermissionsAsync();
    /// the same, waited for on the calling thread - a worker, or a console, where no command loop answers the
    /// asynchronous one. A charge may use up the balance and take a permission away, so whoever charges and goes on
    /// working asks this; a failure keeps the permissions the session has
    DATAMODELUTILS_API void updatePermissionsSync();

    DATAMODELUTILS_API MR::Expected<std::string> getAccessTokenRefreshIfNeeded();
    // The same without waiting. A token that needs no sign-in goes to @p onToken at once, on the calling thread; an
    // expired one is renewed - asynchronously in wasm, on a worker on the desktop, joining a sign-in under way -
    // and goes to @p onToken on the main thread. Not from a worker that may wait: it calls the one above
    DATAMODELUTILS_API void getAccessTokenAsync(
        std::function<void( const MR::Expected<std::string>& accessToken )> onToken );
    void resetAccessToken();

    DATAMODELUTILS_API void setPublicToken( const std::string& token );
    // Blocks on the request for the rights, so never from the main thread. The token cannot be renewed
    DATAMODELUTILS_API MR::Expected<void> authorizeWithPublicToken( const std::string& token );
    // The same without waiting, in every build. Where there are workers, the function above runs on one: the rights
    // are tried three times with their pauses. The single threaded build stops the sign-in task of a saved session in
    // place and asks for the rights once, by sendRequestWithoutWaiting. @p onDone on the main thread
    DATAMODELUTILS_API void authorizeWithPublicTokenAsync(
        const std::string& token, std::function<void( const MR::Expected<void>& signedIn )> onDone );

    /// Inject an already-issued Cognito access token for headless/console runs (no refresh token stored).
    DATAMODELUTILS_API MR::Expected<void> setAccessTokenHeadless( const std::string& accessToken );

    DATAMODELUTILS_API void runAuthorizationTask();
    DATAMODELUTILS_API void stopAuthorizationTask();

    // Deep link handed token over: re-read saved one. Authorization restarts only when token is new, so stray
    // wake-up keeps session; true only then - every instance hears every call, and only one signed in comes forward
    DATAMODELUTILS_API bool acceptSavedAuthData();

    // Nobody is there to sign in by hand, as in a console run: no sign-in form is drawn, and a session that cannot
    // be renewed stays without access
    DATAMODELUTILS_API void setUnattended( const bool unattended );
    DATAMODELUTILS_API bool isUnattended() const;

    // Start of the application: signs in with the session handed over before it (setStartupSession), unattended,
    // and never with the saved token then; with none handed over, with the saved token as before
    DATAMODELUTILS_API void startAuthorization();
    // Why the token handed over at start was rejected; empty if it was not
    DATAMODELUTILS_API std::string startupSessionError() const;
private:
    WebAuthorization();

    // caller holds mutex_, except constructor: object is not shared yet
    void obtainSavedAuthData_();
    // the token getAccessTokenRefreshIfNeeded returns without signing in, or why there is none; empty when an expired
    // access token is to be renewed
    std::optional<MR::Expected<std::string>> tokenWithoutSignIn_() const;
    // An answer to a sign-in is taken only while the refresh token it was sent with is of the session - its current one
    // or one the server has renewed since (earlierRefreshTokens_): a sign-out clears them, another account or a token
    // handed over starts a session of its own, and the late answer is dropped. The Locked one: caller holds mutex_
    bool isSessionToken_( const std::string& refreshToken ) const;
    bool isSessionTokenLocked_( const std::string& refreshToken ) const;
    // The session's current refresh token: a refusal marks the session expired only for it
    bool isCurrentRefreshToken_( const std::string& refreshToken ) const;
    // a session of its own, the earlier tokens forgotten; caller holds mutex_
    void startSessionLocked_( const std::string& email, const std::string& refreshToken );
    // the earlier tokens of the session and the saved one a startup session falls back on, forgotten; caller holds
    // mutex_
    void forgetEarlierSessionLocked_();
    // @p refreshToken the session's current one, the one it replaces kept among the earlier (the last few); caller
    // holds mutex_
    void replaceRefreshTokenLocked_( const std::string& refreshToken );
    // A sign-in under way, waiting or not: whoever signs in meanwhile with the same refresh token takes its result
    // instead of sending another request
    using SignedIn = std::function<void( const MR::Expected<void>& signedIn )>;
    struct SignInInFlight
    {
        std::string refreshToken; // the one it is sent with
        std::thread::id ownerThread; // the one signing in, which never waits for itself
        std::promise<MR::Expected<void>> promise;
        std::shared_future<MR::Expected<void>> result; // a thread that may wait waits here
        std::vector<SignedIn> waiting; // asynchronous callers, told on the main thread
    };
    struct JoinedSignIn
    {
        std::shared_ptr<SignInInFlight> signIn;
        bool owner = false; // the caller signs it in and ends it with finishSignIn_
    };
    // the sign-in under way with the session's refresh token, joined, or a new one; @p waiting, if any, is told by
    // its end
    JoinedSignIn joinSignIn_( SignedIn waiting = {} );
    void finishSignIn_( const std::shared_ptr<SignInInFlight>& signIn, const MR::Expected<void>& res );
    // The sign-in of authorize() through joinSignIn_; the main thread may not wait and sends its own
    MR::Expected<void> signInOnce_();
    // requestAccessToken_ and logged
    MR::Expected<void> signIn_();
    // true signed in; false - the answer is dropped, the session holding another refresh token meanwhile
    MR::Expected<bool> requestAccessToken_();
    // The parts of a sign-in by a refresh token, shared by the waiting and the asynchronous one; each takes mutex_
    // itself. A session found expired, @p refused the token sent: the saved token of the account a startup session
    // signs in to, put in place and returned to be tried once; none - the refresh token is marked expired, unless the
    // session holds another one by now
    std::optional<std::string> takeFallbackRefreshToken_( const std::string& refused );
    // requestAccessToken_ of the single threaded build, which has no thread to wait on: one attempt, the next asked
    // from its callback, answers taken the same way, no pause between attempts - that build never had one
    struct SignInAttempt
    {
        std::string email;
        std::string refreshToken;
        std::string clientId;
        std::string errors;
        int attempt = 0;
    };
    using AccessTokenDone = std::function<void( const MR::Expected<std::string>& accessToken )>;
    // @p onDone on the main thread; an answer that comes when the session holds another refresh token is dropped
    void requestAccessTokenAsync_( SignInAttempt state, AccessTokenDone onDone );
    // authorize() of the single threaded build: the token, then the rights, then Authorized, none waited for; a
    // failure is logged. @p onDone on the main thread
    void authorizeAsync_( std::function<void( const MR::Expected<void>& signedIn )> onDone );
    // the tokens of a sign-in with @p refreshToken taken, if the session still holds it: a new refresh token kept (and
    // saved on the desktop), the access token decoded and stored, AccessTokenReceived sent from the calling thread.
    // The access token, or why it is not taken
    MR::Expected<std::string> acceptSignInTokens_(
        const std::string& email, const std::string& refreshToken, const SignInTokens& tokens );
    // the permissions asked for after it, if the session still holds @p refreshToken: taken, or the session's previous
    // ones kept - without any the sign-in fails; Authorized posted to mainThread_
    MR::Expected<void> takeSignInPermissions_(
        const std::string& refreshToken, const MR::Expected<void>& requested, Permissions permissions );
    // the permissions an update asked for with @p refreshToken, taken under mutex_ if the session still holds it;
    // whoever asked for them logs them
    void setUpdatedPermissions_( const std::string& refreshToken, Permissions permissions );
    // the token of a link and the rights it brought are taken, AccessTokenReceived and Authorized told
    void signInWithPublicToken_( const std::string& token, Permissions permissions );

    struct RefreshToken
    {
        std::string jwtValue;
        bool expired = false;
        bool isEmpty() const { return jwtValue.empty(); }
        bool isExpired() const { return expired; }
    };
    struct Token
    {
        int version;
        std::string sub;
        std::string iss;
        std::string client_id;
        std::string origin_jti;
        std::string event_id;
        std::string token_use;
        std::string scope;
        unsigned int exp;
        unsigned int iat;
        std::string jti;
        std::string username;
        std::string jwtValue;
        std::chrono::time_point<std::chrono::steady_clock> auth_time_machine;
        bool isEmpty() const;
        bool isExpired() const;
        int expiredInMs() const;
        MLHELPERS_REFLECTED( (exp)(iat) )
    };
    struct PublicToken
    {
        std::string value;
        bool isEmpty() const { return value.empty(); }
    };
    struct AuthData
    {
        std::string email;
        RefreshToken refreshToken;
        Token authToken;
        PublicToken publicToken;
        Permissions permissions;
        std::string clientId;
        bool isNoPublicToken() const { return publicToken.isEmpty(); }
        bool isNoRefreshToken() const { return email.empty() || refreshToken.isEmpty() || refreshToken.isExpired(); }
        bool isNoAccsessToken() const { return authToken.isEmpty() || authToken.isExpired(); }
    };
    MR::Expected<void> decodeAccessToken_( const std::string& accessToken, Token& authToken );
    void rejectStartupSession_( const std::string& reason );

    AuthData authData_;
    bool headlessAccessTokenMode_ = false; // set by setAccessTokenHeadless; no refresh token in this mode
    std::atomic_bool permissionsUpdateInFlight_ = false;
    std::atomic_bool unattended_ = false;
    // the sign-in under way, none when null; signInMutex_
    std::mutex signInMutex_;
    std::shared_ptr<SignInInFlight> currentSignIn_;
    // the last refresh tokens of the session the server has renewed since; mutex_
    std::vector<std::string> earlierRefreshTokens_;
    // saved token of the account a startup session signs in to, tried once if the session's own is refused; mutex_
    std::string fallbackRefreshToken_;
    // account of the session saved on this computer when a startup session came; mutex_
    std::string savedLogin_;
    // mutex_
    std::string startupSessionError_;
    // the viewer's loop till an application says otherwise: what every application had before setMainThread
    Threading::MainThread mainThread_ = Threading::MainThread::viewer();
    mutable std::shared_mutex mutex_;

    Utils::Platform::TaskLoop asyncAuthorizationTask_;
};

DATAMODELUTILS_API void signInEmail(
    const std::string& email, const std::string& password, std::function<void( const Json::Value& response )> cb,
    const bool async );

DATAMODELUTILS_API void signUp(
    const std::string& email, const std::string& password, std::function<void( const Json::Value& response )> cb,
    const bool async );

DATAMODELUTILS_API void confirmSignUp(
    const std::string& email, const std::string& code, std::function<void( const Json::Value& response )> cb,
    const bool async );

DATAMODELUTILS_API void resendConfirmationCode(
    const std::string& email, std::function<void( const Json::Value& response )> cb, const bool async );

DATAMODELUTILS_API void forget(
    const std::string& email, std::function<void( const Json::Value& response )> cb, const bool async );

DATAMODELUTILS_API void confirmForget(
    const std::string& email, const std::string& password, const std::string& code,
    std::function<void( const Json::Value& response )> cb, const bool async );

} // namespace WebServices
