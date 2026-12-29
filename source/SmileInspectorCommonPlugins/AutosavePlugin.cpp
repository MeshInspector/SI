#include "AutosavePlugin.h"

#include "CaseManagementWithProgress.h"
#include "LastActivityTime.h"
#include "PluginsManager.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/MainThread.h"

#include "DataModel/Aligner.h"
#include "DataModel/FakeGingiva.h"
#include "DataModel/Fillers.h"
#include "DataModel/PrintableModel.h"

#include "Utils/InstanceLock.h"
#include "Utils/PersistentFolder.h"

#include "MRMesh/MRObjectLoad.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonMenu.h"

#ifndef VIEWER_ONLY
#include "MRVoxels/MRObjectVoxels.h"
#endif

#ifdef __EMSCRIPTEN__
#include <emscripten.h>
#endif

// #pragma optimize( "", off )

namespace
{

// a copy of a case is backup<key>: the key is the case's code in the CMS, or the name of a local case
constexpr char cBackupFolderPrefix[] = "backup";
constexpr char cBackupRootFile[] = "Root.json";
// the name of the lock of a copy is this and the path of its folder
constexpr char cBackupLockPrefix[] = "autosave:";

// Copy found on disk and how long ago it was written last; nullopt when unknown
struct ListedBackup
{
    std::filesystem::path folder;
    std::optional<std::chrono::milliseconds> age;
    // desktop folder without Root.json - first write cut short: its age is the folder's, and it is offered to nobody
    bool hasRoot = true;
};

AutosavePlugin* sInstance{ nullptr };

// The folder of the copy of the case @p key names. Only what a file name may not hold is replaced: a local case's name
// in any alphabet stays apart from another one
std::filesystem::path sBackupFolderOf( const std::string& key )
{
    return Application::folderAutosave() /
        PathUtils::stringToPath( PathUtils::sanitizeFilename( cBackupFolderPrefix + key ) );
}

// The folder of the open case's copy
std::filesystem::path sCaseBackupFolder()
{
    const auto& theCase = DataModel::Case::instance();
    return sBackupFolderOf( theCase.getCloudCMSId().empty() ? theCase.getCaseName() : theCase.getCloudCMSId() );
}

// Whether a case is locked with autosave off too. Not in the doctor viewer: it writes no copy, saves nothing over the
// case, opens it without the CMS lock on purpose, and a second tab of it - the portal link clicked again - must open
bool sLocksCaseWithoutAutosave()
{
    return !Application::isDoctorViewer();
}

// What marks the copy in @p folder as the case of a running instance: a lock beside the folder, named after it
Utils::InstanceLockId sBackupLockId( const std::filesystem::path& folder )
{
    std::filesystem::path file = folder;
    file += ".lock";
    return { .name = cBackupLockPrefix + PathUtils::pathToString( folder ), .file = std::move( file ) };
}

// Deletes the copy in @p folder whole; in wasm its database goes with it, the mount point unmounted first
void sDeleteBackupFolder( const std::filesystem::path& folder )
{
    Utils::PersistentFolder::drop( folder );
    std::error_code ec;
    std::filesystem::remove_all( folder, ec );
    if ( ec )
        Logs::error(
            "Deleting folder {} failed: {}", PathUtils::pathToString( folder ), MR::systemToUtf8( ec.message() ) );
}

bool sIsBackupFolder( const std::filesystem::path& folder )
{
    return PathUtils::pathToString( folder.filename() ).starts_with( cBackupFolderPrefix );
}

// Newest first; copies of unknown age last
void sSortNewestFirst( std::vector<ListedBackup>& backups )
{
    std::sort(
        backups.begin(), backups.end(),
        []( const ListedBackup& a, const ListedBackup& b ) { return a.age && ( !b.age || *a.age < *b.age ); } );
}

// The copies of every case, the one written last first. In wasm they are not in memory at start but each in its
// database, so it is the databases that are listed, by the time they were written; a desktop folder without a root
// holds no copy yet - the root goes last
void sListBackups( std::function<void( std::vector<ListedBackup> backups )> onDone )
{
#ifdef __EMSCRIPTEN__
    Utils::PersistentFolder::list(
        Application::folderAutosave(),
        [onDone = std::move( onDone )]( const std::vector<std::pair<std::filesystem::path, int64_t>>& kept )
        {
            const auto now = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch() );
            std::vector<ListedBackup> backups;
            for ( const auto& [folder, time] : kept )
            {
                if ( !sIsBackupFolder( folder ) )
                    continue;
                ListedBackup backup{ .folder = folder };
                if ( time > 0 )
                    backup.age = now - std::chrono::milliseconds( time );
                backups.push_back( std::move( backup ) );
            }
            sSortNewestFirst( backups );
            onDone( std::move( backups ) );
        } );
#else
    std::vector<ListedBackup> backups;
    const auto now = std::filesystem::file_time_type::clock::now();
    std::error_code ec;
    // increment( ec ): operator++ throws, and another thread may delete folders meanwhile
    std::filesystem::directory_iterator it( Application::folderAutosave(), ec );
    for ( ; !ec && it != std::filesystem::directory_iterator(); it.increment( ec ) )
    {
        const auto& entry = *it;
        std::error_code entryEc;
        if ( !entry.is_directory( entryEc ) || !sIsBackupFolder( entry.path() ) )
            continue;
        ListedBackup backup{ .folder = entry.path() };
        auto time = std::filesystem::last_write_time( entry.path() / cBackupRootFile, entryEc );
        if ( entryEc )
        {
            backup.hasRoot = false;
            entryEc.clear();
            time = std::filesystem::last_write_time( entry.path(), entryEc );
        }
        if ( !entryEc )
            backup.age = std::chrono::duration_cast<std::chrono::milliseconds>( now - time );
        backups.push_back( std::move( backup ) );
    }
    sSortNewestFirst( backups );
    onDone( std::move( backups ) );
#endif
}

// Folders of sListBackups that hold copy
void sListBackupFolders( std::function<void( std::vector<std::filesystem::path> folders )> onDone )
{
    sListBackups(
        [onDone = std::move( onDone )]( std::vector<ListedBackup> backups )
        {
            std::vector<std::filesystem::path> folders;
            for ( auto& backup : backups )
            {
                if ( backup.hasRoot )
                    folders.push_back( std::move( backup.folder ) );
            }
            onDone( std::move( folders ) );
        } );
}

// Moves the written part of a copy over the previous one, the root last: unchanged meshes stay where they are and the
// root refers to them, so a move cut short leaves the previous root with the files it refers to
void sMoveFilesFromFolderToFolder( const std::filesystem::path& folderFrom, const std::filesystem::path& folderTo )
{
    const auto prefix = PathUtils::pathToString( folderFrom, false );
    const auto rootFrom = folderFrom / cBackupRootFile;
    for ( auto const& dir_entry : std::filesystem::recursive_directory_iterator{ folderFrom } )
    {
        if ( dir_entry.path() == rootFrom )
            continue;
        const std::string relativePath =
            PathUtils::pathToString( dir_entry.path(), false ).substr( prefix.size() + 1, std::string_view::npos );
        std::filesystem::path pathTo = folderTo / PathUtils::stringToPath( relativePath );
        if ( dir_entry.is_directory() )
        {
            if ( !std::filesystem::exists( pathTo ) )
                std::filesystem::create_directory( pathTo );
        }
        else
        {
            std::filesystem::rename( dir_entry, pathTo );
        }
    }
    if ( std::filesystem::exists( rootFrom ) )
        std::filesystem::rename( rootFrom, folderTo / cBackupRootFile );
}

// Whether @p folder holds a copy: its root on the desktop, at once; in wasm its database among those listed - a
// database that is not there is not mounted, as a mount would make an empty one
void sHasBackup( const std::filesystem::path& folder, std::function<void( bool has )> onDone )
{
#ifdef __EMSCRIPTEN__
    sListBackupFolders( [folder, onDone = std::move( onDone )]( const std::vector<std::filesystem::path>& folders )
                        { onDone( std::find( folders.begin(), folders.end(), folder ) != folders.end() ); } );
#else
    std::error_code ec;
    onDone( std::filesystem::exists( folder / cBackupRootFile, ec ) );
#endif
}

// The copy in @p folder - in wasm once its database is read in. One without a root holds nothing, and one whose root
// cannot be read would fail at every offer: either goes, and @p onDone gets an empty folder
void sReadBackup( const std::filesystem::path& folder, std::function<void( const AutosavePlugin::BackupData& )> onDone )
{
    auto read = [folder, onDone = std::move( onDone )]()
    {
        const auto root = folder / cBackupRootFile;
        std::error_code ec;
        if ( std::filesystem::exists( root, ec ) )
        {
            const auto info = DataModel::readCaseInfo( root );
            // a newer build's copy is left for it whatever its root looks like: the version is looked at first
            if ( info && info->dataModelVersion > DataModel::getCurrentDataModelVersion() )
            {
                onDone( { .folder = folder, .newerFormat = true } );
                return;
            }
            if ( info && info->metadata )
            {
                const auto& metadata = *info->metadata;
                onDone(
                    { .folder = folder,
                      .caseId = metadata.cloudCMSId.empty() ? metadata.caseName : metadata.cloudCMSId,
                      .caseName = metadata.caseName,
                      .local = metadata.cloudCMSId.empty(),
                      .savedAt = info->savedAt } );
                return;
            }
            Logs::warn( "Autosave backup {} cannot be read and is deleted", PathUtils::pathToString( folder ) );
        }
        sDeleteBackupFolder( folder );
        onDone( {} );
    };
    if ( !Utils::PersistentFolder::isMounted( folder ) )
        Utils::PersistentFolder::mount( folder, true, std::move( read ) );
    else
        read();
}

} // namespace

AutosavePlugin::AutosavePlugin()
{
    sInstance = this;

    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            // only the events handled below: the configuration is read for them, and is not for any other
            const auto type = event.type();
            if ( type != Event::Type::CaseOpened && type != Event::Type::CaseSaved && type != Event::Type::CaseClosed )
                return;
            // with autosave off there is no copy, but the case is locked all the same: another window or tab finds it
            // open here by the lock, as with autosave on. The opening is ended by its callback, as with it on
            if ( !isAutosaveEnabled() )
            {
                if ( !sLocksCaseWithoutAutosave() )
                    return;
                std::lock_guard<std::mutex> guard( mutex_ );
                // the case's own key: the lock handed by holdForOpening has that name and goes on. A save may give
                // a local case its code in the CMS: the lock follows the key, the new one taken before the old goes
                if ( event.type() == Event::Type::CaseOpened || event.type() == Event::Type::CaseSaved )
                    takeCaseLock_( sCaseBackupFolder() );
                else if ( event.type() == Event::Type::CaseClosed )
                    caseLock_.reset();
                return;
            }

            if ( event.type() == Event::Type::CaseOpened )
            {
                std::lock_guard<std::mutex> guard( mutex_ );
                caseOpened_ = true;
                objectsTree_ = {};
                lastBackupTime_ = std::chrono::system_clock::now();
                // the case's own folder. One chosen for it - a restored copy, a case opened in place of its copy - is
                // the folder handed over, whatever key the metadata gives now: a local case renamed before the crash
                // keeps its copy, and the key catches up at the next save, by followCaseKey_. In wasm a folder
                // mounted afresh starts empty, and its first, full copy replaces what the database held
                takeBackupFolder_( chosenFolder_.empty() ? sCaseBackupFolder() : chosenFolder_ );
            }
            else if ( event.type() == Event::Type::CaseClosed )
            {
                std::lock_guard<std::mutex> guard( mutex_ );
                caseOpened_ = false;
                removeBackup( false );
                backupFolder_.clear();
                caseLock_.reset();
            }
            else if ( event.type() == Event::Type::CaseSaved )
            {
                std::lock_guard<std::mutex> guard( mutex_ );
                lastBackupTime_ = std::chrono::system_clock::now();
                // the key first: the old folder goes whole, with no write of it left to finish after its database
                // is deleted - only then is the copy, the new one, emptied
                followCaseKey_();
                removeBackup();
            }
        } );
}

AutosavePlugin::~AutosavePlugin() noexcept
{
    sInstance = nullptr;
}

AutosavePlugin* AutosavePlugin::instance()
{
    return sInstance;
}

void AutosavePlugin::getBackupData(
    const std::string& cloudId, const std::vector<std::filesystem::path>& skipped,
    std::function<void( const BackupData& )> onDone )
{
    // with autosave off no copy left behind is looked for; the lock of a case asked for is, below - but in the doctor
    // viewer, which opens a case in any number of tabs
    if ( !sInstance || ( !sInstance->isAutosaveEnabled() && ( cloudId.empty() || !sLocksCaseWithoutAutosave() ) ) )
    {
        onDone( {} );
        return;
    }
    // cleanup holds locks of copies it deletes: this one would take its own instance for another
    if ( sInstance->cleanupRunning_ )
    {
        ++sInstance->backupQueries_;
        sInstance->afterCleanup_.push_back(
            [cloudId, skipped, onDone = std::move( onDone )]() mutable
            {
                if ( sInstance )
                    --sInstance->backupQueries_;
                getBackupData( cloudId, skipped, std::move( onDone ) );
            } );
        return;
    }
    ++sInstance->backupQueries_;
    auto done = [onDone = std::move( onDone )]( const BackupData& data )
    {
        if ( sInstance )
            --sInstance->backupQueries_;
        onDone( data );
    };
    if ( cloudId.empty() )
    {
        listLeftBehindBackups_(
            [done, skipped]( std::vector<std::filesystem::path> leftBehind )
            {
                std::erase_if(
                    leftBehind, [&skipped]( const auto& folder )
                    { return std::find( skipped.begin(), skipped.end(), folder ) != skipped.end(); } );
                takeFirstBackup_( std::move( leftBehind ), done );
            } );
        return;
    }
    const auto folder = sBackupFolderOf( cloudId );
    // the case open here writes this copy itself: there is nothing to offer
    if ( sInstance->caseLock_ && sInstance->caseLock_->id().name == sBackupLockId( folder ).name )
    {
        done( {} );
        return;
    }
    // already in this instance's hands - an offer on screen, an opening under way: that one decides the case
    if ( auto own = ownLock_( sBackupLockId( folder ).name ) )
    {
        done( { .folder = folder, .alreadyInHand = true, .lock = std::move( own ) } );
        return;
    }
    // taken, not only asked about: from here till the case opens no other instance takes the case or its copy
    takeBackupLock_(
        folder,
        [done, folder]( const std::shared_ptr<Utils::InstanceLock>& lock, const bool heldElsewhere )
        {
            if ( heldElsewhere )
            {
                done( { .openElsewhere = true } );
                return;
            }
            // with autosave off there is no copy to look for: the lock alone goes to the opening, as with no copy
            if ( !sInstance || !sInstance->isAutosaveEnabled() )
            {
                done( { .lock = lock } );
                return;
            }
            // only a listed copy is read in: in wasm mounting a database that is not there makes an empty one
            sHasBackup(
                folder,
                [done, folder, lock]( const bool has )
                {
                    if ( !has )
                    {
                        done( { .lock = lock } );
                        return;
                    }
                    sReadBackup(
                        folder,
                        [done, lock]( const BackupData& data )
                        {
                            auto held = data;
                            held.lock = lock;
                            done( held );
                        } );
                } );
        } );
}

void AutosavePlugin::holdForOpening( std::shared_ptr<Utils::InstanceLock> lock, std::filesystem::path folder )
{
    if ( !sInstance )
        return;
    // one opening at a time whether autosave is on or off: its callback ends it by releaseChosenBackup
    sInstance->openingUnderWay_ = true;
    // with autosave off too the lock is handed over: there is no copy, but the case is locked from its choice on
    sInstance->chosenLock_ = std::move( lock );
    sInstance->chosenFolder_ = std::move( folder );
}

void AutosavePlugin::releaseChosenBackup()
{
    if ( !sInstance )
        return;
    sInstance->chosenLock_.reset();
    sInstance->chosenFolder_.clear();
    sInstance->openingUnderWay_ = false;
}

void AutosavePlugin::takeBackupLock_(
    const std::filesystem::path& folder,
    std::function<void( std::shared_ptr<Utils::InstanceLock> lock, bool heldElsewhere )> onTaken )
{
    auto lockId = sBackupLockId( folder );
    // handed to an opening under way, or kept by an offer still on screen: this instance holds it, and a second take
    // would be refused by this very instance
    if ( auto own = ownLock_( lockId.name ) )
    {
        onTaken( std::move( own ), false );
        return;
    }
    Utils::InstanceLock::tryTake(
        std::move( lockId ),
        [onTaken = std::move( onTaken ), folder]( std::unique_ptr<Utils::InstanceLock> lock, const bool heldElsewhere )
        {
            // not taken for a reason of its own - a file that cannot be written, an error of the Web Locks: the case
            // goes on without the mark, as before the marks were
            if ( !lock && !heldElsewhere )
                Logs::warn( "Autosave backup {} goes on without its lock", PathUtils::pathToString( folder ) );
            std::shared_ptr<Utils::InstanceLock> taken( std::move( lock ) );
            if ( taken && sInstance )
            {
                auto& offered = sInstance->offeredLocks_;
                std::erase_if( offered, []( const auto& weak ) { return weak.expired(); } );
                offered.push_back( taken );
            }
            onTaken( std::move( taken ), heldElsewhere );
        } );
}

bool AutosavePlugin::holdsLock_( const std::string& name )
{
    return ( sInstance && sInstance->caseLock_ && sInstance->caseLock_->id().name == name ) || ownLock_( name );
}

std::shared_ptr<Utils::InstanceLock> AutosavePlugin::ownLock_( const std::string& name )
{
    if ( !sInstance )
        return {};
    if ( sInstance->chosenLock_ && sInstance->chosenLock_->id().name == name )
        return sInstance->chosenLock_;
    for ( const auto& weak : sInstance->offeredLocks_ )
    {
        if ( auto lock = weak.lock(); lock && lock->id().name == name )
            return lock;
    }
    return {};
}

void AutosavePlugin::takeFirstBackup_(
    std::vector<std::filesystem::path> folders, std::function<void( const BackupData& )> done )
{
    if ( folders.empty() )
    {
        done( {} );
        return;
    }
    const auto folder = folders.front();
    folders.erase( folders.begin() );
    takeBackupLock_(
        folder,
        [folder, folders = std::move( folders ),
         done]( const std::shared_ptr<Utils::InstanceLock>& lock, const bool heldElsewhere ) mutable
        {
            // another instance took it since the list was made: the next one
            if ( heldElsewhere )
            {
                takeFirstBackup_( std::move( folders ), std::move( done ) );
                return;
            }
            sReadBackup(
                folder,
                [folders = std::move( folders ), done, lock]( const BackupData& data ) mutable
                {
                    if ( data.newerFormat )
                    {
                        Logs::info(
                            "Autosave backup {} is of a newer build and is left for it",
                            PathUtils::pathToString( data.folder ) );
                        // read in only to be looked at: its database stays, the memory it took goes
                        Utils::PersistentFolder::unmount( data.folder );
                    }
                    else if ( !data.folder.empty() )
                    {
                        auto held = data;
                        held.lock = lock;
                        done( held );
                        return;
                    }
                    // an empty one, or one this build cannot read: its lock goes with this call
                    takeFirstBackup_( std::move( folders ), std::move( done ) );
                } );
        } );
}

void AutosavePlugin::restoreBackup(
    const std::filesystem::path& folder, const std::optional<WebServices::CaseDataResult>& card,
    const CaseManagement::CloneAfterOpen& cloneAfterOpen,
    std::function<void( const MR::Expected<std::string, CaseManagement::RestoreFromBackupError>& restored )> onDone )
{
    Logs::info( "Restore autosave backup {}", PathUtils::pathToString( folder ) );
    CaseManagement::restoreCaseFromBackupWithProgress(
        folder, card, cloneAfterOpen,
        [folder, onDone = std::move( onDone )](
            const MR::Expected<std::string, CaseManagement::RestoreFromBackupError>& restored )
        {
            // what the user is told is the caller's, success and failure alike; the English line of a failure is logged
            // where it happened
            if ( !restored )
            {
                // a copy that cannot be read or opened would fail the same way at every start
                if ( restored.error().copyUnreadable )
                    deleteBackup( folder );
                // the case was not locked: the copy waits for another time, and the memory it was read into goes
                else
                    setBackupAside( folder );
            }
            if ( onDone )
                onDone( restored );
        } );
}

void AutosavePlugin::setBackupAside( const std::filesystem::path& folder )
{
    Utils::PersistentFolder::unmount( folder );
}

void AutosavePlugin::deleteBackup( const std::filesystem::path& folder )
{
    Logs::info( "Delete autosave backup {}", PathUtils::pathToString( folder ) );
    sDeleteBackupFolder( folder );
}

void AutosavePlugin::hasBackupOf( const std::string& cloudId, std::function<void( bool has )> onDone )
{
    // with autosave off no copy is offered: there is none to speak of
    if ( !sInstance || !sInstance->isAutosaveEnabled() )
    {
        onDone( false );
        return;
    }
    // copy cleanup deletes would be seen here as kept
    if ( sInstance->cleanupRunning_ )
    {
        sInstance->afterCleanup_.push_back( [cloudId, onDone = std::move( onDone )]() mutable
                                            { hasBackupOf( cloudId, std::move( onDone ) ); } );
        return;
    }
    sHasBackup( sBackupFolderOf( cloudId ), std::move( onDone ) );
}

std::filesystem::path AutosavePlugin::backupToAttach()
{
    // the open case's own copy: this instance holds its lock, so it is never among the left-behind ones
    if ( sInstance && sInstance->caseOpened_ )
    {
        std::lock_guard<std::mutex> guard( sInstance->mutex_ );
        std::error_code ec;
        const auto& folder = sInstance->backupFolder_;
        return !folder.empty() && std::filesystem::exists( folder / cBackupRootFile, ec ) ? folder
                                                                                          : std::filesystem::path{};
    }
    std::filesystem::path found;
#ifndef __EMSCRIPTEN__
    // cleanup at start may be deleting what would be found
    if ( sInstance && sInstance->cleanupRunning_ )
        return found;
    // answered at once on the desktop
    listLeftBehindBackups_(
        [&found]( const std::vector<std::filesystem::path>& leftBehind )
        {
            if ( !leftBehind.empty() )
                found = leftBehind.front();
        } );
#endif
    return found;
}

void AutosavePlugin::listLeftBehindBackups_(
    std::function<void( const std::vector<std::filesystem::path>& leftBehind )> onDone )
{
    sListBackupFolders(
        [onDone = std::move( onDone )]( std::vector<std::filesystem::path> folders )
        {
            std::vector<Utils::InstanceLockId> lockIds;
            for ( const auto& folder : folders )
                lockIds.push_back( sBackupLockId( folder ) );
            Utils::queryHeldInstanceLocks(
                lockIds,
                [onDone, folders = std::move( folders )]( const std::set<std::string>& held )
                {
                    std::vector<std::filesystem::path> leftBehind;
                    for ( const auto& folder : folders )
                    {
                        const auto name = sBackupLockId( folder ).name;
                        if ( !held.contains( name ) )
                        {
                            leftBehind.push_back( folder );
                            continue;
                        }
                        // the case of another running instance, not work left behind; this instance's own is no news
                        if ( !holdsLock_( name ) )
                            Logs::info(
                                "Autosave backup {} is open in another instance", PathUtils::pathToString( folder ) );
                    }
                    onDone( leftBehind );
                } );
        } );
}

void AutosavePlugin::deleteExpiredBackups_( const std::chrono::milliseconds maxAge, std::function<void()> onDone )
{
    sListBackups(
        [maxAge, onDone = std::move( onDone )]( std::vector<ListedBackup> backups )
        {
            std::erase_if( backups, [maxAge]( const auto& backup ) { return !backup.age || *backup.age < maxAge; } );
            if ( backups.empty() )
            {
                if ( onDone )
                    onDone();
                return;
            }
            auto left = std::make_shared<size_t>( backups.size() );
            for ( const auto& backup : backups )
            {
                if ( !sInstance )
                    return;
#ifndef __EMSCRIPTEN__
                if ( Threading::stopRequested() )
                    return;
                // desktop lock is not waited for: CaseOpened, which takes it under mutex_, waits here till ours goes
                std::lock_guard<std::mutex> guard( sInstance->mutex_ );
#endif
                Utils::InstanceLock::tryTake(
                    sBackupLockId( backup.folder ),
                    [backup, left, onDone]( std::unique_ptr<Utils::InstanceLock> lock, const bool )
                    {
                        // held by running instance - or lock failed: left as is. wasm answers on main thread, where
                        // CaseOpened sets backupFolder_
                        if ( lock && sInstance )
                        {
                            if ( sInstance->backupFolder_ != backup.folder )
                            {
                                Logs::info(
                                    "Autosave backup {} untouched for {} days is deleted",
                                    PathUtils::pathToString( backup.folder ),
                                    std::chrono::duration_cast<std::chrono::hours>( *backup.age ).count() / 24 );
                                sDeleteBackupFolder( backup.folder );
                            }
                            lock.reset();
                        }
                        if ( --*left == 0 && onDone )
                            onDone();
                    } );
            }
        } );
}

void AutosavePlugin::finishCleanup_()
{
    if ( !sInstance )
        return;
    sInstance->cleanupRunning_ = false;
    auto waiting = std::move( sInstance->afterCleanup_ );
    sInstance->afterCleanup_.clear();
    for ( auto& query : waiting )
        query();
}

bool AutosavePlugin::isAutosaveEnabled() const
{
    return MLHelpers::getConfig<bool, "technical.Plugins.Autosave.active">();
}

void AutosavePlugin::init( MR::Viewer* viewer_ )
{
    MR::ViewerPlugin::init( viewer_ );

    stopped_ = false;
    saveTriggerOn_ = false;
    caseOpened_ = false;
    timer_ = MLHelpers::getConfig<int, "technical.Plugins.Autosave.saveEvery">();

    savePrintableModels_ = MLHelpers::getConfig<bool, "technical.Plugins.Autosave.savePrintableModels">();
    saveFakeGingiva_ = MLHelpers::getConfig<bool, "technical.Plugins.Autosave.saveFakeGingiva">();

    // viewers write no copies; copies of main application are not theirs to delete
    const int days = MLHelpers::getConfig<int, "technical.Plugins.Autosave.deleteAfterDays">();
    if ( !Application::isViewer() && days > 0 )
    {
        const std::chrono::milliseconds maxAge = std::chrono::days( days );
        cleanupRunning_ = true;
#ifdef __EMSCRIPTEN__
        // list and Web Locks answer on main thread only; deletion there is asynchronous anyway
        deleteExpiredBackups_( maxAge, &AutosavePlugin::finishCleanup_ );
#else
        Threading::runInBackground(
            [maxAge]()
            {
                deleteExpiredBackups_( maxAge, {} );
                return true;
            },
            []( const bool ) { finishCleanup_(); } );
#endif
    }

    if ( isAutosaveEnabled() )
        autosaveTask_.run( [&]() { autosaveRoutine_(); } );
}

void AutosavePlugin::shutdown()
{
    if ( isAutosaveEnabled() )
    {
        dataConnection_.disconnect();
        stopped_ = true;
        autosaveTask_.wait();
        // no copy is deleted here: a case closed before the exit took its own with it, and one still open means the
        // application is shut down after a crash MeshLib caught - its copy is the work to offer at the next start
    }
}

void AutosavePlugin::saveData( const bool forceBackup )
{
    if ( isAutosaveEnabled() )
        cloneObjectsToSave_( forceBackup );
}

void AutosavePlugin::removeBackup( bool saveFolder )
{
    objectsTree_ = {};
    if ( backupFolder_.empty() )
        return;
    // the open case writes on into its folder: what it holds goes, and in wasm its database is emptied with it
    if ( saveFolder && caseOpened_ )
    {
        // the root first: a folder whose root is gone holds no copy, whatever else could not be removed
        std::error_code ec;
        std::vector<std::filesystem::path> entries{ backupFolder_ / cBackupRootFile };
        for ( const auto& entry : std::filesystem::directory_iterator( backupFolder_, ec ) )
            if ( entry.path().filename() != cBackupRootFile )
                entries.push_back( entry.path() );
        for ( const auto& entry : entries )
        {
            std::filesystem::remove_all( entry, ec );
            if ( ec )
                Logs::error(
                    "Clearing {} failed: {}", PathUtils::pathToString( entry ), MR::systemToUtf8( ec.message() ) );
        }
        Utils::PersistentFolder::persist( backupFolder_ );
        return;
    }
    // a copy of a closed case or one refused at start goes whole
    sDeleteBackupFolder( backupFolder_ );
}

void AutosavePlugin::takeBackupFolder_( std::filesystem::path folder )
{
    backupFolder_ = std::move( folder );
    if ( !Utils::PersistentFolder::isMounted( backupFolder_ ) )
        Utils::PersistentFolder::mount( backupFolder_, false, {} );
    std::error_code ec;
    std::filesystem::create_directories( backupFolder_, ec );
    if ( ec )
        Logs::error(
            "Failed to create backup folder {}: {}", PathUtils::pathToString( backupFolder_ ),
            MR::systemToUtf8( ec.message() ) );
    takeCaseLock_( backupFolder_ );
}

void AutosavePlugin::takeCaseLock_( const std::filesystem::path& folder )
{
    // the lock taken when the case was chosen, handed by holdForOpening, goes on; a case keeps the lock it holds; a new
    // key's lock is taken before the old one goes
    const auto lockId = sBackupLockId( folder );
    if ( chosenLock_ && chosenLock_->id().name == lockId.name )
        caseLock_ = std::move( chosenLock_ );
    else if ( !caseLock_ || caseLock_->id().name != lockId.name )
        caseLock_ = std::make_shared<Utils::InstanceLock>( lockId );
    // the opening holdForOpening began goes on till its callback has run, which ends it by releaseChosenBackup
    chosenLock_.reset();
    chosenFolder_.clear();
}

void AutosavePlugin::followCaseKey_()
{
    if ( !caseOpened_ || backupFolder_.empty() )
        return;
    const auto folder = sCaseBackupFolder();
    if ( folder == backupFolder_ )
        return;
    Logs::info(
        "Autosave copy of the case moves from {} to {}", PathUtils::pathToString( backupFolder_ ),
        PathUtils::pathToString( folder ) );
    // what it holds is in the CMS by the save that has just been done: the old folder goes whole
    sDeleteBackupFolder( backupFolder_ );
    takeBackupFolder_( folder );
}

void AutosavePlugin::cloneObjectsToSave_( const bool forceBackup )
{
    if ( backupInProgress_ )
        return; // do nothing backup because process is running and new data backuping doesn't seem necessary

    mapOriginalMeshToBackupObject_.clear();

    // clone objects from scene
    if ( !objectsTree_ || forceBackup )
    {
        // full backup
        objectsTree_ = updateObjectsRecursive_( nullptr, MR::SceneRoot::getSharedPtr(), true );
    }
    else
    {
        // if previous backup is success then we prepare backup for only changed object
        objectsTree_ = updateObjectsRecursive_( objectsTree_, MR::SceneRoot::getSharedPtr(), false );
    }
    mapOriginalMeshToBackupObject_.clear();

    std::lock_guard<std::mutex> guard( mutex_ );
    backupInProgress_ = true;
    saveTriggerOn_ = true;
    lastBackupTime_ = std::chrono::system_clock::now();
}

std::shared_ptr<MR::Object> AutosavePlugin::cloneObjectToSave_(
    const std::shared_ptr<MR::Object>& obj, const std::shared_ptr<MR::Object>& clone, bool forceBackup )
{
    if ( const auto objDental = std::dynamic_pointer_cast<DataModel::DentalMeshObject>( obj ) )
    {
        const auto clonedDentalObj =
            std::dynamic_pointer_cast<DataModel::DentalMeshObject>( objDental->shallowClone() );

        const auto it = mapOriginalMeshToBackupObject_.find( objDental->meshPtr() );
        if ( it != mapOriginalMeshToBackupObject_.end() ) // mesh found -> link to saved backup mesh
        {
            it->second->markModelAsShared();
            clonedDentalObj->markModelAsShared();
        }
        else
        {
            mapOriginalMeshToBackupObject_[objDental->meshPtr()] = clonedDentalObj;
        }

        // check if mesh is not changed after last backup
        if ( !forceBackup && !objDental->needBackup() )
            clonedDentalObj->skipModelSerialization( true );

        // reset flag that mesh was changed
        objDental->setNeedBackup( false );

        // save path to shared model from previous backup
        if ( const auto objPreviousBackupModel = std::dynamic_pointer_cast<DataModel::DentalMeshObject>( clone ) )
            clonedDentalObj->setLinkToBackupModel( objPreviousBackupModel->getLinkToModel() );
        return clonedDentalObj;
    }
    return obj->clone();
}

std::shared_ptr<MR::Object> AutosavePlugin::updateObjectsRecursive_(
    std::shared_ptr<MR::Object> clone, std::shared_ptr<MR::Object> obj, bool forceBackup )
{
    const auto tree = cloneObjectToSave_( obj, clone, forceBackup );
    const auto& children = obj->children();

    if ( auto metadata = std::dynamic_pointer_cast<DataModel::CaseMetadata>( tree ) )
    {
        metadata->backup = true;
    }

    int indexWithoutSkippedChildren = 0;
    for ( int i = 0; i < children.size(); ++i )
    {
#ifndef VIEWER_ONLY
        if ( std::dynamic_pointer_cast<MR::ObjectVoxels>( children[i] ) )
            continue;
#endif
        if ( std::dynamic_pointer_cast<DataModel::SerializationPreventer>( children[i] ) || children[i]->isAncillary() )
        {
            continue;
        }
        if ( !savePrintableModels_ && std::dynamic_pointer_cast<DataModel::Fillers>( children[i] ) )
        {
            continue;
        }
        if ( ( std::dynamic_pointer_cast<DataModel::PrintableModel>( children[i] ) ||
               std::dynamic_pointer_cast<DataModel::Aligner>( children[i] ) ) )
        {
            continue;
        }
        if ( !saveFakeGingiva_ && std::dynamic_pointer_cast<DataModel::FakeGingiva>( children[i] ) )
        {
            continue;
        }

        if ( forceBackup || !clone )
        {
            tree->addChild( updateObjectsRecursive_( nullptr, children[i], true ) );
        }
        else
        {
            if ( clone->children().size() > indexWithoutSkippedChildren &&
                 clone->children()[indexWithoutSkippedChildren]->name() == children[i]->name() )
            {
                tree->addChild( updateObjectsRecursive_(
                    clone->children()[indexWithoutSkippedChildren], children[i], forceBackup ) );
            }
            else
            {
                tree->addChild( updateObjectsRecursive_( nullptr, children[i], true ) );
                forceBackup = true;
            }
        }
        ++indexWithoutSkippedChildren;
    }

    if ( clone )
    {
        clone.reset();
    }

    return tree;
}

void removeMeshesRecursive( const std::shared_ptr<MR::Object>& tree )
{
    if ( auto meshObj = std::dynamic_pointer_cast<DataModel::DentalMeshObject>( tree ) )
    {
        meshObj->cleanMesh();
    }

    for ( auto& obj : tree->children() )
    {
        removeMeshesRecursive( obj );
    }
}

void AutosavePlugin::autosaveRoutine_()
{
    while ( !stopped_ )
    {
        {
            std::lock_guard<std::mutex> guard( mutex_ );
            if ( caseOpened_ )
            {
                if ( saveTriggerOn_ )
                {
                    if ( objectsTree_ && !backupFolder_.empty() && std::filesystem::exists( backupFolder_ ) )
                    {
                        makeDataBackup_( objectsTree_ );
                        removeMeshesRecursive( objectsTree_ );
                    }
                    backupInProgress_ = false;
                    saveTriggerOn_ = false;
                    continue;
                }
                else // run by timer if needed
                {
                    const auto caseLastActivityTime = LastActivityTime::instance()->getCaseLastActivityTime();
                    const auto now = std::chrono::system_clock::now();
                    // the last try was refused: tried again saveEvery after the refusal, with no new activity needed -
                    // what it was to save is unsaved still. A save meanwhile sets lastBackupTime_ and ends that
                    if ( timerRefused_.exchange( false ) && !lastBackupTime_ )
                        refusedAt_ = now;
                    if ( lastBackupTime_ )
                        refusedAt_.reset();
                    const auto countFrom = lastBackupTime_ ? lastBackupTime_ : refusedAt_;
                    const bool unsaved = refusedAt_ ||
                        ( caseLastActivityTime && lastBackupTime_ &&
                          lastBackupTime_.value() < caseLastActivityTime.value() );
                    if ( countFrom && unsaved &&
                         std::chrono::duration_cast<std::chrono::seconds>( now - countFrom.value() ).count() >= timer_ )
                    {
                        lastBackupTime_ = {};
                        refusedAt_.reset();
                        // skip one frame to protect from empty event in MR::CommandLoop::appendCommand
                        LastActivityTime::instance()->skipCaseActivityFrames();
                        MR::CommandLoop::appendCommand(
                            [this]()
                            {
                                if ( !DataModel::isCaseOpened() )
                                    return;
                                // an operation under way - a save, a step of AI - works with the scene from its
                                // task: no copy of it half done; the next try comes saveEvery later, and a save
                                // that ends well resets the count anyway
                                if ( MR::ProgressBar::isOrdered() )
                                {
                                    Logs::info( "Autosave by timer postponed: an operation is in progress" );
                                    timerRefused_ = true;
                                    return;
                                }
                                Logs::info( "Run autosave by timer" );
                                if ( PluginsManager::autoSave() )
                                    return;
                                // refused - an export in progress, a tool not ready to save: the next try comes
                                // saveEvery later; left alone, the timer would never fire again till the case is
                                // saved or opened anew. Told to the loop of autosave, which holds the mutex while
                                // it writes a backup: the main thread does not wait
                                timerRefused_ = true;
                            } );
                    }
                }
            }
        }
        std::this_thread::sleep_for( std::chrono::milliseconds( 100 ) );
    }
}

void AutosavePlugin::makeDataBackup_( const std::shared_ptr<MR::Object>& preparingObjects )
{
    Logs::info( "Autosave is running..." );

    if ( !preparingObjects )
    {
        Logs::warn( "No objects for backup" );
        return;
    }

    Logs::info( "Backup case..." );
#ifdef __EMSCRIPTEN__
    auto tmp_path = backupFolder_ / ( "tmp" );
#else
    auto tmp_path = MR::UniqueTemporaryFolder();
#endif
    const auto res = DataModel::Case::instance().backup( *preparingObjects, tmp_path );
    if ( !res )
    {
        Logs::error( "Backup failed, error: {}", res.error() );
        return;
    }
    Logs::info( "Backup success.." );
    Logs::info( "Move folder..." );

    sMoveFilesFromFolderToFolder( tmp_path, backupFolder_ );

#ifdef __EMSCRIPTEN__
    std::error_code ec;
    if ( !std::filesystem::remove_all( tmp_path, ec ) )
        // result may be zero if folder_ did not exist to begin with, see
        // https://en.cppreference.com/w/cpp/filesystem/remove
        Logs::error( "Folder {} did not exist", PathUtils::pathToString( tmp_path ) );
#endif
    // wasm: the copy goes to its database in one transaction, another tab sees the previous one or this one
    Utils::PersistentFolder::persist( backupFolder_ );

    Logs::info( "Autosave completed." );
}

MRVIEWER_PLUGIN_REGISTRATION( AutosavePlugin );
