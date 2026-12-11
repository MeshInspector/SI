#pragma once

#include "exports.h"

#include "WebServices/CMSCommunication.h"

// Use structs methods only not in main thread !!!

struct iExternalStorage
{
    virtual ~iExternalStorage() = default;
    virtual bool initStorage( const std::filesystem::path& localFolderPath, std::optional<std::string>& error ) = 0;
    virtual std::optional<std::string> saveToStorage( const std::string& fileName ) = 0;
    virtual std::optional<std::string> readFromStorage( const std::string& fileName ) = 0;
    virtual std::optional<std::string> deleteInStorage( const std::string& fileName ) = 0;
    virtual std::optional<std::string> finishSuccessfulSession() { return std::nullopt; }
    virtual std::optional<std::string> deinitStorage( const std::vector<std::string>& storedFiles ) = 0;
    virtual std::string toStorageFileName( const std::string& fileName ) const { return fileName; }
    // The local folder is a destination of its own, so a file stays there after it is saved to the storage.
    virtual bool keepsLocalFiles() const { return false; }
};

struct RealFileSystemStorage : iExternalStorage
{
    RealFileSystemStorage();
    virtual ~RealFileSystemStorage();
    virtual bool initStorage(
        const std::filesystem::path& localFolderPath, std::optional<std::string>& error ) override;
    virtual std::optional<std::string> saveToStorage( const std::string& fileName ) override;
    virtual std::optional<std::string> readFromStorage( const std::string& fileName ) override;
    virtual std::optional<std::string> deleteInStorage( const std::string& fileName ) override;
    virtual std::optional<std::string> deinitStorage( const std::vector<std::string>& storedFiles ) override;
};

struct IndexedDBStorage : iExternalStorage
{
    IndexedDBStorage( const std::string& storeName );
    virtual ~IndexedDBStorage();
    virtual bool initStorage(
        const std::filesystem::path& localFolderPath, std::optional<std::string>& error ) override;
    virtual std::optional<std::string> saveToStorage( const std::string& fileName ) override;
    virtual std::optional<std::string> readFromStorage( const std::string& fileName ) override;
    virtual std::optional<std::string> deleteInStorage( const std::string& fileName ) override;
    virtual std::optional<std::string> deinitStorage( const std::vector<std::string>& storedFiles ) override;
private:
    const std::string storeName_;
    std::string dbName_;
    std::filesystem::path localFolderPath_;
};

struct WebStorage : iExternalStorage
{
    WebStorage(
        const WebServices::CMSFileType filesType, const std::string& fileNamePrefix, const bool keepLocalFiles );
    virtual ~WebStorage();
    virtual bool initStorage(
        const std::filesystem::path& localFolderPath, std::optional<std::string>& error ) override;
    virtual std::optional<std::string> saveToStorage( const std::string& fileName ) override;
    virtual std::optional<std::string> readFromStorage( const std::string& fileName ) override;
    virtual std::optional<std::string> deleteInStorage( const std::string& fileName ) override;
    virtual std::optional<std::string> finishSuccessfulSession() override;
    virtual std::optional<std::string> deinitStorage( const std::vector<std::string>& storedFiles ) override;
    virtual std::string toStorageFileName( const std::string& fileName ) const override;
    virtual bool keepsLocalFiles() const override { return keepLocalFiles_; }
private:
    const WebServices::CMSFileType filesType_;
    const std::string fileNamePrefix_;
    const bool keepLocalFiles_;
    std::string cloudCMSId_;
    std::filesystem::path localFolderPath_;
    std::map<std::string, WebServices::CMSFileDescription> filesDesc_;
};

DATAMODELUTILS_API bool isLocalStorageAvailable();
DATAMODELUTILS_API bool isWebStorageAvailable();

// Claims this tab's export cache in IndexedDB and frees what closed and crashed tabs left there; main thread, wasm only
DATAMODELUTILS_API void claimExportCache();
DATAMODELUTILS_API std::unique_ptr<iExternalStorage> getExternalExportCache();
DATAMODELUTILS_API std::unique_ptr<iExternalStorage> getExternalExportTarget( const bool useLocalStorage );
