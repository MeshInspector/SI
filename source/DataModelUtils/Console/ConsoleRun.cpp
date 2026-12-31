// Desktop only: wasm has no command line to ask for run
#ifndef __EMSCRIPTEN__

#include "ConsoleRun.h"

#include "CaseConsoleOps.h"

#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/WebServices/CMSCommunication.h"
#include "DataModelUtils/Workflow/WorkflowAvailability.h"
#include "DataModelUtils/Workflow/WorkflowState.h"

#include "DentalGeometry/GingivaData.h"

#include "DataModel/Case.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/Event.h"
#include "DataModel/JawPair.h"
#include "DataModel/ToothChart.h"
#include "DataModel/TreatmentPlanStrategy.h"

#include "Settings/global_config.h"
#include "Utils/CaseType.h"
#include "Utils/FatalErrors.h"
#include "Utils/Logs.h"
#include "Utils/PathUtils.h"
#include "Utils/StringUtils.h"
#include "Utils/TaskLoopTimer.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <fmt/ranges.h>
#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <ctime>
#include <functional>
#include <memory>
#include <set>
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

// Address of file alone: query is of no use in message
std::string sUrlWithoutQuery( const std::string& url )
{
    return url.substr( 0, url.find( '?' ) );
}

// Extension (with leading dot) from file name of URL, query string ignored; empty if there is none
std::string sUrlFileExtension( const std::string& url )
{
    const std::string address = sUrlWithoutQuery( url );
    const auto slash = address.find_last_of( '/' );
    const std::string name = slash == std::string::npos ? address : address.substr( slash + 1 );
    const auto dot = name.find_last_of( '.' );
    if ( dot == std::string::npos || dot + 1 >= name.size() )
        return {};
    return name.substr( dot );
}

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

MR::Expected<void> sMakeOutputDirectory( const std::filesystem::path& dir )
{
    std::error_code ec;
    std::filesystem::create_directories( dir, ec );
    if ( ec )
        return MR::unexpected(
            "cannot create output directory " + PathUtils::pathToString( dir ) + ": " +
            MR::systemToUtf8( ec.message() ) );
    return {};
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
        { .flag = "--case-type",
          .text =
              []( Request& r, const std::string& v )
          {
              r.caseType = v;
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

// Name and type of case, keys of every scenario; names read go to @p known
void sLoadCaseName( ConsoleTask::Reader& task, ConsoleTask::RunRequest& req, std::vector<std::string>& known )
{
    req.params.caseName = sLoadName( task, "caseName", "case_name" );
    req.caseType = sLoadName( task, "caseType", "case_type" );
    known.insert( known.end(), { "caseName", "case_name", "caseType", "case_type" } );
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

MR::Expected<ConsoleTask::CaseOpening> sOpening( const MR::Expected<void>& opened )
{
    if ( !opened )
        return MR::unexpected( opened.error() );
    return ConsoleTask::CaseOpening{};
}

// Context of scenario, owned for whole run; works on main thread of host
class RunContext : public ConsoleTask::ConsoleScenarioContext
{
public:
    RunContext( ConsoleTask::ConsoleScenarioParams params, const ConsoleTask::RunHost& host )
      : params_( std::move( params ) ), host_( host )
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
        if ( !cmsCloudId_.empty() )
            return onDone( {} );
        if ( !DataModel::isCaseOpened() )
            return onDone( MR::unexpected( std::string( "no opened case to create in CMS" ) ) );
        if ( params_.settings.runsWorkflow )
            nameCaseOfWorkflow_();
        // worker reads its own copy of card, object of scene, which clone() makes
        const auto metadata =
            std::dynamic_pointer_cast<DataModel::CaseMetadata>( DataModel::Case::instance().getCaseMetadata().clone() );
        Threading::runInBackground(
            [metadata]() { return createLockedRecord_( *metadata ); },
            [this, onDone = std::move( onDone )]( const MR::Expected<std::string>& created )
            {
                if ( !created )
                    return onDone( MR::unexpected( "CMS case creation failed: " + created.error() ) );
                onRecordCreated_( *created );
                // without its scans case in CMS is incomplete
                uploadCaseScansToCms_( onDone );
            } );
    }

    void openCase(
        const ConsoleTask::CaseSource& source,
        std::function<void( MR::Expected<ConsoleTask::CaseOpening> )> onDone ) override
    {
        isCaseFile_ = !source.file.empty();
        if ( source.cmsId.empty() && !source.scans.empty() )
            return createCaseFromScans_(
                source,
                [onDone = std::move( onDone )]( const MR::Expected<void>& made ) { onDone( sOpening( made ) ); } );
        if ( source.cmsId.empty() )
        {
            if ( params_.settings.open == ConsoleTask::OpenStatus::New )
                return onDone( ConsoleTask::CaseOpening{ .skipped = "case file is a case already created" } );
            const auto opened = ConsoleTask::openCaseSync( source.file );
            continuedSavedCase_ = opened.has_value();
            return onDone( sOpening( opened ) );
        }
        // every request to CMS - case card, lock, scans - is waited for off main thread
        Threading::runInBackground(
            [source, settings = params_.settings]() { return openCmsCase_( source, settings ); },
            [this, cloudId = source.cmsId, onDone = std::move( onDone )]( const OpenedCmsCase& res )
            { onDone( onCmsCaseOpened_( cloudId, res ) ); } );
    }

    void uploadFiles(
        const std::vector<std::filesystem::path>& files, const std::filesystem::path& folderInCase,
        std::function<void( MR::Expected<void> )> onDone ) override
    {
        if ( !params_.settings.uploadResult )
            return onDone( {} );
        std::vector<CaseManagement::SaveFileData> filesData;
        for ( const auto& file : files )
            filesData.push_back(
                { .path = file,
                  .pathOnServer = PathUtils::pathToString( folderInCase / file.filename() ),
                  .allowDeleteSourceFile = false } );
        saveFilesToCms_( std::move( filesData ), "file", std::move( onDone ) );
    }

    void closeCase( std::function<void()> onDone ) override
    {
        if ( DataModel::isCaseOpened() )
            CaseManagement::closeCase( false );
        ConsoleTask::dropCaseCache();
        cmsCloudId_.clear();
        cardStatus_.reset();
        continuedSavedCase_ = false;
        resolvedUpper_.clear();
        resolvedLower_.clear();
        if ( heldLock_.empty() )
            return onDone();
        Threading::runInBackground(
            [cloudId = heldLock_]()
            {
                if ( const auto r = WebServices::unlockCase( cloudId ); !r )
                    Logs::warn( "Console run: unlockCase failed for {}: {}", cloudId, r.error() );
                return true;
            },
            [this, onDone = std::move( onDone )]( bool )
            {
                heldLock_.clear();
                onDone();
            } );
    }

    void prepareCase( std::function<void( MR::Expected<void> )> onDone ) override
    {
        const auto& settings = params_.settings;
        if ( !settings.runsWorkflow )
            return onDone( {} );
        // before workflow: cloud AI of its steps is asked about case stored in cloud
        if ( cmsCloudId_.empty() )
            return needsRecord_() ? createCaseInCms( std::move( onDone ) ) : onDone( {} );
        // case continued keeps its status, as one opened in window does
        if ( continuedSavedCase_ )
            return onDone( {} );
        // NEW case keeps type of its card, as one opened in window: its revision is of type its steps go by
        if ( !settings.uploadResult )
            return onDone( {} );
        setCmsCaseInProgress_( std::move( onDone ) );
    }

    void storeResult( std::function<void( MR::Expected<void> )> onDone ) override
    {
        if ( !params_.settings.storesCase )
            return onDone( {} );
        if ( !cmsCloudId_.empty() || !needsRecord_() )
            return saveResult_( onDone );
        createCaseInCms(
            [this, onDone = std::move( onDone )]( const MR::Expected<void>& created )
            {
                if ( !created )
                    return onDone( created );
                saveResult_( onDone );
            } );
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
    // Whether case not in CMS is created there: case file goes only with its result
    bool needsRecord_() const
    {
        return params_.settings.createCmsCase && ( params_.settings.uploadResult || !isCaseFile_ );
    }

    // Case of workflow made of scans has names of matching service where run gives none. Its type is kept: of case
    // file, or productCaseType of one made of scans; charge alone is ModelPreparation
    void nameCaseOfWorkflow_()
    {
        auto& theCase = DataModel::Case::instance();
        if ( isCaseFile_ )
            return;
        theCase.setCaseName( params_.caseName.empty() ? sCurrentDateString() : params_.caseName );
        theCase.setPatientFirstName( params_.patientFirstName.empty() ? "MATCHING" : params_.patientFirstName );
        theCase.setPatientLastName( params_.patientLastName.empty() ? "SERVICE" : params_.patientLastName );
    }

    // Worker: id of case created in CMS; locked before files and result go to it
    static MR::Expected<std::string> createLockedRecord_( const DataModel::CaseMetadata& metadata )
    {
        const auto created = WebServices::createCase( metadata );
        if ( !created )
            return MR::unexpected( "createCase failed: " + created.error() );
        if ( created->code.empty() )
            return MR::unexpected( std::string( "createCase answered no case id" ) );
        if ( const auto locked = WebServices::lockCase( created->code ); !locked )
            return MR::unexpected( fmt::format( "lockCase failed for {}: {}", created->code, locked.error() ) );
        return created->code;
    }

    // Main thread: open case becomes one created in CMS
    void onRecordCreated_( const std::string& cloudId )
    {
        auto& theCase = DataModel::Case::instance();
        theCase.invalidateCaseFolder();
        theCase.setCaseFileName(
            DataModel::composeCaseFileNameForCMSWithExtension( cloudId, DataModel::CaseFileType::Default ) );
        theCase.setCloudCMSId( cloudId );
        theCase.setCaseStatus( CaseManagement::getCaseStatusAsString( CaseManagement::CaseStatus::IN_PROGRESS ) );
        heldLock_ = cloudId;
        setCmsCase_( cloudId );
        Logs::info( "Console run: created CMS case {}, locked.", cloudId );
    }

    // Open case is @p cloudId of CMS: report tells it whatever run ends with
    void setCmsCase_( const std::string& cloudId )
    {
        cmsCloudId_ = cloudId;
        sRun().report.fields["case_id"] = cloudId;
    }

    // as before: status that could not be set does not stop run
    void setCmsCaseInProgress_( std::function<void( MR::Expected<void> )> onDone )
    {
        Threading::runInBackground(
            [cloudId = cmsCloudId_]()
            {
                if ( const auto r = WebServices::setCaseStatus(
                         cloudId, CaseManagement::getCaseStatusAsString( CaseManagement::CaseStatus::IN_PROGRESS ) );
                     !r )
                    Logs::warn( "Console run: setCaseStatus IN_PROGRESS failed for {}: {}", cloudId, r.error() );
                return true;
            },
            [onDone = std::move( onDone )]( bool ) { onDone( {} ); } );
    }

    void uploadCaseScansToCms_( std::function<void( MR::Expected<void> )> onDone )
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
        // scans stay where run keeps them (resolvedUpper_ / resolvedLower_, its scanTmp_) until it ends
        saveFilesToCms_( std::move( filesData ), "scan", onDone );
    }

    // @p what files are, for error
    static void saveFilesToCms_(
        std::vector<CaseManagement::SaveFileData> files, const std::string& what,
        std::function<void( MR::Expected<void> )> onDone )
    {
        Threading::runInBackground(
            [files = std::move( files )]() { return CaseManagement::saveFilesToCaseSync( files ); },
            [what, onDone = std::move( onDone )]( const MR::Expected<void>& saved )
            {
                if ( !onDone )
                    return;
                if ( !saved )
                    return onDone( MR::unexpected( what + " upload to CMS failed: " + saved.error() ) );
                onDone( {} );
            } );
    }

    // Open case into its case of CMS: saved, set its status, charged if asked
    void saveToCms_( std::function<void( MR::Expected<void> )> onDone )
    {
        // CMS bills case as case type workflow creates it with; done, lock of run is given back, failed, it may still
        // be locked with nobody to retry - closeCase releases it then. Lock run did not take stays
        const auto& settings = params_.settings;
        Threading::runInBackground(
            [chargeExport = settings.chargeExport,
             caseStatus = ConsoleTask::resultStatus( settings.caseStatus, cardStatus_ ), cloudId = cmsCloudId_,
             unlock = !heldLock_.empty() && heldLock_ == cmsCloudId_]() -> MR::Expected<std::string>
            {
                // run ends with case: nothing is left to need permissions charge changes
                if ( const auto r = CaseManagement::completeCaseInCmsSync(
                         chargeExport ? std::optional( Utils::CaseType::ModelPreparation ) : std::nullopt, caseStatus,
                         unlock, /*updatePermissions=*/false );
                     !r )
                    return MR::unexpected( r.error() );
                return resultUrl_( cloudId );
            },
            [this, onDone = std::move( onDone )]( const MR::Expected<std::string>& saved )
            {
                if ( !saved )
                    return onDone( MR::unexpected( saved.error() ) );
                if ( heldLock_ == cmsCloudId_ )
                    heldLock_.clear();
                if ( !saved->empty() )
                    sRun().report.fields["output_url"] = *saved;
                onDone( {} );
            } );
    }

    // Worker, best-effort: presigned download URL of saved case .zip (already on S3 via CMS), so caller fetches result
    // without separate authorized CMS request; empty if there is none
    static std::string resultUrl_( const std::string& cloudId )
    {
        // saved case file follows CMS name convention: its presigned URL is fetched by name
        const auto caseFileName = PathUtils::pathToString(
            DataModel::composeCaseFileNameForCMSWithExtension( cloudId, DataModel::CaseFileType::Default ) );
        const auto data = WebServices::getFilesDataFromServer( cloudId, { caseFileName }, /*ignoreLock=*/false );
        if ( !data )
        {
            Logs::warn( "Console run: could not get presigned URL for {}: {}", caseFileName, data.error() );
            return {};
        }
        if ( data->empty() )
        {
            Logs::warn( "Console run: no data returned for case file {}", caseFileName );
            return {};
        }
        return data->front().url;
    }

    // Case and its preview for viewer into @p dir
    MR::Expected<void> saveCase_( const std::filesystem::path& dir )
    {
        if ( const auto made = sMakeOutputDirectory( dir ); !made )
            return made;

        auto& theCase = DataModel::Case::instance();
        theCase.setCaseFolder( std::filesystem::absolute( dir ) );

        const auto zipPath = dir /
            DataModel::composeCaseFileNameWithExtension( theCase.getCaseFileName(), DataModel::CaseFileType::Default );
        // cases of several folders may share name; case of letters is not told apart on Windows
        std::string savedName = PathUtils::pathToString( zipPath.filename() );
        Utils::Strings::toLowerAsciiInPlace( savedName );
        if ( savedFiles_.contains( savedName ) )
            return MR::unexpected(
                "output directory already has " + PathUtils::pathToString( zipPath.filename() ) +
                " of another case of this run" );
        if ( const auto r = theCase.save( zipPath ); !r )
            return MR::unexpected( "saving case failed: " + r.error() );
        Logs::info( "Console run: saved case to {}", PathUtils::pathToString( zipPath ) );
        savedFiles_.insert( savedName );

        // case only made has no setup to show
        if ( params_.settings.open == ConsoleTask::OpenStatus::New )
            return {};

        const auto otpsPath = dir /
            DataModel::composeCaseFileNameWithExtension(
                                  theCase.getCaseFileName(), DataModel::CaseFileType::PreviewDoctor );
        const auto revisions = DataModel::revisionsForViewerPreview();
        // as saving in application does: run stopped before teeth are matched has no setup for viewer
        if ( !revisions )
        {
            Logs::warn( "Console run: no viewer preview saved: {}", revisions.error() );
            sRun().report.addWarning( "no viewer preview: the case has no setup ready for the viewer" );
            return {};
        }
        const StageGingivaBuildersForPrintOtp stageGingivaBuilders( *revisions );
        if ( const auto r = theCase.savePreview( otpsPath, *revisions ); !r )
            return MR::unexpected( "saving preview failed: " + r.error() );
        Logs::info( "Console run: saved preview to {}", PathUtils::pathToString( otpsPath ) );
        return {};
    }

    void saveResult_( const std::function<void( MR::Expected<void> )>& onDone )
    {
        const auto& folder = params_.outputDirectory;
        if ( !params_.settings.uploadResult )
        {
            if ( folder.empty() && isCaseFile_ )
                return onDone( ConsoleTask::saveOpenedCaseLocally() );
            return onDone( saveToOutputDirectory_() );
        }
        if ( !params_.settings.copyUploadedToFolder || folder.empty() )
            return saveToCms_( onDone );

        // folder is made before case goes to CMS: failing on it afterwards would report error of run that has
        // set case status and charged it already
        if ( auto made = sMakeOutputDirectory( folder ); !made )
            return onDone( std::move( made ) );
        // to CMS first: saving into folder moves case folder there
        saveToCms_(
            [this, onDone]( MR::Expected<void> uploaded )
            {
                if ( !uploaded )
                    return onDone( std::move( uploaded ) );
                // case is in CMS, charged if asked: run has succeeded, and error told now would have caller
                // run it, and pay for it, again. Copy that could not be written is warning of report
                if ( const auto saved = saveToOutputDirectory_(); !saved )
                {
                    const std::string warning =
                        "result is in CMS, its copy in output directory failed: " + saved.error();
                    Logs::warn( "Console run: {}", warning );
                    sRun().report.addWarning( warning );
                }
                onDone( {} );
            } );
    }

    // nothing to do without output directory
    MR::Expected<void> saveToOutputDirectory_()
    {
        return params_.outputDirectory.empty() ? MR::Expected<void>{} : saveCase_( params_.outputDirectory );
    }

    // Case in memory, made of scans of @p source: URL is downloaded first, off main thread
    void createCaseFromScans_( const ConsoleTask::CaseSource& source, std::function<void( MR::Expected<void> )> onDone )
    {
        resolveScanInputsAsync_(
            source.scans,
            [this, source, onDone = std::move( onDone )]( MR::Expected<void> made )
            {
                if ( made )
                    made = createCaseFromLocalScans_( source );
                if ( !made )
                    return onDone( MR::unexpected( "case creation failed: " + made.error() ) );
                onDone( {} );
            } );
    }

    // In-memory case from already resolved local scan paths (resolvedUpper_/resolvedLower_)
    MR::Expected<void> createCaseFromLocalScans_( const ConsoleTask::CaseSource& source )
    {
        const ConsoleTask::CaseNames& names = source.names;
        // case is of type caseType asked, else as New Case preselects it; its scans and revision of product type,
        // productCaseType of ModelPreparation
        const Utils::CaseType productType = CaseManagement::productCaseType( params_.caseType );
        const Utils::CaseType caseType = params_.caseType.value_or( productType );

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
            productType, resolvedUpper_, resolvedLower_, cleanUp.applyByDefault, cleanUp, {} );
        if ( !prepared )
            return MR::unexpected( prepared.error() );

        const std::string caseName = source.name();
        DataModel::CaseMetadata caseMetadata;
        caseMetadata.caseName = caseName;
        caseMetadata.caseType = caseType;
        caseMetadata.patientFirstName = names.patientFirst.empty() ? "Console" : names.patientFirst;
        caseMetadata.patientLastName = names.patientLast.empty() ? "Run" : names.patientLast;
        caseMetadata.doctorFirstName = names.doctorFirst;
        caseMetadata.doctorLastName = names.doctorLast;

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
    void resolveScanInputsAsync_( const ConsoleTask::JawScans& scans, std::function<void( MR::Expected<void> )> onDone )
    {
        resolveOneScanAsync_(
            scans.upper, scans.format, "upper", &resolvedUpper_,
            [this, scans, onDone = std::move( onDone )]( MR::Expected<void> rUpper ) mutable
            {
                if ( !rUpper )
                    onDone( std::move( rUpper ) );
                else
                    resolveOneScanAsync_( scans.lower, scans.format, "lower", &resolvedLower_, std::move( onDone ) );
            } );
    }

    // Local path -> stored as is; http(s) URL -> downloaded on worker (extension: --scan-format, else from URL)
    void resolveOneScanAsync_(
        const std::filesystem::path& input, const std::string& format, const std::string& label,
        std::filesystem::path* const out, std::function<void( MR::Expected<void> )> onDone )
    {
        if ( input.empty() )
            return onDone( {} );

        const std::string s = input.string();
        if ( !ConsoleTask::isUrl( s ) )
        {
            *out = input;
            return onDone( {} );
        }

        std::string ext = format.empty() ? sUrlFileExtension( s ) : format;
        if ( ext.empty() )
            return onDone(
                MR::unexpected(
                    "cannot determine format of the " + label + " scan URL '" + sUrlWithoutQuery( s ) +
                    "': pass --scan-format <ext> or use a URL whose file name has an extension" ) );
        if ( ext.front() != '.' )
            ext = '.' + ext;

        if ( !scanTmp_ )
            scanTmp_ = std::make_unique<MR::UniqueTemporaryFolder>();
        if ( !*scanTmp_ )
            return onDone(
                MR::unexpected( std::string( "failed to create a temporary folder for downloaded scans" ) ) );

        const std::filesystem::path dst = *scanTmp_ / ( label + ext );
        Logs::info( "Console run: downloading {} scan to {}", label, PathUtils::pathToString( dst ) );

        // downloaded on worker and waited for there, not answered by MR::WebRequest through command loop; result
        // comes back through main thread of host
        WebServices::DownloadParams params;
        params.url = s;
        params.filePath = dst;
        Threading::runInBackground(
            [params]() { return WebServices::downloadFileSync( params ); },
            [s, label, dst, out, onDone = std::move( onDone )]( MR::Expected<void> downloaded )
            {
                if ( !downloaded )
                    return onDone(
                        MR::unexpected( "failed to download the " + label + " scan: " + downloaded.error() ) );
                std::error_code ec;
                if ( !std::filesystem::exists( dst, ec ) || std::filesystem::file_size( dst, ec ) == 0 )
                    return onDone(
                        MR::unexpected( "downloaded " + label + " scan is empty: " + sUrlWithoutQuery( s ) ) );
                *out = dst;
                onDone( {} );
            } );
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
        sRecordEnd( code, message );
        // safety net: lock run took is given back whatever it ended with
        if ( !heldLock_.empty() )
        {
            if ( const auto r = WebServices::unlockCase( heldLock_ ); !r )
                Logs::warn( "Console run: unlockCase failed for {}: {}", heldLock_, r.error() );
            heldLock_.clear();
        }
        // work left behind may still hold case; its lock is given back above, one run did not take stays
        if ( DataModel::isCaseOpened() && !sRun().hungWork )
            CaseManagement::closeCase( false );
        host_.exit( code );
    }

    // What opening CMS case in background came to: locked tells main thread there is lock to release
    struct OpenedCmsCase
    {
        std::string error;
        // why run does not take it; nothing is locked or downloaded then
        std::string skipped;
        // of its card
        std::optional<std::string> status;
        // by this run
        bool locked = false;
        // case did not open, and lock account held before is still there
        bool lockedBefore = false;
        // NEW case, made of its scans; else saved one continued
        bool madeOfScans = false;
    };

    // Worker: case of CMS as Open Case opens it - saved one continued, NEW one made of its scans
    static OpenedCmsCase openCmsCase_( const ConsoleTask::CaseSource& source, const ConsoleTask::RunSettings& settings )
    {
        const std::string& cloudId = source.cmsId;
        OpenedCmsCase res;
        const auto caseInfo = WebServices::getCaseInfo( cloudId );
        if ( !caseInfo )
        {
            res.error = "cannot read CMS case " + cloudId + ": " + caseInfo.error();
            return res;
        }
        if ( auto skipped = ConsoleTask::skipReason( settings.open, caseInfo->status ); !skipped.empty() )
            res.skipped = std::move( skipped );
        else if ( CaseManagement::isNewCase( caseInfo->status ) )
            res = makeNewCaseOfScans_( *caseInfo, settings, source.scans );
        else
            res = openSavedCase_( *caseInfo, settings.lockCases, !source.scans.empty() );
        res.status = caseInfo->status;
        return res;
    }

    // Worker: case made of scans of NEW case of CMS, locked with lockCases; nothing is written to CMS
    static OpenedCmsCase makeNewCaseOfScans_(
        const WebServices::CaseDataResult& caseInfo, const ConsoleTask::RunSettings& settings,
        const ConsoleTask::JawScans& scans )
    {
        OpenedCmsCase res;
        res.madeOfScans = true;
        if ( settings.lockCases )
        {
            const auto lockTaken = CaseManagement::lockCaseSync( caseInfo.code );
            if ( !lockTaken )
            {
                res.error = "lockCase failed: " + lockTaken.error();
                return res;
            }
            res.locked = *lockTaken;
            res.lockedBefore = !res.locked;
            if ( res.lockedBefore )
                Logs::warn( "Console run: CMS case {} is already locked by this account.", caseInfo.code );
        }
        // made as Open Case makes it: of type of its card, its revision of product type productCaseType gives.
        // Search by name may take input of AI job in case for scan
        const auto opened = scans.empty() ? CaseManagement::openNewCaseFromScansOnServerSync( caseInfo )
                                          : CaseManagement::createCaseFromScansOnServerSync(
                                                { .caseInfo = caseInfo,
                                                  .upperScan = PathUtils::pathToString( scans.upper ),
                                                  .lowerScan = PathUtils::pathToString( scans.lower ) } );
        if ( !opened )
            res.error = "opening CMS case failed: " + opened.error();
        return res;
    }

    // Main thread: lock is kept even when case did not open, finish_ gives it back. Lock account already held
    // stays, but for run of workflow: it takes over one left by run that died
    MR::Expected<ConsoleTask::CaseOpening> onCmsCaseOpened_( const std::string& cloudId, const OpenedCmsCase& res )
    {
        if ( !res.skipped.empty() )
            return ConsoleTask::CaseOpening{ .skipped = res.skipped };
        const auto& settings = params_.settings;
        const bool lockIsOfRun = settings.lockCases && settings.runsWorkflow;
        if ( res.locked || ( res.lockedBefore && lockIsOfRun ) )
            heldLock_ = cloudId;
        if ( !res.error.empty() )
            return MR::unexpected( res.error );
        if ( lockIsOfRun )
            heldLock_ = cloudId;
        setCmsCase_( cloudId );
        cardStatus_ = res.status;
        continuedSavedCase_ = !res.madeOfScans;
        Logs::info( "Console run: opened {}CMS case {}.", continuedSavedCase_ ? "saved " : "", cloudId );
        return ConsoleTask::CaseOpening{};
    }

    // Worker: case saved in CMS opened as in window - its file, revisions of others merged; with @p lock locked and
    // merge saved, without it nothing written to CMS
    static OpenedCmsCase openSavedCase_(
        const WebServices::CaseDataResult& caseInfo, const bool lock, const bool scansGiven )
    {
        OpenedCmsCase res;
        const std::string status = caseInfo.status.value_or( "" );
        if ( scansGiven )
        {
            res.error = fmt::format(
                "CMS case {} is {}: its saved case is continued, scans are only for a NEW one.", caseInfo.code,
                status );
            return res;
        }
        const auto opened = CaseManagement::openCaseFromServerSync( { .desc = caseInfo, .ignoreLock = !lock } );
        if ( !opened )
        {
            res.error = fmt::format(
                "CMS case {} is {}, its saved case did not open: {}", caseInfo.code, status, opened.error() );
            // opening gave back only lock it took
            res.lockedBefore = lock && CaseManagement::isLockedByThisAccount( caseInfo );
            return res;
        }
        res.locked = opened->locked;
        if ( !opened->warning.empty() )
            Logs::warn( "Console run: opening CMS case {}: {}", caseInfo.code, opened->warning );
        return res;
    }

    ConsoleTask::ConsoleScenarioParams params_;
    // open case came as file: without output keys it is saved there
    bool isCaseFile_ = false;
    // names of case files this run saved into outputDirectory, in lower case
    std::set<std::string> savedFiles_;
    // case was saved, not made of scans: its status and type are kept
    bool continuedSavedCase_ = false;
    // status open case of CMS had in its card
    std::optional<std::string> cardStatus_;
    // main thread every result of worker comes back to, pause before steps, exit
    const ConsoleTask::RunHost host_;
    WorkflowType ffStopAfter_ = WorkflowType::MatchTeeth;
    std::function<void( MR::Expected<void> )> onFfDone_;
    bool done_ = false;
    bool workflowAsked_ = false;
    // case of CMS open case is, result of run goes to
    std::string cmsCloudId_;
    // case of CMS run locked: given back by closeCase, by saving case to CMS or when run ends
    std::string heldLock_;
    // URL scans are downloaded into scanTmp_; resolvedUpper_/resolvedLower_ are local paths fed to pipeline
    std::unique_ptr<MR::UniqueTemporaryFolder> scanTmp_;
    std::filesystem::path resolvedUpper_;
    std::filesystem::path resolvedLower_;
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
    // with no case at all, error is that none is given
    if ( !request.caseType.empty() && ( !request.scans.empty() || files || !ids->empty() ) )
    {
        if ( request.scans.empty() || !ids->empty() )
            return MR::unexpected(
                name +
                ": caseType is of a case made of local scans: a case of the CMS and a case file have their own." );
        const auto type = Utils::getCaseTypeByString( request.caseType );
        // ModelPreparation, as card of service, makes revision of productCaseType; Braces: product no application
        // makes case of
        if ( !type || *type == Utils::CaseType::Braces ||
             !( Utils::isProductCaseType( *type ) || *type == Utils::CaseType::ModelPreparation ) )
            return MR::unexpected(
                fmt::format(
                    "{}: caseType '{}' is not a type of case: give Orthodontical, Retainer, Veneer, Nightguards or "
                    "ModelPreparation.",
                    name, request.caseType ) );
        params.caseType = *type;
    }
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
    if ( auto made = sMakeOutputDirectory( params.outputDirectory ); !made )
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
