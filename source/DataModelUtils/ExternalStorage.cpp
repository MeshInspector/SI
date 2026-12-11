#include "ExternalStorage.h"

#include "CaseManagement.h"
#include "MainThread.h"
#include "WebServices/LCSCommunication.h"

#include "Utils/IndexedDB.h"
#include "Utils/MultithreadUtils.h"
#include "Utils/RandomUtils.h"
#include "Utils/RealFileSystem.h"

#include "MRMesh/MRSerializer.h"

#ifdef EMSCRIPTEN
#include "emscripten.h"
#endif // EMSCRIPTEN

const std::string INDEXED_DB_NAME_PREFIX = "SmileInspectorDB-";
const std::string UNCLAIMED_INDEXED_DB_NAME_PREFIX =
    "SmileInspectorUnclaimedDB-"; // outside the sweep of the prefix above
const std::string SHARED_INDEXED_DB_NAME = "SmileInspectorDB"; // the one all tabs used before
const std::chrono::milliseconds SYNC_POINT_TIMEOUT = std::chrono::seconds( 30 );
const std::chrono::milliseconds INIT_SYNC_POINT_TIMEOUT = std::chrono::seconds( 24 * 3600 );

using SyncPoint = Utils::Multithread::SyncPoint<bool>;

// The deadline counts from when the main loop runs @p start, not from when it is queued: a background tab runs the loop
// once a minute, and a write waiting in the queue for longer than the deadline would fail though nothing went wrong.
// Not MainThread::runAndWait, which has no such deadline; the viewer's loop, as no MainThread is handed here yet
MR::Expected<bool> sRunOnMainThreadAndWait(
    std::function<void( const SyncPoint& )> start, const std::chrono::milliseconds timeout = SYNC_POINT_TIMEOUT )
{
    SyncPoint started;
    SyncPoint finished;
    Threading::MainThread::viewer().post(
        [started, finished, start = std::move( start )]()
        {
            started.notify( true );
            start( finished );
        } );
    if ( const auto queued = started.wait( INIT_SYNC_POINT_TIMEOUT ); !queued )
        return MR::unexpected( queued.error() );
    return finished.wait( timeout );
}

using DoneCallback = std::function<void( const std::optional<std::string>& error )>;

// Starts @p call on the main thread, where the browser storage is reached from, and waits for the callback it is handed
std::optional<std::string> sWaitMainThread( std::function<void( DoneCallback )> call )
{
    const auto result = sRunOnMainThreadAndWait(
        [call = std::move( call )]( const SyncPoint& finished )
        {
            call( [finished]( const std::optional<std::string>& err )
                  { finished.notify( err ? MR::unexpected( *err ) : MR::Expected<bool>( true ) ); } );
        } );
    return result ? std::nullopt : std::optional<std::string>( result.error() );
}

RealFileSystemStorage::RealFileSystemStorage()
{
    Logs::info( "Real file system api created" );
}

RealFileSystemStorage::~RealFileSystemStorage()
{
    Logs::info( "Real file system api removed" );
}

#ifdef EMSCRIPTEN
// clang-format off
EM_JS(int, hasFileSystemAccessJs, (), {
  if ('showDirectoryPicker' in window) {
    return 1;
  }
  return 0;
});
// clang-format on

bool hasFileSystemAccess( std::optional<std::string>& error )
{
    const auto result = sRunOnMainThreadAndWait(
        []( const SyncPoint& finished )
        {
            bool enabled = hasFileSystemAccessJs() == 1;
            finished.notify(
                enabled ? MR::Expected<bool>( true )
                        : MR::unexpected( "File System Access API is not supported in this browser" ) );
        } );
    if ( !result )
    {
        error = result.error();
        return false;
    }
    return *result;
}

#endif // EMSCRIPTEN

bool RealFileSystemStorage::initStorage(
    const std::filesystem::path& localFolderPath, std::optional<std::string>& error )
{
#ifdef EMSCRIPTEN
    if ( !hasFileSystemAccess( error ) )
    {
        return false;
    }
#endif // EMSCRIPTEN
    const auto result = sRunOnMainThreadAndWait(
        [localFolderPath]( const SyncPoint& finished )
        {
            RealFileSystem::initRealFolder(
                localFolderPath.string(), [finished]() { finished.notify( true ); },
                [finished]( const std::optional<std::string>& err )
                { finished.notify( err ? MR::unexpected( *err ) : MR::Expected<bool>( false ) ); } );
        },
        INIT_SYNC_POINT_TIMEOUT );
    if ( !result )
    {
        error = result.error();
        return false;
    }
    return *result;
}

std::optional<std::string> RealFileSystemStorage::saveToStorage( const std::string& fileName )
{
    return sWaitMainThread( [fileName]( DoneCallback done ) { RealFileSystem::saveToRealFolder( fileName, done ); } );
}

std::optional<std::string> RealFileSystemStorage::readFromStorage( const std::string& fileName )
{
    return sWaitMainThread( [fileName]( DoneCallback done ) { RealFileSystem::readFromRealFolder( fileName, done ); } );
}

std::optional<std::string> RealFileSystemStorage::deleteInStorage( const std::string& fileName )
{
    return sWaitMainThread( [fileName]( DoneCallback done ) { RealFileSystem::deleteInRealFolder( fileName, done ); } );
}

std::optional<std::string> RealFileSystemStorage::deinitStorage( const std::vector<std::string>& storedFiles )
{
    std::string errorString;
    for ( const auto& file : storedFiles )
    {
        if ( const auto error = deleteInStorage( file ); error.has_value() )
        {
            errorString += ( errorString.empty() ? " " : ", " ) + file + " (" + *error + ")";
        }
    }
    if ( errorString.empty() )
    {
        return std::nullopt;
    }
    return "Failed to delete files in real file system:" + errorString;
}

// Every tab of the origin sees the same IndexedDB, so each keeps a database of its own: in a shared one, a tab
// creating its store clears the other tab's cache, and the upgrade that creates it waits on the other tab's connection
const std::string& sTabId()
{
    static const std::string id = Utils::Random::generateUuidStr();
    return id;
}

std::string sClaimedIndexedDBName()
{
    return INDEXED_DB_NAME_PREFIX + sTabId();
}

IndexedDBStorage::IndexedDBStorage( const std::string& storeName ) : storeName_( storeName )
{
    Logs::info( "IndexedDB API created" );
}

IndexedDBStorage::~IndexedDBStorage()
{
    Logs::info( "IndexedDB API removed" );
}

bool IndexedDBStorage::initStorage( const std::filesystem::path& localFolderPath, std::optional<std::string>& error )
{
    localFolderPath_ = localFolderPath;

    {
        const auto result = sRunOnMainThreadAndWait(
            []( const SyncPoint& finished )
            {
                IndexedDB::ensurePersistentStorage(
                    [finished]( bool granted, const std::optional<std::string>& err )
                    { finished.notify( err ? MR::unexpected( *err ) : MR::Expected<bool>( granted ) ); } );
            } );
        std::string resultStr = result && *result ? "granted" : "not granted";
        if ( !result )
        {
            resultStr += ", error: " + result.error();
        }
        Logs::info( "Persistent storage for IndexedDB is {}", resultStr );
    }

    // claimed again in case the startup claim failed; the sweep it repeats also takes the tabs closed since then
    dbName_ = sClaimedIndexedDBName();
    if ( const auto claimError = sWaitMainThread(
             [this]( DoneCallback done )
             {
                 IndexedDB::claimDatabase( dbName_, INDEXED_DB_NAME_PREFIX, UNCLAIMED_INDEXED_DB_NAME_PREFIX, done );
             } ) )
    {
        // the sweep of another tab would delete an unclaimed database in the middle of the export, so it is named with
        // the time the export starts and is swept only once it is older than any export runs
        Logs::warn( "IndexedDB database {} is not claimed: {}", dbName_, *claimError );
        const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch() );
        dbName_ = fmt::format( "{}{}-{}", UNCLAIMED_INDEXED_DB_NAME_PREFIX, nowMs.count(), sTabId() );
    }

    // emptied, not deleted, and on export rather than at startup: opening a tab must not wipe an older build's export
    if ( const auto clearError =
             sWaitMainThread( []( DoneCallback done ) { IndexedDB::clearDatabase( SHARED_INDEXED_DB_NAME, done ); } ) )
        Logs::warn( "IndexedDB database {} is not cleared: {}", SHARED_INDEXED_DB_NAME, *clearError );

    error = sWaitMainThread( [this]( DoneCallback done ) { IndexedDB::createStore( dbName_, storeName_, done ); } );
    return !error;
}

std::optional<std::string> IndexedDBStorage::saveToStorage( const std::string& fileName )
{
    return sWaitMainThread(
        [this, fileName]( DoneCallback done )
        { IndexedDB::saveFile( dbName_, storeName_, fileName, ( localFolderPath_ / fileName ).string(), done ); } );
}

std::optional<std::string> IndexedDBStorage::readFromStorage( const std::string& fileName )
{
    return sWaitMainThread(
        [this, fileName]( DoneCallback done )
        { IndexedDB::readFile( dbName_, storeName_, fileName, ( localFolderPath_ / fileName ).string(), done ); } );
}

std::optional<std::string> IndexedDBStorage::deleteInStorage( const std::string& fileName )
{
    return sWaitMainThread( [this, fileName]( DoneCallback done )
                            { IndexedDB::deleteFile( dbName_, storeName_, fileName, done ); } );
}

std::optional<std::string> IndexedDBStorage::deinitStorage( const std::vector<std::string>& )
{
    if ( localFolderPath_.empty() )
        return std::nullopt;
    return sWaitMainThread( [this]( DoneCallback done ) { IndexedDB::deleteDatabase( dbName_, done ); } );
}

WebStorage::WebStorage(
    const WebServices::CMSFileType filesType, const std::string& fileNamePrefix, const bool keepLocalFiles )
  : filesType_( filesType ), fileNamePrefix_( fileNamePrefix ), keepLocalFiles_( keepLocalFiles )
{
    Logs::info( "Web storage api created" );
}

WebStorage::~WebStorage()
{
    Logs::info( "Web storage api removed" );
}

bool WebStorage::initStorage( const std::filesystem::path& localFolderPath, std::optional<std::string>& error )
{
    if ( !std::filesystem::exists( localFolderPath ) )
    {
        error = "Failed to init web storage, local folder doesn't exists; folder: " +
            PathUtils::pathToString( localFolderPath );
        return false;
    }
    std::string cloudCMSId = DataModel::Case::instance().getCloudCMSId();
    if ( cloudCMSId.empty() )
    {
        error = "Failed to init web storage, cloudCMSId is empty";
        return false;
    }
    cloudCMSId_ = std::move( cloudCMSId );
    localFolderPath_ = localFolderPath;
    return true;
}

std::optional<std::string> WebStorage::saveToStorage( const std::string& fileName )
{
    const auto storageFileName = toStorageFileName( fileName );
    auto result =
        CaseManagement::saveFileToCaseOnServerSync( cloudCMSId_, { localFolderPath_ / fileName, storageFileName } );
    if ( result.has_value() )
    {
        Logs::info(
            "File uploaded to web storage; cloudCMSId: {}, localFile: {}, externalfile: {}", cloudCMSId_, fileName,
            storageFileName );
        filesDesc_[result->name] = WebServices::CMSFileDescription{ .type = filesType_, .uuid = result->uuid };
        return std::nullopt;
    }
    return result.error();
}

std::optional<std::string> WebStorage::readFromStorage( const std::string& fileName )
{
    const auto storageFileName = toStorageFileName( fileName );
    auto result = CaseManagement::getFileFromCaseOnServerSync( cloudCMSId_, localFolderPath_, storageFileName );
    if ( result )
    {
        const auto& path = result->path;
        std::error_code ec;
        std::filesystem::rename( path, localFolderPath_ / fileName, ec );
        if ( ec )
        {
            return fmt::format(
                "Failed to rename downloaded file: {} to {}, error: {}", PathUtils::pathToString( path ),
                PathUtils::pathToString( localFolderPath_ / fileName ), MR::systemToUtf8( ec.message() ) );
        }
        else
        {
            Logs::info(
                "File downloaded from web storage; cloudCMSId: {}, localFile: {}, externalfile: {}", cloudCMSId_,
                fileName, storageFileName );
        }
    }
    return result.has_value() ? std::nullopt : std::optional<std::string>( result.error() );
}

std::optional<std::string> WebStorage::deleteInStorage( const std::string& fileName )
{
    const auto storageFileName = toStorageFileName( fileName );
    auto result = CaseManagement::deleteFileFromServerWithUpdatingManifest( { storageFileName, "" } );
    if ( result.has_value() )
    {
        Logs::info(
            "File deleted in web storage; cloudCMSId: {}, localFile: {}, externalfile: {}", cloudCMSId_, fileName,
            storageFileName );
        filesDesc_.erase( storageFileName );
    }
    return result.error();
}

std::optional<std::string> WebStorage::finishSuccessfulSession()
{
    const auto res = CaseManagement::updateManifest( filesDesc_ );
    if ( !res )
        return res.error();
    filesDesc_.clear();
    return std::nullopt;
}

std::optional<std::string> WebStorage::deinitStorage( const std::vector<std::string>& )
{
    if ( !filesDesc_.empty() )
    {
        std::vector<WebServices::CMSFile> storedFiles;
        storedFiles.reserve( filesDesc_.size() );
        std::transform(
            filesDesc_.begin(), filesDesc_.end(), std::back_inserter( storedFiles ),
            []( const auto& pair ) { return WebServices::CMSFile{ pair.first, pair.second.uuid }; } );
        auto result = CaseManagement::deleteFilesFromServerWithUpdatingManifest( storedFiles );
        if ( result.has_value() )
        {
            const std::string deletedFiles = std::accumulate(
                std::next( storedFiles.begin() ), storedFiles.end(), storedFiles.begin()->name,
                []( const std::string& a, const auto& b ) { return a + ", " + b.name; } );
            Logs::info(
                "Web storage deinitialized successfully; cloudCMSId: {}, deleted files: {}", cloudCMSId_,
                deletedFiles );
            filesDesc_.clear();
            return std::nullopt;
        }
        return result.error();
    }
    return std::nullopt;
}

std::string WebStorage::toStorageFileName( const std::string& fileName ) const
{
    return fileNamePrefix_ + fileName;
}

bool isLocalStorageAvailable()
{
#ifdef EMSCRIPTEN
    return hasFileSystemAccessJs() == 1;
#else
    return true;
#endif
}

bool isWebStorageAvailable()
{
    return DataModel::isCaseOpenedFromCMS();
}

void claimExportCache()
{
    IndexedDB::claimDatabase(
        sClaimedIndexedDBName(), INDEXED_DB_NAME_PREFIX, UNCLAIMED_INDEXED_DB_NAME_PREFIX,
        []( const std::optional<std::string>& error )
        {
            if ( error )
                Logs::warn( "IndexedDB database {} is not claimed at startup: {}", sClaimedIndexedDBName(), *error );
        } );
}

std::unique_ptr<iExternalStorage> getExternalExportCache()
{
#ifdef EMSCRIPTEN
    return std::make_unique<IndexedDBStorage>( std::string( "ExportCache" ) );
#endif // EMSCRIPTEN
    return nullptr;
}

std::string getExportFileNamePrefix()
{
    auto now = std::chrono::system_clock::now();
    return fmt::format( "export/{:%Y_%m_%d_%H_%M_%S}/", std::chrono::floor<std::chrono::seconds>( now ) );
}

bool sUploadLocalExportToCloud()
{
    return MLHelpers::getConfig<bool, "technical.Export.UploadLocalExportToCloudWithLCS">() &&
        WebServices::LCS::isLCSRunning() && isWebStorageAvailable();
}

std::unique_ptr<iExternalStorage> getExternalExportTarget( const bool useLocalStorage )
{
    bool keepLocalFiles = false;
    if ( useLocalStorage )
    {
#ifdef EMSCRIPTEN
        return std::make_unique<RealFileSystemStorage>();
#else
        if ( !sUploadLocalExportToCloud() )
            return nullptr;
        // the caller copies the files to the folder the user picks after the export, so the upload must not eat them
        keepLocalFiles = true;
#endif // EMSCRIPTEN
    }
    return std::make_unique<WebStorage>( WebServices::CMSFileType::Export, getExportFileNamePrefix(), keepLocalFiles );
}
