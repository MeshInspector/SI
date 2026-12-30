// Desktop only: wasm has no command line to ask for run
#ifndef __EMSCRIPTEN__

#include "ConsoleRun.h"

#include "CaseConsoleOps.h"
#include "CaseSession.h"

#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/WebServices/CMSCommunication.h"
#include "DataModelUtils/Workflow/WorkflowAvailability.h"
#include "DataModelUtils/Workflow/WorkflowState.h"

#include "DataModel/DataModelUtils.h"
#include "DataModel/JawPair.h"

#include "Utils/FatalErrors.h"
#include "Utils/Logs.h"
#include "Utils/PathUtils.h"
#include "Utils/TaskLoopTimer.h"

#include <fmt/ranges.h>
#include <magic_enum/magic_enum.hpp>

#include <atomic>
#include <chrono>
#include <functional>
#include <memory>
#include <string_view>

namespace
{

// Period of timer that asks again whether libraries have come
constexpr int cLibrariesPollPeriodMs = 1000;
// Name of file has 255 bytes: rest is for extension, "_preview", and view, setup and stage of screenshot
constexpr size_t cCaseNameMaxBytes = 150;

// named as in task.json of DgmlService
const std::vector<std::string> cTaskFields = {
    "output_directory", "output_status", "charge_export",    "create_cms_case", "upload_result", "scenario",
    "case_status",      "config",        "patientFirstName", "patientLastName", "metadata" };
const std::vector<std::string> cMetadataFields = { "patientFirstName", "patientLastName", "caseName", "config" };
// set by caller and applied before sign-in: other keys could leak service token
const std::vector<std::string> cMetadataConfigKeys = { "technical.GlobalOcclusalDirection" };

class RunContext;

// Whole state of run, one per process
struct RunState
{
    ConsoleTask::Report report;
    Json::Value taskConfig;
    std::optional<ConsoleTask::ExitCode> exitCode;
    // work that hangs is left behind: process ends without waiting for it
    bool hungWork = false;
    std::optional<ConsoleTask::RunHost> host;
    // owns context of running scenario for whole run: its callbacks capture raw `this`
    std::unique_ptr<RunContext> context;
};

// defined after RunContext, which it owns
RunState& sRun();

// Authorization common to all scenarios, cloud steps need it. Start of application signed in with tokens of arguments
// (setStartupSession): what is left is session not yet exchanged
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

// Logged and reported before exit: application may crash on shutdown even after good run
void sRecordEnd( const ConsoleTask::ExitCode code, const std::string& message )
{
    if ( code == ConsoleTask::ExitCode::Success )
        Logs::info( "Console run finished OK: {}", message );
    else
        Logs::error( "Console run failed ({}): {}", static_cast<int>( code ), message );
    sRun().exitCode = code;
    sRun().report.write( code == ConsoleTask::ExitCode::Success, message );
}

// What @p read takes by key @p name or by its @p alias: both given must agree
template <typename Value>
Value sLoadByAlias(
    ConsoleTask::Reader& task, const char* const name, const char* const alias,
    const std::function<Value( const char* key )>& read )
{
    Value value = read( name );
    Value valueOfAlias = read( alias );
    if ( value.empty() )
        return valueOfAlias;
    if ( !valueOfAlias.empty() && value != valueOfAlias )
        task.fail( fmt::format( "\"{}\" and \"{}\" differ: give one of them.", name, alias ) );
    return value;
}

// Name by key @p name or its @p alias: number is name too, as for other keys of options
std::string sLoadName( ConsoleTask::Reader& task, const char* const name, const char* const alias )
{
    return sLoadByAlias<std::string>(
        task, name, alias,
        [&task]( const char* const key )
        {
            const Json::Value& value = task.json()[key];
            if ( value.isNumeric() )
                return value.asString();
            std::string text;
            task.text( key, text );
            return text;
        } );
}

// Folder of result and names of card, each with its old key; names read go to @p known
void sLoadFolderAndNames( ConsoleTask::Reader& task, ConsoleTask::RunRequest& req, std::vector<std::string>& known )
{
    auto& params = req.params;
    params.outputDirectory = sLoadByAlias<std::filesystem::path>(
        task, "output_directory", "out_dir",
        [&task]( const char* const key )
        {
            std::filesystem::path folder;
            task.path( key, folder );
            return folder;
        } );
    params.patientFirstName = sLoadName( task, "patientFirstName", "patient_first" );
    params.patientLastName = sLoadName( task, "patientLastName", "patient_last" );
    params.doctorFirstName = sLoadName( task, "doctorFirstName", "doctor_first" );
    params.doctorLastName = sLoadName( task, "doctorLastName", "doctor_last" );
    known.insert(
        known.end(),
        { "out_dir", "patient_first", "patient_last", "doctorFirstName", "doctor_first", "doctorLastName",
          "doctor_last" } );
}

// Keys of scenario that stores case, metadata of caller included
MR::Expected<void> sLoadResultFields(
    ConsoleTask::Reader& task, ConsoleTask::RunRequest& req, Json::Value& droppedConfig )
{
    const Json::Value& metadata = task.json()["metadata"];
    if ( !metadata.isNull() && !metadata.isObject() )
        return MR::unexpected( std::string( "\"metadata\": expected an object" ) );
    auto& run = sRun();
    auto& params = req.params;
    task.text( "case_status", req.caseStatus );
    // left unset where task does not name them: scenario does as it does by itself
    task.flag( "charge_export", req.chargeExport );
    task.flag( "create_cms_case", req.createCmsCase );
    task.flag( "upload_result", req.uploadResult );
    for ( const Json::Value* source : { &task.json(), &metadata } )
    {
        if ( source->isNull() )
            continue;
        if ( source == &metadata )
        {
            task.text( metadata, "patientFirstName", params.patientFirstName );
            task.text( metadata, "patientLastName", params.patientLastName );
        }
        task.config( *source, run.taskConfig, source == &metadata ? &cMetadataConfigKeys : nullptr, droppedConfig );
    }
    run.report.outputDirectory = params.outputDirectory;
    if ( metadata.isObject() )
    {
        // over caseName of task, common to all scenarios
        task.text( metadata, "caseName", params.caseName );
        if ( const auto unknown = ConsoleTask::unknownMembers( metadata, cMetadataFields ); !unknown.empty() )
            run.report.unknownFields["metadata"] = unknown;
    }
    return {};
}

// Flags and keys of case every scenario takes; checkRunRequest refuses those it does not. Keys of scans and
// of name have aliases: sLoadScans and sLoadCaseName read them
const std::vector<ConsoleTask::Option<ConsoleTask::RunRequest>>& sCaseOptions()
{
    using Request = ConsoleTask::RunRequest;
    static const auto options = ConsoleTask::withCaseOptions<Request>( {
        { .flag = "--upper-scan", .path = []( Request& r, const std::filesystem::path& v ) { r.scans.upper = v; } },
        { .flag = "--lower-scan", .path = []( Request& r, const std::filesystem::path& v ) { r.scans.lower = v; } },
        { .flag = "--scan-format",
          .text =
              []( Request& r, const std::string& v )
          {
              r.scans.format = v;
              return std::string{};
          } },
        { .flag = "--case-name",
          .text =
              []( Request& r, const std::string& v )
          {
              r.params.caseName = v;
              return std::string{};
          } },
    } );
    return options;
}

// Scan by key @p name or its @p alias: path from folder of task, with @p cmsCase path of file in that case
std::filesystem::path sLoadScan(
    ConsoleTask::Reader& task, const char* const name, const char* const alias, const bool cmsCase )
{
    return sLoadByAlias<std::filesystem::path>(
        task, name, alias,
        [&task, cmsCase]( const char* const key )
        {
            std::filesystem::path scan;
            if ( !cmsCase )
            {
                task.path( key, scan );
                return scan;
            }
            std::string pathInCase;
            task.text( key, pathInCase );
            // URL is kept as it is: check of request refuses it
            return ConsoleTask::pathOf( pathInCase );
        } );
}

// Name of case, key of every scenario; names read go to @p known
void sLoadCaseName( ConsoleTask::Reader& task, ConsoleTask::RunRequest& req, std::vector<std::string>& known )
{
    req.params.caseName = sLoadName( task, "caseName", "case_name" );
    known.insert( known.end(), { "caseName", "case_name" } );
}

// Scans of task, after its keys of case are read; names read go to @p known
void sLoadScans( ConsoleTask::Reader& task, ConsoleTask::RunRequest& req, std::vector<std::string>& known )
{
    const bool cmsCase = !req.caseId.empty() || !req.caseIds.empty();
    req.scans.upper = sLoadScan( task, "scan_upper", "upper_scan", cmsCase );
    req.scans.lower = sLoadScan( task, "scan_lower", "lower_scan", cmsCase );
    task.text( "scan_format", req.scans.format );
    known.insert( known.end(), { "scan_upper", "upper_scan", "scan_lower", "lower_scan", "scan_format" } );
}

// Common keys and host's, then those of scenario: of result where it stores case, its own
MR::Expected<void> sLoadTask(
    const std::filesystem::path& taskPath, ConsoleTask::RunRequest& req, const ConsoleTask::ReadHostTask& readHostTask )
{
    auto loaded = ConsoleTask::Reader::load( taskPath );
    if ( !loaded )
        return MR::unexpected( loaded.error() );
    auto& task = *loaded;
    auto& run = sRun();
    task.path( "output_status", run.report.statusPath );
    // as --run names it; both given must agree
    std::string scenarioName;
    task.text( "scenario", scenarioName );
    if ( !scenarioName.empty() && !req.scenario.empty() && scenarioName != req.scenario )
        task.fail( "\"scenario\" '" + scenarioName + "' of the task differs from --run '" + req.scenario + "'" );
    else if ( !scenarioName.empty() )
        req.scenario = scenarioName;
    // unknown scenario is refused by checkRunRequest
    ConsoleTask::IConsoleScenario* const scenario = ConsoleTask::findConsoleScenario( req.scenario );
    std::vector<std::string> known = { "scenario", "config", "output_status", ConsoleTask::NO_SIGN_IN_KEY };
    // flag beside task wins over its key
    bool noSignIn = false;
    task.flag( ConsoleTask::NO_SIGN_IN_KEY, noSignIn );
    req.noSignIn = req.noSignIn || noSignIn;
    ConsoleTask::readOptions( task, sCaseOptions(), req, known );
    sLoadScans( task, req, known );
    sLoadCaseName( task, req, known );
    Json::Value droppedConfig( Json::arrayValue );
    if ( scenario && !scenario->settings().storesCase )
    {
        task.config( task.json(), run.taskConfig, nullptr, droppedConfig );
        if ( scenario->settings().uploadsFiles )
        {
            task.flag( "upload_result", req.uploadResult );
            known.push_back( "upload_result" );
        }
    }
    else
    {
        // names of metadata go over them
        sLoadFolderAndNames( task, req, known );
        if ( const auto r = sLoadResultFields( task, req, droppedConfig ); !r )
            return r;
        known.insert( known.end(), cTaskFields.begin(), cTaskFields.end() );
    }
    if ( !scenario || scenario->settings().runsWorkflow )
    {
        task.text( "stop_after", req.stopAfter );
        known.push_back( "stop_after" );
    }
    if ( scenario )
        scenario->readTask( task, known );
    if ( readHostTask )
        readHostTask( task, known );
    if ( const auto r = task.result(); !r )
        return r;

    run.report.task = req.scenario;
    if ( const auto unknown = ConsoleTask::unknownMembers( task.json(), known ); !unknown.empty() )
        run.report.unknownFields["task"] = unknown;
    if ( !droppedConfig.empty() )
        run.report.unknownFields["metadata.config"] = droppedConfig;
    if ( !run.report.unknownFields.empty() )
        Logs::warn( "Console run: ignored task fields {}", run.report.unknownFields.toStyledString() );
    return {};
}

void sReportStored(
    const MR::Expected<ConsoleTask::StoredCase>& stored, const std::function<void( MR::Expected<void> )>& onDone )
{
    if ( !stored )
        return onDone( MR::unexpected( stored.error() ) );
    auto& report = sRun().report;
    if ( !stored->outputUrl.empty() )
        report.fields["output_url"] = stored->outputUrl;
    for ( const auto& warning : stored->warnings )
        report.addWarning( warning );
    onDone( {} );
}

// Context of scenario, owned for whole run; works on main thread of host, report added to what its session does
class RunContext : public ConsoleTask::ConsoleScenarioContext
{
public:
    RunContext( ConsoleTask::ConsoleScenarioParams params, const ConsoleTask::RunHost& host )
      : params_( std::move( params ) ), host_( host ), session_(
                                                           params_.settings,
                                                           { .caseName = params_.caseName,
                                                             .patientFirst = params_.patientFirstName,
                                                             .patientLast = params_.patientLastName } )
    {}

    const ConsoleTask::ConsoleScenarioParams& params() const override { return params_; }

    void runFastForwardUntil( WorkflowType stopAfter, std::function<void( MR::Expected<void> )> onDone ) override
    {
        ffStopAfter_ = stopAfter;
        workflowAsked_ = false;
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
            beforeWorkflow_();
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
                    Threading::MainThread::post(
                        [this]()
                        {
                            librariesCheckPosted_ = false;
                            waitForLibraries_();
                        } );
                return true;
            },
            cLibrariesPollPeriodMs );
    }

    // Steps start once host lets them
    void beforeWorkflow_()
    {
        // once: stale check of libraries queued before poll stopped must not start steps again
        if ( workflowAsked_ )
            return;
        workflowAsked_ = true;
        afterHostSettles( [this]() { startWorkflow_(); } );
    }

    void afterHostSettles( std::function<void()> next ) override
    {
        if ( host_.beforeWorkflow )
            host_.beforeWorkflow( std::move( next ) );
        else
            next();
    }

    void createCaseInCms( std::function<void( MR::Expected<void> )> onDone ) override
    {
        session_.createInCms( withCaseId_( std::move( onDone ) ) );
    }

    void openCase(
        const ConsoleTask::CaseSource& source,
        std::function<void( MR::Expected<ConsoleTask::CaseOpening> )> onDone ) override
    {
        session_.open( source, withCaseId_( std::move( onDone ) ) );
    }

    void uploadFiles(
        const std::vector<std::filesystem::path>& files, const std::filesystem::path& folderInCase,
        std::function<void( MR::Expected<void> )> onDone ) override
    {
        session_.uploadFiles( files, folderInCase, std::move( onDone ) );
    }

    void closeCase( std::function<void()> onDone ) override { session_.close( std::move( onDone ) ); }

    void prepareCase( std::function<void( MR::Expected<void> )> onDone ) override
    {
        session_.prepare( withCaseId_( std::move( onDone ) ) );
    }

    void storeResult( std::function<void( MR::Expected<void> )> onDone ) override
    {
        using OnStored = std::function<void( MR::Expected<ConsoleTask::StoredCase> )>;
        session_.store(
            params_.outputDirectory,
            withCaseId_( OnStored( std::bind( sReportStored, std::placeholders::_1, std::move( onDone ) ) ) ) );
    }

    ConsoleTask::Report& report() override { return sRun().report; }

    void succeed( const std::string& message ) override { finish_( ConsoleTask::ExitCode::Success, message ); }
    void fail( const std::string& message ) override { finish_( ConsoleTask::ExitCode::Failure, message ); }
    void failOnHungWork( const std::string& message ) override
    {
        if ( !done_ )
            sRun().hungWork = true;
        finish_( ConsoleTask::ExitCode::Failure, message );
    }
private:
    // case goes to report whatever run ends with
    template <typename Result>
    std::function<void( Result )> withCaseId_( std::function<void( Result )> onDone )
    {
        return [this, onDone = std::move( onDone )]( Result result )
        {
            reportCaseId_();
            onDone( std::move( result ) );
        };
    }

    void reportCaseId_()
    {
        if ( !session_.cmsCloudId().empty() )
            sRun().report.fields["case_id"] = session_.cmsCloudId();
    }

    // Steps run here one after another, with no dialog. Step that has dialog only ends run: it is to be moved below
    // plugins, not handed to its dialog
    void startWorkflow_()
    {
        Logs::info( "Console run: running workflow steps (stop after {}).", magic_enum::enum_name( ffStopAfter_ ) );
        Workflow::HeadlessRun run;
        // billed as dialogs bill AI of case from CMS
        run.chargeMeteredAction = true;
        Workflow::runSteps(
            DataModel::getActiveJawPair(), ffStopAfter_, run,
            [this]( Workflow::IWorkflowState* const step )
            {
                deliverFf_(
                    MR::unexpected( fmt::format( "step {} has dialog only: a run cannot do it", step->stepName() ) ) );
            },
            [this]( MR::Expected<void> result ) { deliverFf_( std::move( result ) ); } );
    }

    void deliverFf_( MR::Expected<void> result )
    {
        if ( !onFfDone_ )
            return;
        auto cb = std::move( onFfDone_ );
        onFfDone_ = {};
        // without stop_after target is config's and permissions': caller learns it from report
        if ( result )
            sRun().report.fieldsOnSuccess["stopped_after"] = std::string( magic_enum::enum_name( ffStopAfter_ ) );
        cb( std::move( result ) );
    }

    void finish_( const ConsoleTask::ExitCode code, const std::string& message )
    {
        if ( done_ )
            return;
        done_ = true;
        // step that never came back did not tell case it is on
        reportCaseId_();
        sRecordEnd( code, message );
        // safety net: lock run took is given back whatever it ended with
        session_.releaseLockNow();
        // work left behind may still hold case; its lock is given back above, one run did not take stays
        if ( DataModel::isCaseOpened() && !sRun().hungWork )
            CaseManagement::closeCase( false );
        host_.exit( code );
    }

    ConsoleTask::ConsoleScenarioParams params_;
    // main thread every result of worker comes back to, pause before steps, exit
    const ConsoleTask::RunHost host_;
    ConsoleTask::CaseSession session_;
    WorkflowType ffStopAfter_ = WorkflowType::MatchTeeth;
    std::function<void( MR::Expected<void> )> onFfDone_;
    bool done_ = false;
    bool workflowAsked_ = false;
    std::chrono::steady_clock::time_point librariesWaitStart_;
    std::atomic<bool> librariesCheckPosted_ = false;
    // last: stopped before members its callback reaches go
    Utils::Platform::TaskLoopTimer librariesPoll_;
};

RunState& sRun()
{
    static RunState run;
    return run;
}

// -<name> of scenario registered, as -save; one dash only
bool sIsShortScenarioFlag( const std::string_view arg )
{
    return arg.size() > 1 && arg[0] == '-' && arg[1] != '-' &&
        ConsoleTask::findConsoleScenario( std::string( arg.substr( 1 ) ) );
}

// Whether scans of @p request are case of run, or files of its one case of CMS
MR::Expected<void> sCheckScans( const ConsoleTask::RunRequest& request, const size_t cmsCases )
{
    const std::string& name = request.scenario;
    if ( request.scans.empty() )
        return {};
    if ( !request.casePath.empty() || !request.casesRoot.empty() )
        return MR::unexpected( name + ": case file is continued as it is, scans are only for case made of them." );
    if ( cmsCases > 1 )
        return MR::unexpected( name + ": scans belong to one case, not to several." );
    if ( cmsCases > 0 &&
         ( ConsoleTask::isUrl( PathUtils::pathToString( request.scans.upper ) ) ||
           ConsoleTask::isUrl( PathUtils::pathToString( request.scans.lower ) ) ) )
        return MR::unexpected( name + ": scans beside case_id are files of that case, not URL." );
    return {};
}

// Settings of scenario with keys of @p request over them
MR::Expected<ConsoleTask::RunSettings> sSettings(
    const ConsoleTask::IConsoleScenario& scenario, const ConsoleTask::RunRequest& request )
{
    ConsoleTask::RunSettings settings = scenario.settings();
    settings.createCmsCase = request.createCmsCase.value_or( settings.createCmsCase );
    settings.uploadResult = request.uploadResult.value_or( settings.uploadResult );
    settings.chargeExport = request.chargeExport.value_or( settings.chargeExport );
    settings.lockCases = settings.uploadResult || request.lockCase.value_or( settings.lockCases );
    if ( request.caseStatus.empty() )
        return settings;
    const auto status = ConsoleTask::parseCaseStatus( request.caseStatus );
    if ( !status )
        return MR::unexpected( status.error() );
    settings.caseStatus = *status;
    return settings;
}

// Whether result of @p request has where to go, cases of it being @p cmsCases of CMS, @p files or scans
MR::Expected<void> sCheckResult( const ConsoleTask::RunRequest& request, const size_t cmsCases, const bool files )
{
    const std::string& name = request.scenario;
    const auto& settings = request.params.settings;
    if ( !settings.storesCase && !settings.uploadsFiles )
        return {};
    if ( request.noSignIn && ( settings.createCmsCase || settings.uploadResult ) )
        return MR::unexpected( std::string( "--no-sign-in signs in nowhere: result cannot go to the CMS." ) );
    const bool notInCms = files || cmsCases == 0;
    if ( settings.uploadResult && !settings.createCmsCase && notInCms )
        return MR::unexpected(
            name + ": result goes to CMS, which needs a case there: give case_id or " +
            ( settings.storesCase ? "create_cms_case." : "case_ids." ) );
    if ( request.createCmsCase == true && !settings.uploadResult && files )
        return MR::unexpected( name + ": case file goes to CMS with its record: give upload_result too." );
    if ( settings.uploadResult && cmsCases > 0 && request.lockCase == false )
        return MR::unexpected( name + ": result goes to CMS, its case is always locked: lock_case cannot be false." );
    // folder of its files is up to scenario
    if ( !settings.storesCase )
        return {};
    // case file is saved where it is, record of scans is result too
    const bool scansCreated = settings.createCmsCase && !files && cmsCases == 0;
    if ( settings.uploadResult || scansCreated || !request.params.outputDirectory.empty() ||
         ( files && cmsCases == 0 ) )
        return {};
    return MR::unexpected( name + ": result goes nowhere: give output_directory or upload_result." );
}

// Case made of scans of @p request, named by its params
ConsoleTask::CaseSource sCaseOfScans( const ConsoleTask::RunRequest& request )
{
    const auto& params = request.params;
    ConsoleTask::CaseSource source{ .scans = request.scans };
    // comes from caller as it is, and files are named by it
    if ( !params.caseName.empty() )
        source.names.caseName = PathUtils::sanitizeFilename( params.caseName, cCaseNameMaxBytes );
    source.names.patientFirst = params.patientFirstName;
    source.names.patientLast = params.patientLastName;
    source.names.doctorFirst = params.doctorFirstName;
    source.names.doctorLast = params.doctorLastName;
    return source;
}

// Settings and cases of @p request into its params: any case is taken by any scenario, only keys that contradict each
// other are refused
MR::Expected<void> sTakeCases( const ConsoleTask::IConsoleScenario& scenario, ConsoleTask::RunRequest& request )
{
    const auto ids = ConsoleTask::cmsCaseIds( request.caseId, request.caseIds, request.noSignIn );
    if ( !ids )
        return MR::unexpected( ids.error() );
    if ( request.lockCase == true && ids->empty() )
        return MR::unexpected( std::string( "lock_case is for a case of the CMS: give case_id." ) );
    const std::string& name = request.scenario;
    auto& params = request.params;
    const auto settings = sSettings( scenario, request );
    if ( !settings )
        return MR::unexpected( settings.error() );
    params.settings = *settings;
    if ( auto scans = sCheckScans( request, ids->size() ); !scans )
        return scans;
    const bool files = !request.casePath.empty() || !request.casesRoot.empty();
    const bool onlyNew = params.settings.open == ConsoleTask::OpenStatus::New;
    if ( ids->empty() && request.scans.empty() )
    {
        if ( !files )
            return MR::unexpected(
                fmt::format(
                    "{} requires a case: give {}case_id, case_ids or scan_upper / scan_lower.", name,
                    onlyNew ? "" : "case, cases_root, " ) );
        if ( onlyNew )
            return MR::unexpected( name + " takes NEW cases: a case file is a case already created." );
    }
    std::error_code ec;
    if ( !request.casesRoot.empty() && !std::filesystem::is_directory( request.casesRoot, ec ) )
        return MR::unexpected(
            name + ": cases_root is not a directory: " + PathUtils::pathToString( request.casesRoot ) );
    // run of NEW cases skips files: nothing of them to store
    if ( auto result = sCheckResult( request, ids->size(), files && !onlyNew ); !result )
        return result;
    params.cases.clear();
    if ( !request.casePath.empty() )
        params.cases.push_back( { .file = request.casePath } );
    for ( const auto& id : *ids )
        params.cases.push_back( { .cmsId = id, .scans = request.scans } );
    if ( ids->empty() && !files )
        params.cases.push_back( sCaseOfScans( request ) );
    params.casesRoot = request.casesRoot;
    return {};
}

// Report replaces file it is written to: path of task, case or scan given by mistake would lose it
bool sReportIsInput( const std::filesystem::path& reportPath, const ConsoleTask::RunArgs& args )
{
    const auto isReport = [&reportPath]( const std::filesystem::path& input )
    {
        std::error_code ec;
        return !input.empty() && std::filesystem::equivalent( reportPath, input, ec );
    };
    const auto& request = args.request;
    return !reportPath.empty() &&
        ( isReport( args.taskPath ) || isReport( request.casePath ) || isReport( request.scans.upper ) ||
          isReport( request.scans.lower ) );
}

// Places result goes to, before sign-in and first step: wrong path found after them would lose their work
MR::Expected<void> sPrepareOutput( const ConsoleTask::ConsoleScenarioParams& params )
{
    auto& report = sRun().report;
    if ( auto prepared = report.prepare(); !prepared )
    {
        // nowhere to write refusal either
        report.statusPath.clear();
        return prepared;
    }
    const auto& settings = params.settings;
    const bool savesToFolder = settings.storesCase && !params.outputDirectory.empty() &&
        ( !settings.uploadResult || settings.copyUploadedToFolder );
    if ( !savesToFolder )
        return {};
    if ( auto made = ConsoleTask::makeOutputDirectory( params.outputDirectory ); !made )
        return made;
    report.markStart( params.outputDirectory );
    return {};
}

// Flags every scenario takes: --no-sign-in, and of session, which checkRunRequest refuses beside it
const std::vector<ConsoleTask::Option<ConsoleTask::RunRequest>>& sCommonOptions()
{
    static const auto options = ConsoleTask::withSessionOptions<ConsoleTask::RunRequest>(
        { { .flag = ConsoleTask::NO_SIGN_IN_FLAG,
            .key = ConsoleTask::NO_SIGN_IN_KEY,
            .on = &ConsoleTask::RunRequest::noSignIn } } );
    return options;
}

} // namespace

namespace ConsoleTask
{

const std::vector<Option<RunRequest>>& runOptions()
{
    static const std::vector<Option<RunRequest>> options = withSessionOptions<RunRequest>( {
        { .flag = "--outputDirectory",
          .path = []( RunRequest& r, const std::filesystem::path& v ) { r.params.outputDirectory = v; } },
        { .flag = "--output-directory",
          .path = []( RunRequest& r, const std::filesystem::path& v ) { r.params.outputDirectory = v; } },
        { .flag = "--out-dir",
          .path = []( RunRequest& r, const std::filesystem::path& v ) { r.params.outputDirectory = v; } },
        // kebab-case of keys, old names beside them
        { .flag = "--patient-first-name",
          .text =
              []( RunRequest& r, const std::string& v )
          {
              r.params.patientFirstName = v;
              return std::string{};
          } },
        { .flag = "--patient-first",
          .text =
              []( RunRequest& r, const std::string& v )
          {
              r.params.patientFirstName = v;
              return std::string{};
          } },
        { .flag = "--patient-last-name",
          .text =
              []( RunRequest& r, const std::string& v )
          {
              r.params.patientLastName = v;
              return std::string{};
          } },
        { .flag = "--patient-last",
          .text =
              []( RunRequest& r, const std::string& v )
          {
              r.params.patientLastName = v;
              return std::string{};
          } },
        { .flag = "--doctor-first-name",
          .text =
              []( RunRequest& r, const std::string& v )
          {
              r.params.doctorFirstName = v;
              return std::string{};
          } },
        { .flag = "--doctor-first",
          .text =
              []( RunRequest& r, const std::string& v )
          {
              r.params.doctorFirstName = v;
              return std::string{};
          } },
        { .flag = "--doctor-last-name",
          .text =
              []( RunRequest& r, const std::string& v )
          {
              r.params.doctorLastName = v;
              return std::string{};
          } },
        { .flag = "--doctor-last",
          .text =
              []( RunRequest& r, const std::string& v )
          {
              r.params.doctorLastName = v;
              return std::string{};
          } },
        { .flag = "--stop-after",
          .text =
              []( RunRequest& r, const std::string& v )
          {
              r.stopAfter = v;
              return std::string{};
          } },
        { .flag = "--case-status",
          .text =
              []( RunRequest& r, const std::string& v )
          {
              r.caseStatus = v;
              return std::string{};
          } },
    } );
    return options;
}

void findRunScenario( const int argc, char** argv, RunArgs& args )
{
    for ( int i = 1; i < argc; ++i )
    {
        const std::string_view arg = argv[i];
        std::string name;
        if ( matchesFlag( arg, "--run" ) || matchesFlag( arg, "--task" ) )
        {
            const bool task = matchesFlag( arg, "--task" );
            const auto value = takeFlagValue( argc, argv, i, task ? "--task" : "--run" );
            if ( !value )
                return;
            if ( !task )
                name = *value;
            else if ( const auto loaded = Reader::load( PathUtils::stringToPath( *value ) ) )
            {
                const Json::Value& scenario = loaded->json()["scenario"];
                name = scenario.isString() ? scenario.asString() : std::string{};
            }
        }
        else if ( sIsShortScenarioFlag( arg ) )
            name = arg.substr( 1 );
        // first named rules: takeRunArg refuses another
        if ( IConsoleScenario* const scenario = findConsoleScenario( name ) )
        {
            args.scenario = scenario;
            return;
        }
    }
}

MR::Expected<bool> takeRunArg( const int argc, char** argv, int& i, RunArgs& args )
{
    const std::string_view arg = argv[i];
    const bool shortFlag = sIsShortScenarioFlag( arg );
    if ( matchesFlag( arg, "--task" ) || matchesFlag( arg, "--run" ) || shortFlag )
    {
        const bool task = matchesFlag( arg, "--task" );
        auto value = shortFlag ? MR::Expected<std::string>( std::string( arg.substr( 1 ) ) )
                               : takeFlagValue( argc, argv, i, task ? "--task" : "--run" );
        if ( !value )
            return MR::unexpected( value.error() );
        if ( task )
        {
            args.taskPath = PathUtils::stringToPath( *value );
            args.anyGiven = true;
            return true;
        }
        if ( !args.request.scenario.empty() && args.request.scenario != *value )
            return MR::unexpected(
                fmt::format( "Use only one scenario: '{}' and '{}' were given.", args.request.scenario, *value ) );
        args.runGiven = true;
        args.request.scenario = *value;
        return true;
    }
    // not a parameter of scenario: may go beside task
    if ( const auto common = takeOption( argc, argv, i, sCommonOptions(), args.request ); !common || *common )
    {
        if ( !common )
            return MR::unexpected( common.error() );
        args.anyGiven = true;
        return true;
    }
    // what task carries instead, as flags of scenario
    if ( const auto cases = takeOption( argc, argv, i, sCaseOptions(), args.request ); !cases || *cases )
    {
        if ( !cases )
            return MR::unexpected( cases.error() );
        args.anyGiven = args.scenarioFlagGiven = true;
        return true;
    }
    if ( args.scenario )
    {
        const auto own = args.scenario->takeOption( argc, argv, i );
        if ( !own )
            return own;
        if ( *own )
        {
            args.anyGiven = args.scenarioFlagGiven = true;
            return true;
        }
        const auto settings = args.scenario->settings();
        if ( !settings.storesCase || ( !settings.runsWorkflow && matchesFlag( arg, "--stop-after" ) ) )
            return false;
    }
    // switches: there is what they turn on; left unset unless given, so no member switch of table
    if ( matchesFlag( arg, "--create-cms-case" ) || matchesFlag( arg, "--upload-result" ) )
    {
        if ( arg.find( '=' ) != std::string_view::npos )
            return MR::unexpected( std::string( arg.substr( 0, arg.find( '=' ) ) ) + " takes no value." );
        ( arg == "--create-cms-case" ? args.request.createCmsCase : args.request.uploadResult ) = true;
        args.anyGiven = args.scenarioFlagGiven = true;
        return true;
    }
    const auto option = takeOption( argc, argv, i, runOptions(), args.request );
    if ( !option )
        return MR::unexpected( option.error() );
    if ( !*option )
        return false;
    args.anyGiven = true;
    args.scenarioFlagGiven = args.scenarioFlagGiven || !( *option )->flagOnly;
    return true;
}

bool isRunAsked( const RunArgs& args )
{
    return args.runGiven || !args.taskPath.empty();
}

MR::Expected<void> finishRunArgs( RunArgs& args, const ReadHostTask& readHostTask )
{
    if ( !args.taskPath.empty() )
    {
        if ( args.scenarioFlagGiven )
        {
            const std::string error =
                "--task carries the parameters of the scenario: give them in the file, not as flags.";
            // refusal goes to report task names, as any other
            if ( auto loaded = Reader::load( args.taskPath ) )
                loaded->path( "output_status", sRun().report.statusPath );
            sRun().report.write( false, error );
            return MR::unexpected( error );
        }
        const auto loaded = sLoadTask( args.taskPath, args.request, readHostTask );
        sRun().report.caseName = args.request.params.caseName;
        if ( !loaded )
        {
            sRun().report.write( false, loaded.error() );
            return loaded;
        }
    }
    if ( sReportIsInput( sRun().report.statusPath, args ) )
    {
        const std::string path = PathUtils::pathToString( sRun().report.statusPath );
        sRun().report.statusPath.clear();
        return MR::unexpected( "output_status is an input of the run and would be replaced: " + path );
    }
    auto checked = checkRunRequest( args.request );
    if ( checked )
        checked = sPrepareOutput( args.request.params );
    if ( !checked )
        sRun().report.write( false, checked.error() );
    else if ( args.request.noSignIn )
        WebServices::turnOffWebAuthorization();
    return checked;
}

MR::Expected<void> checkRunRequest( RunRequest& request )
{
    if ( request.scenario.empty() )
        return MR::unexpected(
            std::string( "no scenario to run: give --run <scenario> or \"scenario\" in the task." ) );
    if ( !request.stopAfter.empty() )
    {
        const auto step = parseStopAfter( request.stopAfter );
        if ( !step )
            return MR::unexpected( step.error() );
        request.params.stopAfter = *step;
    }
    const IConsoleScenario* scenario = findConsoleScenario( request.scenario );
    if ( !scenario )
        return MR::unexpected(
            fmt::format(
                "Unknown scenario '{}': this application does not run it. Supported: {}.", request.scenario,
                fmt::join( consoleScenarioNames(), ", " ) ) );
    if ( const auto cases = sTakeCases( *scenario, request ); !cases )
        return cases;
    if ( const auto valid = scenario->validate( request.params ); !valid )
        return valid;
    const auto& session = request.session;
    if ( request.noSignIn &&
         !( session.email.empty() && session.refreshToken.empty() && session.accessToken.empty() &&
            session.serviceToken.empty() ) )
        return MR::unexpected( std::string( "--no-sign-in signs in nowhere: --email and the tokens are not for it." ) );
    return checkSession( session );
}

void setRunHost( RunHost host )
{
    sRun().host = std::move( host );
}

void startRun( RunRequest request )
{
    auto& run = sRun();
    if ( !run.host )
        MLHelpers::fatalError( "Console run: no host to run in" );
    IConsoleScenario* const scenario = findConsoleScenario( request.scenario );
    if ( !scenario )
        return endRun( ExitCode::WrongArguments, "unknown scenario '" + request.scenario + "'." );
    Logs::info( "Console run: scenario '{}'.", request.scenario );
    auto& params = request.params;
    if ( !params.casesRoot.empty() )
    {
        auto listed = zipCases( params.casesRoot );
        if ( !listed )
            return endRun( ExitCode::Failure, listed.error() );
        for ( auto& file : *listed )
            params.cases.push_back( { .file = std::move( file ) } );
    }
    if ( !request.noSignIn )
        if ( const auto r = sAuthorizeHeadless(); !r )
            return endRun( ExitCode::AuthorizationFailed, r.error() );
    run.context = std::make_unique<RunContext>( std::move( params ), *run.host );
    scenario->run( *run.context );
}

void endRun( const ExitCode code, const std::string& message )
{
    sRecordEnd( code, message );
    if ( sRun().host )
        sRun().host->exit( code );
}

const Json::Value& runConfig()
{
    return sRun().taskConfig;
}

std::optional<ExitCode> runExitCode()
{
    return sRun().exitCode;
}

bool runLeftHungWork()
{
    return sRun().hungWork;
}

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
