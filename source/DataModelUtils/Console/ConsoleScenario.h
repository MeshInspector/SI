#pragma once
#include "../exports.h"

// Desktop only: wasm has no command line to ask for run
#ifndef __EMSCRIPTEN__

#include "ConsoleTask.h"

#include "DataModelUtils/Workflow/WorkflowState.h"

#include "MRMesh/MRExpected.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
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

/// How many cases scenario works on
enum class CaseCount
{
    None,
    One,
    Many
};

/// Cases scenario takes, as it declares them: keys of run are checked against it before any work, context opens them
struct CaseInput
{
    CaseCount count = CaseCount::None;
    // sources taken: case file, case of CMS, scans
    bool files = true;
    bool cms = true;
    bool scans = true;
    // changes case of CMS: it is always locked
    bool writesToCms = false;
    // case made of scans is refused: scans, and NEW case of CMS, which has no saved case; so is one case opened
    // without teeth, of many scenario skips it
    bool needsTeeth = false;
};

/// Parsed, scenario-relevant CLI inputs. Authorization and window mode are handled by the engine, not here.
struct ConsoleScenarioParams
{
    std::filesystem::path outputDirectory; // where to save results; empty -> scenario decides / nothing saved

    // CMS export (MatchingService) metadata. Empty fields fall back to defaults (MATCHING / SERVICE / current date).
    std::string patientFirstName;
    std::string patientLastName;
    std::string caseName;

    // case and case_id, case_ids, or scans, then *.zip of casesRoot, listed when run starts
    std::vector<CaseSource> cases;
    std::filesystem::path casesRoot;
    // case of CMS is locked while run works on it: scenario writes to CMS, or lock_case asks
    bool lockCases = false;
    // Step workflow runs up to and including. Not given - last step of technical.Workflow.FastForward.Enabled on path
    // of case that runs on its own; matching-service stops after MatchTeeth
    std::optional<WorkflowType> stopAfter;
    // false for a caller that charges the run itself; counts where result goes to CMS
    bool chargeExport = true;
    // status result saved to CMS is set to: IN_PROGRESS for case whose work goes on in a later run
    CaseManagement::CaseStatus caseStatus = CaseManagement::CaseStatus::DONE;
    // Case made of scans is created in CMS, scans uploaded, before workflow - cloud AI that takes only a case stored
    // in cloud needs it. Case of CMS is there already. Not given - as scenario does by itself:
    // matching-service creates it, fast-forward does not
    std::optional<bool> createCmsCase;
    // Result is saved to CMS and case set caseStatus; needs case in CMS. Not given - as scenario does by itself:
    // matching-service saves it there, fast-forward does not
    std::optional<bool> uploadResult;
};

/// Where case of a run lives and where its result goes, once what was not given is taken from the scenario
struct ConsoleCaseStorage
{
    bool createCmsCase = false;
    bool uploadResult = false;
    // result that went to CMS is also saved into outputDirectory; scenario's own, task does not set it
    bool copyUploadedToFolder = true;
};

/// Engine-provided toolbox a scenario uses to do its work and report completion. All methods run on the main thread.
class ConsoleScenarioContext
{
public:
    virtual ~ConsoleScenarioContext() = default;

    virtual const ConsoleScenarioParams& params() const = 0;

    /// Run FastForward up to and including `stopAfter`; `onDone` runs on the main thread when it finishes.
    virtual void runFastForwardUntil( WorkflowType stopAfter, std::function<void( MR::Expected<void> )> onDone ) = 0;

    /// Save the current case into `dir` as the editable case (.zip) and the viewer preview (.otps). Synchronous.
    virtual MR::Expected<void> saveCase( const std::filesystem::path& dir ) = 0;

    /// Create the case in the CMS up front (type MatchingService, IN_PROGRESS, locked), before FastForward.
    /// Synchronous.
    virtual MR::Expected<void> createCaseInCms() = 0;

    /// Open @p source: case file and saved case of CMS as Open Case does; NEW case of CMS made of its scans, unless
    /// scenario needs teeth; scans alone - case made of them in memory. Case of CMS is locked with params().lockCases;
    /// lock is given back by closeCase or when run ends. Asynchronous; `onDone` runs on main thread.
    virtual void openCase( const CaseSource& source, std::function<void( MR::Expected<void> )> onDone ) = 0;

    /// Close open case and give back lock run took on it. Asynchronous; `onDone` runs on main thread.
    virtual void closeCase( std::function<void()> onDone ) = 0;

    /// Upload the original jaw scans into the CMS case. Asynchronous; `onDone` runs on the main thread.
    virtual void uploadCaseScansToCms( std::function<void( MR::Expected<void> )> onDone ) = 0;

    /// Finalize the CMS export (upload -> DONE -> billing). Asynchronous; `onDone` runs on the main thread.
    virtual void finalizeCmsExport( std::function<void( MR::Expected<void> )> onDone ) = 0;

    /// Case run works on: first of params().cases opened; one made of scans is, with `createCmsCase`, created in CMS
    /// with scans uploaded. `checkCase` is asked once case is there, before CMS case is created or set
    /// IN_PROGRESS; its error ends preparation. Asynchronous; `onDone` runs on the main thread.
    virtual void prepareCase(
        const bool createCmsCase, std::function<MR::Expected<void>()> checkCase,
        std::function<void( MR::Expected<void> )> onDone ) = 0;

    /// Result of the run: with `uploadResult` saved to CMS, set caseStatus and charged by chargeExport; saved into
    /// outputDirectory if one is given, after CMS only with `copyUploadedToFolder`. Asynchronous; `onDone` runs on
    /// the main thread.
    virtual void storeResult( const ConsoleCaseStorage& storage, std::function<void( MR::Expected<void> )> onDone ) = 0;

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

    /// Cases scenario takes. Default: none
    virtual CaseInput caseInput() const { return {}; }

    /// Validate the CLI params up front (before the viewer is launched). Default: no extra requirements.
    virtual MR::Expected<void> validate( const ConsoleScenarioParams& ) const { return {}; }

    /// Whether run reads ConsoleScenarioParams - scans, output_directory, stop_after, CMS switches - from
    /// flags of workflow and keys of task
    virtual bool readsScenarioParams() const { return false; }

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

struct CaseTally
{
    size_t ok = 0;
    size_t skipped = 0;
    size_t failed = 0;
};

/// Work on one case of runOverCases, on main thread: @p opened is error of opening if case did not open. Calls
/// @p done once
using CaseWork = std::function<void(
    const CaseSource& source, const MR::Expected<void>& opened, std::function<void( CaseOutcome )> done )>;

/// Each case of params().cases in turn: opened by @p ctx, @p work done on it, closed, lock of run given back. @p onEnd
/// gets counts once all are done
DATAMODELUTILS_API void runOverCases(
    ConsoleScenarioContext& ctx, CaseWork work, std::function<void( const CaseTally& )> onEnd );

/// Storage of a run: what params say, and @p byDefault of the scenario for what they do not
DATAMODELUTILS_API ConsoleCaseStorage
caseStorage( const ConsoleScenarioParams& params, const ConsoleCaseStorage& byDefault );
/// What scenario asks of case it is given: case of CMS where result goes to CMS
DATAMODELUTILS_API MR::Expected<void> validateCaseParams(
    const std::string& scenario, const ConsoleScenarioParams& params, const ConsoleCaseStorage& byDefault );
/// Whole fast-forward scenario: prepareCase, workflow up to and including @p requestedStop - without it last step of
/// FastForward on path of case that runs on its own - storeResult. Target run cannot reach fails it before any work:
/// before case made of scans goes to CMS, after case_id case is opened. Storage params leave unset comes from
/// @p byDefault
DATAMODELUTILS_API void runFastForwardScenario(
    ConsoleScenarioContext& ctx, const std::optional<WorkflowType> requestedStop, const ConsoleCaseStorage& byDefault );

/// fast-forward: steps of technical.Workflow.FastForward.Enabled that run on their own, up to stop_after if given
DATAMODELUTILS_API std::unique_ptr<IConsoleScenario> makeFastForwardScenario();
/// matching-service: fast-forward to MatchTeeth, case created in CMS and result saved there unless task says otherwise
DATAMODELUTILS_API std::unique_ptr<IConsoleScenario> makeMatchingServiceScenario();

/// Modes on local case files and config, no account: new case of scans, open and fill case, reset it, ML export,
/// staging collision report, alveolar discrepancy of cases
DATAMODELUTILS_API std::unique_ptr<IConsoleScenario> makeNewScenario();
DATAMODELUTILS_API std::unique_ptr<IConsoleScenario> makeOpenScenario();
DATAMODELUTILS_API std::unique_ptr<IConsoleScenario> makeResetScenario();
DATAMODELUTILS_API std::unique_ptr<IConsoleScenario> makeSaveScenario();
DATAMODELUTILS_API std::unique_ptr<IConsoleScenario> makeCollisionsScenario();
DATAMODELUTILS_API std::unique_ptr<IConsoleScenario> makeAlveolarStatsScenario();
/// import-cases: each local case into CMS of account, IN_PROGRESS
DATAMODELUTILS_API std::unique_ptr<IConsoleScenario> makeImportCasesScenario();

/// Scenario registry of application, filled at its start; scenario it did not register is unknown to it
DATAMODELUTILS_API void registerConsoleScenario( std::unique_ptr<IConsoleScenario> scenario );
DATAMODELUTILS_API IConsoleScenario* findConsoleScenario( const std::string& name );
DATAMODELUTILS_API std::vector<std::string> consoleScenarioNames();

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
