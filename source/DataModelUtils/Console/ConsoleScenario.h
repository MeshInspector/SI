#pragma once
#include "../exports.h"

// Desktop only: wasm has no command line to ask for run
#ifndef __EMSCRIPTEN__

#include "ConsoleTask.h"

#include "DataModelUtils/CaseManagementStatus.h"
#include "DataModelUtils/Workflow/WorkflowState.h"

#include "Utils/CaseType.h"

#include "MRMesh/MRExpected.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ConsoleTask
{

/// Jaw scans case is made of: local path or http(s) URL each; beside case of CMS, path of file in that case
struct JawScans
{
    std::filesystem::path upper;
    std::filesystem::path lower;
    // extension for URL, e.g. "stl"; empty -> from file name of URL
    std::string format;

    bool empty() const { return upper.empty() && lower.empty(); }
};

/// Names case made of scans is given; empty ones get defaults of run
struct CaseNames
{
    std::string caseName;
    std::string patientFirst;
    std::string patientLast;
    std::string doctorFirst;
    std::string doctorLast;
};

/// Case of run: case file, case of CMS by its id, or scans it is made of
struct CaseSource
{
    std::filesystem::path file;
    std::string cmsId;
    // alone: case is made of them; with cmsId: scans of NEW case, not given - those found in it
    JawScans scans;
    CaseNames names;

    /// Name of file without extension, id, or name case of scans is given: names case in log and report
    DATAMODELUTILS_API std::string name() const;
};

/// Status of cases run takes, others are skipped. NEW case is only scans: given ones, or those of case of CMS by its
/// card; case file is never NEW
enum class OpenStatus
{
    Any,
    New,
    InProgress,
    Done
};

/// Why case of CMS with @p cardStatus is skipped by run taking @p open; empty - it is taken
DATAMODELUTILS_API std::string skipReason( const OpenStatus open, const std::optional<std::string>& cardStatus );

/// Which cases run takes and where they go: scenario says it by default, keys of run over it
struct RunSettings
{
    OpenStatus open = OpenStatus::Any;
    // result is case itself: it is saved where output keys say, case file without them where it is
    bool storesCase = false;
    // result is files made of case: with upload_result they go into case of CMS they are made of
    bool uploadsFiles = false;
    // steps of workflow run on case: its record in CMS is made before them, as cloud AI needs, of type and with names
    // of matching service
    bool runsWorkflow = false;
    // case that is not in CMS is created there, its scans uploaded
    bool createCmsCase = false;
    // result is saved to CMS; needs case there
    bool uploadResult = false;
    // result that went to CMS is also saved into outputDirectory; scenario's own, no key sets it
    bool copyUploadedToFolder = true;
    // off unless key asks: backend that calls run charges it; counts where result goes to CMS
    bool chargeExport = false;
    // case of CMS is locked while run works on it; always where result goes to CMS
    bool lockCases = false;
    // status of result in CMS; none - see resultStatus
    std::optional<CaseManagement::CaseStatus> caseStatus;
};

/// Status result is given in CMS: @p given, or status of @p cardStatus case had; case that was NEW or had none becomes
/// IN_PROGRESS
DATAMODELUTILS_API CaseManagement::CaseStatus resultStatus(
    const std::optional<CaseManagement::CaseStatus> given, const std::optional<std::string>& cardStatus );

/// Parsed, scenario-relevant CLI inputs. Authorization and window mode are handled by the engine, not here.
struct ConsoleScenarioParams
{
    std::filesystem::path outputDirectory; // where to save results; empty -> scenario decides / nothing saved

    // card of case made of scans
    std::string patientFirstName;
    std::string patientLastName;
    std::string doctorFirstName;
    std::string doctorLastName;
    std::string caseName;
    // of case made of local scans: product type or ModelPreparation; not given - CaseManagement::productCaseType
    std::optional<Utils::CaseType> caseType;

    // case and case_id, case_ids, or scans, then *.zip of casesRoot, listed when run starts
    std::vector<CaseSource> cases;
    std::filesystem::path casesRoot;
    // of scenario, keys of run over them
    RunSettings settings;
    // Step workflow runs up to and including. Not given - last step of technical.Workflow.FastForward.Enabled on path
    // of case that runs on its own; matching-service stops after MatchTeeth
    std::optional<WorkflowType> stopAfter;

    /// Several cases asked for, by count or as folder of them
    bool manyCases() const { return !casesRoot.empty() || cases.size() > 1; }
};

/// What opening of case came to, unless it failed
struct CaseOpening
{
    // why case is not taken; empty - it is open
    std::string skipped;
};

/// Engine-provided toolbox a scenario uses to do its work and report completion. All methods run on the main thread.
class ConsoleScenarioContext
{
public:
    virtual ~ConsoleScenarioContext() = default;

    virtual const ConsoleScenarioParams& params() const = 0;

    /// Run FastForward up to and including `stopAfter`; `onDone` runs on the main thread when it finishes.
    virtual void runFastForwardUntil( WorkflowType stopAfter, std::function<void( MR::Expected<void> )> onDone ) = 0;

    /// Open @p source: case file and saved case of CMS as Open Case does; NEW case of CMS made of its scans, scans
    /// alone
    /// - case made of them in memory. Case settings do not take is skipped before lock and download. Case of CMS is
    /// locked with settings.lockCases; lock is given back by closeCase or when run ends. Asynchronous; `onDone` runs on
    /// main thread.
    virtual void openCase( const CaseSource& source, std::function<void( MR::Expected<CaseOpening> )> onDone ) = 0;

    /// What open case needs in CMS before steps of workflow: record created, or status set. Asynchronous; `onDone` runs
    /// on main thread.
    virtual void prepareCase( std::function<void( MR::Expected<void> )> onDone ) = 0;

    /// Open case created in CMS, locked, scans it is made of uploaded; one that is there already is left as it is.
    /// Asynchronous; `onDone` runs on main thread.
    virtual void createCaseInCms( std::function<void( MR::Expected<void> )> onDone ) = 0;

    /// Open case saved where settings say: to CMS - created there first if need be, set its status, charged - into
    /// outputDirectory, or into its own file. Asynchronous; `onDone` runs on main thread.
    virtual void storeResult( std::function<void( MR::Expected<void> )> onDone ) = 0;

    /// @p files made of open case put into @p folderInCase of its case of CMS; nothing without settings.uploadResult.
    /// Files stay until `onDone`. Asynchronous; `onDone` runs on main thread.
    virtual void uploadFiles(
        const std::vector<std::filesystem::path>& files, const std::filesystem::path& folderInCase,
        std::function<void( MR::Expected<void> )> onDone ) = 0;

    /// Close open case and give back lock run took on it. Asynchronous; `onDone` runs on main thread.
    virtual void closeCase( std::function<void()> onDone ) = 0;

    /// @p next once host is ready for scene to be drawn - application lets its window settle; at once without window
    virtual void afterHostSettles( std::function<void()> next ) = 0;

    /// report.json of run, written when it ends; scenario adds its own fields
    virtual Report& report() = 0;

    /// Report scenario completion - call exactly once (further calls are ignored). Ends the run.
    virtual void succeed( const std::string& message ) = 0;
    virtual void fail( const std::string& message ) = 0;
    /// Fails run with work that hangs left behind: process ends waiting neither for it nor for any teardown
    virtual void failOnHungWork( const std::string& message ) = 0;
};

/// Console auto-run scenario, made by make function application registers
class IConsoleScenario
{
public:
    virtual ~IConsoleScenario() = default;

    /// CLI name, used as `--run <name>`.
    virtual std::string name() const = 0;

    /// What run does where its keys do not say. Default: any case is opened, none is stored
    virtual RunSettings settings() const { return {}; }

    /// Validate the CLI params up front (before the viewer is launched). Default: no extra requirements.
    virtual MR::Expected<void> validate( const ConsoleScenarioParams& ) const { return {}; }

    /// Own option of scenario at argv[@p i], @p i stepping over its value; false - not its own
    virtual MR::Expected<bool> takeOption( int /*argc*/, char** /*argv*/, int& /*i*/ ) { return false; }

    /// Own keys of scenario from @p task, as its flags set them; names read go to @p known
    virtual void readTask( Reader& /*task*/, std::vector<std::string>& /*known*/ ) {}

    /// Start the scenario; complete via ctx.succeed/ctx.fail (synchronously or from an async callback).
    virtual void run( ConsoleScenarioContext& ctx ) = 0;
};

/// Scenario with options of its own: its flags and keys of task fill @p Args, which run reads
template <typename Args>
class ConsoleScenarioWithOptions : public IConsoleScenario
{
public:
    /// Flags and keys of scenario
    virtual const std::vector<Option<Args>>& options() const = 0;

    MR::Expected<bool> takeOption( int argc, char** argv, int& i ) override
    {
        const auto option = ConsoleTask::takeOption( argc, argv, i, options(), args_ );
        if ( !option )
            return MR::unexpected( option.error() );
        return *option != nullptr;
    }

    void readTask( Reader& task, std::vector<std::string>& known ) override
    {
        readOptions( task, options(), args_, known );
    }
protected:
    Args args_;
};

/// What became of one case of runOverCases
enum class CaseOutcome
{
    Ok,
    Skipped,
    Failed
};

struct CaseResult
{
    CaseResult( const CaseOutcome caseOutcome = CaseOutcome::Ok, std::string why = {} )
      : outcome( caseOutcome ), reason( std::move( why ) )
    {}

    CaseOutcome outcome;
    // why case is skipped or failed
    std::string reason;
};

struct CaseTally
{
    size_t ok = 0;
    size_t skipped = 0;
    size_t failed = 0;
    // reason of first one, with name of case
    std::string firstSkipped;
    std::string firstFailed;
    // reason of failed one, without name
    std::string failedReason;
    // left by stopAfterCase
    size_t notStarted = 0;
};

/// What run comes to when it skipped every case
enum class AllSkipped
{
    Fails,
    Succeeds
};

/// Result of run over cases, one rule for every scenario: any failed case fails it, only case with its own error, and
/// so does any case not started
DATAMODELUTILS_API MR::Expected<void> resultOfCases(
    const CaseTally& tally, const AllSkipped allSkipped = AllSkipped::Fails );

/// Work on one case of runOverCases, on main thread: @p opened is error of opening if case did not open. Calls
/// @p done once
using CaseWork = std::function<void(
    const CaseSource& source, const MR::Expected<void>& opened, std::function<void( CaseResult )> done )>;

/// Each case of params().cases in turn: opened by @p ctx, @p work done on it, closed, lock of run given back. Case
/// @p ctx skips is not given to @p work. Counts and result of each of several cases go to report. @p onEnd gets counts
/// once all are done
DATAMODELUTILS_API void runOverCases(
    ConsoleScenarioContext& ctx, CaseWork work, std::function<void( const CaseTally& )> onEnd );

/// Where runOverCases is
struct CaseInWork
{
    std::string name;
    size_t done = 0;
    size_t total = 0;
};

/// From any thread; empty while no case is in work: before first one and after last
DATAMODELUTILS_API std::optional<CaseInWork> caseInWork();

/// From any thread: case in work is finished as usual, no other is started, and run fails if any is left
DATAMODELUTILS_API void stopAfterCase();

/// Whether open case can be worked on, asked before anything is written to CMS
using CaseCheck = std::function<MR::Expected<void>()>;
/// Action of scenario on open case, on main thread; calls @p done once
using CaseAction = std::function<void( const CaseSource& source, std::function<void( MR::Expected<void> )> done )>;

/// Whole run: each case opened, checked, prepared, @p action done on it, result stored as settings say, closed. Fails
/// if any case failed or none was taken; only case fails with its own error. @p check may be empty
DATAMODELUTILS_API void workOnCases(
    ConsoleScenarioContext& ctx, CaseCheck check, CaseAction action,
    std::function<void( const MR::Expected<void>& )> onEnd );

/// fast-forward: steps of technical.Workflow.FastForward.Enabled that run on their own, up to stop_after if given
DATAMODELUTILS_API std::unique_ptr<IConsoleScenario> makeFastForwardScenario();
/// matching-service: fast-forward to MatchTeeth, case created in CMS and result saved there unless task says otherwise
DATAMODELUTILS_API std::unique_ptr<IConsoleScenario> makeMatchingServiceScenario();

/// Modes: case made of NEW one, case filled from files, case reset, ML export, staging collision report, alveolar
/// discrepancy of cases
DATAMODELUTILS_API std::unique_ptr<IConsoleScenario> makeNewScenario();
DATAMODELUTILS_API std::unique_ptr<IConsoleScenario> makeOpenScenario();
DATAMODELUTILS_API std::unique_ptr<IConsoleScenario> makeResetScenario();
DATAMODELUTILS_API std::unique_ptr<IConsoleScenario> makeSaveScenario();
DATAMODELUTILS_API std::unique_ptr<IConsoleScenario> makeCollisionsScenario();
DATAMODELUTILS_API std::unique_ptr<IConsoleScenario> makeAlveolarStatsScenario();
/// export-cases: each case into output_directory as it is
DATAMODELUTILS_API std::unique_ptr<IConsoleScenario> makeExportCasesScenario();
/// import-cases: each case into CMS of account, IN_PROGRESS
DATAMODELUTILS_API std::unique_ptr<IConsoleScenario> makeImportCasesScenario();

/// Scenario registry of application, filled at its start; scenario it did not register is unknown to it
DATAMODELUTILS_API void registerConsoleScenario( std::unique_ptr<IConsoleScenario> scenario );
DATAMODELUTILS_API IConsoleScenario* findConsoleScenario( const std::string& name );
DATAMODELUTILS_API std::vector<std::string> consoleScenarioNames();

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
