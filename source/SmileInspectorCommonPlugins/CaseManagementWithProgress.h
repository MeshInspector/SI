#pragma once
#include "exports.h"

#include "DataModelUtils/CaseManagement.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

class CasePrefetch;

// The dialogs over the operations of CaseManagement: each runs the ...Sync of DataModelUtils in a task of
// MR::ProgressBar and calls back on the main thread. A console or a batch mode calls the ...Sync itself
namespace CaseManagement
{

// createCaseSync and, for a case of the CMS, uploadCBCTScansOnServerSync behind one progress dialog with no Cancel;
// then the callbacks on the main thread - those of cbctData first, the case being created whatever came of the CBCT
COREPLUGINS_API void createCaseWithProgress(
    const bool onServer, const std::vector<Scan>& scans, const bool uploadScans,
    const std::optional<CbctUploadData>& cbctData = {},
    const std::vector<std::filesystem::path>& supplementaryFiles = {}, std::function<void()> callbackSuccess = nullptr,
    std::function<void( const std::string& )> callbackError = nullptr );

// saveCaseSync behind a progress dialog; then, on the main thread, the time of the save, the callbacks and CaseSaved
COREPLUGINS_API void saveCaseWithProgress(
    const SaveCaseParams& params, std::function<void()> callbackSuccess = nullptr,
    std::function<void( const std::string& )> callbackError = nullptr );

// restoreCaseFromBackupSync behind a progress dialog with no Cancel; @p onDone on the main thread
COREPLUGINS_API void restoreCaseFromBackupWithProgress(
    const std::filesystem::path& folder, const std::optional<WebServices::CaseDataResult>& card,
    const CloneAfterOpen& cloneAfterOpen,
    std::function<void( const MR::Expected<std::string, RestoreFromBackupError>& restored )> onDone );

// closeCaseSync behind a progress dialog with no Cancel: the lock and the status go to the server off the main thread,
// and nothing is opened meanwhile; @p onDone on the main thread once the case is closed and the server told
COREPLUGINS_API void closeCaseWithProgress(
    const bool unlockAfterClose, const std::optional<CaseStatus> setCaseStatus, std::function<void()> onDone );

// saveCaseSync and, once it succeeded, closeCaseSync behind one progress dialog - the time of the save and CaseSaved
// come between them, as after a save of its own, and then @p beforeClose, on the main thread, if given (the forced
// close lets the plugins go there, after the save). @p onClosed on the main thread once the case is closed and the
// server told - at once, with no progress, when no case is open; a save that failed or was stopped closes nothing
// and calls @p onSaveError with its error instead
COREPLUGINS_API void saveAndCloseCaseWithProgress(
    const SaveCaseParams& params, const bool unlockAfterClose, const std::optional<CaseStatus> setCaseStatus,
    std::function<void()> onClosed, std::function<void( const std::string& error )> onSaveError,
    std::function<void()> beforeClose = nullptr );

// The Save of Close Case, for whoever saves a case to close it: the plugins let go - one that asks the user may keep
// itself open, and nothing goes on then -, @p beforeSave, then saveAndCloseCaseWithProgress with the previews of a
// close. false from @p beforeSave stops before the save; with no case open by then, @p onClosed at once. A failed save
// is told by showSaveError and keeps the case open, @p onSaveError after it. The close by inactivity is not this one:
// it lets the plugins go after the save, forced
COREPLUGINS_API void disablePluginsSaveAndCloseCaseWithProgress(
    std::function<void()> onClosed, std::function<void( const std::string& error )> onSaveError = nullptr,
    std::function<bool()> beforeSave = nullptr );
// The Don't save of Close Case: the plugins let go as above, @p beforeClose, then closeCaseWithProgress, unlocked but
// in the doctor viewer. With no case open by then - closed meanwhile - @p onClosed at once, with no progress
COREPLUGINS_API void disablePluginsAndCloseCaseWithProgress(
    std::function<void()> onClosed, std::function<void()> beforeClose = nullptr );

// A save that failed, told in the notifications and in a dialog; @p onClosed when the dialog goes. For whoever saves
// through CaseManagement itself, as the close that saves first
COREPLUGINS_API void showSaveError( const std::string& error, std::function<void()> onClosed = nullptr );

// openCaseSync of a case in its own folder behind a progress dialog. CaseOpened is sent unless the caller goes on
// with the case and sends it itself, as the import does once the case is made in the CMS
COREPLUGINS_API void openCaseLocalWithProgress(
    const std::filesystem::path& path, std::function<void()> callbackSuccess = nullptr,
    std::function<void( const std::string& )> callbackError = nullptr, const bool sendCaseOpened = true );

// openCaseFromServerSync behind one progress dialog; the single-threaded build goes by openCaseFromServerAsync. With
// @p prefetch, the files of the case already on their way, the dialog first waits for them, showing their progress,
// and opens with what they brought - what they did not, the opening fetches itself
COREPLUGINS_API void openCaseFromServerWithProgress(
    const OpenCaseFromServerParams& params, std::shared_ptr<const CasePrefetch> prefetch = nullptr,
    std::function<void( const std::string& )> callbackSuccess = nullptr,
    std::function<void( const std::string& )> callbackError = nullptr );

// openNewCaseFromScansOnServerSync behind a progress dialog - the UI Open Case
COREPLUGINS_API void openNewCaseFromScansOnServerWithProgress(
    const WebServices::CaseDataResult& caseInfo, const Utils::CaseType caseType,
    std::function<void( const std::string& )> callbackSuccess = nullptr,
    std::function<void( const std::string& )> callbackError = nullptr );

// savePreviewPatientSync behind a progress dialog, savePreviewPatientAsync in the single threaded build;
// callbackSuccess gets the public token of the patient viewer file and the link the server gives
COREPLUGINS_API void savePreviewPatientWithProgress(
    const std::string& revisionUid,
    std::function<void( const WebServices::PatientService::UploadedPreview& )> callbackSuccess = nullptr,
    std::function<void( const std::string& )> callbackError = nullptr );

// exportRevisionSync behind a progress dialog, exportRevisionAsync in the single threaded build, Cancel only while the
// file is written; nothing without an open case
COREPLUGINS_API void exportRevisionWithProgress(
    const std::string& revisionUid, std::function<void()> callbackSuccess = nullptr,
    std::function<void( const std::string& )> callbackError = nullptr );

// importRevisionSync behind a progress dialog; the callbacks on the main thread
COREPLUGINS_API void importRevisionWithProgress(
    const WebServices::CMSFileInfo& desc, std::function<void()> callbackSuccess = nullptr,
    std::function<void( const std::string& )> callbackError = nullptr );

// saveRevisionsSummarySync behind a progress dialog with no Cancel; nothing at all without an open case
COREPLUGINS_API void saveRevisionsSummaryWithProgress(
    std::function<void()> callbackSuccess = nullptr,
    std::function<void( const std::string& )> callbackError = nullptr );

// approveRevisionSync behind a progress dialog with no Cancel, approveRevisionAsync in the single threaded build. The
// main thread sets the revision Approved and makes it the main one before; callbackError only when the summary failed
COREPLUGINS_API void approveRevisionWithProgress(
    const std::string& revisionName, const std::string& revisionUid, std::function<void()> callbackSuccess = nullptr,
    std::function<void( const std::string& )> callbackError = nullptr );
// rejectRevisionSync the same way, rejectRevisionAsync in the single threaded build; wasApproved resets the approval
// of the case
COREPLUGINS_API void rejectRevisionWithProgress(
    const std::string& revisionName, const std::string& revisionUid, const bool wasApproved, const std::string& comment,
    std::function<void()> callbackSuccess = nullptr,
    std::function<void( const std::string& )> callbackError = nullptr );

// getFilesByExtensionsSync behind a progress dialog; callbackSuccess gets the files downloaded into folder
COREPLUGINS_API void getFilesByExtensionsWithProgress(
    const std::vector<std::string>& extensions, const std::filesystem::path& folder,
    std::function<void( const std::vector<WebServices::CMSFileDownloadResult>& )> callbackSuccess,
    std::function<void( const std::string& error )> callbackError = nullptr, const bool ignoreLock = false,
    const std::function<bool( const WebServices::CMSFileInfo& )>& pickPredicate = {} );

// saveFilesToCaseSync behind a progress dialog. The files are taken over before this returns, so the caller may
// remove its own at once
COREPLUGINS_API void saveFilesToCaseWithProgress(
    const std::vector<SaveFileData>& filesData, std::function<void()> callbackSuccess = nullptr,
    std::function<void( const std::string& error )> callbackError = nullptr, const bool ignoreLock = false );
// The same for one file, put into the case under its own name
COREPLUGINS_API void saveFileToCaseWithProgress(
    const std::filesystem::path& filePath, std::function<void()> callbackSuccess = nullptr,
    std::function<void( const std::string& error )> callbackError = nullptr, const bool ignoreLock = false );

// mergeRevisionsSync behind a progress dialog; callbackAfter on the main thread, whatever came of it
COREPLUGINS_API void mergeRevisionsWithProgress(
    const std::vector<WebServices::CMSFileInfo>& revisionsFiles, const bool lockRevision,
    const RevisionSummaryInfo& revisionsSummaryJson, const bool saveCaseAfterMerge,
    std::function<void()> callbackAfter = nullptr, const CloneAfterOpen& cloneAfterOpen = {} );

} // namespace CaseManagement
