#pragma once
#include "../exports.h"

#include "MRMesh/MRExpected.h"
#include "MRMesh/MRMatrix4.h"
#include "MRMesh/MRVector3.h"
#include "MRViewer/MRWebRequest.h"

namespace WebServices
{
// A request the caller waits for on the spot. Off the main thread in wasm it goes asynchronously and
// is waited for with a deadline, and stays synchronous everywhere else - sendRequestAndWait chooses.
// `request` is the caller's to fill; the timeout is kept here as well, since the wait needs the same
// one and a request cannot be asked what it carries
struct DATAMODELUTILS_CLASS RequestSync
{
public:
    /// the timeout MR::WebRequest gives a request that was told none
    static constexpr int cDefaultTimeoutMs = 10000;

    DATAMODELUTILS_API explicit RequestSync( std::string url, int timeoutMs = cDefaultTimeoutMs );
    MR::WebRequest request;

    DATAMODELUTILS_API Json::Value post();
    DATAMODELUTILS_API Json::Value get();

    // returns "status_code" from response or 0 in case is it's impossible
    static int responseCode( const Json::Value& resp )
    {
        const std::string statusTag = "status_code";
        if ( resp[statusTag] && resp[statusTag].isInt() )
            return resp[statusTag].asInt();

        return 0;
    }

    static bool checkResponseStatus( const Json::Value& resp )
    {
        // assume any 2XX code is Ok
        if ( ( responseCode( resp ) / 100 ) * 100 == 200 )
            return true;

        return false;
    }

    static std::string content( const Json::Value& resp )
    {
        const std::string contentTag = "text";
        if ( resp[contentTag] && resp[contentTag].isString() )
            return resp[contentTag].asString();

        return "";
    }
private:
    int timeoutMs_ = cDefaultTimeoutMs;
};

// Request with access token of session; no token, web authorization off included, is error and nothing is sent
DATAMODELUTILS_API MR::Expected<RequestSync> makeAuthorizedRequest(
    const std::string& url, const int timeoutMs,
    const std::unordered_map<std::string, std::string>& extraHeaders = {} );

// workflow-jobs-service keeps a job's scans and result in the CMS case, so a local case has none to give
MR::Expected<std::string> caseCodeForAiJob();

class CloudSegmentationApi
{
public:
    using Date = std::chrono::time_point<std::chrono::system_clock>;
    using Id = std::string;

    struct AuthorizationInfo
    {
        std::string email;
        std::string password;
    };

    struct AuthToken
    {
        Id key;
        Date expirationDate;
    };

    struct FileUploadInfo
    {
        Id id;
        std::string filename;
        std::string url;
    };

    struct FileDownloadInfo
    {
        Id inputFileId;
        Id id;
        std::string name;
        std::string downloadUrl;

        MLHELPERS_REFLECTED(
                ("inputFileId", inputFileId)
                ("id", id)
                ("name", name)
                ("downloadUrl", downloadUrl)
            )
    };

    enum class TaskPriority
    {
        normal,
        high,
        urgent,
    };

    enum class TaskStatus
    {
        Created,
        Started,
        Completed,
        Failed
    };

    struct TaskId
    {
        std::string id;

        MLHELPERS_REFLECTED(("id", id))
    };

    struct Metadata
    {
        std::string appVersion;
        std::string engineVersion;

        MLHELPERS_REFLECTED(("appVersion", appVersion)("engineVersion", engineVersion))
    };

    struct SegmentationTaskStartInfo
    {
        std::optional<MR::Vector3f> occlusionDir;
        std::vector<std::string> fileIds;
        TaskPriority priority{ TaskPriority::normal };
        std::string referenceId; // case name
    };

    struct SegmentationTaskInfo
    {
        Id id;
        TaskStatus status;
        Date created;
        Date updated;
        TaskPriority priority;
        std::vector<FileUploadInfo> input;
        std::vector<FileDownloadInfo> output;
        Metadata meta;
    };

    struct ArticulationTaskStartInfo
    {
        struct ScanInfo
        {
            std::optional<MR::Vector3f> occlusalDirection;
            std::string fileId;

            MLHELPERS_REFLECTED(
                    ("occlusalDirection", occlusalDirection)
                    ("fileId", fileId)
                )
        } lower, upper;

        std::string referenceId;
        bool saveOutput = false;
        std::optional<std::string> outputFormat;

        MLHELPERS_REFLECTED(
                ("lower", lower)
                ("upper", upper)
                ("referenceId", referenceId)
                ("saveOutput", saveOutput)
                ("outputFormat", outputFormat)
            )
    };

    struct ArticulationTaskInfo
    {
        Id id;
        TaskStatus status;

        std::string created;
        std::string updated;

        struct Content
        {
            MR::Matrix4f xf;
            MLHELPERS_REFLECTED(("xf", xf))
        };

        struct Output
        {
            Id id;
            std::string name;
            std::string downloadUrl;
            std::optional<std::string> inputFileId;

            MLHELPERS_REFLECTED(
                    ("id", id)
                    ("name", name)
                    ("downloadUrl", downloadUrl)
                    ("inputFileId", inputFileId)
                )
        };
        std::vector<Output> output;

        Metadata meta;
        std::string referenceId;
    };

    CloudSegmentationApi( const std::string& apiUrl, const int requestTimeout );

    MR::Expected<std::vector<CloudSegmentationApi::FileUploadInfo>> initiateSession(
        const std::string& jobType, const std::vector<std::filesystem::path>& files );

    MR::Expected<void> executeFileUpload( const FileUploadInfo& info, std::istream& input );
    MR::Expected<void> executeFileUpload( const FileUploadInfo& info, std::filesystem::path filename );

    MR::Expected<Id> initiateSegmentationTask( const SegmentationTaskStartInfo& info );
    MR::Expected<SegmentationTaskInfo> fetchSegmentationStatus();

    MR::Expected<TaskId> initiateArticulationTask( const ArticulationTaskStartInfo& info );
    MR::Expected<ArticulationTaskInfo> fetchArticulationStatus();

    MR::Expected<void> retrieveFile( const std::string& url, std::ostream& output );
    MR::Expected<void> retrieveFile( const std::string& url, std::filesystem::path filename );
private:
    std::string apiEndpoint_;
    Id jobId_;
    int timeout_ = 1000; // msec

    MR::Expected<RequestSync> prepareRequest_( const std::string& urlPath, const bool useJobId = true );
};
} // namespace WebServices
