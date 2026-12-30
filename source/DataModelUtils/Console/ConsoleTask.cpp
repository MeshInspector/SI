// Desktop only: wasm has no command line to give a task
#ifndef __EMSCRIPTEN__

#include "ConsoleTask.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/ConfigServiceSync.h"
#include "DataModelUtils/TaskManager.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"
#include "DataModelUtils/WebServices/WebLogService.h"

#include "Utils/JsonUtils.h"
#include "Utils/PlatformDepended.h"

#include "MRMesh/MRSerializer.h"

#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <fstream>

namespace
{

constexpr std::string_view RUN_START_PROBE_PREFIX = ".run_start_";

// console run waits so long for configuration and rights of account
constexpr auto cAccountTimeout = std::chrono::minutes( 5 );

void sAddConfig(
    Json::Value& tree, const Json::Value& config, const std::vector<std::string>* allowedKeys, Json::Value& dropped,
    const std::string& prefix = {} )
{
    for ( const std::string& name : config.getMemberNames() )
    {
        const std::string key = prefix.empty() ? name : prefix + "." + name;
        const bool listed =
            allowedKeys && std::find( allowedKeys->begin(), allowedKeys->end(), key ) != allowedKeys->end();
        if ( config[name].isObject() && !listed )
            sAddConfig( tree, config[name], allowedKeys, dropped, key );
        else if ( allowedKeys && !listed )
            dropped.append( key );
        else
            JsonUtils::getOrAddJsonSubtree( tree, key ) = config[name];
    }
}

bool sAuthorizedOrNotRequired()
{
    return !WebServices::isWebAuthorizationEnabled() || WebServices::WebAuthorization::instance().isAuthorized();
}

} // namespace

namespace ConsoleTask
{

MR::Expected<Reader> Reader::load( const std::filesystem::path& taskPath )
{
    auto task = MR::deserializeJsonValue( taskPath );
    if ( !task )
        return MR::unexpected( "cannot read the task " + PathUtils::pathToString( taskPath ) + ": " + task.error() );
    if ( !task->isObject() )
        return MR::unexpected( std::string( "the task is not a json object" ) );
    Reader reader;
    reader.task_ = std::move( *task );
    reader.folder_ = taskPath.parent_path();
    return reader;
}

void Reader::text( const Json::Value& source, const char* name, std::string& dst )
{
    const Json::Value& v = source[name];
    if ( v.isNull() )
        return;
    if ( !v.isString() )
        fail( std::string( "\"" ) + name + "\": expected a string" );
    else
        dst = v.asString();
}

void Reader::path( const char* name, std::filesystem::path& dst )
{
    std::string value;
    text( name, value );
    if ( value.empty() )
        return;
    const auto p = pathOf( value );
    dst = isUrl( value ) || p.is_absolute() ? p : folder_ / p;
}

void Reader::flag( const char* name, bool& dst )
{
    const Json::Value& v = task_[name];
    if ( v.isBool() )
        dst = v.asBool();
    else if ( !v.isNull() )
        fail( std::string( "\"" ) + name + "\": expected true or false" );
}

void Reader::flag( const char* name, std::optional<bool>& dst )
{
    if ( task_[name].isNull() )
        return;
    bool value = false;
    flag( name, value );
    dst = value;
}

void Reader::number( const char* name, std::optional<float>& dst )
{
    const Json::Value& v = task_[name];
    if ( v.isNumeric() )
        dst = v.asFloat();
    else if ( !v.isNull() )
        fail( std::string( "\"" ) + name + "\": expected a number" );
}

void Reader::config(
    const Json::Value& source, Json::Value& tree, const std::vector<std::string>* allowedKeys, Json::Value& dropped )
{
    const Json::Value& config = source["config"];
    if ( !config.isNull() && !config.isObject() )
        fail( "\"config\": expected an object" );
    else if ( config.isObject() )
        sAddConfig( tree, config, allowedKeys, dropped );
}

void Reader::fail( std::string error )
{
    if ( error_.empty() )
        error_ = std::move( error );
}

MR::Expected<void> Reader::result() const
{
    if ( !error_.empty() )
        return MR::unexpected( error_ );
    return {};
}

std::filesystem::path pathOf( const std::string& value )
{
    return isUrl( value ) ? std::filesystem::path( value ) : PathUtils::stringToPath( value );
}

bool matchesFlag( const std::string_view arg, const std::string_view flag )
{
    return arg == flag || ( arg.size() > flag.size() && arg.starts_with( flag ) && arg[flag.size()] == '=' );
}

MR::Expected<std::string> takeFlagValue( const int argc, char** argv, int& i, const std::string_view flag )
{
    const std::string_view arg = argv[i];
    if ( arg != flag )
        return std::string( arg.substr( flag.size() + 1 ) );
    if ( i + 1 >= argc )
        return MR::unexpected( "Missing value after " + std::string( flag ) );
    return std::string( argv[++i] );
}

Json::Value unknownMembers( const Json::Value& object, const std::vector<std::string>& known )
{
    Json::Value unknown( Json::arrayValue );
    for ( const std::string& name : object.getMemberNames() )
        if ( std::find( known.begin(), known.end(), name ) == known.end() )
            unknown.append( name );
    return unknown;
}

bool isUrl( const std::string& value )
{
    return value.starts_with( "http://" ) || value.starts_with( "https://" );
}

MR::Expected<WorkflowType> parseStopAfter( const std::string& name )
{
    const auto step = magic_enum::enum_cast<WorkflowType>( name );
    if ( step && *step != WorkflowType::None )
        return *step;
    std::string steps;
    for ( const WorkflowType s : magic_enum::enum_values<WorkflowType>() )
        if ( s != WorkflowType::None )
            steps += ( steps.empty() ? "" : ", " ) + std::string( magic_enum::enum_name( s ) );
    return MR::unexpected( "unknown stop_after step '" + name + "'. Steps: " + steps + "." );
}

std::string appendCaseIds( const std::string& text, std::vector<std::string>& ids )
{
    std::string_view rest = text;
    while ( true )
    {
        const size_t comma = rest.find( ',' );
        std::string_view id = rest.substr( 0, comma );
        while ( !id.empty() && std::isspace( static_cast<unsigned char>( id.front() ) ) )
            id.remove_prefix( 1 );
        while ( !id.empty() && std::isspace( static_cast<unsigned char>( id.back() ) ) )
            id.remove_suffix( 1 );
        if ( id.empty() )
            return "empty case id in '" + text + "'";
        ids.emplace_back( id );
        if ( comma == std::string_view::npos )
            return {};
        rest.remove_prefix( comma + 1 );
    }
}

MR::Expected<std::vector<std::string>> cmsCaseIds(
    const std::string& caseId, const std::vector<std::string>& caseIds, const bool noSignIn )
{
    if ( !caseId.empty() && !caseIds.empty() )
        return MR::unexpected( std::string( "give case_id or case_ids, not both." ) );
    std::vector<std::string> ids = caseId.empty() ? caseIds : std::vector<std::string>{ caseId };
    if ( !ids.empty() && noSignIn )
        return MR::unexpected( std::string( "--no-sign-in signs in nowhere: a case of the CMS cannot be opened." ) );
    return ids;
}

MR::Expected<CaseManagement::CaseStatus> parseCaseStatus( const std::string& name )
{
    const auto usable = []( const CaseManagement::CaseStatus s )
    {
        return s != CaseManagement::CaseStatus::NEW && s != CaseManagement::CaseStatus::UNKNOWN;
    };
    if ( const auto status = CaseManagement::getCaseStatusByString( name ); usable( status ) )
        return status;
    std::string statuses;
    for ( const CaseManagement::CaseStatus s : magic_enum::enum_values<CaseManagement::CaseStatus>() )
        if ( usable( s ) )
            statuses += ( statuses.empty() ? "" : ", " ) + CaseManagement::getCaseStatusAsString( s );
    return MR::unexpected( "unknown case_status '" + name + "'. Statuses: " + statuses + "." );
}

MR::Expected<void> checkSession( const WebServices::StartupSession& session )
{
    if ( !session.refreshToken.empty() && session.email.empty() )
        return MR::unexpected( std::string( "--refresh-token also requires --email." ) );
    if ( !session.email.empty() && session.refreshToken.empty() )
        return MR::unexpected( std::string( "--email also requires --refresh-token." ) );
    return {};
}

void Report::addWarning( const std::string& text )
{
    warning += ( warning.empty() ? "" : "; " ) + text;
}

MR::Expected<void> Report::prepare()
{
    if ( statusPath.empty() )
        return {};
    const auto refuse = [this]( const std::string& reason )
    {
        return MR::unexpected( "cannot write the report " + PathUtils::pathToString( statusPath ) + ": " + reason );
    };
    std::error_code ec;
    if ( std::filesystem::is_directory( statusPath, ec ) )
        return refuse( "it is a folder" );
    if ( statusPath.has_parent_path() )
    {
        std::filesystem::create_directories( statusPath.parent_path(), ec );
        if ( ec )
            return refuse( MR::systemToUtf8( ec.message() ) );
    }
    // device or pipe has no old report, and opening it would be seen by its reader
    if ( std::filesystem::exists( statusPath, ec ) && !std::filesystem::is_regular_file( statusPath, ec ) )
        return {};
    // file mounted into container cannot be removed and link is not ours to remove: opening empties them
    const auto removeFile = [this, &ec]()
    {
        if ( !std::filesystem::is_symlink( statusPath, ec ) )
            std::filesystem::remove( statusPath, ec );
    };
    removeFile();
    if ( !std::ofstream( statusPath ) )
        return refuse( "the file cannot be written" );
    if ( const auto created = std::filesystem::last_write_time( statusPath, ec ); !ec )
        startedAt = created;
    removeFile();
    return {};
}

std::optional<std::filesystem::file_time_type> fileSystemNow( const std::filesystem::path& dir )
{
    std::optional<std::filesystem::file_time_type> now;
    std::error_code ec;
    if ( !std::filesystem::is_directory( dir, ec ) )
        return std::filesystem::file_time_type::min();
    const auto probe = dir /
        fmt::format( "{}{}", RUN_START_PROBE_PREFIX, std::chrono::system_clock::now().time_since_epoch().count() );
    if ( !std::ofstream( probe ) )
        return now;
    if ( const auto created = std::filesystem::last_write_time( probe, ec ); !ec )
        now = created;
    std::filesystem::remove( probe, ec );
    return now;
}

std::vector<std::filesystem::path> filesWrittenSince(
    const std::filesystem::path& dir, const std::filesystem::file_time_type since )
{
    std::vector<std::filesystem::path> files;
    std::error_code ec;
    // increment taking error code: range-for one throws on folder that cannot be read
    for ( auto entry = std::filesystem::recursive_directory_iterator( dir, ec );
          !ec && entry != std::filesystem::recursive_directory_iterator(); entry.increment( ec ) )
    {
        std::error_code entryError;
        // probe whose remove failed is no file of run
        if ( entry->is_regular_file( entryError ) && entry->last_write_time( entryError ) >= since &&
             !entry->path().filename().string().starts_with( RUN_START_PROBE_PREFIX ) )
            files.push_back( entry->path().lexically_relative( dir ) );
    }
    std::sort( files.begin(), files.end() );
    return files;
}

void Report::markStart( const std::filesystem::path& dir )
{
    if ( statusPath.empty() )
        return;
    if ( const auto now = fileSystemNow( dir ) )
        startedAt = *now;
}

void Report::write( const bool ok, const std::string& message ) const
{
    if ( statusPath.empty() )
        return;
    Json::Value report( Json::objectValue );
    report["status"] = ok ? "ok" : "error";
    if ( !ok )
        report["error"] = message;
    report["task"] = task;
    report["caseName"] = caseName.empty() ? "Unknown" : caseName;
    if ( !unknownFields.empty() )
        report["unknown_fields"] = unknownFields;
    for ( const std::string& name : fields.getMemberNames() )
        report[name] = fields[name];
    if ( !warning.empty() )
        report["warning"] = warning;
    if ( ok )
        for ( const std::string& name : fieldsOnSuccess.getMemberNames() )
            report[name] = fieldsOnSuccess[name];
    Json::Value files( Json::arrayValue );
    std::error_code ec;
    if ( ok && !outputDirectory.empty() )
        for ( const auto& entry : std::filesystem::directory_iterator( outputDirectory, ec ) )
            if ( entry.is_regular_file( ec ) && entry.last_write_time( ec ) >= startedAt )
                files.append( PathUtils::pathToString( entry.path().filename() ) );
    report["files"] = files;
    // run that failed before it saved anything has made no folder yet, and report of failure is one caller waits for
    std::filesystem::create_directories( statusPath.parent_path(), ec );
    if ( const auto r = MR::serializeJsonValue( report, statusPath ); !r )
        Logs::error( "Could not write the report {}: {}", PathUtils::pathToString( statusPath ), r.error() );
}

std::string signInRefusedReason()
{
    if ( !WebServices::isWebAuthorizationEnabled() )
        return {};
    const auto& auth = WebServices::WebAuthorization::instance();
    if ( auth.isAuthorized() )
        return {};
    if ( auto error = auth.startupSessionError(); !error.empty() )
        return error;
    if ( auth.checkRefreshTokenExpired() )
        return "the server refused the refresh token (session expired); sign in via the GUI once, or pass "
               "--refresh-token + --email";
    if ( !auth.checkRefreshTokenExists() )
        return "no saved session and no token in the arguments; sign in via the GUI once, or pass "
               "--refresh-token + --email";
    return {};
}

Loop::Loop() : queue_( std::make_shared<Threading::QueueMainLoop>() )
{
    Threading::installMainLoop( queue_ );
}

MR::Expected<void> Loop::runUntil(
    const std::function<bool()>& done, const std::optional<std::chrono::milliseconds> timeout )
{
    const auto started = std::chrono::steady_clock::now();
    while ( !done() )
    {
        if ( timeout && std::chrono::steady_clock::now() - started > *timeout )
            return MR::unexpected(
                fmt::format(
                    "did not end in {} s", std::chrono::duration_cast<std::chrono::seconds>( *timeout ).count() ) );
        queue_->drain( std::chrono::milliseconds( 100 ) );
    }
    return {};
}

void startSignInWithConfiguration(
    const WebServices::StartupSession& session, std::function<void( const std::string& error )> onRequiredFailed )
{
    if ( !session.refreshToken.empty() || !session.accessToken.empty() || !session.serviceToken.empty() )
        WebServices::setStartupSession( session );
    // told on a worker of TaskManager: handed to the loop, where the run reads what it writes
    ConfigServiceSync::instance().setOnRequiredFailed(
        [onRequiredFailed = std::move( onRequiredFailed )]( const std::string& error )
        { Threading::MainThread::post( [onRequiredFailed, error]() { onRequiredFailed( error ); } ); } );
    // the data folder: nothing to mount on the desktop, the event is the folders' part of the start
    Utils::Platform::mountFolder(
        Application::dataFolder(),
        []()
        {
            Threading::MainThread::post(
                []()
                {
                    EventDataAppFolderSynchronized eventData{ Application::dataFolder() };
                    DataModel::signal()( { Event::Type::AppFolderSynchronized, &eventData } );
                } );
        } );
    // what the start of the application does with its viewer, on this loop; no look is fetched
    // the task of the start signs in at once, on a worker: a sign-in of this thread beside it would send a second one
    Application::startServices();
}

void whenAccountReady(
    std::function<void()> onReady, std::function<void( ExitCode code, const std::string& message )> onFailed,
    std::function<bool()> keepWaiting )
{
    Application::whenInitialized(
        std::move( onReady ),
        [onFailed = std::move( onFailed ), keepWaiting = std::move( keepWaiting ),
         waitStart = std::chrono::steady_clock::now()]()
        {
            const bool waiting = !keepWaiting || keepWaiting();
            const std::string refused = waiting ? signInRefusedReason() : std::string{};
            const bool timedOut = waiting && std::chrono::steady_clock::now() - waitStart > cAccountTimeout;
            if ( !refused.empty() )
                onFailed( ExitCode::AuthorizationFailed, "authorization failed: " + refused );
            else if ( timedOut )
            {
                const bool authorized = sAuthorizedOrNotRequired();
                onFailed(
                    authorized ? ExitCode::Failure : ExitCode::AuthorizationFailed,
                    fmt::format(
                        "the configuration of the account did not come in {} min{}", cAccountTimeout.count(),
                        authorized ? "" : ", no session was obtained" ) );
            }
            return waiting && refused.empty() && !timedOut;
        },
        // configuration may come from cache before rights of account: work waits for both
        sAuthorizedOrNotRequired );
}

void stopBackground( Loop& loop )
{
    // the run that set it ends: a file failing later tells nobody
    ConfigServiceSync::instance().setOnRequiredFailed( {} );
    Threading::requestStop();
    WebServices::WebAuthorization::instance().stopAuthorizationTask();
    TaskManager::instance().stop();
    // what workers handed over before they saw the stop is run, so none of them is left waiting for the main thread
    (void)loop.runUntil( []() { return false; }, std::chrono::milliseconds( 500 ) );
    Threading::waitBackground();
    // the logs of the end go out too, as the application sends them after its background
    WebServices::WebLogService::instance().stop( true );
}

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
