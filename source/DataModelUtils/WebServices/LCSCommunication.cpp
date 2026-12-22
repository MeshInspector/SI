#if !defined( EMSCRIPTEN ) && !defined( VIEWER_ONLY )

#include "LCSCommunication.h"

#include "../MainThread.h"
#include "CMSCommunication.h"
#include "WebAuthorization.h"
#include "WebRequestFuture.h"
#include "WebSettings.h"

#include "DataModel/DataModelUtils.h"

#include "Utils/SensitiveLogger.h"
#include "Utils/TaskLoopTimer.h"

#include "MRMesh/MRConfig.h"
#include "MRViewer/MRWebRequest.h"

namespace
{

using WebServices::LCS::CaseFolderAnswer;
using WebServices::LCS::CaseSyncState;
using WebServices::LCS::ChangeCheck;
using WebServices::LCS::Connection;
using WebServices::LCS::Source;

const int cDownloadTimeout = 10 * 60 * 1000; // 10 min

constexpr int cSyncStateTimeoutMs = 5 * 1000;
// Case in sync is only copied into its folder: seconds, more for large one on busy computer. Request sent cannot be
// stopped, so ending application waits this long at worst
constexpr int cCaseFolderTimeoutMs = 60 * 1000;
// How soon state of case is asked again
constexpr std::chrono::seconds cSyncingPeriod{ 3 };
constexpr std::chrono::seconds cSettledPeriod{ 30 };
// Syncing longer than this is no download under way - LCS cut off from server, say: asked as seldom as settled state
constexpr std::chrono::seconds cLongSyncing{ 60 };

// Last answer of LCS on state of case; main thread only
struct CaseSync
{
    std::string codeCMSId;
    CaseSyncState state = CaseSyncState::Unknown;
    std::chrono::steady_clock::time_point syncingSince; // when state turned Syncing
    bool asked = false; // at least once, for this case
    bool asking = false;
    bool stale = false; // files went through LCS since last request
};

// LCS as this application sees it: which one is chosen and whether it is used, whether it took tokens, what it said of
// open case and of its folder. One per process, never destroyed; functions of WebServices::LCS forward to it
class LocalCacheService
{
public:
    static LocalCacheService& instance();

    void init();
    std::optional<Source> currentSource();
    void selectSource( const Source& source );
    bool isEnabled();
    void setEnabled( const bool enabled );
    Connection connection();
    void reconnect();
    void changeWhenNotSyncing( std::function<void()> apply );
    const ChangeCheck& changeCheck() const { return changeCheck_; }
    std::string url();
    bool isRunning() const { return running_; }
    MR::Expected<void> bootstrapToken();

    CaseSyncState caseSyncState( const std::string& codeCMSId );
    boost::signals2::connection onCaseSyncStateChanged( std::function<void()> handler )
    {
        return caseSyncStateChanged_.connect( std::move( handler ) );
    }
    MR::Expected<CaseFolderAnswer> caseFolder( const std::string& codeCMSId );
    std::filesystem::path lastCaseFolder( const std::string& codeCMSId );
    // files went through LCS: what it says of case has changed
    void markCaseSyncStale()
    {
        caseSyncStale_ = true;
        requestCaseSyncRefresh_();
    }
    // LCS as service of case files: speaks API of CMS, serves its cache without token, and downloads files from CMS
    // itself before it answers with their urls
    WebServices::CaseFilesService filesService();
private:
    LocalCacheService();

    // Main thread, before LCS is changed: workers stop using it, running_ cleared under the lock their answers are
    // written under. Returns number of new choice
    unsigned stopUsing_();
    // Main thread, after change: tokens are handed over to LCS of @p choice in background; result for earlier choice
    // is dropped
    void connect_( const unsigned choice );
    // Hands tokens of session over to LCS; error when it is not there
    MR::Expected<void> handOverTokens_();
    // caseFolder without the asking anew after it
    MR::Expected<CaseFolderAnswer> askCaseFolder_( const std::string& codeCMSId );
    // Case has been syncing for less than cLongSyncing
    bool syncingShortly_() const;
    // Any thread: something that state depends on has changed - case, LCS, files that went through it - or timer has
    // come. refreshCaseSync_ is posted to main thread, once till it runs
    void requestCaseSyncRefresh_();
    // Main thread: state is kept for open case of server while LCS runs, and asked when it is not known, stale, or
    // due by timer. Nobody has to draw for that
    void refreshCaseSync_();
    void askCaseSyncState_();
    // Main thread: timer runs till open case is in sync - every cSyncingPeriod while it is syncing, every
    // cSettledPeriod once that lasts, or LCS has no case or gave no answer
    void followCaseSync_();

    // Choice of user in Settings and whether LCS is used: read from user config by init, written by selectSource and
    // setEnabled - all on main thread, as MR::Config has no lock. Workers read only these copies
    std::atomic<bool> initialized_ = false;
    std::mutex sourceMutex_;
    std::optional<Source> source_;
    std::optional<bool> enabled_;

    std::atomic<bool> running_ = false; // workers read it while token is handed over
    // Number of last choice of LCS, changed on main thread: token handed over to earlier one is late, and dropped.
    // Compared and running_ written after it under choiceMutex_, so a choice made between them is not missed
    std::mutex choiceMutex_;
    unsigned lastSourceChoice_ = 0;
    std::atomic<int> connecting_ = 0; // hand-overs of tokens under way, from any thread
    // Some hand-over has ended: till then LCS not running is not its answer
    std::atomic<bool> connectTried_ = false;
    // Last check of CMS for cases syncing before a change; main thread only
    ChangeCheck changeCheck_;

    CaseSync caseSync_;
    // Number of last request for state: answer to any earlier one is late, and dropped
    unsigned lastCaseSyncRequest_ = 0;
    // Sent on main thread once answer has changed state of case
    boost::signals2::signal<void()> caseSyncStateChanged_;
    // Has state asked again till case is in sync. Started and stopped on main thread
    Utils::Platform::TaskLoopTimer caseSyncPoll_;
    std::chrono::seconds caseSyncPollPeriod_{ 0 }; // of poll started last; main thread only
    std::atomic<bool> caseSyncPollDue_ = false; // timer has come since last refresh
    // Case that caseSyncState asked refresh for last: asked once for each; main thread only
    std::string caseSyncRefreshAskedFor_;
    // refreshCaseSync_ is posted and not run yet: main loop that stands still gets no second one
    std::atomic<bool> caseSyncRefreshPosted_ = false;
    // Set on any thread once files went through LCS: what it says of case has changed
    std::atomic<bool> caseSyncStale_ = false;
    // Set on any thread once case is opened or closed, or LCS is changed: state kept is not of what comes next
    std::atomic<bool> caseSyncReset_ = false;
    boost::signals2::connection connection_; // never disconnected: instance is never destroyed

    // Case and its folder by last answer of LCS: written by thread that asked, read by main one
    std::mutex lastCaseFolderMutex_;
    std::pair<std::string, std::filesystem::path> lastCaseFolder_;
};

LocalCacheService& LocalCacheService::instance()
{
    // never destroyed: slot of DataModel's signal points at it, and DataModel's statics may outlive ours
    static auto* service = new LocalCacheService;
    return *service;
}

LocalCacheService::LocalCacheService()
{
    connection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            // not CaseClosed: case still counts as open then, and would be asked about once more
            if ( event.type() == Event::Type::CaseOpened || event.type() == Event::Type::CasePostClosed )
            {
                caseSyncReset_ = true;
                requestCaseSyncRefresh_();
            }
        } );
}

bool LocalCacheService::isEnabled()
{
    if ( !initialized_ || WebServices::LCS::presets().empty() )
        return false;
    std::lock_guard lock( sourceMutex_ );
    return enabled_.value_or( false );
}

std::optional<Source> LocalCacheService::currentSource()
{
    if ( WebServices::LCS::presets().empty() )
        return {};
    std::lock_guard lock( sourceMutex_ );
    return source_;
}

Connection LocalCacheService::connection()
{
    if ( !isEnabled() )
        return Connection::Off;
    if ( connecting_ > 0 )
        return Connection::Connecting;
    if ( running_ )
        return Connection::Connected;
    return connectTried_ ? Connection::NotConnected : Connection::NotTried;
}

void LocalCacheService::reconnect()
{
    if ( !isEnabled() )
        return;
    Logs::info( "LCS reconnect at {}", url() );
    // refusal of an earlier change is no word of this LCS
    changeCheck_ = {};
    connect_( stopUsing_() );
}

void LocalCacheService::changeWhenNotSyncing( std::function<void()> apply )
{
    if ( changeCheck_.state == ChangeCheck::State::Checking )
    {
        Logs::info( "LCS change is not taken: check of cases syncing is under way" );
        return;
    }
    changeCheck_ = { .state = ChangeCheck::State::Checking };
    // LCS keeps files of cases it syncs: it is not changed under them
    WebServices::findSyncingCasesAsync(
        [this, apply = std::move( apply )]( const MR::Expected<std::vector<std::string>>& codes )
        {
            if ( !codes )
            {
                Logs::warn( "LCS change refused: CMS did not answer: {}", codes.error() );
                changeCheck_ = { .state = ChangeCheck::State::Failed };
                return;
            }
            if ( !codes->empty() )
            {
                std::string list;
                for ( const auto& code : *codes )
                    list += ( list.empty() ? "" : ", " ) + code;
                Logs::info( "LCS change refused: cases syncing {}", list );
                changeCheck_ = { .state = ChangeCheck::State::Refused, .syncingCases = *codes };
                return;
            }
            changeCheck_ = {};
            // Settings are not modal: case may have been opened while CMS was asked
            if ( DataModel::isCaseOpened() )
            {
                Logs::info( "LCS change dropped: case was opened meanwhile" );
                return;
            }
            Logs::info( "LCS change: no cases syncing" );
            apply();
        } );
}

std::string LocalCacheService::url()
{
    if ( !isEnabled() )
        return {};
    const auto source = currentSource();
    // Custom with no address yet
    if ( !source || !WebServices::LCS::isValidAddress( source->host, source->port ) )
        return {};
    return fmt::format( "http://{}:{}", source->host, source->port );
}

MR::Expected<void> LocalCacheService::bootstrapToken()
{
    // sign-in at start comes before account's configuration: init hands tokens over once it is applied
    if ( !initialized_ )
        return MR::unexpected( "LCS is not initialized yet" );
    // turned off, or Custom with no address: nothing is tried, state stays
    if ( url().empty() )
        return MR::unexpected( "LCS is turned off or has no address" );
    unsigned choice = 0;
    {
        std::lock_guard lock( choiceMutex_ );
        choice = lastSourceChoice_;
    }
    ++connecting_;
    auto res = handOverTokens_();
    bool dropped = false;
    bool wasRunning = false;
    {
        // written once, after answer: worker that saves case meanwhile must not see LCS as stopped. LCS chosen or
        // turned off meanwhile - renewal of token runs on any worker - answers for itself
        std::lock_guard lock( choiceMutex_ );
        dropped = choice != lastSourceChoice_;
        if ( !dropped )
        {
            wasRunning = running_.exchange( res.has_value() );
            connectTried_ = true;
        }
    }
    if ( dropped )
        Logs::info( "LCS answer for earlier choice is dropped" );
    --connecting_;
    // token renewed for LCS that runs changes nothing of case: only LCS that has started or stopped is told
    if ( !dropped && wasRunning != res.has_value() )
    {
        // LCS started again may have begun syncing case anew
        if ( res )
            caseSyncStale_ = true;
        requestCaseSyncRefresh_();
    }
    return res;
}

CaseSyncState LocalCacheService::caseSyncState( const std::string& codeCMSId )
{
    if ( codeCMSId.empty() || !running_ )
        return CaseSyncState::Unknown;
    if ( caseSync_.codeCMSId == codeCMSId )
        return caseSync_.state;
    // case took its code after it was opened, with no event - local one put on server: asked about now. Once for
    // each code, as refresh that does not take it would be asked for with every frame
    if ( std::exchange( caseSyncRefreshAskedFor_, codeCMSId ) != codeCMSId )
        requestCaseSyncRefresh_();
    return CaseSyncState::Unknown;
}

MR::Expected<CaseFolderAnswer> LocalCacheService::caseFolder( const std::string& codeCMSId )
{
    auto answer = askCaseFolder_( codeCMSId );
    {
        // case found syncing or missing has no folder by now either, whatever an earlier press got
        std::lock_guard lock( lastCaseFolderMutex_ );
        lastCaseFolder_ = { codeCMSId, answer ? answer->folder : std::filesystem::path{} };
    }
    // state the main thread holds is asked anew after what was found here: button drawn by it follows that
    markCaseSyncStale();
    return answer;
}

std::filesystem::path LocalCacheService::lastCaseFolder( const std::string& codeCMSId )
{
    std::lock_guard lock( lastCaseFolderMutex_ );
    return lastCaseFolder_.first == codeCMSId ? lastCaseFolder_.second : std::filesystem::path{};
}

WebServices::CaseFilesService LocalCacheService::filesService()
{
    return {
        .casesUrl = url() + "/v1/cases",
        .tokenRequired = false,
        .downloadUrlsTimeoutMs = cDownloadTimeout,
        .errorsForUser = false,
    };
}

bool LocalCacheService::syncingShortly_() const
{
    return caseSync_.state == CaseSyncState::Syncing &&
        std::chrono::steady_clock::now() - caseSync_.syncingSince < cLongSyncing;
}

unsigned LocalCacheService::stopUsing_()
{
    unsigned choice = 0;
    {
        std::lock_guard lock( choiceMutex_ );
        running_ = false;
        choice = ++lastSourceChoice_;
    }
    // what LCS before said of case and of its folder is not word of next one
    caseSyncReset_ = true;
    requestCaseSyncRefresh_();
    std::lock_guard lock( lastCaseFolderMutex_ );
    lastCaseFolder_ = {};
    return choice;
}

void LocalCacheService::connect_( const unsigned choice )
{
    if ( url().empty() )
        return;
    ++connecting_;
    Threading::runInBackground(
        Threading::MainThread::viewer(), [this]() { return handOverTokens_(); },
        [this, choice]( const MR::Expected<void>& res )
        {
            --connecting_;
            {
                // LCS chosen since answers for itself
                std::lock_guard lock( choiceMutex_ );
                connectTried_ = true;
                if ( choice != lastSourceChoice_ )
                    return;
                running_ = res.has_value();
            }
            if ( res )
                Logs::info( "Local Cache Service is running at {}", url() );
            else
                Logs::warn( "Local Cache Service at {} is not running: {}", url(), res.error() );
            // case opened before LCS took tokens is asked about now
            caseSyncStale_ = true;
            requestCaseSyncRefresh_();
        } );
}

// Keys of user config: choice is kept per environment, each having its own presets
std::string sSourceConfigKey()
{
    return "LCS.Source." + WebServices::getEnvironment().name;
}

std::string sEnabledConfigKey()
{
    return "LCS.Enabled." + WebServices::getEnvironment().name;
}

Source sPresetSource( const WebServices::LCSPreset& preset )
{
    return { .presetName = preset.name, .host = preset.host, .port = preset.port };
}

// Custom address in user config: {"Preset": name} or {"Custom": true}, with "Host" and "Port" of custom address kept
// either way. Empty when none was saved, or saved one is not valid
Source sSavedCustomSource( const Json::Value& saved )
{
    if ( !saved["Host"].isString() || !saved["Port"].isInt() )
        return {};
    Source custom{ .host = saved["Host"].asString(), .port = saved["Port"].asInt() };
    if ( WebServices::LCS::isValidAddress( custom.host, custom.port ) )
        return custom;
    Logs::warn( "LCS address {}:{} in user config is not valid", custom.host, custom.port );
    return {};
}

// Choice saved in user config; first preset when none is, or saved one is gone from configuration. Presets not empty
Source sSavedSource( const std::vector<WebServices::LCSPreset>& presets )
{
    const auto saved = MR::Config::instance().getJsonValue( sSourceConfigKey() );
    if ( saved["Custom"].isBool() && saved["Custom"].asBool() )
        return sSavedCustomSource( saved );
    if ( saved["Preset"].isString() )
    {
        const auto name = saved["Preset"].asString();
        const auto it = std::ranges::find( presets, name, &WebServices::LCSPreset::name );
        if ( it != presets.end() )
            return sPresetSource( *it );
        Logs::warn( "LCS preset {} is not in configuration, first one is used", name );
    }
    return sPresetSource( presets.front() );
}

// Without token request still goes out: LCS then works under its stored one. Waits for token, so not on main thread
std::unordered_map<std::string, std::string> sJsonHeaders()
{
    std::unordered_map<std::string, std::string> headers{ { "Content-Type", "application/json" } };
    if ( const auto accessToken = WebServices::WebAuthorization::instance().getAccessTokenRefreshIfNeeded() )
        headers["Authorization"] = "Bearer " + *accessToken;
    return headers;
}

// State of case in list of cases LCS keeps; @p status gets status as LCS wrote it
CaseSyncState sParseCaseSyncState( const Json::Value& resp, const std::string& codeCMSId, std::string& status )
{
    status.clear();
    const auto cases = WebServices::parseResponsePayloadWithRequiredCode( resp, 200 );
    if ( !cases || !cases->isArray() )
        return CaseSyncState::Unknown;
    for ( const auto& caseInfo : *cases )
    {
        if ( !caseInfo.isObject() || !caseInfo["caseId"].isString() || caseInfo["caseId"].asString() != codeCMSId )
            continue;
        status = caseInfo["status"].isString() ? caseInfo["status"].asString() : caseInfo["status"].toStyledString();
        // NOTSYNC, INPROGRESS seen; folder is asked for only in sync, whatever else LCS may say
        return status == "INSYNC" ? CaseSyncState::InSync : CaseSyncState::Syncing;
    }
    return CaseSyncState::NoCase;
}

// Folder in answer of LCS. Errors that reach user are msgids; what LCS answered goes to log
MR::Expected<std::filesystem::path> sParseCaseFolder( const Json::Value& resp, const std::string& url )
{
    if ( resp["code"].isInt() && resp["code"].asInt() == 404 )
    {
        Logs::warn( "LCS answered 404 to {}", url );
        return MR::unexpected( LCS_CASE_FOLDER_NOT_FOUND );
    }
    const auto answer = WebServices::parseResponsePayloadWithRequiredCode( resp, 200 );
    if ( !answer )
        return MR::unexpected( answer.error() );
    if ( !answer->isObject() || !( *answer )["path"].isString() || ( *answer )["path"].asString().empty() )
    {
        Logs::Sensitive::warn( "LCS answered {} with no path: {}", url, answer->toStyledString() );
        return MR::unexpected( LCS_UNEXPECTED_ANSWER );
    }
    return PathUtils::stringToPath( ( *answer )["path"].asString() );
}

MR::Expected<WebServices::WebAuthorization::Credentials> sGetCreadentials()
{
    const auto res = WebServices::WebAuthorization::instance().getAccessTokenRefreshIfNeeded();
    if ( !res )
    {
        Logs::error( "{}", res.error() );
        return MR::unexpected( res.error() );
    }
    return WebServices::WebAuthorization::instance().getCredentials();
}

// Members below use helpers above them

void LocalCacheService::init()
{
    const auto& all = WebServices::LCS::presets();
    // run again on switch of environment: LCS of the one before is not used from here
    const unsigned choice = stopUsing_();
    {
        std::lock_guard lock( sourceMutex_ );
        if ( !all.empty() )
        {
            const auto saved = MR::Config::instance().getJsonValue( sEnabledConfigKey() );
            enabled_ = saved.isBool() ? saved.asBool() : WebServices::getEnvironment().webLCSEnabled;
            source_ = sSavedSource( all );
        }
        else
        {
            enabled_ = false;
            source_.reset();
        }
    }
    initialized_ = true;
    Logs::info( "LCS {}: {}", isEnabled() ? "enabled" : "disabled", all.empty() ? "no presets" : url() );
    connect_( choice );
}

void LocalCacheService::selectSource( const Source& source )
{
    if ( WebServices::LCS::presets().empty() )
        return;
    // custom address is kept while preset is chosen: Custom chosen again shows it
    auto saved = MR::Config::instance().getJsonValue( sSourceConfigKey() );
    if ( !saved.isObject() )
        saved = Json::objectValue;
    const bool validAddress = WebServices::LCS::isValidAddress( source.host, source.port );
    if ( source.presetName.empty() )
    {
        saved.removeMember( "Preset" );
        saved["Custom"] = true;
        if ( validAddress )
        {
            saved["Host"] = source.host;
            saved["Port"] = source.port;
        }
    }
    else
    {
        saved.removeMember( "Custom" );
        saved["Preset"] = source.presetName;
    }
    MR::Config::instance().setJsonValue( sSourceConfigKey(), saved );
    // refusal of an earlier change is no word of this LCS
    changeCheck_ = {};
    const unsigned choice = stopUsing_();
    {
        std::lock_guard lock( sourceMutex_ );
        source_ = source;
    }
    if ( !validAddress )
        Logs::info( "LCS selected: custom, no address yet" );
    else
        Logs::info(
            "LCS selected: {} {}:{}", source.presetName.empty() ? "custom" : source.presetName, source.host,
            source.port );
    connect_( choice );
}

void LocalCacheService::setEnabled( const bool enabled )
{
    if ( WebServices::LCS::presets().empty() )
        return;
    MR::Config::instance().setJsonValue( sEnabledConfigKey(), enabled );
    // refusal of an earlier change is no word of this LCS
    changeCheck_ = {};
    const unsigned choice = stopUsing_();
    {
        std::lock_guard lock( sourceMutex_ );
        enabled_ = enabled;
    }
    Logs::info( "LCS {}", enabled ? "enabled" : "disabled" );
    connect_( choice );
}

MR::Expected<void> LocalCacheService::handOverTokens_()
{
    const auto lcsUrl = url();
    if ( lcsUrl.empty() )
        return MR::unexpected( "LCS is turned off, has no address, or environment has no LCS presets" );
    if ( !WebServices::isWebAuthorizationEnabled() )
        return MR::unexpected( "web authorization is off: no tokens to hand over" );

    const auto resCredentials = sGetCreadentials();
    if ( !resCredentials )
        return MR::unexpected( resCredentials.error() );

    Json::Value body;
    body["accessToken"] = resCredentials->authToken;
    body["refreshToken"] = resCredentials->refreshToken;
    body["expiresInMs"] = resCredentials->authTokenExpiredInMs;

    MR::WebRequest req( lcsUrl + "/auth/token" );
    req.setHeaders( { { "Content-Type", "application/json" } } );
    req.setMethod( MR::WebRequest::Method::Post );
    req.setBody( body.toStyledString() );
    req.setLogName( "LCS Bootstrap Token" );

    Logs::Sensitive::debug( "LCS Bootstrap Token body: {}", body.toStyledString() );

    // the local service answers at once or is not there: half a second
    const auto resp = WebServices::sendRequestAndWait( std::move( req ), { .timeoutMs = 500 } );
    Logs::Sensitive::debug( "LCS Bootstrap Token resp:{}", resp.toStyledString() );

    return WebServices::parseResponseWithRequiredCode( resp, 200 );
}

MR::Expected<CaseFolderAnswer> LocalCacheService::askCaseFolder_( const std::string& codeCMSId )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );
    // taken before LCS is checked: one changed after it is not asked, by the address of the one that runs
    const auto lcsUrl = url();
    if ( !running_ )
        return MR::unexpected( LCS_NOT_RUNNING );

    // state first: LCS answers for folder only once case is in sync, which may take minutes
    MR::WebRequest stateReq( lcsUrl + "/system/cases" );
    stateReq.setMethod( MR::WebRequest::Method::Get );
    stateReq.setHeaders( sJsonHeaders() );
    stateReq.setLogName( "LCS Cases" );
    const auto stateResp = WebServices::sendRequestAndWait(
        std::move( stateReq ), { .timeoutMs = cSyncStateTimeoutMs, .wakeViewer = false } );
    std::string status;
    switch ( sParseCaseSyncState( stateResp, codeCMSId, status ) )
    {
    case CaseSyncState::InSync:
        break;
    case CaseSyncState::Syncing:
        Logs::info( "LCS folder of case {} is not asked for: case is {}", codeCMSId, status );
        return CaseFolderAnswer{ .syncing = true };
    case CaseSyncState::NoCase:
        Logs::warn( "LCS keeps nothing of case {}", codeCMSId );
        return MR::unexpected( LCS_CASE_HAS_NO_FOLDER );
    case CaseSyncState::Unknown:
        {
            const auto parsed = WebServices::parseResponseWithRequiredCode( stateResp, 200 );
            if ( !parsed )
            {
                Logs::warn( "LCS gave no state of case {}: {}", codeCMSId, parsed.error() );
                return MR::unexpected( parsed.error() );
            }
            Logs::Sensitive::warn( "LCS answered list of cases with no list: {}", stateResp.toStyledString() );
            return MR::unexpected( LCS_UNEXPECTED_ANSWER );
        }
    }

    const std::string folderUrl = lcsUrl + "/system/cases/" + codeCMSId + "/folder";
    MR::WebRequest req( folderUrl );
    req.setMethod( MR::WebRequest::Method::Post );
    req.setHeaders( sJsonHeaders() );
    req.setBody( "{}" );
    req.setLogName( "LCS Case Folder" );
    auto folder = sParseCaseFolder(
        WebServices::sendRequestAndWait( std::move( req ), { .timeoutMs = cCaseFolderTimeoutMs } ), folderUrl );
    if ( !folder )
    {
        Logs::warn( "LCS gave no folder of case {}: {}", codeCMSId, folder.error() );
        return MR::unexpected( folder.error() );
    }
    Logs::info( "LCS folder of case {}: {}", codeCMSId, PathUtils::pathToString( *folder ) );
    return CaseFolderAnswer{ .folder = std::move( *folder ) };
}

void LocalCacheService::askCaseSyncState_()
{
    const unsigned request = ++lastCaseSyncRequest_;
    caseSync_.asked = true;
    caseSync_.asking = true;
    caseSync_.stale = false;
    // nobody waits to draw answer: its frame is not user's activity
    WebServices::sendRequestWithoutWaiting(
        [this]() -> MR::Expected<MR::WebRequest>
        {
            MR::WebRequest req( url() + "/system/cases" );
            req.setMethod( MR::WebRequest::Method::Get );
            req.setHeaders( sJsonHeaders() );
            req.setLogName( "LCS Cases" );
            return req;
        },
        { .timeoutMs = cSyncStateTimeoutMs, .wakeViewer = false },
        [this, codeCMSId = caseSync_.codeCMSId, request]( const Json::Value& resp )
        {
            // later request is under way - for another case, or for this one opened again - and answers for itself
            if ( request != lastCaseSyncRequest_ )
                return;
            caseSync_.asking = false;
            // case is being closed or LCS changed, and refresh has not run yet: answer is of what is going away
            if ( !running_ || caseSyncReset_ )
            {
                requestCaseSyncRefresh_();
                return;
            }
            std::string status;
            const auto state = sParseCaseSyncState( resp, codeCMSId, status );
            if ( state != caseSync_.state )
            {
                caseSync_.state = state;
                if ( state == CaseSyncState::Syncing )
                    caseSync_.syncingSince = std::chrono::steady_clock::now();
                Logs::debug(
                    "LCS state of case {}: {} {}", codeCMSId, WebServices::LCS::caseSyncStateName( state ), status );
                caseSyncStateChanged_();
            }
            // files went through LCS while this request was under way: its answer may be of state before them
            if ( caseSync_.stale )
                askCaseSyncState_();
            followCaseSync_();
        } );
}

void LocalCacheService::requestCaseSyncRefresh_()
{
    if ( Threading::stopRequested() )
        return;
    // nobody waits to draw it: frame of this command is not user's activity. Posted once till it runs, so loop that
    // is not launched yet, or never is - console - holds one command at most
    if ( !caseSyncRefreshPosted_.exchange( true ) )
        Threading::MainThread::viewer().postOwn( [this] { refreshCaseSync_(); } );
}

void LocalCacheService::refreshCaseSync_()
{
    caseSyncRefreshPosted_ = false;
    const bool pollDue = caseSyncPollDue_.exchange( false );
    const bool reset = caseSyncReset_.exchange( false );
    const std::string codeCMSId =
        running_ && DataModel::isCaseOpenedFromCMS() ? DataModel::Case::instance().getCloudCMSId() : std::string{};
    if ( reset || caseSync_.codeCMSId != codeCMSId )
    {
        const bool changed = caseSync_.state != CaseSyncState::Unknown;
        caseSync_ = { .codeCMSId = codeCMSId };
        // same code met again - case closed and put on server anew - is asked about again
        caseSyncRefreshAskedFor_.clear();
        // answer still to come is of case, or of LCS, that was
        ++lastCaseSyncRequest_;
        if ( changed )
            caseSyncStateChanged_();
    }
    if ( codeCMSId.empty() )
    {
        // staleness is kept for case to come
        caseSyncPoll_.stop();
        return;
    }
    if ( caseSyncStale_.exchange( false ) )
        caseSync_.stale = true;
    if ( !caseSync_.asking && ( !caseSync_.asked || caseSync_.stale || pollDue ) )
        askCaseSyncState_();
    followCaseSync_();
}

void LocalCacheService::followCaseSync_()
{
    // case in sync is not asked about: one changed elsewhere meanwhile is found out by folder request, and files
    // that go through LCS make state stale
    if ( caseSync_.codeCMSId.empty() || caseSync_.state == CaseSyncState::InSync )
    {
        caseSyncPoll_.stop();
        return;
    }
    const auto period = syncingShortly_() ? cSyncingPeriod : cSettledPeriod;
    if ( caseSyncPoll_.isStarted() && period == caseSyncPollPeriod_ )
        return;
    // period is given to loop when it starts: changed one takes restart
    caseSyncPoll_.stop();
    caseSyncPollPeriod_ = period;
    caseSyncPoll_.start(
        [this]
        {
            // on thread of timer: state is main thread's
            if ( Threading::stopRequested() )
                return false;
            caseSyncPollDue_ = true;
            requestCaseSyncRefresh_();
            return true;
        },
        int( std::chrono::duration_cast<std::chrono::milliseconds>( period ).count() ) );
}

} // namespace

namespace WebServices
{

namespace LCS
{

void init()
{
    LocalCacheService::instance().init();
}

bool isLCSRunning()
{
    return LocalCacheService::instance().isRunning();
}

const std::vector<LCSPreset>& presets()
{
    return getEnvironment().webLCSPresets;
}

std::optional<Source> currentSource()
{
    return LocalCacheService::instance().currentSource();
}

void selectSource( const Source& source )
{
    LocalCacheService::instance().selectSource( source );
}

Source savedCustomSource()
{
    return sSavedCustomSource( MR::Config::instance().getJsonValue( sSourceConfigKey() ) );
}

bool isEnabled()
{
    return LocalCacheService::instance().isEnabled();
}

void setEnabled( const bool enabled )
{
    LocalCacheService::instance().setEnabled( enabled );
}

Connection connection()
{
    return LocalCacheService::instance().connection();
}

void reconnect()
{
    LocalCacheService::instance().reconnect();
}

void changeWhenNotSyncing( std::function<void()> apply )
{
    LocalCacheService::instance().changeWhenNotSyncing( std::move( apply ) );
}

ChangeCheck changeCheck()
{
    return LocalCacheService::instance().changeCheck();
}

bool isValidAddress( const std::string& host, const int port )
{
    return !host.empty() && port > 0 && port <= 65535;
}

std::string getLCSUrl()
{
    return LocalCacheService::instance().url();
}

CaseSyncState caseSyncState( const std::string& codeCMSId )
{
    return LocalCacheService::instance().caseSyncState( codeCMSId );
}

boost::signals2::connection onCaseSyncStateChanged( std::function<void()> handler )
{
    return LocalCacheService::instance().onCaseSyncStateChanged( std::move( handler ) );
}

MR::Expected<CaseFolderAnswer> getCaseFolder( const std::string& codeCMSId )
{
    return LocalCacheService::instance().caseFolder( codeCMSId );
}

std::filesystem::path lastCaseFolder( const std::string& codeCMSId )
{
    return LocalCacheService::instance().lastCaseFolder( codeCMSId );
}

MR::Expected<void> bootstrapToken()
{
    return LocalCacheService::instance().bootstrapToken();
}

MR::Expected<CMSFileDownloadResult> getFile(
    const std::string& codeCMSId, const std::filesystem::path& folder, const std::string& fileName,
    const MR::ProgressCallback& progressCb )
{
    const auto res = getFiles( codeCMSId, folder, { fileName }, progressCb );
    if ( !res )
        return MR::unexpected( res.error() );

    return res.value()[0];
}

MR::Expected<std::vector<CMSFileDownloadResult>> getFiles(
    const std::string& codeCMSId, const std::filesystem::path& folder,
    const std::vector<std::string>& filePathsOnServer, const MR::ProgressCallback& progressCb )
{
    auto& service = LocalCacheService::instance();
    // taken before LCS is checked: one changed after it is not asked, by the address of the one that runs
    const auto filesService = service.filesService();
    if ( !service.isRunning() )
        return MR::unexpected( LCS_NOT_RUNNING );
    auto res = downloadFilesFromServiceSync( filesService, codeCMSId, folder, filePathsOnServer, progressCb );
    if ( res )
        service.markCaseSyncStale();
    return res;
}

MR::Expected<CMSFile> saveFile(
    const std::string& codeCMSId, const UploadFileData& fileData, const MR::ProgressCallback& progressCb )
{
    const auto result = saveFiles( codeCMSId, std::vector<UploadFileData>{ fileData }, progressCb );
    if ( !result )
        return MR::unexpected( result.error() );

    return result.value()[0];
}

MR::Expected<std::vector<CMSFile>> saveFiles(
    const std::string& codeCMSId, const std::vector<UploadFileData>& filesData, const MR::ProgressCallback& progressCb )
{
    auto& service = LocalCacheService::instance();
    // taken before LCS is checked: one changed after it is not asked, by the address of the one that runs
    const auto filesService = service.filesService();
    if ( !service.isRunning() )
        return MR::unexpected( LCS_NOT_RUNNING );
    auto res = uploadFilesToServiceSync( filesService, codeCMSId, filesData, progressCb );
    if ( res )
        service.markCaseSyncStale();
    return res;
}

} // namespace LCS

} // namespace WebServices

#endif
