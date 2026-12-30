#pragma once
#include "../exports.h"

// Desktop only: wasm opens a case through its window alone
#ifndef __EMSCRIPTEN__

#include "ConsoleScenario.h"

#include "MRMesh/MRExpected.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>

namespace MR
{
class UniqueTemporaryFolder;
}

namespace ConsoleTask
{

struct OpenedCmsCase;

/// What storing of open case came to, unless it failed
struct StoredCase
{
    // presigned link to case file saved to CMS; empty - none
    std::string outputUrl;
    // what did not stop storing, as viewer preview not saved
    std::vector<std::string> warnings;
    // files written into folder, or case file saved in place
    std::vector<std::filesystem::path> files;
};

/// @p dir made with folders above it; error names it
DATAMODELUTILS_API MR::Expected<void> makeOutputDirectory( const std::filesystem::path& dir );

/// One case at a time opened, put into CMS, stored and closed without window: what a console run does to each case,
/// for any caller. Lock it takes in CMS is its own until close, store to CMS or releaseLockNow. Main thread only;
/// every request to CMS is waited for on a worker, `onDone` comes back on main thread; session outlives every pending
/// one
class CaseSession
{
public:
    /// @p namesOfWorkflow name case made of scans that workflow puts into CMS; empty ones get names of matching service
    DATAMODELUTILS_API CaseSession( RunSettings settings, CaseNames namesOfWorkflow );
    DATAMODELUTILS_API ~CaseSession();

    CaseSession( const CaseSession& ) = delete;
    CaseSession& operator=( const CaseSession& ) = delete;

    /// What session does with case: open status taken, lock, store targets
    const RunSettings& settings() const { return settings_; }

    /// Case file and saved case of CMS as Open Case does; NEW case of CMS made of its scans, scans alone - case made of
    /// them in memory. Case settings do not take is skipped before lock and download
    DATAMODELUTILS_API void open( const CaseSource& source, std::function<void( MR::Expected<CaseOpening> )> onDone );

    /// What open case needs in CMS before steps of workflow: record created, or status set
    DATAMODELUTILS_API void prepare( std::function<void( MR::Expected<void> )> onDone );

    /// Open case created in CMS, locked, scans it is made of uploaded; one that is there already is left as it is
    DATAMODELUTILS_API void createInCms( std::function<void( MR::Expected<void> )> onDone );

    /// Open case stored where settings say: to CMS - created there first if need be, set its status, charged - into
    /// @p outputDirectory, or into its own file. Nothing without settings.storesCase
    DATAMODELUTILS_API void store(
        const std::filesystem::path& outputDirectory, std::function<void( MR::Expected<StoredCase> )> onDone );

    /// @p files made of open case put into @p folderInCase of its case of CMS; nothing without settings.uploadResult.
    /// Files stay until `onDone`
    DATAMODELUTILS_API void uploadFiles(
        const std::vector<std::filesystem::path>& files, const std::filesystem::path& folderInCase,
        std::function<void( MR::Expected<void> )> onDone );

    /// Open case closed, lock of session given back on worker
    DATAMODELUTILS_API void close( std::function<void()> onDone );

    /// Lock session holds given back right here, waited for on this thread: for end of process, where no worker is left
    DATAMODELUTILS_API void releaseLockNow();

    /// Case of CMS open case is; empty - none
    const std::string& cmsCloudId() const { return cmsCloudId_; }
private:
    bool needsRecord_() const;
    void nameCaseOfWorkflow_();
    void onRecordCreated_( const std::string& cloudId );
    void setCmsCaseInProgress_( std::function<void( MR::Expected<void> )> onDone );
    void uploadCaseScansToCms_( std::function<void( MR::Expected<void> )> onDone );
    void saveToCms_( std::function<void( MR::Expected<StoredCase> )> onDone );
    MR::Expected<void> saveCase_( const std::filesystem::path& dir, StoredCase& stored );
    void storeResult_(
        const std::filesystem::path& outputDirectory, const std::function<void( MR::Expected<StoredCase> )>& onDone );
    MR::Expected<StoredCase> saveToOutputDirectory_( const std::filesystem::path& outputDirectory );
    void createCaseFromScans_( const CaseSource& source, std::function<void( MR::Expected<void> )> onDone );
    MR::Expected<void> createCaseFromLocalScans_( const CaseSource& source );
    void resolveScanInputsAsync_( const JawScans& scans, std::function<void( MR::Expected<void> )> onDone );
    void resolveOneScanAsync_(
        const std::filesystem::path& input, const std::string& format, const std::string& label,
        std::filesystem::path* const out, std::function<void( MR::Expected<void> )> onDone );
    MR::Expected<CaseOpening> onCmsCaseOpened_( const std::string& cloudId, const OpenedCmsCase& opened );

    RunSettings settings_;
    CaseNames namesOfWorkflow_;
    // open case came as file: without folder to store it into it is saved there
    bool isCaseFile_ = false;
    // names of case files this session saved into folders, in lower case
    std::set<std::string> savedFiles_;
    // case was saved, not made of scans: its status and type are kept
    bool continuedSavedCase_ = false;
    // status open case of CMS had in its card
    std::optional<std::string> cardStatus_;
    // case of CMS open case is, result goes to
    std::string cmsCloudId_;
    // case of CMS session locked: given back by close, by storing case to CMS or by releaseLockNow
    std::string heldLock_;
    // URL scans are downloaded into scanTmp_; resolvedUpper_/resolvedLower_ are local paths fed to pipeline
    std::unique_ptr<MR::UniqueTemporaryFolder> scanTmp_;
    std::filesystem::path resolvedUpper_;
    std::filesystem::path resolvedLower_;
};

} // namespace ConsoleTask

#endif // !__EMSCRIPTEN__
