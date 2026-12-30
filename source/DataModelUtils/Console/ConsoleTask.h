#pragma once
#include "../exports.h"

// Desktop only: wasm has no command line to give a task
#ifndef __EMSCRIPTEN__

#include "DataModelUtils/CaseManagementStatus.h"
#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/Workflow/WorkflowState.h"

#include "Utils/PathUtils.h"

#include "MRMesh/MRExpected.h"

#include <json/value.h>

#include <chrono>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace WebServices
{
struct StartupSession;
} // namespace WebServices

// Task of a run without a user - task.json in, report.json out - read the same by the console and by the --run of
// the application: what each of them takes from a task is its own, how it is read and reported is here
namespace ConsoleTask
{

// Fields of a task read one by one: types checked, relative paths taken from the folder of the task. A field that is
// absent leaves its destination as it was; a wrong one keeps the first error for result()
class Reader
{
public:
    DATAMODELUTILS_API static MR::Expected<Reader> load( const std::filesystem::path& taskPath );

    const Json::Value& json() const { return task_; }

    DATAMODELUTILS_API void text( const Json::Value& source, const char* name, std::string& dst );
    void text( const char* name, std::string& dst ) { text( task_, name, dst ); }
    // URL and absolute path are taken as they are
    DATAMODELUTILS_API void path( const char* name, std::filesystem::path& dst );
    DATAMODELUTILS_API void flag( const char* name, bool& dst );
    DATAMODELUTILS_API void flag( const char* name, std::optional<bool>& dst );
    DATAMODELUTILS_API void number( const char* name, std::optional<float>& dst );
    // "config" of @p source into @p tree by dotted keys; with @p allowedKeys any other key is not taken but listed in
    // @p dropped
    DATAMODELUTILS_API void config(
        const Json::Value& source, Json::Value& tree, const std::vector<std::string>* allowedKeys,
        Json::Value& dropped );

    // first error stays
    DATAMODELUTILS_API void fail( std::string error );
    DATAMODELUTILS_API MR::Expected<void> result() const;
private:
    Json::Value task_;
    std::filesystem::path folder_;
    std::string error_;
};

DATAMODELUTILS_API bool isUrl( const std::string& value );

// Path of a value of the command line or a task, UTF-8: a URL is kept as it is - its slashes are not made native
DATAMODELUTILS_API std::filesystem::path pathOf( const std::string& value );

// Whether @p arg is @p flag, alone or as "--flag=value"
DATAMODELUTILS_API bool matchesFlag( std::string_view arg, std::string_view flag );

// Value of @p flag at argv[i]: of "--flag=value", or the next argument, @p i stepping over it
DATAMODELUTILS_API MR::Expected<std::string> takeFlagValue( int argc, char** argv, int& i, std::string_view flag );

// Run of any scenario on local configuration, with no account: web authorization turned off for process
inline constexpr const char* NO_SIGN_IN_FLAG = "--no-sign-in";
inline constexpr const char* NO_SIGN_IN_KEY = "no_sign_in";

// Case of any run: file, folder of them, CMS case or list of them; lock_case - lock CMS case while run works, as
// window does
inline constexpr const char* CASE_FLAG = "--case";
inline constexpr const char* CASE_KEY = "case";
inline constexpr const char* CASES_ROOT_FLAG = "--cases-root";
inline constexpr const char* CASES_ROOT_KEY = "cases_root";
inline constexpr const char* CASE_ID_FLAG = "--case-id";
inline constexpr const char* CASE_ID_KEY = "case_id";
inline constexpr const char* CASE_IDS_FLAG = "--case-ids";
inline constexpr const char* CASE_IDS_KEY = "case_ids";
inline constexpr const char* LOCK_CASE_FLAG = "--lock-case";
inline constexpr const char* LOCK_CASE_KEY = "lock_case";

// Exit code of console run, same in every application that runs one
enum class ExitCode : int
{
    Success = 0,
    Failure = 1,
    // bad flags or task, scenario application does not have
    WrongArguments = 2,
    AuthorizationFailed = 3,
    // run asked for but never ended: crash or abnormal exit
    NotCompleted = 4,
};

// Option of a run: --flag on command line (--flag value or --flag=value), "key" in task.json. One of the setters
// takes it; a switch (on, onOptional) has no value
template <typename Args>
struct Option
{
    const char* flag;
    const char* key = nullptr; // none: command line only
    bool Args::* on = nullptr; // switch: given is on
    std::optional<bool> Args::* onOptional = nullptr; // switch left unset unless given
    // error, empty if taken
    std::string ( *text )( Args&, const std::string& ) = nullptr;
    void ( *path )( Args&, const std::filesystem::path& ) = nullptr;
    // a token: never read from a task, where it would lie in a file
    bool flagOnly = false;
};

// Takes argv[i] if it is one of @p options, @p i stepping over its value: the option taken, nullptr for an argument
// none of them is - whoever parses decides on it
template <typename Args>
MR::Expected<const Option<Args>*> takeOption(
    int argc, char** argv, int& i, const std::vector<Option<Args>>& options, Args& args )
{
    for ( const auto& option : options )
    {
        if ( !matchesFlag( argv[i], option.flag ) )
            continue;
        if ( option.on || option.onOptional )
        {
            // given a value, the switch is refused rather than the value dropped unseen
            if ( std::string_view( argv[i] ).find( '=' ) != std::string_view::npos )
                return MR::unexpected( std::string( option.flag ) + " takes no value." );
            if ( option.on )
                args.*( option.on ) = true;
            else
                args.*( option.onOptional ) = true;
            return &option;
        }
        auto value = takeFlagValue( argc, argv, i, option.flag );
        if ( !value )
            return MR::unexpected( value.error() );
        if ( option.path )
            option.path( args, pathOf( *value ) );
        else if ( auto error = option.text( args, *value ); !error.empty() )
            return MR::unexpected( std::move( error ) );
        return &option;
    }
    return nullptr;
}

// Keys of @p options from @p task, as their flags would set them; the names read go to @p known
template <typename Args>
void readOptions( Reader& task, const std::vector<Option<Args>>& options, Args& args, std::vector<std::string>& known )
{
    for ( const auto& option : options )
    {
        if ( option.flagOnly || !option.key )
            continue;
        known.push_back( option.key );
        const Json::Value& value = task.json()[option.key];
        if ( value.isNull() )
            continue;
        if ( option.on )
            task.flag( option.key, args.*( option.on ) );
        else if ( option.onOptional )
            task.flag( option.key, args.*( option.onOptional ) );
        else if ( option.path )
        {
            std::filesystem::path path;
            task.path( option.key, path );
            option.path( args, path );
        }
        else if ( value.isArray() )
        {
            for ( const Json::Value& item : value )
                if ( !item.isString() )
                    task.fail( std::string( "\"" ) + option.key + "\": expected an array of strings" );
                else if ( auto error = option.text( args, item.asString() ); !error.empty() )
                    task.fail( std::move( error ) );
        }
        else if ( !value.isString() && !value.isNumeric() )
            task.fail( std::string( "\"" ) + option.key + "\": expected a string" );
        else if ( auto error = option.text( args, value.asString() ); !error.empty() )
            task.fail( std::move( error ) );
    }
}

// Ids of --case-ids "a,b" or of one item of "case_ids" array, appended to @p ids; empty id is error
DATAMODELUTILS_API std::string appendCaseIds( const std::string& text, std::vector<std::string>& ids );

// @p options and flags of case into Args::casePath, Args::casesRoot, Args::caseId, Args::caseIds, Args::lockCase:
// --case, --cases-root, --case-id, --case-ids, --lock-case, and their keys in task
template <typename Args>
std::vector<Option<Args>> withCaseOptions( std::vector<Option<Args>> options )
{
    options.push_back(
        { .flag = CASE_FLAG,
          .key = CASE_KEY,
          .path = []( Args& args, const std::filesystem::path& value ) { args.casePath = value; } } );
    options.push_back(
        { .flag = CASES_ROOT_FLAG,
          .key = CASES_ROOT_KEY,
          .path = []( Args& args, const std::filesystem::path& value ) { args.casesRoot = value; } } );
    options.push_back(
        { .flag = CASE_ID_FLAG,
          .key = CASE_ID_KEY,
          .text = []( Args& args, const std::string& value )
          {
              args.caseId = value;
              return value.empty() ? std::string( "empty case id" ) : std::string{};
          } } );
    options.push_back(
        { .flag = CASE_IDS_FLAG,
          .key = CASE_IDS_KEY,
          .text = []( Args& args, const std::string& value ) { return appendCaseIds( value, args.caseIds ); } } );
    options.push_back( { .flag = LOCK_CASE_FLAG, .key = LOCK_CASE_KEY, .onOptional = &Args::lockCase } );
    return options;
}

// CMS cases run asked for: case_id or case_ids, not both; none without sign-in
DATAMODELUTILS_API MR::Expected<std::vector<std::string>> cmsCaseIds(
    const std::string& caseId, const std::vector<std::string>& caseIds, const bool noSignIn );

// @p options and flags of session into Args::session, never read from task: --email, --refresh-token, --accessToken,
// --service-token
template <typename Args>
std::vector<Option<Args>> withSessionOptions( std::vector<Option<Args>> options )
{
    options.push_back(
        { .flag = "--email",
          .text =
              []( Args& args, const std::string& value )
          {
              args.session.email = value;
              return std::string{};
          },
          .flagOnly = true } );
    options.push_back(
        { .flag = "--refresh-token",
          .text =
              []( Args& args, const std::string& value )
          {
              args.session.refreshToken = value;
              return std::string{};
          },
          .flagOnly = true } );
    options.push_back(
        { .flag = "--accessToken",
          .text =
              []( Args& args, const std::string& value )
          {
              args.session.accessToken = value;
              return std::string{};
          },
          .flagOnly = true } );
    options.push_back(
        { .flag = "--service-token",
          .text =
              []( Args& args, const std::string& value )
          {
              args.session.serviceToken = value;
              return std::string{};
          },
          .flagOnly = true } );
    return options;
}

// Refresh token and email go together: alone, either signs in with saved session of GUI, maybe of other account
DATAMODELUTILS_API MR::Expected<void> checkSession( const WebServices::StartupSession& session );

// Names of @p object not in @p known, as json array
DATAMODELUTILS_API Json::Value unknownMembers( const Json::Value& object, const std::vector<std::string>& known );

// Step of workflow a run may stop after: None is no step
DATAMODELUTILS_API MR::Expected<WorkflowType> parseStopAfter( const std::string& name );

// Status result saved to CMS is set to: any but NEW, whose case is made of scans again, and UNKNOWN, no status at all
DATAMODELUTILS_API MR::Expected<CaseManagement::CaseStatus> parseCaseStatus( const std::string& name );

// Now by clock of file system of @p dir, read off probe file; min if @p dir is absent, nullopt if not writable
DATAMODELUTILS_API std::optional<std::filesystem::file_time_type> fileSystemNow( const std::filesystem::path& dir );

// Files under @p dir and its folders written since @p since, relative to @p dir and sorted; probes left out
DATAMODELUTILS_API std::vector<std::filesystem::path> filesWrittenSince(
    const std::filesystem::path& dir, const std::filesystem::file_time_type since );

// report.json of a run: written once it ends, well or not
struct Report
{
    std::filesystem::path statusPath; // empty: no report
    std::string task;
    std::string caseName;
    // its files written since startedAt are listed in report of good run
    std::filesystem::path outputDirectory;
    // by clock of file system, set by prepare and markStart: files of earlier runs stay in folder and are not of this
    // one
    std::filesystem::file_time_type startedAt = std::filesystem::file_time_type::min();
    Json::Value unknownFields{ Json::objectValue };
    // written as they are
    Json::Value fields{ Json::objectValue };
    Json::Value fieldsOnSuccess{ Json::objectValue };
    // what went wrong in a run that succeeded all the same
    std::string warning;

    DATAMODELUTILS_API void addWarning( const std::string& text );
    // Before run: report of earlier one is removed, so that killed run leaves none, and new one is proved writable
    DATAMODELUTILS_API MR::Expected<void> prepare();
    // Before first file is written into @p dir: its file system may have clock other than that of report
    DATAMODELUTILS_API void markStart( const std::filesystem::path& dir );
    // Before exit: application may crash on shutdown even after good run
    DATAMODELUTILS_API void write( bool ok, const std::string& message ) const;
};

// Why no session can come any more, with nobody to sign in; empty while one still may
DATAMODELUTILS_API std::string signInRefusedReason();

// Loop of console: queue of its own on this thread, installed as loop of main thread - one per process, made before
// anything is posted. Runs what workers hand to main thread while it waits for console's work, posted to it step by
// step
class Loop
{
public:
    DATAMODELUTILS_API Loop();

    // Drains the queue until @p done holds; without @p timeout there is no limit
    DATAMODELUTILS_API MR::Expected<void> runUntil(
        const std::function<bool()>& done, std::optional<std::chrono::milliseconds> timeout = {} );
private:
    std::shared_ptr<Threading::QueueMainLoop> queue_;
};

// What the start of the application does with its viewer, for a console: starts sign-in with @p session - the saved
// one of the GUI when it holds no token - and the configuration of account and user from Configuration Service, all of
// it coming back to main thread; the token starts sending logs to the server, as in the application. Waits for nothing:
// Application::whenInitialized on the loop starts the work, its onWaiting tells a refused sign-in
// (signInRefusedReason); @p onRequiredFailed, on the loop, a file of the account that never came. A failure that may
// pass, a network one, is left to the authorization task to retry. Background it starts is ended by stopBackground
DATAMODELUTILS_API void startSignInWithConfiguration(
    const WebServices::StartupSession& session, std::function<void( const std::string& error )> onRequiredFailed );

// Application::whenInitialized for console run: @p onReady once configuration and rights of account came; @p onFailed
// once sign-in is refused or they did not come in 5 min. Waiting ends early once @p keepWaiting turns false
DATAMODELUTILS_API void whenAccountReady(
    std::function<void()> onReady, std::function<void( ExitCode code, const std::string& message )> onFailed,
    std::function<bool()> keepWaiting = {} );

// Ends background work of startSignInWithConfiguration - authorization task, downloads - and waits for it, then sends
// the logs collected, before exit; @p loop runs meanwhile, so that a worker handing something to the main thread is not
// left waiting
DATAMODELUTILS_API void stopBackground( Loop& loop );

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
