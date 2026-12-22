#pragma once
#include "../exports.h"

// Desktop only: wasm has no command line to ask for run
#ifndef __EMSCRIPTEN__

#include "ConsoleTask.h"

#include "DataModelUtils/MainThread.h"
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

/// Parsed, scenario-relevant CLI inputs. Authorization and window mode are handled by the engine, not here.
struct ConsoleScenarioParams
{
    // local file path or http(s) URL; with cmsCaseId, the path of a file in that case
    std::filesystem::path upperScan;
    std::filesystem::path lowerScan;
    std::filesystem::path outputDirectory; // where to save results; empty -> scenario decides / nothing saved

    // Scan format (extension) for URL inputs, e.g. "stl"; empty -> derive from the URL file name.
    std::string scanFormat;

    // CMS export (MatchingService) metadata. Empty fields fall back to defaults (MATCHING / SERVICE / current date).
    std::string patientFirstName;
    std::string patientLastName;
    std::string caseName;

    std::string cmsCaseId;
    // Step workflow runs up to and including. Not given - last step of technical.Workflow.FastForward.Enabled on path
    // of case that runs on its own; matching-service stops after MatchTeeth
    std::optional<WorkflowType> stopAfter;
    // false for a caller that charges the run itself; counts where result goes to CMS
    bool chargeExport = true;
    // Case made of scans is created in CMS, scans uploaded, before workflow - cloud AI that takes only a case stored
    // in cloud needs it. With cmsCaseId case is there already. Not given - as scenario does by itself:
    // matching-service creates it, fast-forward does not
    std::optional<bool> createCmsCase;
    // Result is saved to CMS and case set DONE; needs case in CMS. Not given - as scenario does by itself:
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

    /// Create a case in memory from the two scans, downloading any URL inputs first.
    /// Asynchronous (URL scans are fetched off the main-thread block); `onDone` runs on the main thread.
    virtual void createCaseFromScans( std::function<void( MR::Expected<void> )> onDone ) = 0;

    /// Run FastForward up to and including `stopAfter`; `onDone` runs on the main thread when it finishes.
    virtual void runFastForwardUntil( WorkflowType stopAfter, std::function<void( MR::Expected<void> )> onDone ) = 0;

    /// Save the current case into `dir` as the editable case (.zip) and the viewer preview (.otps). Synchronous.
    virtual MR::Expected<void> saveCase( const std::filesystem::path& dir ) = 0;

    /// Create the case in the CMS up front (type MatchingService, IN_PROGRESS, locked), before FastForward.
    /// Synchronous.
    virtual MR::Expected<void> createCaseInCms() = 0;

    /// Open an existing CMS case (params().cmsCaseId): lock it and build the working case from its uploaded scans;
    /// status is left as it is - prepareCase sets IN_PROGRESS. Asynchronous; `onDone` runs on the main thread.
    virtual void openCmsCase( std::function<void( MR::Expected<void> )> onDone ) = 0;

    /// Upload the original jaw scans into the CMS case. Asynchronous; `onDone` runs on the main thread.
    virtual void uploadCaseScansToCms( std::function<void( MR::Expected<void> )> onDone ) = 0;

    /// Finalize the CMS export (upload -> DONE -> billing). Asynchronous; `onDone` runs on the main thread.
    virtual void finalizeCmsExport( std::function<void( MR::Expected<void> )> onDone ) = 0;

    /// Case the run works on: opened from CMS with cmsCaseId; else made of scans and, with `createCmsCase`, created
    /// in CMS with scans uploaded. `checkCase` is asked once case is there, before CMS case is created or set
    /// IN_PROGRESS; its error ends preparation. Asynchronous; `onDone` runs on the main thread.
    virtual void prepareCase(
        const bool createCmsCase, std::function<MR::Expected<void>()> checkCase,
        std::function<void( MR::Expected<void> )> onDone ) = 0;

    /// Result of the run: with `uploadResult` saved to CMS, set DONE and charged by chargeExport; saved into
    /// outputDirectory if one is given, after CMS only with `copyUploadedToFolder`. Asynchronous; `onDone` runs on
    /// the main thread.
    virtual void storeResult( const ConsoleCaseStorage& storage, std::function<void( MR::Expected<void> )> onDone ) = 0;

    /// Main thread of run: results of workers come back to it
    virtual const Threading::MainThread& mainThread() const = 0;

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

    /// Validate the CLI params up front (before the viewer is launched). Default: no extra requirements.
    virtual MR::Expected<void> validate( const ConsoleScenarioParams& ) const { return {}; }

    /// Whether run reads ConsoleScenarioParams - scans or case_id, output_directory, stop_after, CMS switches - from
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

/// Storage of a run: what params say, and @p byDefault of the scenario for what they do not
DATAMODELUTILS_API ConsoleCaseStorage
caseStorage( const ConsoleScenarioParams& params, const ConsoleCaseStorage& byDefault );
/// What a scenario asks of params: scans or a CMS case to work on, and a CMS case where result goes to CMS.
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
