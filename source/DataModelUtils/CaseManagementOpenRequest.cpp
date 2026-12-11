#include "CaseManagementOpenRequest.h"

#include "Utils/StringUtils.h"

#include <mutex>

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

namespace
{

// What the application was asked to open; see CaseManagement::setOpenCaseRequest
struct OpenCaseRequestStore
{
    std::mutex mutex;
    CaseManagement::OpenCaseRequest request;
    boost::signals2::connection caseClosed; // never disconnected: the store is never destroyed
    boost::signals2::signal<void()> changed; // see CaseManagement::onOpenCaseRequestChanged
};

// Leaked on purpose: the CaseClosed slot points at it, and the signal lives in DataModel, whose statics may
// outlive ours - a store destroyed first would leave the slot dangling, a scoped connection would disconnect
// from a signal already gone
OpenCaseRequestStore& sOpenCaseRequestStore()
{
    static auto* store = new OpenCaseRequestStore;
    return *store;
}

// Puts one key of an open-case request where it belongs; false when the key is none of ours
bool sApplyOpenCaseParam( CaseManagement::OpenCaseRequest& request, const std::string_view key, std::string value )
{
    if ( key == "caseCode" )
        request.caseCode = std::move( value );
    else if ( key == "caseId" )
    {
        Logs::warn( "Open case request: 'caseId' is deprecated, use 'caseCode'" );
        request.caseCode = std::move( value );
    }
    else if ( key == "revisionUid" )
        request.revisionUid = std::move( value );
    else if ( key == "createRevisionFromUid" )
        request.createRevisionFromUid = std::move( value );
    else if ( key == "newRevisionName" )
        request.newRevisionName = std::move( value );
    else if ( key == "allowedRevisionUids" )
        request.allowedRevisionUids = Utils::Strings::splitAndTrim( value, ',' );
    else if ( key == "ref" || key == "token" )
        request.publicToken = std::move( value );
    else
        return false;

    return true;
}

// The keys sApplyOpenCaseParam reads, and the deep link's: isOpenCaseArg goes by them
constexpr std::string_view cOpenCaseKeys[] = {
    "url", "caseCode", "caseId", "revisionUid", "createRevisionFromUid", "newRevisionName", "allowedRevisionUids",
    "ref", "token" };

// Keys of a query into the request; the page query and the query of a deep link are read alike
void sApplyOpenCaseQuery( CaseManagement::OpenCaseRequest& request, const std::string_view query )
{
    for ( auto& [key, value] : Utils::Strings::parseUrlQuery( query ) )
    {
        if ( key == "devmode" )
            request.devMode = value == "1";
        else if ( !sApplyOpenCaseParam( request, key, std::move( value ) ) )
            Logs::warn( "Open case query: unknown key '{}', skipped", key );
    }
}

// The query of a case link "smileinspector://case?<query>#<fragment>", the fragment left out; none for a link of
// another kind or one without a query
std::optional<std::string_view> sCaseLinkQuery( const std::string_view url )
{
    const auto query = url.find( '?' );
    if ( query == std::string_view::npos || CaseManagement::deepLinkAction( url ) != "case" )
        return {};
    return url.substr( query, url.find( '#', query ) - query );
}

} // namespace

namespace CaseManagement
{

OpenCaseRequest parseOpenCaseQuery( const std::string_view query )
{
    OpenCaseRequest request;
    sApplyOpenCaseQuery( request, query );
    return request;
}

bool isOpenCaseArg( const std::string_view flag )
{
    if ( flag.size() < 2 || flag.front() != '-' )
        return false;
    return std::ranges::find( cOpenCaseKeys, flag.substr( 1 ) ) != std::end( cOpenCaseKeys );
}

std::string deepLinkAction( const std::string_view url )
{
    const auto schemeEnd = url.find( "://" );
    if ( schemeEnd == std::string_view::npos )
        return {};
    const auto host = url.substr( schemeEnd + 3 );
    return std::string( host.substr( 0, host.find_first_of( "/?#" ) ) );
}

std::optional<OpenCaseRequest> parseOpenCaseLink( const std::string_view url )
{
    const auto query = sCaseLinkQuery( url );
    if ( !query )
        return {};
    return parseOpenCaseQuery( *query );
}

void setOpenCaseRequest( OpenCaseRequest request )
{
    auto& store = sOpenCaseRequestStore();
    {
        std::scoped_lock lock( store.mutex );
        store.request = std::move( request );
        // the request serves the case it brought: its whitelist must not hide setups of the next case
        if ( !store.caseClosed.connected() )
            store.caseClosed = DataModel::signal().connect(
                []( const Event& event )
                {
                    if ( event.type() == Event::Type::CaseClosed )
                        clearOpenCaseRequest();
                } );
    }
    // past the lock: a listener reads the request back
    store.changed();
}

OpenCaseRequest getOpenCaseRequest()
{
    auto& store = sOpenCaseRequestStore();
    std::scoped_lock lock( store.mutex );
    return store.request;
}

void updateOpenCaseRequest( const std::function<void( OpenCaseRequest& )>& update )
{
    auto& store = sOpenCaseRequestStore();
    {
        std::scoped_lock lock( store.mutex );
        update( store.request );
    }
    store.changed();
}

boost::signals2::connection onOpenCaseRequestChanged( std::function<void()> handler )
{
    return sOpenCaseRequestStore().changed.connect( std::move( handler ) );
}

void clearOpenCaseRequest()
{
    updateOpenCaseRequest( []( OpenCaseRequest& request ) { request = {}; } );
}

bool hasCaseToOpen()
{
    auto& store = sOpenCaseRequestStore();
    std::scoped_lock lock( store.mutex );
    return !store.request.caseCode.empty();
}

bool isRevisionAllowed( const std::string& uid )
{
    auto& store = sOpenCaseRequestStore();
    std::scoped_lock lock( store.mutex );
    const auto& allowed = store.request.allowedRevisionUids;
    return allowed.empty() || std::ranges::find( allowed, uid ) != allowed.end();
}

OpenCaseRequest parseOpenCaseArgs( const int argc, char** argv )
{
    OpenCaseRequest request;
    // the value follows its key, and a key of somebody else is left where it is
    for ( int i = 1; i + 1 < argc; ++i )
    {
        const std::string_view flag( argv[i] );
        if ( flag.size() < 2 || flag.front() != '-' )
            continue;
        if ( flag == "-url" )
        {
            // a deep link that started this process: "smileinspector://case?<the same query as the page's>"
            if ( const auto query = sCaseLinkQuery( argv[i + 1] ) )
                sApplyOpenCaseQuery( request, *query );
            ++i;
        }
        else if ( sApplyOpenCaseParam( request, flag.substr( 1 ), argv[i + 1] ) )
            ++i;
    }
    return request;
}

} // namespace CaseManagement

#ifdef __EMSCRIPTEN__
// The page hands what to open to whichever application runs: the plugin that opens cases takes it from the store.
// Calls other than the first stay for one release: post_load_*.js has no hash in its name, so browser may run
// cached one against new module
extern "C"
{
EMSCRIPTEN_KEEPALIVE int openCaseFromWebQuery( const char* query )
{
    auto request = CaseManagement::parseOpenCaseQuery( query ? query : "" );
    if ( request.caseCode.empty() )
    {
        Logs::error( "openCaseFromWebQuery: no caseCode in the query, nothing to open" );
        return 1;
    }
    CaseManagement::setOpenCaseRequest( std::move( request ) );
    return 0;
}

EMSCRIPTEN_KEEPALIVE int openCaseFromWeb( const char* urlID, const char* revisionUid )
{
    CaseManagement::setOpenCaseRequest(
        { .caseCode = urlID ? urlID : "", .revisionUid = revisionUid ? revisionUid : "" } );
    return 0;
}

EMSCRIPTEN_KEEPALIVE int openCaseFromWebWithAllowedRevisions(
    const char* urlID, const char* revisionUid, const char* allowedRevisionUidsCsv )
{
    CaseManagement::setOpenCaseRequest(
        { .caseCode = urlID ? urlID : "",
          .revisionUid = revisionUid ? revisionUid : "",
          .allowedRevisionUids =
              Utils::Strings::splitAndTrim( allowedRevisionUidsCsv ? allowedRevisionUidsCsv : "", ',' ) } );
    return 0;
}

EMSCRIPTEN_KEEPALIVE int openCaseFromWebWithToken( const char* urlID, const char* token, const char* revisionUid )
{
    CaseManagement::setOpenCaseRequest(
        { .caseCode = urlID ? urlID : "",
          .revisionUid = revisionUid ? revisionUid : "",
          .publicToken = token ? token : "" } );
    return 0;
}
}
#endif
