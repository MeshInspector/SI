#include "LocalStorage.h"

LocalStorage::LocalStorage( std::unique_ptr<iExternalStorage>&& externalStorage )
  : tempFolderHolder_( []( const std::filesystem::path& ) {} ), externalStorage_( std::move( externalStorage ) )
{
    Logs::info( "Local storage folder created: {}", PathUtils::pathToString( tempFolderHolder_ ) );
}

LocalStorage::~LocalStorage()
{
    Logs::info( "Local storage folder deleted: {}", PathUtils::pathToString( tempFolderHolder_ ) );
}

bool LocalStorage::initExternalStorage( std::optional<std::string>& error )
{
    if ( externalStorage_ )
    {
        std::lock_guard<std::mutex> lock( mutex_ );
        std::optional<std::string> externalStorageError;
        if ( !externalStorage_->initStorage( tempFolderHolder_, externalStorageError ) )
        {
            externalStorage_.reset();
        }
        if ( externalStorageError )
        {
            error = fmt::format( "Failed to initialize external storage: {}", *externalStorageError );
        }
        else
        {
            Logs::info( "External storage initialized successfully" );
        }
        return externalStorage_.operator bool();
    }
    return true;
}

MR::Expected<void> LocalStorage::indexStoredFile( const std::string& fileName )
{
    std::lock_guard<std::mutex> lock( mutex_ );
    const auto localPath = tempFolderHolder_ / fileName;
    if ( !std::filesystem::exists( localPath ) )
    {
        std::string error = fmt::format(
            "No file found in local storage, failed to process; path: {}", PathUtils::pathToString( localPath ) );
        Logs::error( "{}", error );
        return MR::unexpected( std::move( error ) );
    }
    if ( externalStorage_ )
    {
        auto externalError = externalStorage_->saveToStorage( fileName );

        if ( externalError )
        {
            std::string error = fmt::format(
                "Failed to save file to external storage; path: {}, error: {}", PathUtils::pathToString( localPath ),
                *externalError );
            Logs::error( "{}", error );
            return MR::unexpected( std::move( error ) );
        }
        else
        {
            Logs::info( "File saved in external storage; filename: {}", fileName );
            indexedFiles_.insert( fileName );
        }

        if ( externalStorage_->keepsLocalFiles() )
        {
            Logs::info( "File kept in local storage; filePath: {}", PathUtils::pathToString( localPath ) );
        }
        else
        {
            std::filesystem::remove( localPath );
            Logs::info( "File removed from local storage; filePath: {}", PathUtils::pathToString( localPath ) );
        }
    }
    else
    {
        Logs::info( "File saved in local storage; filePath: {}", PathUtils::pathToString( localPath ) );
        indexedFiles_.insert( fileName );
    }
    return {};
}

bool LocalStorage::hasStoredFile( const std::string& fileName )
{
    std::lock_guard<std::mutex> lock( mutex_ );
    return indexedFiles_.contains( fileName );
}

MR::Expected<std::filesystem::path> LocalStorage::freeStoredFile( const std::string& fileName )
{
    std::lock_guard<std::mutex> lock( mutex_ );
    if ( !indexedFiles_.contains( fileName ) )
    {
        std::string error = fmt::format( "No file was indexed in local storage; name: {}", fileName );
        Logs::error( "{}", error );
        return MR::unexpected( std::move( error ) );
    }
    const auto localPath = tempFolderHolder_ / fileName;
    if ( externalStorage_ && !externalStorage_->keepsLocalFiles() )
    {
        auto externalError = externalStorage_->readFromStorage( fileName );
        if ( externalError )
        {
            std::string error = fmt::format(
                "Failed to load file from external storage; fileName: {}, error: {}", fileName, *externalError );
            Logs::error( "{}", error );
            return MR::unexpected( std::move( error ) );
        }
        else
        {
            Logs::info( "File loaded from external storage; filename: {}", fileName );
        }
    }
    deleteExternalFile_( fileName );
    if ( !std::filesystem::exists( localPath ) )
    {
        std::string error =
            fmt::format( "File was lost in local storage; path: {}", PathUtils::pathToString( localPath ) );
        Logs::error( "{}", error );
        return MR::unexpected( std::move( error ) );
    }
    else
    {
        Logs::info( "File is free; filePath: {}", PathUtils::pathToString( localPath ) );
    }
    return localPath;
}

void LocalStorage::deleteStoredFile( const std::string& fileName )
{
    std::lock_guard<std::mutex> lock( mutex_ );
    if ( !indexedFiles_.contains( fileName ) )
    {
        return;
    }
    deleteExternalFile_( fileName );
    const auto localPath = tempFolderHolder_ / fileName;
    if ( std::filesystem::exists( localPath ) )
    {
        std::filesystem::remove( localPath );
        Logs::info( "File in local storage deleted; filePath: {}", PathUtils::pathToString( localPath ) );
    }
}

void LocalStorage::forgetStoredFile( const std::string& fileName )
{
    std::lock_guard<std::mutex> lock( mutex_ );
    indexedFiles_.erase( fileName );
    Logs::info( "File not indexed anymore; fileName: {}", fileName );
}

void LocalStorage::finishSuccessfulSession()
{
    if ( externalStorage_ )
    {
        std::lock_guard<std::mutex> lock( mutex_ );
        auto error = externalStorage_->finishSuccessfulSession();
        if ( error )
        {
            Logs::error( "Failed to finish session with external storage; error: {}", *error );
        }
        else
        {
            Logs::info( "Session with external storage finished successfully" );
        }
    }
}

std::string LocalStorage::getExternalFileName( const std::string& fileName ) const
{
    if ( externalStorage_ )
    {
        return externalStorage_->toStorageFileName( fileName );
    }
    return fileName;
}

void LocalStorage::deinitExternalStorage()
{
    if ( externalStorage_ )
    {
        std::lock_guard<std::mutex> lock( mutex_ );
        std::vector<std::string> filesToDelete{ indexedFiles_.begin(), indexedFiles_.end() };
        std::optional<std::string> error = externalStorage_->deinitStorage( filesToDelete );
        if ( error )
        {
            Logs::error( "Failed to deinitialize external storage: {}", *error );
        }
        else
        {
            Logs::info( "External storage deinitialized successfully" );
        }
        indexedFiles_.clear();
    }
}

void LocalStorage::deleteExternalFile_( const std::string& fileName )
{
    indexedFiles_.erase( fileName );
    if ( externalStorage_ )
    {
        auto error = externalStorage_->deleteInStorage( fileName );
        if ( error )
        {
            Logs::error( "Failed to delete file from external storage; fileName: {}, error: {}", fileName, *error );
        }
        else
        {
            Logs::info( "File deleted in external storage; filename: {}", fileName );
        }
    }
    Logs::info( "File not indexed anymore; fileName: {}", fileName );
}
