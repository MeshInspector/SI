#pragma once
#include "exports.h"

#include "TaskManager.h"
#include "WebServices/ConfigurationService.h"

#include "MRMesh/MRMeshFwd.h"

#include <filesystem>

namespace MR
{
class UniqueTemporaryFolder;
}

class TaskDownload : public TaskManager::ITask
{
public:
    enum class FileForDownloadType
    {
        Any,
        Case,
        Config,
    };
    struct DownloadData
    {
        FileForDownloadType type = FileForDownloadType::Any;
        std::string name;
        std::string caseCloudId;
        std::string url;
        std::string authToken;
        std::filesystem::path folder;
        // config files only: where copies named by checksum are kept between runs
        std::filesystem::path cacheFolder;
        // config files only: what the service has already said about the file, by its bulk request - taken from the
        // cache or downloaded by its url with no request about it again. None: the file is asked about by itself
        std::optional<WebServices::ConfigService::ConfigurationAnswer> configAnswer;
    };
    struct DownloadResult : public TaskManager::ITaskResult
    {
        std::unique_ptr<MR::UniqueTemporaryFolder> tmpFolder;
        std::filesystem::path filePath;
    };

    DATAMODELUTILS_API virtual MR::Expected<std::shared_ptr<TaskManager::ITaskResult>> run() override;
    // wasm, both builds: a file of the Config Service, of the bucket or of a case comes by callbacks, no worker waits
    // for it
    DATAMODELUTILS_API virtual bool runsAsync() const override;
    DATAMODELUTILS_API virtual void runAsync( OnRun onDone ) override;
    DATAMODELUTILS_API void setData( DownloadData data ) { data_ = std::move( data ); }
private:
    // The result to fill, holding a temporary folder when the data names none
    std::shared_ptr<DownloadResult> makeResult_() const;
    std::filesystem::path folder_( const DownloadResult& result ) const;
    // What a download ends in, either way: canceled, failed, nothing to take, or the file
    MR::Expected<std::shared_ptr<TaskManager::ITaskResult>> finish_(
        const std::shared_ptr<DownloadResult>& result, const std::string& error, const bool notProvided ) const;
    MR::ProgressCallback getDownloadProgressCallback_( const std::string& fileName );

    DownloadData data_;
};
