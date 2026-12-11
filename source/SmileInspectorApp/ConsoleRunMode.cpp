// Desktop only: wasm has no command line to ask for a run
#ifndef __EMSCRIPTEN__

#include "ConsoleRunMode.h"

#include "ConsoleScenario.h"

#include "SmileInspectorPlugins/FastForwardPlugin.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/WebServices/CMSCommunication.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"
#include "DataModelUtils/Workflow/WorkflowAvailability.h"
#include "DataModelUtils/Workflow/WorkflowState.h"

#include "DataModel/Case.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/Event.h"
#include "DataModel/JawPair.h"
#include "DataModel/ToothChart.h"
#include "DataModel/TreatmentPlanStrategy.h"

#include "Settings/global_config.h"
#include "Utils/CaseType.h"
#include "Utils/FatalErrors.h"
#include "Utils/JsonUtils.h"
#include "Utils/Logs.h"
#include "Utils/PathUtils.h"
#include "Utils/TaskLoopTimer.h"

#include "MRMesh/MRExpected.h"
#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRStringConvert.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <fmt/ranges.h>
#include <json/value.h>
#include <magic_enum/magic_enum.hpp>
#ifdef _WIN32
#include <windows.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>

namespace
{

using SmileInspectorApp::ConsoleRunExitCode;

// Period of timers that ask again whether run may go on
constexpr int cStartPollPeriodMs = 1000;
// Settle the window/DPI/ribbon before FastForward, else the font-atlas rebuild races with rendering and crashes ImGui.
constexpr int kSettleMs = 2000;

// named as in the task.json of DgmlService
const std::vector<std::string> cTaskFields = { "scan_upper",      "scan_lower", "scan_format",   "output_directory",
                                               "output_status",   "case_id",    "charge_export", "create_cms_case",
                                               "upload_result",   "stop_after", "scenario",      "patientFirstName",
                                               "patientLastName", "caseName",   "config",        "metadata" };
const std::vector<std::string> cMetadataFields = { "patientFirstName", "patientLastName", "caseName", "config" };
// set by the caller and applied before sign-in: other keys could leak the service token
const std::vector<std::string> cMetadataConfigKeys = { "technical.GlobalOcclusalDirection" };

enum class WinMode
{
    // Hide (default): hidden window with a real GL context (the workflow needs the frame loop + ImGui). NoWindow is
    // intentionally not supported, so it is not offered.
    Hide,
    Show
};

struct ConsoleRunRequest
{
    std::string scenario;
    // name of WorkflowType, parsed into params once task is read
    std::string stopAfter;
    std::string accessToken; // optional: a plain Cognito access token (3-segment JWT)
    std::string serviceToken;
    std::string refreshToken; // optional: Cognito refresh token (content of the saved .token file)
    std::string email; // required together with refreshToken
    WinMode windowMode = WinMode::Hide;
    SmileInspectorApp::ConsoleScenarioParams params;
};

struct ConsoleRunReport
{
    std::filesystem::path statusPath;
    std::string task;
    std::string caseName;
    std::filesystem::path outputDirectory;
    Json::Value unknownFields{ Json::objectValue };
    std::string cloudCaseId;
    std::string outputUrl;
    // what went wrong in a run that succeeded all the same
    std::string warning;
    // step workflow reached, set once it did
    std::string stoppedAfter;
};

class ConsoleScenarioContextImpl;

// Whole state of --run, one per process. Application hands its main thread over before run starts
struct ConsoleRun
{
    static ConsoleRun& instance();

    std::optional<ConsoleRunRequest> request; // cleared when scenario starts
    bool requested = false;
    ConsoleRunReport report;
    Json::Value taskConfig;
    std::optional<int> exitCode;
    // where run comes back to: viewer's command loop in window application, own queue in console
    std::optional<Threading::MainThread> mainThread;
    std::optional<std::chrono::steady_clock::time_point> initWaitStart; // first time run found app not ready
    // check posted by startPoll and not run yet: stalled loop gets no second one
    std::atomic<bool> startPollPosted = false;
    // owns running scenario's context for whole run (callbacks capture raw `this` into it)
    std::unique_ptr<ConsoleScenarioContextImpl> context;
    // asks sStartConsoleScenario again while app is not ready. Last: stopped before members its callback reaches go
    Utils::Platform::TaskLoopTimer startPoll;
};

// Exit now, skipping viewer/global teardown which can std::terminate under software GL after a successful run
[[noreturn]] void sExitProcess( const ConsoleRunExitCode code )
{
    Logs::flush();
#ifdef _WIN32
    // _Exit still runs static destructors of every DLL, and a plugin's task_group waits there for a task whose
    // thread ExitProcess has already killed - the run hangs after it finished. TerminateProcess detaches no DLL
    TerminateProcess( GetCurrentProcess(), static_cast<UINT>( code ) );
#endif
    std::_Exit( static_cast<int>( code ) );
}

// Date-only string (YYYY-MM-DD) for default CMS case names.
std::string sCurrentDateString()
{
    const auto t = std::chrono::system_clock::to_time_t( std::chrono::system_clock::now() );
    std::tm tm{};
#ifdef _WIN32
    localtime_s( &tm, &t );
#else
    localtime_r( &t, &tm );
#endif
    char buf[16] = {};
    std::strftime( buf, sizeof( buf ), "%Y-%m-%d", &tm );
    return buf;
}

bool sIsUrlInput( const std::string& s )
{
    return s.rfind( "http://", 0 ) == 0 || s.rfind( "https://", 0 ) == 0;
}

// Extension (with leading dot) from a URL's file name, query string ignored; empty if there is none.
std::string sUrlFileExtension( const std::string& url )
{
    std::string s = url.substr( 0, url.find( '?' ) );
    const auto slash = s.find_last_of( '/' );
    const std::string name = slash == std::string::npos ? s : s.substr( slash + 1 );
    const auto dot = name.find_last_of( '.' );
    if ( dot == std::string::npos || dot + 1 >= name.size() )
        return {};
    return name.substr( dot );
}

// one run may leave several things undone
void sAddReportWarning( const std::string& warning )
{
    auto& runReport = ConsoleRun::instance().report;
    runReport.warning += ( runReport.warning.empty() ? "" : "; " ) + warning;
}

// before exit: the app may crash on shutdown even after a good run
void sWriteReport( const ConsoleRunExitCode code, const std::string& message )
{
    const auto& runReport = ConsoleRun::instance().report;
    if ( runReport.statusPath.empty() )
        return;
    const bool ok = code == ConsoleRunExitCode::Success;
    Json::Value report( Json::objectValue );
    report["status"] = ok ? "ok" : "error";
    if ( !ok )
        report["error"] = message;
    report["task"] = runReport.task;
    report["caseName"] = runReport.caseName.empty() ? "Unknown" : runReport.caseName;
    if ( !runReport.unknownFields.empty() )
        report["unknown_fields"] = runReport.unknownFields;
    if ( !runReport.cloudCaseId.empty() )
        report["case_id"] = runReport.cloudCaseId;
    if ( !runReport.outputUrl.empty() )
        report["output_url"] = runReport.outputUrl;
    if ( !runReport.warning.empty() )
        report["warning"] = runReport.warning;
    if ( ok && !runReport.stoppedAfter.empty() )
        report["stopped_after"] = runReport.stoppedAfter;
    Json::Value files( Json::arrayValue );
    std::error_code ec;
    if ( ok && !runReport.outputDirectory.empty() )
        for ( const auto& entry : std::filesystem::directory_iterator( runReport.outputDirectory, ec ) )
            if ( entry.is_regular_file( ec ) )
                files.append( PathUtils::pathToString( entry.path().filename() ) );
    report["files"] = files;
    // run that failed before it saved anything has made no folder yet, and report of failure is one caller waits for
    std::filesystem::create_directories( runReport.statusPath.parent_path(), ec );
    if ( const auto r = MR::serializeJsonValue( report, runReport.statusPath ); !r )
        Logs::error(
            "Console run: could not write the report {}: {}", PathUtils::pathToString( runReport.statusPath ),
            r.error() );
}

// Why no session can come any more, with nobody to sign in; empty while one still may
std::string sSignInRefusedReason()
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

// Engine-level authorization, common to all scenarios. Cloud workflow stages (Articulation/Segmentation) require it.
// The start of the application signed in with the tokens of the arguments (setStartupSession): what is left is a
// session not yet exchanged
MR::Expected<void> sAuthorizeHeadless()
{
    auto& auth = WebServices::WebAuthorization::instance();
    if ( !auth.isAuthorized() )
    {
        if ( const auto r = auth.authorize( /*spawnBrowser=*/false, /*force=*/false ); !r )
            return MR::unexpected(
                "authorization failed (refresh token missing/expired? sign in via the GUI once, or pass "
                "--refresh-token + --email): " +
                r.error() );
    }
    if ( !auth.isAuthorized() )
        return MR::unexpected( std::string( "not authorized after token exchange" ) );
    Logs::info( "Console run: authorized." );
    return {};
}

[[noreturn]] void sStopWithExitCode( const ConsoleRunExitCode code, const std::string& message )
{
    Logs::error( "Console run: {}", message );
    sWriteReport( code, message );
    ConsoleRun::instance().exitCode = static_cast<int>( code );
    sExitProcess( code );
}

// Reads the value for `flag` ("--flag value" or "--flag=value"); false + err if a separate value is missing.
bool sTakeFlagValue( int argc, char** argv, int& i, const std::string& flag, std::string& dst, std::string& err )
{
    const std::string a = argv[i];
    if ( a == flag )
    {
        if ( i + 1 >= argc )
        {
            err = "Missing value after " + flag;
            return false;
        }
        dst = argv[++i];
        return true;
    }
    // a == "--flag=value"
    dst = a.substr( flag.size() + 1 );
    return true;
}

// Step of workflow a run may stop after: None is no step
MR::Expected<WorkflowType> sParseStopAfter( const std::string& name )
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

Json::Value sUnknownMembers( const Json::Value& object, const std::vector<std::string>& known )
{
    Json::Value unknown( Json::arrayValue );
    for ( const std::string& name : object.getMemberNames() )
        if ( std::find( known.begin(), known.end(), name ) == known.end() )
            unknown.append( name );
    return unknown;
}

void sAddConfig(
    Json::Value& tree, const Json::Value& config, const std::vector<std::string>* allowedKeys, Json::Value& droppedKeys,
    const std::string& prefix = {} )
{
    for ( const std::string& name : config.getMemberNames() )
    {
        const std::string key = prefix.empty() ? name : prefix + "." + name;
        const bool listed =
            allowedKeys && std::find( allowedKeys->begin(), allowedKeys->end(), key ) != allowedKeys->end();
        if ( config[name].isObject() && !listed )
            sAddConfig( tree, config[name], allowedKeys, droppedKeys, key );
        else if ( allowedKeys && !listed )
            droppedKeys.append( key );
        else
            JsonUtils::getOrAddJsonSubtree( tree, key ) = config[name];
    }
}

MR::Expected<void> sLoadTask( const std::filesystem::path& taskPath, ConsoleRunRequest& req )
{
    const auto task = MR::deserializeJsonValue( taskPath );
    if ( !task )
        return MR::unexpected( "cannot read the task " + PathUtils::pathToString( taskPath ) + ": " + task.error() );
    if ( !task->isObject() )
        return MR::unexpected( std::string( "the task is not a json object" ) );
    const Json::Value& metadata = ( *task )["metadata"];
    if ( !metadata.isNull() && !metadata.isObject() )
        return MR::unexpected( std::string( "\"metadata\": expected an object" ) );

    std::string err;
    auto text = [&err]( const Json::Value& source, const char* name, std::string& dst )
    {
        const Json::Value& v = source[name];
        if ( v.isNull() )
            return;
        if ( !v.isString() )
            err = std::string( "\"" ) + name + "\": expected a string";
        else
            dst = v.asString();
    };
    const auto folder = taskPath.parent_path();
    auto path = [&]( const char* name )
    {
        std::string value;
        text( *task, name, value );
        const auto p = PathUtils::stringToPath( value );
        return value.empty() || sIsUrlInput( value ) || p.is_absolute() ? p : folder / p;
    };
    // with a case, the scans are paths of files in it
    std::string caseId;
    text( *task, "case_id", caseId );
    auto scan = [&]( const char* name )
    {
        std::string value;
        text( *task, name, value );
        return caseId.empty() ? path( name ) : PathUtils::stringToPath( value );
    };

    auto& run = ConsoleRun::instance();
    auto& params = req.params;
    params.upperScan = scan( "scan_upper" );
    params.lowerScan = scan( "scan_lower" );
    params.outputDirectory = path( "output_directory" );
    run.report.statusPath = path( "output_status" );
    text( *task, "scan_format", params.scanFormat );
    text( *task, "stop_after", req.stopAfter );
    // as --run names it; both given must agree
    std::string scenario;
    text( *task, "scenario", scenario );
    if ( !scenario.empty() && !req.scenario.empty() && scenario != req.scenario )
        err = "\"scenario\" '" + scenario + "' of the task differs from --run '" + req.scenario + "'";
    else if ( !scenario.empty() )
        req.scenario = scenario;
    params.cmsCaseId = caseId;
    auto flag = [&err, &task]( const char* name, bool& dst )
    {
        const Json::Value& v = ( *task )[name];
        if ( v.isBool() )
            dst = v.asBool();
        else if ( !v.isNull() )
            err = std::string( "\"" ) + name + "\": expected true or false";
    };
    flag( "charge_export", params.chargeExport );
    // left unset where task does not name them: scenario does as it does by itself
    for ( const auto& [name, dst] :
          { std::pair{ "create_cms_case", &params.createCmsCase },
            std::pair{ "upload_result", &params.uploadResult } } )
    {
        if ( ( *task )[name].isNull() )
            continue;
        bool value = false;
        flag( name, value );
        *dst = value;
    }
    Json::Value droppedConfig( Json::arrayValue );
    for ( const Json::Value* source : { &*task, &metadata } )
    {
        if ( source->isNull() )
            continue;
        text( *source, "patientFirstName", params.patientFirstName );
        text( *source, "patientLastName", params.patientLastName );
        text( *source, "caseName", params.caseName );
        const Json::Value& config = ( *source )["config"];
        if ( !config.isNull() && !config.isObject() )
            err = "\"config\": expected an object";
        else if ( config.isObject() )
            sAddConfig( run.taskConfig, config, source == &metadata ? &cMetadataConfigKeys : nullptr, droppedConfig );
    }
    if ( !err.empty() )
        return MR::unexpected( err );

    run.report.task = req.scenario;
    run.report.caseName = params.caseName;
    run.report.outputDirectory = params.outputDirectory;
    if ( const auto unknown = sUnknownMembers( *task, cTaskFields ); !unknown.empty() )
        run.report.unknownFields["task"] = unknown;
    if ( metadata.isObject() )
        if ( const auto unknown = sUnknownMembers( metadata, cMetadataFields ); !unknown.empty() )
            run.report.unknownFields["metadata"] = unknown;
    if ( !droppedConfig.empty() )
        run.report.unknownFields["metadata.config"] = droppedConfig;
    if ( !run.report.unknownFields.empty() )
        Logs::warn( "Console run: ignored task fields {}", run.report.unknownFields.toStyledString() );
    return {};
}

// Concrete ConsoleScenarioContext, owned for the whole run; runs inside the normal viewer event loop.
class ConsoleScenarioContextImpl : public SmileInspectorApp::ConsoleScenarioContext
{
public:
    ConsoleScenarioContextImpl(
        SmileInspectorApp::ConsoleScenarioParams params, const Threading::MainThread& mainThread )
      : params_( std::move( params ) ), mainThread_( mainThread )
    {}

    const SmileInspectorApp::ConsoleScenarioParams& params() const override { return params_; }

    void createCaseFromScans( std::function<void( MR::Expected<void> )> onDone ) override
    {
        const bool hasUpper = !params_.upperScan.empty();
        const bool hasLower = !params_.lowerScan.empty();
        if ( !hasUpper && !hasLower )
            return onDone( MR::unexpected( std::string( "need at least one of --upper-scan / --lower-scan" ) ) );

        // URL inputs are downloaded asynchronously first, then the case is built from the resulting local paths.
        resolveScanInputsAsync_(
            [this, onDone = std::move( onDone )]( MR::Expected<void> resolved )
            {
                if ( !resolved )
                    onDone( MR::unexpected( resolved.error() ) );
                else
                    onDone( createCaseFromLocalScans_() );
            } );
    }

    void runFastForwardUntil( WorkflowType stopAfter, std::function<void( MR::Expected<void> )> onDone ) override
    {
        ffStopAfter_ = stopAfter;
        lastPluginStep_ = WorkflowType::None;
        onFfDone_ = std::move( onDone );
        librariesWaitStart_ = std::chrono::steady_clock::now();
        waitForLibraries_();
    }

    // Matching and attachments take libraries on disk when they come: run waits till those it needs are fetched
    void waitForLibraries_()
    {
        constexpr auto cLibrariesTimeout = std::chrono::minutes( 5 );
        const auto jawPair = DataModel::getActiveJawPair();
        const auto pending = jawPair ? Workflow::librariesDownloadingForRun( jawPair->getCaseType(), ffStopAfter_ )
                                     : std::vector<std::string>{};
        if ( pending.empty() )
        {
            librariesPoll_.stop();
            settleBeforeWorkflow_();
            return;
        }
        if ( std::chrono::steady_clock::now() - librariesWaitStart_ > cLibrariesTimeout )
        {
            librariesPoll_.stop();
            deliverFf_(
                MR::unexpected(
                    fmt::format(
                        "libraries did not download in {} min: {}", cLibrariesTimeout.count(),
                        fmt::join( pending, ", " ) ) ) );
            return;
        }
        if ( librariesPoll_.isStarted() )
            return;
        Logs::info( "Console run: waiting for libraries {}.", fmt::join( pending, ", " ) );
        librariesPoll_.start(
            [this]()
            {
                if ( !librariesCheckPosted_.exchange( true ) )
                    mainThread_.post(
                        [this]()
                        {
                            librariesCheckPosted_ = false;
                            waitForLibraries_();
                        } );
                return true;
            },
            cStartPollPeriodMs );
    }

    // Steps start kSettleMs later, posted to main thread: window draws on its own meanwhile, no frame is forced
    void settleBeforeWorkflow_()
    {
        // once: stale check of libraries queued before poll stopped must not start steps again
        if ( settleStarted_ )
            return;
        settleStarted_ = true;
        Logs::info( "Console run: letting the UI settle before FastForward." );
        settleTimer_.start(
            [this]()
            {
                mainThread_.post( [this]() { startWorkflow_(); } );
                return false;
            },
            kSettleMs );
    }

    MR::Expected<void> saveCase( const std::filesystem::path& dir ) override
    {
        std::error_code ec;
        std::filesystem::create_directories( dir, ec );
        if ( ec )
            return MR::unexpected( "cannot create output directory: " + ec.message() );

        auto& theCase = DataModel::Case::instance();
        theCase.setCaseFolder( std::filesystem::absolute( dir ) );

        const auto zipPath = dir /
            DataModel::composeCaseFileNameWithExtension( theCase.getCaseFileName(), DataModel::CaseFileType::Default );
        if ( const auto r = theCase.save( zipPath ); !r )
            return MR::unexpected( "saving case failed: " + r.error() );
        Logs::info( "Console run: saved case to {}", MR::utf8string( zipPath ) );

        const auto otpsPath = dir /
            DataModel::composeCaseFileNameWithExtension(
                                  theCase.getCaseFileName(), DataModel::CaseFileType::PreviewDoctor );
        const auto revisions = DataModel::revisionsForViewerPreview();
        // as saving in the application does: run stopped before teeth are matched has no setup for viewer
        if ( !revisions )
        {
            Logs::warn( "Console run: no viewer preview saved: {}", revisions.error() );
            sAddReportWarning( "no viewer preview: the case has no setup ready for the viewer" );
            return {};
        }
        if ( const auto r = theCase.savePreview( otpsPath, *revisions ); !r )
            return MR::unexpected( "saving preview failed: " + r.error() );
        Logs::info( "Console run: saved preview to {}", MR::utf8string( otpsPath ) );
        return {};
    }

    MR::Expected<void> createCaseInCms() override
    {
        if ( !DataModel::isCaseOpened() )
            return MR::unexpected( std::string( "no opened case to create in CMS" ) );

        auto& theCase = DataModel::Case::instance();
        // CMS/billing case type is MatchingService (jaw-pair workflow type unchanged); empty params default to
        // MATCHING/SERVICE/date.
        theCase.getCaseMetadataRef().caseType = Utils::CaseType::ModelPreparation;
        theCase.setCaseName( params_.caseName.empty() ? sCurrentDateString() : params_.caseName );
        theCase.setPatientFirstName( params_.patientFirstName.empty() ? "MATCHING" : params_.patientFirstName );
        theCase.setPatientLastName( params_.patientLastName.empty() ? "SERVICE" : params_.patientLastName );

        const auto createResult = WebServices::createCase( theCase.getCaseMetadata() );
        if ( !createResult )
            return MR::unexpected( "createCase failed: " + createResult.error() );

        const std::string cloudId = createResult->code;
        theCase.invalidateCaseFolder();
        theCase.setCaseFileName(
            DataModel::composeCaseFileNameForCMSWithExtension( cloudId, DataModel::CaseFileType::Default ) );
        theCase.setCloudCMSId( cloudId );
        theCase.setCaseStatus( CaseManagement::getCaseStatusAsString( CaseManagement::CaseStatus::IN_PROGRESS ) );

        // lock the case before uploading files / the result to it
        if ( const auto resLock = WebServices::lockCase( cloudId ); !resLock )
            return MR::unexpected( "lockCase failed: " + resLock.error() );
        cmsCaseLocked_ = true;
        cmsCloudId_ = cloudId;
        Logs::info( "Console run: created CMS case {} (type MODEL_PREPARATION, IN_PROGRESS, locked).", cloudId );
        return {};
    }

    void openCmsCase( std::function<void( MR::Expected<void> )> onDone ) override
    {
        const std::string cloudId = params_.cmsCaseId;
        if ( cloudId.empty() )
            return onDone( MR::unexpected( std::string( "no --case-id given" ) ) );

        // every request to the CMS - the case card, the lock, the scans - is waited for off the main thread
        Threading::runInBackground(
            mainThread_,
            [cloudId, upperScan = PathUtils::pathToString( params_.upperScan ),
             lowerScan = PathUtils::pathToString( params_.lowerScan ), mainThread = mainThread_]()
            {
                OpenedCmsCase res;
                const auto caseInfo = WebServices::getCaseInfo( cloudId );
                if ( !caseInfo )
                {
                    res.error = "cannot read CMS case " + cloudId + ": " + caseInfo.error();
                    return res;
                }
                if ( const auto resLock = WebServices::lockCase( cloudId ); !resLock )
                {
                    res.error = "lockCase failed: " + resLock.error();
                    return res;
                }
                res.locked = true;
                // Build with the Orthodontical workflow (enables fake gingiva) regardless of the CMS case type.
                auto caseData = caseInfo.value();
                caseData.caseType.reset();
                // the search by name may take the input of an AI job in the case for a scan
                const auto opened = upperScan.empty() && lowerScan.empty()
                    ? CaseManagement::openNewCaseFromScansOnServerSync(
                          caseData, Utils::CaseType::Orthodontical, mainThread )
                    : CaseManagement::createCaseFromScansOnServerSync(
                          { .caseInfo = caseData,
                            .caseType = Utils::CaseType::Orthodontical,
                            .upperScan = upperScan,
                            .lowerScan = lowerScan },
                          mainThread );
                if ( !opened )
                    res.error = "opening CMS case failed: " + opened.error();
                return res;
            },
            [this, cloudId, onDone]( const OpenedCmsCase& res )
            {
                if ( res.locked )
                {
                    cmsCaseLocked_ = true;
                    cmsCloudId_ = cloudId;
                }
                if ( !res.error.empty() )
                    return onDone( MR::unexpected( res.error ) );
                DataModel::Case::instance().getCaseMetadataRef().caseType = Utils::CaseType::ModelPreparation;
                Logs::info( "Console run: opened CMS case {}.", cloudId );
                onDone( {} );
            } );
    }

    // as before: status that could not be set does not stop run
    void setCmsCaseInProgress_( std::function<void( MR::Expected<void> )> onDone )
    {
        Threading::runInBackground(
            mainThread_,
            [cloudId = params_.cmsCaseId]()
            {
                if ( const auto r = WebServices::setCaseStatus(
                         cloudId, CaseManagement::getCaseStatusAsString( CaseManagement::CaseStatus::IN_PROGRESS ) );
                     !r )
                    Logs::warn( "Console run: setCaseStatus IN_PROGRESS failed for {}: {}", cloudId, r.error() );
                return true;
            },
            [onDone = std::move( onDone )]( bool ) { onDone( {} ); } );
    }

    void uploadCaseScansToCms( std::function<void( MR::Expected<void> )> onDone ) override
    {
        std::vector<CaseManagement::SaveFileData> filesData;
        const auto addScan = [&filesData]( const std::filesystem::path& path, WebServices::CMSFileType type )
        {
            if ( path.empty() )
                return;
            CaseManagement::SaveFileData fileData;
            fileData.path = path;
            fileData.manifestDesc = WebServices::CMSFileDescription{ .type = type };
            fileData.allowDeleteSourceFile = false;
            filesData.push_back( std::move( fileData ) );
        };
        addScan( resolvedUpper_, WebServices::CMSFileType::OriginalJawScanUpper );
        addScan( resolvedLower_, WebServices::CMSFileType::OriginalJawScanLower );
        if ( filesData.empty() )
        {
            if ( onDone )
                onDone( {} );
            return;
        }
        // the scans stay where the run keeps them (resolvedUpper_ / resolvedLower_, its scanTmp_) until it ends
        Threading::runInBackground(
            mainThread_, [filesData]() { return CaseManagement::saveFilesToCaseSync( filesData ); },
            [onDone]( MR::Expected<void> res )
            {
                if ( !onDone )
                    return;
                if ( !res )
                    return onDone( MR::unexpected( "scan upload to CMS failed: " + res.error() ) );
                onDone( {} );
            } );
    }

    void finalizeCmsExport( std::function<void( MR::Expected<void> )> onDone ) override
    {
        // the CMS bills the case as the case type the run creates it with; done, the case is unlocked, failed, it may
        // still be locked with nobody to retry - finish_ releases it then
        Threading::runInBackground(
            mainThread_,
            [chargeExport = params_.chargeExport, mainThread = mainThread_]()
            {
                // the run ends with the case: nothing is left to need the permissions a charge changes
                return CaseManagement::completeCaseInCmsSync(
                    chargeExport ? std::optional( Utils::CaseType::ModelPreparation ) : std::nullopt,
                    /*updatePermissions=*/false, mainThread );
            },
            [this, onDone = std::move( onDone )]( MR::Expected<void> r )
            {
                if ( r )
                {
                    cmsCaseLocked_ = false;
                    reportCaseOutputUrl_();
                }
                if ( onDone )
                    onDone( std::move( r ) );
            } );
    }

    // Best-effort: log a presigned download URL for the saved case .zip (already on S3 via the CMS),
    // so the caller can fetch the result without a separate authorized CMS request.
    void reportCaseOutputUrl_()
    {
        if ( cmsCloudId_.empty() )
            return;
        // The saved case file follows the CMS name convention, so fetch its presigned URL directly by name.
        const auto caseFileName = MR::utf8string(
            DataModel::composeCaseFileNameForCMSWithExtension( cmsCloudId_, DataModel::CaseFileType::Default ) );
        const auto data = WebServices::getFilesDataFromServer( cmsCloudId_, { caseFileName }, /*ignoreLock=*/false );
        if ( !data )
        {
            Logs::warn( "Console run: could not get presigned URL for {}: {}", caseFileName, data.error() );
            return;
        }
        if ( data->empty() )
        {
            Logs::warn( "Console run: no data returned for case file {}", caseFileName );
            return;
        }
        ConsoleRun::instance().report.outputUrl = data->front().url;
    }

    void prepareCase(
        const bool createCmsCase, std::function<MR::Expected<void>()> checkCase,
        std::function<void( MR::Expected<void> )> onDone ) override
    {
        if ( !params_.cmsCaseId.empty() )
        {
            // error names what failed already
            openCmsCase(
                [this, checkCase = std::move( checkCase ), onDone = std::move( onDone )]( MR::Expected<void> opened )
                {
                    if ( !opened )
                        return onDone( std::move( opened ) );
                    // case refused keeps status it had
                    if ( auto checked = checkCase(); !checked )
                        return onDone( std::move( checked ) );
                    setCmsCaseInProgress_( onDone );
                } );
            return;
        }

        createCaseFromScans(
            [this, createCmsCase, checkCase = std::move( checkCase ),
             onDone = std::move( onDone )]( MR::Expected<void> created )
            {
                if ( !created )
                    return onDone( MR::unexpected( "case creation failed: " + created.error() ) );
                // before CMS: a case refused there would be left in it
                if ( auto checked = checkCase(); !checked )
                    return onDone( std::move( checked ) );
                if ( !createCmsCase )
                    return onDone( {} );
                // before workflow: cloud AI of its steps is asked about case stored in cloud
                if ( const auto r = createCaseInCms(); !r )
                    return onDone( MR::unexpected( "CMS case creation failed: " + r.error() ) );
                // without its scans case in CMS is incomplete
                uploadCaseScansToCms( onDone );
            } );
    }

    void storeResult(
        const SmileInspectorApp::ConsoleCaseStorage& storage,
        std::function<void( MR::Expected<void> )> onDone ) override
    {
        if ( !storage.uploadResult )
            return onDone( saveToOutputDirectory_() );
        if ( !storage.copyUploadedToFolder )
            return finalizeCmsExport( std::move( onDone ) );

        // folder is made before case goes to CMS: failing on it afterwards would report error of a run that has
        // set case DONE and charged it already
        if ( !params_.outputDirectory.empty() )
        {
            std::error_code ec;
            std::filesystem::create_directories( params_.outputDirectory, ec );
            if ( ec )
                return onDone( MR::unexpected( "cannot create output directory: " + ec.message() ) );
        }
        // to CMS first: saving into folder moves case folder there
        finalizeCmsExport(
            [this, onDone = std::move( onDone )]( MR::Expected<void> uploaded )
            {
                if ( !uploaded )
                    return onDone( std::move( uploaded ) );
                // case is DONE in CMS, charged if asked: run has succeeded, and error told now would have caller
                // run it, and pay for it, again. Copy that could not be written is a warning of report
                if ( const auto saved = saveToOutputDirectory_(); !saved )
                {
                    const std::string warning =
                        "result is in CMS, its copy in output directory failed: " + saved.error();
                    Logs::warn( "Console run: {}", warning );
                    sAddReportWarning( warning );
                }
                onDone( {} );
            } );
    }

    void succeed( const std::string& message ) override { finish_( ConsoleRunExitCode::Success, message ); }
    void fail( const std::string& message ) override { finish_( ConsoleRunExitCode::Failure, message ); }
private:
    // nothing to do without output directory
    MR::Expected<void> saveToOutputDirectory_()
    {
        return params_.outputDirectory.empty() ? MR::Expected<void>{} : saveCase( params_.outputDirectory );
    }

    // Build the in-memory case from the already-resolved local scan paths (resolvedUpper_/resolvedLower_).
    MR::Expected<void> createCaseFromLocalScans_()
    {
        constexpr Utils::CaseType caseType = Utils::CaseType::Orthodontical;

        std::string treatmentPlanStrategy = DataModel::readDefaultStageRestrictionsPreset();
        const auto presetNames = DataModel::readStageRestrictionPresetNames();
        if ( std::find( presetNames.begin(), presetNames.end(), treatmentPlanStrategy ) == presetNames.end() )
            return MR::unexpected( "invalid default stage restrictions preset: " + treatmentPlanStrategy );

        auto treatmentRestrictions = DataModel::readTreatmentRestrictions( "Normal" );
        if ( !treatmentRestrictions )
            return MR::unexpected( treatmentRestrictions.error() );
        auto stageRestrictions = DataModel::readStageRestrictions( treatmentPlanStrategy );
        if ( !stageRestrictions )
            return MR::unexpected( stageRestrictions.error() );

        auto toothChart = MLHelpers::getConfig<DataModel::ToothChart, "personal.DefaultToothChart">();
        const bool keepOriginalScansInCase = MLHelpers::getConfig<bool, "technical.NewCase.keepOriginalScansInCase">();
        const auto& cleanUp = CaseManagement::getInitialScansCleanUpSettingsDefault();

        auto prepared = CaseManagement::prepareScans(
            caseType, resolvedUpper_, resolvedLower_, cleanUp.applyByDefault, cleanUp, {} );
        if ( !prepared )
            return MR::unexpected( prepared.error() );

        const std::string caseName = "console_run";
        DataModel::CaseMetadata caseMetadata;
        caseMetadata.caseName = caseName;
        caseMetadata.caseType = caseType;
        caseMetadata.patientFirstName = "Console";
        caseMetadata.patientLastName = "Run";

        if ( !CaseManagement::createCaseFromScans(
                 caseName, std::move( caseMetadata ), prepared.value(), std::move( toothChart ),
                 keepOriginalScansInCase, treatmentPlanStrategy, std::move( treatmentRestrictions.value() ),
                 std::move( stageRestrictions.value() ) ) )
            return MR::unexpected( std::string( "createCaseFromScans returned false" ) );

        DataModel::signal()( Event::Type::CaseOpened );
        Logs::info( "Console run: case created from scans." );
        return {};
    }

    // Resolve both scan inputs into resolvedUpper_/resolvedLower_ (downloading URL inputs), then call onDone. Async.
    void resolveScanInputsAsync_( std::function<void( MR::Expected<void> )> onDone )
    {
        resolveOneScanAsync_(
            params_.upperScan, "upper", &resolvedUpper_,
            [this, onDone = std::move( onDone )]( MR::Expected<void> rUpper ) mutable
            {
                if ( !rUpper )
                    onDone( std::move( rUpper ) );
                else
                    resolveOneScanAsync_( params_.lowerScan, "lower", &resolvedLower_, std::move( onDone ) );
            } );
    }

    // Local path -> stored as-is; http(s) URL -> downloaded on a worker (extension: --scan-format, else from URL).
    void resolveOneScanAsync_(
        const std::filesystem::path& input, const std::string& label, std::filesystem::path* out,
        std::function<void( MR::Expected<void> )> onDone )
    {
        if ( input.empty() )
            return onDone( {} );

        const std::string s = input.string();
        if ( !sIsUrlInput( s ) )
        {
            *out = input;
            return onDone( {} );
        }

        std::string ext = params_.scanFormat.empty() ? sUrlFileExtension( s ) : params_.scanFormat;
        if ( ext.empty() )
            return onDone(
                MR::unexpected(
                    "cannot determine format of the " + label + " scan URL '" + s +
                    "': pass --scan-format <ext> or use a URL whose file name has an extension" ) );
        if ( ext.front() != '.' )
            ext = '.' + ext;

        if ( !scanTmp_ )
            scanTmp_ = std::make_unique<MR::UniqueTemporaryFolder>();
        if ( !*scanTmp_ )
            return onDone(
                MR::unexpected( std::string( "failed to create a temporary folder for downloaded scans" ) ) );

        const std::filesystem::path dst = *scanTmp_ / ( label + ext );
        Logs::info( "Console run: downloading {} scan to {}", label, MR::utf8string( dst ) );

        // downloaded on a worker and waited for there, not answered by MR::WebRequest through the command loop; the
        // result comes back through MainThread, which a console will point at a queue of its own
        WebServices::DownloadParams params;
        params.url = s;
        params.filePath = dst;
        Threading::runInBackground(
            mainThread_, [params]() { return WebServices::downloadFileSync( params ); },
            [s, label, dst, out, onDone = std::move( onDone )]( MR::Expected<void> downloaded )
            {
                if ( !downloaded )
                    return onDone(
                        MR::unexpected( "failed to download the " + label + " scan: " + downloaded.error() ) );
                std::error_code ec;
                if ( !std::filesystem::exists( dst, ec ) || std::filesystem::file_size( dst, ec ) == 0 )
                    return onDone( MR::unexpected( "downloaded " + label + " scan is empty: " + s ) );
                *out = dst;
                onDone( {} );
            } );
    }

    // Steps below plugins run here one after another, with no dialog. A step that is still a plugin is handed to
    // FastForward alone, and walk comes back here for what follows: step that runs with no dialog never goes through
    // its plugin. Once every step is below, FastForward is not reached at all
    void startWorkflow_()
    {
        Logs::info(
            "Console run: running workflow steps (stop after workflow stage {}).",
            magic_enum::enum_name( ffStopAfter_ ) );
        Workflow::HeadlessRun run;
        run.mainThread = mainThread_;
        // billed as dialogs bill AI of a case from CMS
        run.chargeMeteredAction = true;
        Workflow::runSteps(
            DataModel::getActiveJawPair(), ffStopAfter_, run,
            [this]( Workflow::IWorkflowState* step ) { startFastForward_( step ); },
            [this]( MR::Expected<void> result ) { deliverFf_( std::move( result ) ); } );
    }

    // FastForward runs @p step, one that has dialog only, and nothing past it
    void startFastForward_( Workflow::IWorkflowState* const step )
    {
        auto* ff = FastForwardPlugin::instance();
        if ( !ff )
        {
            deliverFf_( MR::unexpected( std::string( "FastForwardPlugin instance is not available" ) ) );
            return;
        }
        const WorkflowType stepType = step->getWorkflowType();
        // FastForward ended step, and walk names it again: handed over once more, it would be handed over forever
        if ( stepType == lastPluginStep_ )
        {
            deliverFf_(
                MR::unexpected(
                    fmt::format(
                        "step {} still has work after FastForward ended it", magic_enum::enum_name( stepType ) ) ) );
            return;
        }
        lastPluginStep_ = stepType;
        Logs::info( "Console run: running FastForward for step {}, which has dialog only.", step->stepName() );
        ff->setStopAfterWorkflow( stepType );
        // walk goes on after any step but target, and what follows may have no dialog: FastForward closes the one it
        // drove. After target case is saved as it always was, dialog open
        ff->setCloseDialogWhenFinished( stepType != ffStopAfter_ );
        // FastForward fires onFinished on any exit and says how it ended; success is step done, else the run would
        // save an incomplete case with exit 0
        ff->setOnFinished(
            [this, stepType, jawPair = DataModel::getActiveJawPair()]( const FastForwardResult& result )
            {
                if ( !result.error.empty() )
                {
                    deliverFf_( MR::unexpected( result.error ) );
                    return;
                }
                // Not target: back to walk, what follows may run with no dialog. Which step FastForward ended on is
                // not asked - order product lists steps in need not be that of path. Step left with work is named
                // by walk again, and run fails there
                if ( stepType != ffStopAfter_ )
                {
                    startWorkflow_();
                    return;
                }
                // Target: success is target stage done or a later one, else run would save incomplete case with exit 0
                if ( result.lastStep == ffStopAfter_ || Workflow::isStepPast( jawPair, result.lastStep, ffStopAfter_ ) )
                {
                    deliverFf_( {}, result.lastStep );
                    return;
                }
                deliverFf_(
                    MR::unexpected(
                        fmt::format(
                            "FastForward stopped after {}, short of the target stage {}",
                            magic_enum::enum_name( result.lastStep ), magic_enum::enum_name( ffStopAfter_ ) ) ) );
            } );
        ff->action();
    }

    // @p reached: step case got to, past target where FastForward went on
    void deliverFf_( MR::Expected<void> result, const std::optional<WorkflowType> reached = std::nullopt )
    {
        if ( !onFfDone_ )
            return;
        auto cb = std::move( onFfDone_ );
        onFfDone_ = {};
        // without stop_after target is config's and permissions': caller learns it from report
        if ( result )
            ConsoleRun::instance().report.stoppedAfter =
                std::string( magic_enum::enum_name( reached.value_or( ffStopAfter_ ) ) );
        cb( std::move( result ) );
    }

    void finish_( ConsoleRunExitCode code, const std::string& message )
    {
        if ( done_ )
            return;
        done_ = true;
        ConsoleRun::instance().exitCode = static_cast<int>( code );
        settleTimer_.stop();
        if ( auto* ff = FastForwardPlugin::instance() )
        {
            ff->setStopAfterWorkflow( std::nullopt );
            ff->setCloseDialogWhenFinished( false );
            ff->setOnFinished( {} );
        }
        if ( code == ConsoleRunExitCode::Success )
            Logs::info( "Console run finished OK: {}", message );
        else
            Logs::error( "Console run failed ({}): {}", static_cast<int>( code ), message );
        ConsoleRun::instance().report.cloudCaseId = cmsCloudId_;
        sWriteReport( code, message );
        // Safety net: release the CMS lock if the run failed before the case was completed in the CMS
        if ( cmsCaseLocked_ && !cmsCloudId_.empty() )
        {
            if ( const auto r = WebServices::unlockCase( cmsCloudId_ ); !r )
                Logs::warn( "Console run: unlockCase failed for {}: {}", cmsCloudId_, r.error() );
            cmsCaseLocked_ = false;
        }
        if ( DataModel::isCaseOpened() )
            CaseManagement::closeCase( true );
        sExitProcess( code );
    }

    // What opening a CMS case in the background came to: locked tells the main thread there is a lock to release
    struct OpenedCmsCase
    {
        std::string error;
        bool locked = false;
    };

    SmileInspectorApp::ConsoleScenarioParams params_;
    // where every result of a worker comes back to: the viewer's command loop while the run lives in the viewer
    const Threading::MainThread mainThread_;
    WorkflowType ffStopAfter_ = WorkflowType::MatchTeeth;
    // step FastForward was given last, None before first one
    WorkflowType lastPluginStep_ = WorkflowType::None;
    std::function<void( MR::Expected<void> )> onFfDone_;
    bool done_ = false;
    bool settleStarted_ = false;
    bool cmsCaseLocked_ = false;
    std::string cmsCloudId_;
    // URL scans are downloaded into scanTmp_; resolvedUpper_/resolvedLower_ are the local paths fed to the pipeline.
    std::unique_ptr<MR::UniqueTemporaryFolder> scanTmp_;
    std::filesystem::path resolvedUpper_;
    std::filesystem::path resolvedLower_;
    std::chrono::steady_clock::time_point librariesWaitStart_;
    std::atomic<bool> librariesCheckPosted_ = false;
    // last: stopped before members their callbacks reach go
    Utils::Platform::TaskLoopTimer librariesPoll_;
    Utils::Platform::TaskLoopTimer settleTimer_;
};

ConsoleRun& ConsoleRun::instance()
{
    static ConsoleRun run;
    return run;
}

// Checked once a second till app is initialized, then: authorize, look the scenario up by name, run it.
// Last function here: it makes ConsoleScenarioContextImpl, so it stands after the class
void sStartConsoleScenario()
{
    auto& run = ConsoleRun::instance();
    if ( !run.request )
        return;

    // Wait for app initialization before running, else workflow plugins report "Application is not initialized".
    // It waits for a session, so a refused one ends the run here, and a stall is cut off instead of looping forever
    if ( !Application::isInitialized() )
    {
        if ( const auto refused = sSignInRefusedReason(); !refused.empty() )
        {
            sStopWithExitCode( ConsoleRunExitCode::AuthorizationFailed, "authorization failed: " + refused );
        }
        constexpr auto cInitTimeout = std::chrono::minutes( 5 );
        const auto now = std::chrono::steady_clock::now();
        if ( !run.initWaitStart )
            run.initWaitStart = now;
        else if ( now - *run.initWaitStart > cInitTimeout )
        {
            const bool authorized =
                !WebServices::isWebAuthorizationEnabled() || WebServices::WebAuthorization::instance().isAuthorized();
            sStopWithExitCode(
                authorized ? ConsoleRunExitCode::Failure : ConsoleRunExitCode::AuthorizationFailed,
                fmt::format(
                    "the application did not initialize in {} min{}", cInitTimeout.count(),
                    authorized ? "" : ", no session was obtained" ) );
        }
        return; // asked again by startPoll
    }
    run.startPoll.stop();

    ConsoleRunRequest req = std::move( *run.request );
    run.request.reset();

    SmileInspectorApp::IConsoleScenario* scenario = SmileInspectorApp::findConsoleScenario( req.scenario );
    if ( !scenario )
    {
        sStopWithExitCode( ConsoleRunExitCode::UnknownScenario, "unknown scenario '" + req.scenario + "'." );
        return;
    }

    Logs::info( "Console run: scenario '{}'.", req.scenario );
    if ( const auto r = sAuthorizeHeadless(); !r )
    {
        sStopWithExitCode( ConsoleRunExitCode::AuthorizationFailed, r.error() );
        return;
    }

    run.context = std::make_unique<ConsoleScenarioContextImpl>( std::move( req.params ), *run.mainThread );
    scenario->run( *run.context );
}

} // namespace

namespace SmileInspectorApp
{

bool consumeConsoleRunArgs( int& argc, char** argv, std::string& err )
{
    err.clear();
    auto& run = ConsoleRun::instance();
    run.request.reset();
    run.requested = false;

    ConsoleRunRequest req;
    bool seen = false;
    bool sawOtherConsoleFlag = false;
    bool sawScenarioFlag = false;
    std::string windowModeStr;
    std::string taskPath;

    auto matches = []( const char* arg, const std::string& flag )
    {
        return arg == flag || ( std::strncmp( arg, ( flag + "=" ).c_str(), flag.size() + 1 ) == 0 );
    };

    int out = 1; // keep argv[0]
    for ( int i = 1; i < argc; ++i )
    {
        std::string value;
        for ( const char* f :
              { "--accessToken", "--service-token", "--refresh-token", "--email", "--upper-scan", "--lower-scan",
                "--outputDirectory", "--patient-first-name", "--patient-last-name", "--case-name", "--case-id",
                "--scan-format", "--create-cms-case", "--upload-result", "--stop-after", "--window-mode", "--task" } )
            if ( matches( argv[i], f ) )
                sawOtherConsoleFlag = true;
        for ( const char* f :
              { "--upper-scan", "--lower-scan", "--outputDirectory", "--patient-first-name", "--patient-last-name",
                "--case-name", "--case-id", "--scan-format", "--create-cms-case", "--upload-result", "--stop-after" } )
            if ( matches( argv[i], f ) )
                sawScenarioFlag = true;
        if ( matches( argv[i], "--task" ) )
        {
            if ( !sTakeFlagValue( argc, argv, i, "--task", taskPath, err ) )
                return false;
            continue;
        }
        if ( matches( argv[i], "--run" ) )
        {
            seen = true;
            if ( !sTakeFlagValue( argc, argv, i, "--run", req.scenario, err ) )
                return false;
            continue;
        }
        if ( matches( argv[i], "--accessToken" ) )
        {
            if ( !sTakeFlagValue( argc, argv, i, "--accessToken", req.accessToken, err ) )
                return false;
            continue;
        }
        if ( matches( argv[i], "--service-token" ) )
        {
            if ( !sTakeFlagValue( argc, argv, i, "--service-token", req.serviceToken, err ) )
                return false;
            continue;
        }
        if ( matches( argv[i], "--refresh-token" ) )
        {
            if ( !sTakeFlagValue( argc, argv, i, "--refresh-token", req.refreshToken, err ) )
                return false;
            continue;
        }
        if ( matches( argv[i], "--email" ) )
        {
            if ( !sTakeFlagValue( argc, argv, i, "--email", req.email, err ) )
                return false;
            continue;
        }
        if ( matches( argv[i], "--upper-scan" ) )
        {
            if ( !sTakeFlagValue( argc, argv, i, "--upper-scan", value, err ) )
                return false;
            req.params.upperScan = value;
            continue;
        }
        if ( matches( argv[i], "--lower-scan" ) )
        {
            if ( !sTakeFlagValue( argc, argv, i, "--lower-scan", value, err ) )
                return false;
            req.params.lowerScan = value;
            continue;
        }
        if ( matches( argv[i], "--outputDirectory" ) )
        {
            if ( !sTakeFlagValue( argc, argv, i, "--outputDirectory", value, err ) )
                return false;
            req.params.outputDirectory = value;
            continue;
        }
        if ( matches( argv[i], "--patient-first-name" ) )
        {
            if ( !sTakeFlagValue( argc, argv, i, "--patient-first-name", value, err ) )
                return false;
            req.params.patientFirstName = value;
            continue;
        }
        if ( matches( argv[i], "--patient-last-name" ) )
        {
            if ( !sTakeFlagValue( argc, argv, i, "--patient-last-name", value, err ) )
                return false;
            req.params.patientLastName = value;
            continue;
        }
        if ( matches( argv[i], "--case-name" ) )
        {
            if ( !sTakeFlagValue( argc, argv, i, "--case-name", value, err ) )
                return false;
            req.params.caseName = value;
            continue;
        }
        if ( matches( argv[i], "--case-id" ) )
        {
            if ( !sTakeFlagValue( argc, argv, i, "--case-id", value, err ) )
                return false;
            req.params.cmsCaseId = value;
            continue;
        }
        if ( matches( argv[i], "--scan-format" ) )
        {
            if ( !sTakeFlagValue( argc, argv, i, "--scan-format", value, err ) )
                return false;
            req.params.scanFormat = value;
            continue;
        }
        if ( matches( argv[i], "--stop-after" ) )
        {
            if ( !sTakeFlagValue( argc, argv, i, "--stop-after", req.stopAfter, err ) )
                return false;
            continue;
        }
        // flags with no value: there is what they turn on. Given one, flag is refused rather than dropped unseen
        if ( matches( argv[i], "--create-cms-case" ) || matches( argv[i], "--upload-result" ) )
        {
            const std::string_view arg = argv[i];
            if ( arg.find( '=' ) != std::string_view::npos )
            {
                err = std::string( arg.substr( 0, arg.find( '=' ) ) ) + " takes no value.";
                return false;
            }
            ( arg == "--create-cms-case" ? req.params.createCmsCase : req.params.uploadResult ) = true;
            continue;
        }
        if ( matches( argv[i], "--window-mode" ) )
        {
            if ( !sTakeFlagValue( argc, argv, i, "--window-mode", windowModeStr, err ) )
                return false;
            continue;
        }
        argv[out++] = argv[i];
    }
    argc = out;

    // task names its scenario itself
    if ( !seen && taskPath.empty() )
    {
        // A console flag given without --run (e.g. a typo in the scenario name): fail loudly, like the other modes.
        if ( sawOtherConsoleFlag )
        {
            err = "console-run flags were given without --run <scenario> or --task <task.json>.";
            return false;
        }
        return true;
    }

    auto refuse = [&err]( std::string reason )
    {
        err = std::move( reason );
        sWriteReport( ConsoleRunExitCode::Failure, err );
        return false;
    };
    if ( !taskPath.empty() )
    {
        if ( sawScenarioFlag )
        {
            err = "--task carries the parameters of the scenario: give them in the file, not as flags.";
            return false;
        }
        if ( const auto r = sLoadTask( PathUtils::stringToPath( taskPath ), req ); !r )
            return refuse( r.error() );
    }
    if ( req.scenario.empty() )
        return refuse( "no scenario to run: give --run <scenario> or \"scenario\" in the task." );
    if ( !req.stopAfter.empty() )
    {
        const auto step = sParseStopAfter( req.stopAfter );
        if ( !step )
            return refuse( step.error() );
        req.params.stopAfter = *step;
    }

    const IConsoleScenario* scenario = findConsoleScenario( req.scenario );
    if ( !scenario )
    {
        std::string supported;
        for ( const auto& name : consoleScenarioNames() )
            supported += ( supported.empty() ? "" : ", " ) + name;
        return refuse( "Unknown scenario: '" + req.scenario + "'. Supported: " + supported + "." );
    }
    if ( const auto v = scenario->validate( req.params ); !v )
        return refuse( v.error() );
    if ( !req.refreshToken.empty() && req.email.empty() )
    {
        err = "--refresh-token also requires --email.";
        return false;
    }
    if ( !windowModeStr.empty() )
    {
        if ( windowModeStr == "show" )
            req.windowMode = WinMode::Show;
        else if ( windowModeStr == "hide" )
            req.windowMode = WinMode::Hide;
        else
        {
            err = "Invalid --window-mode '" + windowModeStr +
                "'. Use show | hide (nowindow is not supported: the workflow needs a real GL context).";
            return false;
        }
    }

    run.request = std::move( req );
    run.requested = true;
    return true;
}

bool hasConsoleRunRequest()
{
    return ConsoleRun::instance().requested;
}

bool consoleRunShowsWindow()
{
    const auto& run = ConsoleRun::instance();
    return run.request && run.request->windowMode == WinMode::Show;
}

void scheduleConsoleRunIfNeeded()
{
    auto& run = ConsoleRun::instance();
    if ( !run.requested )
        return;
    // The start of the application signs in with it, unattended, and never with the saved token then: the session of
    // the arguments is the one the preload waits for, and no sign-in form is ever drawn
    if ( run.request )
        WebServices::setStartupSession(
            { .email = run.request->email,
              .refreshToken = run.request->refreshToken,
              .accessToken = run.request->accessToken,
              .serviceToken = run.request->serviceToken } );
    if ( !run.mainThread )
        MLHelpers::fatalError( "Console run: application has not handed its main thread over" );
    // Asked once a second till scenario starts: timer posts check to main thread, one at a time - loop is not turned
    // for it, and no window is waited for
    run.startPoll.start(
        [&run]()
        {
            if ( !run.startPollPosted.exchange( true ) )
                run.mainThread->post(
                    [&run]()
                    {
                        run.startPollPosted = false;
                        sStartConsoleScenario();
                    } );
            return true;
        },
        cStartPollPeriodMs );
}

void setConsoleRunMainThread( const Threading::MainThread& mainThread )
{
    ConsoleRun::instance().mainThread = mainThread;
}

const Json::Value& consoleRunConfig()
{
    return ConsoleRun::instance().taskConfig;
}

std::optional<int> consoleRunExitCode()
{
    return ConsoleRun::instance().exitCode;
}

} // namespace SmileInspectorApp

#endif // !__EMSCRIPTEN__
