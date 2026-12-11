#include "LibrariesTeethManager.h"

#include "Application.h"
#include "LibrariesManager.h"
#include "TaskManager.h"
#include "WebServices/CMSCommunication.h"

#include "DataModel/Library.h"

#include "Utils/StringUtils.h"

#include "MRMesh/MRObjectLoad.h"

namespace
{

bool sIsLibraryDownloading( const std::string& name )
{
    const auto state = TaskManager::instance().getTaskState( Libraries::LibrariesManager::downloadTaskName( name ) );
    if ( state )
        return *state == TaskManager::TaskState::Pending || *state == TaskManager::TaskState::Running;
    return false;
}

MR::Expected<DataModel::CaseTree> sReadLibraryTree( const std::filesystem::path& path )
{
    std::error_code ec;
    if ( !std::filesystem::exists( path, ec ) )
        return MR::unexpected( fmt::format( "Library file does not exist ({})", ec ? ec.message() : "not found" ) );
    return DataModel::loadFromFile( path, DataModel::CaseFileType::Default );
}

} // namespace

namespace Libraries
{

std::shared_ptr<DataModel::Library> getLibrary( const Utils::CaseType caseType )
{
    return LibrariesTeeth::instance().getLibrary( caseType );
}

MR::Expected<void> checkDefaultTeethLibraryAvailable( const Utils::CaseType caseType )
{
    if ( !getLibrary( caseType ) )
    {
        const std::string libraryName = LibrariesTeeth::instance().defaultLibraryName( caseType );
        if ( sIsLibraryDownloading( libraryName ) )
            return MR::unexpected( DEFAULT_TEETH_LIBRARY_LOADING );
        return MR::unexpected( NO_DEFAULT_TEETH_LIBRARY );
    }
    return {};
}

MR::Expected<void> checkTeethLibraryForCaseTypeAvailable( const Utils::CaseType caseType )
{
    if ( !LibrariesTeeth::instance().getAvailableLibrariesForCaseType( caseType ).empty() )
        return {};
    return MR::unexpected( NO_TEETH_LIBRARIES_FOR_CURRENT_CASE_TYPE );
}

LibrariesTeeth& LibrariesTeeth::instance()
{
    static LibrariesTeeth instance;
    return instance;
}

std::shared_ptr<DataModel::Library> LibrariesTeeth::getLibraryFromPath( const std::filesystem::path& path )
{
    const auto libraryTree = sReadLibraryTree( path );
    const auto library = libraryTree ? std::dynamic_pointer_cast<DataModel::Library>( libraryTree->root ) : nullptr;
    if ( library )
        Logs::info( "Loading teeth library: {}", PathUtils::pathToString( path ) );
    else if ( !libraryTree )
        Logs::error( "Failed to load library: {}, message: {}", PathUtils::pathToString( path ), libraryTree.error() );
    else
        Logs::error( "Failed to load library: {}, the file holds no library", PathUtils::pathToString( path ) );
    return library;
}

std::shared_ptr<DataModel::Library> LibrariesTeeth::getLibraryFromApplicationStorage( const std::string& name )
{
    return getLibraryFromPath( getBuiltInLibraryPath( name ) );
}

std::shared_ptr<DataModel::Library> LibrariesTeeth::getLibrary( const Utils::CaseType caseType )
{
    if ( const auto currentLibraryInfo = getCurrentLibraryInfo_( caseType ) )
        return currentLibraryInfo.library;

    return {};
}

LibrariesTeeth::LibraryInfo LibrariesTeeth::getCurrentLibraryInfo_( const Utils::CaseType caseType )
{
    // check library is already loaded
    {
        std::shared_lock lock( mutexCurrentLibrary_ );
        if ( const auto currentLibraryInfo = tryGetIfCurrentLibraryLoaded_( caseType ) )
            return currentLibraryInfo;
    }

    std::unique_lock lock( mutexCurrentLibrary_ );
    {
        if ( const auto currentLibraryInfo = tryGetIfCurrentLibraryLoaded_( caseType ) )
            return currentLibraryInfo;

        if ( loadDefaultLibraryLocked_( caseType ) )
            return currentLibrary_;
    }
    return {};
}

LibrariesTeeth::LibraryInfo LibrariesTeeth::tryGetIfCurrentLibraryLoaded_( const Utils::CaseType caseType )
{
    if ( currentLibrary_ && !currentLibrary_.caseType )
        return currentLibrary_;

    if ( currentLibrary_ && currentLibrary_.caseType == caseType )
        return currentLibrary_;

    return {};
}

std::string LibrariesTeeth::getLibraryName( const Utils::CaseType caseType )
{
    if ( const auto currentLibraryInfo = getCurrentLibraryInfo_( caseType ) )
        return currentLibraryInfo.name;
    return {};
}

std::string LibrariesTeeth::defaultLibraryName( const Utils::CaseType caseType ) const
{
    const auto& defaultNames = MLHelpers::getConfig<
        std::unordered_map<Utils::CaseType, std::string>, "technical.Libraries.DefaultLibrariesByCaseType">();
    auto it = defaultNames.find( caseType );
    if ( it != defaultNames.end() )
        return it->second;
    else
        return MLHelpers::getConfig<std::string, "technical.Libraries.DefaultLibrary">();
}

bool LibrariesTeeth::loadDefaultLibrary( const Utils::CaseType caseType )
{
    std::unique_lock lock( mutexCurrentLibrary_ );
    return loadDefaultLibraryLocked_( caseType );
}

bool LibrariesTeeth::loadDefaultLibraryLocked_( const Utils::CaseType caseType )
{
    if ( currentLibrary_.caseType != caseType )
        currentLibrary_ = LibraryInfo{ .caseType = caseType, .downloadStatus_ = LibraryDownloadStatus::None };

    if ( currentLibrary_.downloadStatus_ == LibraryDownloadStatus::Success )
        return true;
    if ( currentLibrary_.downloadStatus_ == LibraryDownloadStatus::Failed )
        return false;

    const std::string libraryName = defaultLibraryName( caseType );

    if ( sIsLibraryDownloading( libraryName ) )
    {
        if ( currentLibrary_.downloadStatus_ != LibraryDownloadStatus::Downloading )
        {
            currentLibrary_.downloadStatus_ = LibraryDownloadStatus::Downloading;
            Logs::warn( "Default library {} is downloading.", libraryName );
        }
        return false;
    }

    if ( const auto library = getLibraryByNameForCaseType( caseType, libraryName ) )
    {
        currentLibrary_.library = library;
        currentLibrary_.name = libraryName;
        currentLibrary_.caseType = caseType;
        currentLibrary_.downloadStatus_ = LibraryDownloadStatus::Success;

        Logs::info( "Default library {} loaded successfully.", libraryName );
        return true;
    }

    currentLibrary_.downloadStatus_ = LibraryDownloadStatus::Failed;
    Logs::error( "Default library {} is not loaded.", libraryName );
    return false;
}

bool LibrariesTeeth::loadLibrary( const std::filesystem::path& path, const std::optional<Utils::CaseType>& caseType )
{
    if ( const auto library = getLibraryFromPath( path ) )
    {
        return setLibrary( library, MR::utf8string( path.filename() ), caseType );
    }
    return false;
}

bool LibrariesTeeth::setLibrary(
    std::shared_ptr<DataModel::Library> library, const std::string& name,
    const std::optional<Utils::CaseType>& caseType )
{
    std::unique_lock lock( mutexCurrentLibrary_ );
    if ( library != currentLibrary_.library )
    {
        currentLibrary_.library = std::move( library );
        currentLibrary_.name = name;
        currentLibrary_.caseType = caseType;
        currentLibrary_.downloadStatus_ = LibraryDownloadStatus::Success;
        return true;
    }
    return false;
}

void LibrariesTeeth::resetLibrary()
{
    std::unique_lock lock( mutexCurrentLibrary_ );
    currentLibrary_ = {};
}

WebServices::CMSFileType LibrariesTeeth::fileType_() const
{
    return WebServices::CMSFileType::LibraryTeeth;
}

std::filesystem::path LibrariesTeeth::cacheFolder_() const
{
    return Application::folderLibrariesTeeth();
}

bool LibrariesTeeth::loadFromServer_() const
{
    return MLHelpers::getConfig<bool, "technical.Libraries.LoadFromServer">();
}

const std::optional<std::vector<Utils::CaseType>>& LibrariesTeeth::loadFromServerOnlyForCaseTypes_() const
{
    return MLHelpers::getConfig<
        std::optional<std::vector<Utils::CaseType>>, "technical.Libraries.LoadFromServerOnlyForCaseTypes">();
}

bool LibrariesTeeth::loadFromConfigurationService_() const
{
    return MLHelpers::getConfig<bool, "technical.Libraries.LoadFromConfigurationService">();
}

const AvailableLibraries* LibrariesTeeth::availableLibraries_() const
{
    return &MLHelpers::getConfig<AvailableLibraries, "technical.Libraries.AvailableLibraries">();
}

const std::vector<std::string>& LibrariesTeeth::lookUpFolders_() const
{
    return MLHelpers::getConfig<std::vector<std::string>, "technical.Libraries.LibrariesLookUpFolders">();
}

void LibrariesTeeth::onFileStored_(
    const std::string& name, const std::vector<Utils::CaseType>& caseTypes,
    const std::optional<std::unordered_set<Utils::CaseType>>& allowedCaseTypes )
{
    for ( const auto caseType : caseTypes )
    {
        // no list of allowed types is every type
        if ( ( !allowedCaseTypes || allowedCaseTypes->contains( caseType ) ) && defaultLibraryName( caseType ) == name )
        {
            resetLibrary();
            getLibrary( caseType );
            return;
        }
    }
}

std::shared_ptr<DataModel::Library> LibrariesTeeth::getLibraryByNameForCaseType(
    const Utils::CaseType caseType, const std::string& name ) const
{
    const auto available = getAvailableLibrariesForCaseType( caseType );
    if ( const auto it = std::ranges::find( available, name, &LibraryFileInfo::name ); it != available.end() )
    {
        if ( auto library = getLibraryFromPath( it->path ) )
            return library;

        // a cached download that does not open goes, to be fetched anew; a file of the user stays
        std::error_code ec;
        if ( it->path.parent_path() == cacheFolder_() )
        {
            Logs::error( "Removing corrupted library file: {}", PathUtils::pathToString( it->path ) );
            std::filesystem::remove( it->path, ec );
            if ( ec )
                Logs::error(
                    "Failed to delete corrupted library {} : {}", PathUtils::pathToString( it->path ),
                    MR::systemToUtf8( ec.message() ) );
        }
    }
    return getLibraryFromApplicationStorage( name );
}

} // namespace Libraries
