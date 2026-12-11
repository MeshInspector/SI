#pragma once
#include "exports.h"

#include "ExternalStorage.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"

// Use only not in main thread !!!

class LocalStorage
{
public:
    DATAMODELUTILS_API LocalStorage( std::unique_ptr<iExternalStorage>&& externalStorage );
    DATAMODELUTILS_API ~LocalStorage();
    LocalStorage( const LocalStorage& ) = delete;
    LocalStorage& operator=( const LocalStorage& ) = delete;
    LocalStorage( LocalStorage&& ) = delete;
    LocalStorage& operator=( LocalStorage&& ) = delete;

    DATAMODELUTILS_API bool initExternalStorage( std::optional<std::string>& error );

    DATAMODELUTILS_API std::filesystem::path getFolderPath() const { return tempFolderHolder_; }
    // add saved in tempFolder file for processing
    DATAMODELUTILS_API MR::Expected<void> indexStoredFile( const std::string& fileName );
    DATAMODELUTILS_API bool hasStoredFile( const std::string& fileName );
    // free saved in tempFolder file for processing, external copy will be deleted
    DATAMODELUTILS_API MR::Expected<std::filesystem::path> freeStoredFile( const std::string& fileName );
    DATAMODELUTILS_API void deleteStoredFile( const std::string& fileName );
    // stop processing of file
    DATAMODELUTILS_API void forgetStoredFile( const std::string& fileName );
    DATAMODELUTILS_API void finishSuccessfulSession();
    DATAMODELUTILS_API std::string getExternalFileName( const std::string& fileName ) const;

    DATAMODELUTILS_API void deinitExternalStorage();
    DATAMODELUTILS_API bool isOnlyLocal() const { return !externalStorage_; }
private:
    void deleteExternalFile_( const std::string& fileName );
    MR::UniqueTemporaryFolder tempFolderHolder_;
    std::unique_ptr<iExternalStorage> externalStorage_;
    std::unordered_set<std::string> indexedFiles_;
    std::mutex mutex_;
};
