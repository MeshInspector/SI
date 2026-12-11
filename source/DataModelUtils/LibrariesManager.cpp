#include "LibrariesManager.h"

#include "TaskDownload.h"
#include "TaskManager.h"
#include "WebServices/CMSCommunication.h"
#include "WebServices/ConfigurationService.h"
#include "WebServices/WebAuthorization.h"

#include "Utils/sha256utils.h"

#include "MRMesh/MRSystemPath.h"

namespace
{

// Enough of the checksum to tell copies apart, little enough to keep the path short: all 64
// characters bring it close to the Windows limit
constexpr size_t cChecksumCharsInName = 16;

Threading::MainThread sMainThread;

std::string sComposeFileNameWithVersion( const std::string& name, const int version )
{
    std::filesystem::path fileName = name;
    return fmt::format(
        "{}.{}{}", PathUtils::pathToString( fileName.stem() ), version,
        PathUtils::pathToString( fileName.extension() ) );
}

} // namespace

namespace Libraries
{

void setMainThread( const Threading::MainThread& mainThread )
{
    sMainThread = mainThread;
}

const Threading::MainThread& mainThread()
{
    return sMainThread;
}

std::vector<Utils::CaseType> caseTypesForFile( const Json::Value& descriptionJson )
{
    // Read only a list that is there: the reflection takes a missing element for an error and throws, and a
    // record of the service may carry no description at all
    std::vector<Utils::CaseType> caseTypes;
    if ( descriptionJson.isObject() )
    {
        const Json::Value& caseTypeJson = descriptionJson["caseType"];
        if ( caseTypeJson.isArray() && !caseTypeJson.empty() )
            MLHelpers::JsonReflection::deserializeObject( caseTypes, caseTypeJson );
    }
    if ( !caseTypes.empty() )
        return caseTypes;

    caseTypes.reserve( size_t( Utils::CaseType::_count ) );
    for ( int caseType = 0; caseType < int( Utils::CaseType::_count ); ++caseType )
        caseTypes.push_back( Utils::CaseType( caseType ) );
    return caseTypes;
}

std::filesystem::path getBuiltInLibraryPath( const std::string& libraryName )
{
    return MR::SystemPath::getResourcesDirectory() / libraryName;
}

bool needDownload(
    const std::vector<Utils::CaseType>& casesTypes,
    const std::optional<std::unordered_set<Utils::CaseType>>& allowedCasesTypes )
{
    if ( allowedCasesTypes )
    {
        for ( const auto caseType : casesTypes )
        {
            if ( !allowedCasesTypes->contains( caseType ) )
                continue;
            return true;
        }
    }
    else
        return true;
    return false;
}

std::string composeCachedFileName( const std::string& name, const std::string& checksum, const int version )
{
    if ( checksum.empty() )
        return sComposeFileNameWithVersion( name, version );

    const std::filesystem::path fileName = name;
    return fmt::format(
        "{}.{}{}", PathUtils::pathToString( fileName.stem() ), checksum.substr( 0, cChecksumCharsInName ),
        PathUtils::pathToString( fileName.extension() ) );
}

void removeOtherCachedCopies(
    const std::filesystem::path& folder, const std::string& name, const std::filesystem::path& keep )
{
    const std::filesystem::path fileName = name;
    const auto prefix = PathUtils::pathToString( fileName.stem() ) + ".";
    const auto extension = PathUtils::pathToString( fileName.extension() );

    // advanced by increment: operator++ of range-for throws when folder changes under it, error_code or not
    std::error_code ec;
    for ( std::filesystem::directory_iterator it( folder, ec ); !ec && it != std::filesystem::directory_iterator();
          it.increment( ec ) )
    {
        const auto entryPath = it->path();
        const auto candidate = PathUtils::pathToString( entryPath.filename() );
        if ( entryPath == keep || candidate.size() <= prefix.size() + extension.size() )
            continue;
        if ( !candidate.starts_with( prefix ) || !candidate.ends_with( extension ) )
            continue;

        // what stands between the name and the extension is the version or the checksum, and never a
        // dot - that would be another library whose own name begins with this one
        const auto token = candidate.substr( prefix.size(), candidate.size() - prefix.size() - extension.size() );
        // error of its own: failed removal must not end the loop
        std::error_code removeEc;
        if ( token.find( '.' ) == std::string::npos )
            std::filesystem::remove( entryPath, removeEc );
    }
}

bool LibrariesManager::loadsFromServer() const
{
    return loadFromServer_();
}

std::optional<std::unordered_set<Utils::CaseType>> LibrariesManager::allowedCaseTypes_() const
{
    const auto& types = loadFromServerOnlyForCaseTypes_();
    if ( !types )
        return std::nullopt;
    return std::unordered_set<Utils::CaseType>( types->begin(), types->end() );
}

std::string LibrariesManager::downloadTaskName( const std::string& name )
{
    return "Download " + name;
}

std::string LibrariesManager::defaultLibraryName( const Utils::CaseType ) const
{
    return {};
}

std::vector<std::string> LibrariesManager::downloading( const Utils::CaseType caseType ) const
{
    std::vector<std::string> names;
    std::scoped_lock lock( downloadingMutex_ );
    for ( const auto& [name, caseTypes] : fetched_ )
    {
        if ( std::ranges::find( caseTypes, caseType ) == caseTypes.end() )
            continue;
        const auto state = TaskManager::instance().getTaskState( downloadTaskName( name ) );
        if ( !state )
            continue;
        // failed or canceled task is not waited for; restarted one is Pending again
        if ( *state == TaskManager::TaskState::Pending || *state == TaskManager::TaskState::Running ||
             ( *state == TaskManager::TaskState::Finished && unlisted_.contains( name ) ) )
            names.push_back( name );
    }
    return names;
}

void LibrariesManager::settleDownload_( const std::string& name )
{
    std::scoped_lock lock( downloadingMutex_ );
    unlisted_.erase( name );
}

void LibrariesManager::initDataFromServer( const Json::Value& manifestJson )
{
    if ( !manifestJson.isObject() || !manifestJson["files"] )
        return;

    const std::filesystem::path cacheFolder = cacheFolder_();
    if ( cacheFolder.empty() )
        return;

    std::error_code ec;
#ifdef __EMSCRIPTEN__
    const auto tmp_path = cacheFolder / ( "tmp" );
    if ( !std::filesystem::exists( tmp_path, ec ) )
        create_directories( tmp_path, ec );
#endif

    std::map<std::string, WebServices::CMSFileDescription> filesDesc;
    MLHelpers::JsonReflection::deserializeObject<
        MLHelpers::JsonReflection::Flags::allowRawJson | MLHelpers::JsonReflection::Flags::allowMissingItems |
        MLHelpers::JsonReflection::Flags::allowUnusedItems>( filesDesc, manifestJson["files"] );

    onManifestRead_();

    const auto allowedCaseTypes = allowedCaseTypes_();
    const auto logName = logName_();
    // only called once the manifest came from the configuration service, so the service is enabled here
    const bool downloadsFromConfigurationService = loadFromConfigurationService_();
    if ( !downloadsFromConfigurationService )
        Logs::info(
            "{} files are not downloaded, only the copies already stored are used: LoadFromConfigurationService of "
            "the kind is off",
            logName );
    std::vector<std::shared_ptr<TaskManager::ITask>> filesToDownloadInBackground;
    for ( const auto& [name, desc] : filesDesc )
    {
        if ( desc.type != fileType_() )
            continue;

        const auto casesTypes = caseTypesForFile( desc.descriptionJson );

        const auto pathToStoredFile = cacheFolder / composeCachedFileName( name, desc.checksum, desc.version );

        // The name carries the checksum, so a file that is there was checked when it was stored
        if ( std::filesystem::exists( pathToStoredFile, ec ) )
        {
            Logs::info( "{} {} already exists. No need to download.", logName, name );
            for ( const auto caseType : casesTypes )
                filesOnServer_[caseType].push_back( { name, pathToStoredFile, desc.version } );
            continue;
        }

        if ( !downloadsFromConfigurationService || !needDownload( casesTypes, allowedCaseTypes ) )
            continue;

        std::shared_ptr<TaskDownload> task = std::make_shared<TaskDownload>();
        task->name = downloadTaskName( name );
        task->priority = 0;
        for ( const auto caseType : casesTypes )
        {
            if ( allowedCaseTypes && !allowedCaseTypes->contains( caseType ) )
                continue;

            if ( caseType == Utils::CaseType::Orthodontical )
                task->priority = 1;
            // what a case type opens with goes first
            if ( defaultLibraryName( caseType ) == name )
                task->priority = 2;
        }

        TaskDownload::DownloadData data;
        data.name = name;
        data.type = TaskDownload::FileForDownloadType::Config;
        data.authToken = WebServices::WebAuthorization::instance().getAccessToken();
#ifdef __EMSCRIPTEN__
        data.folder = tmp_path;
#endif
        task->setData( std::move( data ) );

        task->onFinished = [this, name, logName, pathToStoredFile, casesTypes, allowedCaseTypes, version = desc.version,
                            checksum = desc.checksum]( std::shared_ptr<TaskManager::ITaskResult> result )
        {
            const auto resDownload = std::dynamic_pointer_cast<TaskDownload::DownloadResult>( result );
            if ( !resDownload )
            {
                settleDownload_( name );
                return;
            }

            Logs::info( "{} '{}' downloaded successfully!", logName, name );

            std::error_code ec;
            // Checked before it is moved, so a damaged download never becomes a cached copy
            if ( !checksumMatches( resDownload->filePath, checksum ) )
            {
                Logs::error( "{} '{}' does not match the checksum of the manifest", logName, name );
                std::filesystem::remove( resDownload->filePath, ec );
                settleDownload_( name );
                return;
            }

            if ( std::filesystem::exists( pathToStoredFile, ec ) )
                Logs::info( "{} {} already exists", logName, name );
            else
                std::filesystem::rename( resDownload->filePath, pathToStoredFile, ec );

            std::filesystem::remove( resDownload->filePath, ec );
            removeOtherCachedCopies( pathToStoredFile.parent_path(), name, pathToStoredFile );

            sMainThread.post(
                [this, name, pathToStoredFile, casesTypes, allowedCaseTypes, version]
                {
                    for ( const auto caseType : casesTypes )
                        filesOnServer_[caseType].push_back( { name, pathToStoredFile, version } );
                    settleDownload_( name );
                    onFileStored_( name, casesTypes, allowedCaseTypes );
                } );
        };
        // left unlisted: task state is Failed, and restart counts it again
        task->onError = [name, logName]( const std::string& error )
        {
            Logs::error( "Can't load {} '{}' from server: {}", logName, name, error );
        };
        {
            std::scoped_lock lock( downloadingMutex_ );
            fetched_[name] = casesTypes;
            unlisted_.insert( name );
        }
        filesToDownloadInBackground.push_back( std::move( task ) );
    }

    if ( !filesToDownloadInBackground.empty() )
    {
        Logs::info( "Run worker to download {} files in background...", logName );
        TaskManager::instance().addTasks( std::move( filesToDownloadInBackground ) );
    }
}

std::vector<LibraryFileInfo> LibrariesManager::getAvailableLibrariesForCaseType( const Utils::CaseType caseType ) const
{
    std::vector<LibraryFileInfo> listed;
    // sources come from the highest priority down, so the first file of a name is the one that stays
    const auto add = [&listed]( const LibraryFileInfo& file )
    {
        if ( !std::ranges::any_of( listed, [&file]( const LibraryFileInfo& f ) { return f.name == file.name; } ) )
            listed.push_back( file );
    };

    for ( const auto& file : addedByHand_ )
        add( file );
    for ( const auto& file : lookUpFiles_() )
        add( file );

    // fetched files name their case types themselves, in the manifest; LoadFromServerOnlyForCaseTypes picked them
    if ( const auto it = filesOnServer_.find( caseType ); it != filesOnServer_.end() )
        for ( const auto& file : it->second )
            add( file );

    // AvailableLibraries lists built-in files only, and offers none of them to a case type it does not list
    const AvailableLibraries* builtIn = availableLibraries_();
    if ( !builtIn || !builtIn->contains( caseType ) )
        return listed;
    for ( const auto& name : builtIn->at( caseType ) )
    {
        std::error_code ec;
        if ( const auto path = getBuiltInLibraryPath( name ); std::filesystem::exists( path, ec ) )
            add( { name, path } );
    }
    return listed;
}

LibraryFileInfo LibrariesManager::addFromDisk( const std::filesystem::path& path )
{
    LibraryFileInfo file{ PathUtils::pathToString( path.filename() ), path };
    if ( std::erase_if( addedByHand_, [&file]( const LibraryFileInfo& f ) { return f.name == file.name; } ) > 0 )
        Logs::warn( "{} {} picked from disk again, the earlier one is replaced", logName_(), file.name );
    Logs::info( "{} added from disk: {}", logName_(), PathUtils::pathToString( path ) );
    addedByHand_.push_back( file );
    return file;
}

std::vector<LibraryFileInfo> LibrariesManager::lookUpFiles_() const
{
    std::vector<LibraryFileInfo> files;
    for ( const auto& folder : lookUpFolders_() )
    {
        std::error_code ec;
        const auto folderPath = PathUtils::stringToPath( folder );
        // folders absent on this computer are not worth a word
        if ( !std::filesystem::is_directory( folderPath, ec ) )
            continue;

        for ( const auto& entry : std::filesystem::directory_iterator( folderPath, ec ) )
        {
            if ( entry.is_regular_file( ec ) &&
                 MR::toLower( PathUtils::pathToString( entry.path().extension() ) ) == ".zip" )
                files.push_back( { PathUtils::pathToString( entry.path().filename() ), entry.path() } );
        }
    }
    return files;
}

} // namespace Libraries
