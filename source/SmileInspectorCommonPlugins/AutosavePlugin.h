#pragma once

#include "exports.h"

#include "MRMesh/MRExpected.h"
#include "MRPch/MRTBB.h"
#include "MRViewer/MRViewerPlugin.h"

namespace CaseManagement
{
struct CloneAfterOpen;
struct RestoreFromBackupError;
} // namespace CaseManagement

namespace Utils
{
class InstanceLock;
}

namespace WebServices
{
struct CaseDataResult;
}

class AutosavePlugin : public MR::ViewerPlugin
{
public:
    AutosavePlugin();
    ~AutosavePlugin() noexcept;

    COREPLUGINS_API static AutosavePlugin* instance();

    // The copy a bug report carries: with a case open, its own; with none, the newest one no running instance holds -
    // the work a crash left. Empty when there is none. Without a case open the desktop only: wasm lists its copies
    // asynchronously, and answers with nothing
    COREPLUGINS_API static std::filesystem::path backupToAttach();

    // A case's autosave copy, as getBackupData finds it
    struct BackupData
    {
        std::filesystem::path folder; // backup<key>; empty when there is no copy, or none that can be read
        std::string caseId; // the key of the copy: the case's code in the CMS, or a local case's name
        std::string caseName;
        bool local = false; // a local case's: no cloud case to open instead
        std::string savedAt; // when it was written, ISO-8601 in UTC; empty in a copy of a build before the field
        // written by a newer build, in a case format this one cannot read: it is not offered, and deleted only once
        // expired (deleteAfterDays) - the build that wrote it restores it
        bool newerFormat = false;
        bool openElsewhere = false; // another running instance holds it, and nothing else is looked at
        // this instance has it in hand already - an offer of it on screen, an opening under way - and that decides it
        bool alreadyInHand = false;
        // the lock of the copy - of the case, when there is no copy -, held while any copy of this lives: the offer
        // keeps it, and holdForOpening hands it to the case that opens
        std::shared_ptr<Utils::InstanceLock> lock;
    };
    // The copy of @p cloudId, or with an empty one the newest copy of any case no running instance holds. Its lock is
    // taken - with no copy too: the case is about to open - and comes in BackupData::lock, so no other instance takes
    // the case or its copy while the answer is in hand. A free copy is read in - in wasm its database is mounted - and
    // stays so for the restore or the deletion that follows; one without a root holds nothing and goes. With an empty
    // id the copies in @p skipped are passed by: set aside already, the next one is looked for. @p onDone at once on
    // the desktop, later on the main thread in wasm - and on both after cleanup of expired copies at start ends
    COREPLUGINS_API static void getBackupData(
        const std::string& cloudId, const std::vector<std::filesystem::path>& skipped,
        std::function<void( const BackupData& )> onDone );
    // true while a getBackupData is under way: no case is to be opened or created before its answer
    bool isBackupQueryRunning() const { return backupQueries_ > 0; }
    // true from holdForOpening till releaseChosenBackup, which the callback of the opening calls whether the case
    // opened or not: no other case is to be opened meanwhile - one at a time, so the lock handed over is the one
    // CaseOpened takes, and a link waits till the opened case has shown its setup
    bool isOpeningUnderWay() const { return openingUnderWay_; }
    // The copy getBackupData found, opened as the case by restoreCaseFromBackupWithProgress - a case of the CMS, whose
    // @p card is given, locked first, its metadata taken from the card and the revisions uploaded meanwhile merged in,
    // with @p cloneAfterOpen, as opening it from the cloud does, but saved by nobody but the user; it goes on in
    // @p folder. A copy that cannot be read is deleted; one whose case was not locked stays. What the user is told,
    // of a success or a failure, is the caller's. @p onDone on the main thread
    COREPLUGINS_API static void restoreBackup(
        const std::filesystem::path& folder, const std::optional<WebServices::CaseDataResult>& card,
        const CaseManagement::CloneAfterOpen& cloneAfterOpen,
        std::function<void( const MR::Expected<std::string, CaseManagement::RestoreFromBackupError>& restored )>
            onDone );
    // The copy getBackupData found, deleted whole - the case is opened from the cloud instead
    COREPLUGINS_API static void deleteBackup( const std::filesystem::path& folder );
    // The copy getBackupData found, left for another time: kept, but in wasm the memory it was read into goes - its
    // database is mounted again when the copy is next looked at
    COREPLUGINS_API static void setBackupAside( const std::filesystem::path& folder );
    // Right before the case of a BackupData is restored or opened: the opening is marked under way - with autosave off
    // too -, its @p lock goes to the case at CaseOpened, so it is not let go between the choice and the opening, and
    // its
    // @p folder becomes the case's copy - empty when there is none, and the case's key gives it
    COREPLUGINS_API static void holdForOpening(
        std::shared_ptr<Utils::InstanceLock> lock, std::filesystem::path folder );
    // Ends the opening holdForOpening began, from its callback, opened or not: the lock it took is let go if the case
    // did not open after all - one the case opened with is its own
    COREPLUGINS_API static void releaseChosenBackup();
    // Whether a copy of @p cloudId is kept here, untouched: a case another user has locked keeps its copy - the only
    // place the work left behind is - till the case is free, or till expired (deleteAfterDays). @p onDone at once on
    // the desktop, later in wasm - and on both after cleanup of expired copies at start ends
    COREPLUGINS_API static void hasBackupOf( const std::string& cloudId, std::function<void( bool has )> onDone );

    // MR::ViewerPlugin overrides
    virtual void init( MR::Viewer* viewer_ ) override;
    virtual void shutdown() override;

    bool isAutosaveEnabled() const;

    COREPLUGINS_API void saveData( const bool forceBackup = false );
    void removeBackup( bool saveFolder = true );
private:
    // clone and preapare objects to save (call in main thread!)
    void cloneObjectsToSave_( const bool forceBackup );
    std::shared_ptr<MR::Object> cloneObjectToSave_(
        const std::shared_ptr<MR::Object>& obj, const std::shared_ptr<MR::Object>& clone, bool forceBackup );
    std::shared_ptr<MR::Object> updateObjectsRecursive_(
        std::shared_ptr<MR::Object> clone, std::shared_ptr<MR::Object> obj, bool forceBackup );
    void autosaveRoutine_();
    // save preparing data to temp directory (call in separate thread!)
    void makeDataBackup_( const std::shared_ptr<MR::Object>& preparingObjects );
    // The copies no running instance holds, newest first - the work crashes left; for the restore and the bug report.
    // @p onDone at once on the desktop, later on the main thread in wasm
    static void listLeftBehindBackups_(
        std::function<void( const std::vector<std::filesystem::path>& leftBehind )> onDone );
    // The lock of the copy in @p folder, taken without waiting; @p onTaken gets it, or nullptr - @p heldElsewhere when
    // another holds it, without it when it could not be taken for a reason of its own and the case goes on unmarked
    static void takeBackupLock_(
        const std::filesystem::path& folder,
        std::function<void( std::shared_ptr<Utils::InstanceLock> lock, bool heldElsewhere )> onTaken );
    // The lock named @p name this instance has in hand besides its open case's: handed to an opening, or kept by an
    // offer still on screen; nullptr when there is none
    static std::shared_ptr<Utils::InstanceLock> ownLock_( const std::string& name );
    // true when this instance holds the lock named @p name in any way: its open case's, or one ownLock_ finds
    static bool holdsLock_( const std::string& name );
    // The first of @p folders, newest first, whose lock is taken and which holds a copy; the ones taken meanwhile by
    // another instance are passed by, the empty ones go
    static void takeFirstBackup_(
        std::vector<std::filesystem::path> folders, std::function<void( const BackupData& )> done );
    // Makes @p folder backupFolder_, the open case's copy: mounted in wasm, made if missing, and locked while the case
    // is open, so that another instance does not take it for work left behind
    void takeBackupFolder_( std::filesystem::path folder );
    // The lock of the case whose copy is @p folder becomes caseLock_: the one handed by holdForOpening, the one held,
    // or a new one. With autosave off it is taken alone, with no folder: another window or tab still finds the case
    void takeCaseLock_( const std::filesystem::path& folder );
    // Deletes copies not written for @p maxAge that no running instance holds; @p onDone once every one is decided -
    // in wasm later, on main thread. Any thread on desktop
    static void deleteExpiredBackups_( const std::chrono::milliseconds maxAge, std::function<void()> onDone );
    // Ends cleanup at start: runs what waited for it. Main thread
    static void finishCleanup_();
    // A case that got its code in the CMS after it was opened - an imported local one - switches its copy and its lock
    // from its name to the code. Called right after a save, which has put what the copy held into the CMS
    void followCaseKey_();

    volatile bool stopped_ = false;
    std::atomic<bool> saveTriggerOn_ = false;
    std::atomic<bool> backupInProgress_ = false;
    bool savePrintableModels_ = true;
    bool saveFakeGingiva_ = false;
    int backupQueries_ = 0; // getBackupData under way, main thread only
    bool openingUnderWay_ = false; // see isOpeningUnderWay; main thread only
    // cleanup of expired copies holds their locks: copy queries wait in afterCleanup_ till it ends; main thread only
    bool cleanupRunning_ = false;
    std::vector<std::function<void()>> afterCleanup_;
    std::filesystem::path backupFolder_;
    // marks the open case's copy as in the hands of this instance
    std::shared_ptr<Utils::InstanceLock> caseLock_;
    // the lock holdForOpening was handed, kept from the restore or the opening till CaseOpened; main thread only
    std::shared_ptr<Utils::InstanceLock> chosenLock_;
    // the folder of the copy holdForOpening was handed, with chosenLock_; main thread only
    std::filesystem::path chosenFolder_;
    // every lock getBackupData has handed out, alive while an answer holding it is; main thread only
    std::vector<std::weak_ptr<Utils::InstanceLock>> offeredLocks_;
    tbb::task_group autosaveTask_; // async task
    std::shared_ptr<MR::Object> objectsTree_; // saved object on backup
    std::mutex mutex_;

    std::atomic<bool> caseOpened_ = false;
    std::optional<std::chrono::time_point<std::chrono::system_clock>> lastBackupTime_;
    // set on the main thread when the autosave the timer asked for was refused; the loop of autosave then notes the
    // moment in refusedAt_
    std::atomic<bool> timerRefused_ = false;
    // when the refusal was noted, while no save followed it: the next try comes saveEvery later, new activity or
    // not; the loop of autosave only
    std::optional<std::chrono::time_point<std::chrono::system_clock>> refusedAt_;
    int timer_ = 60; // timer, run autosave every sec

    // mesh as identity within one backup pass; the clone in the value shares it, so the address stays taken
    std::unordered_map<const MR::Mesh*, std::shared_ptr<DataModel::DentalMeshObject>> mapOriginalMeshToBackupObject_;

    boost::signals2::scoped_connection dataConnection_;
};
