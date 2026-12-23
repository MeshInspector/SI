#include "WorkflowJobs.h"

#include "CMSCommunication.h"
#include "WebApi.h"
#include "WebSettings.h"

#include "Utils/SensitiveLogger.h"

#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <fmt/format.h>
#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <fstream>
#include <thread>

namespace
{

// Service answers 201 on create, its published spec says 200
const std::vector<int> cCreatedCodes = { 200, 201 };

std::string sStringField( const Json::Value& node, const char* key )
{
    return node.isObject() && node[key].isString() ? node[key].asString() : std::string{};
}

bool sBoolField( const Json::Value& node, const char* key )
{
    return node.isObject() && node[key].isBool() && node[key].asBool();
}

// Payload of answer with one of @p codes
MR::Expected<Json::Value> sPayload( const Json::Value& response, const std::vector<int>& codes )
{
    if ( auto res = WebServices::parseResponseWithRequiredCodes( response, codes ); !res )
        return MR::unexpected( res.error() );
    const std::string text = response["text"].isString() ? response["text"].asString() : std::string{};
    auto payload = MR::deserializeJsonValue( text );
    if ( !payload )
        return MR::unexpected( fmt::format( "Could not parse response: {}\n{}", text, payload.error() ) );
    return payload;
}

} // namespace

namespace WebServices
{

bool waitCancelable(
    const std::chrono::milliseconds duration, const std::chrono::milliseconds slice,
    const std::function<bool()>& keepGoing )
{
    const auto sleepUntil = std::chrono::steady_clock::now() + duration;
    while ( std::chrono::steady_clock::now() < sleepUntil )
    {
        if ( !keepGoing() )
            return false;
        std::this_thread::sleep_for(
            std::min<std::chrono::milliseconds>(
                slice,
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    sleepUntil - std::chrono::steady_clock::now() ) ) );
    }
    return true;
}

} // namespace WebServices

namespace WebServices::WorkflowJobs
{

MR::Expected<CreatedJob> parseCreatedJob( const Json::Value& answer )
{
    CreatedJob job{ .id = sStringField( answer, "id" ) };
    if ( job.id.empty() )
        return MR::unexpected( std::string( "answer has no job id" ) );

    const Json::Value& files = answer["files"];
    if ( !files.isNull() && !files.isArray() )
        return MR::unexpected( fmt::format( "job {}: 'files' is not array", job.id ) );
    for ( const auto& file : files )
    {
        UploadUrl upload{ .name = sStringField( file, "name" ), .url = sStringField( file, "uploadUrl" ) };
        if ( !upload.name.empty() && !upload.url.empty() )
            job.uploads.push_back( std::move( upload ) );
    }
    return job;
}

MR::Expected<Job> parseJob( const Json::Value& answer )
{
    if ( !answer.isObject() )
        return MR::unexpected( std::string( "job answer is not object" ) );

    Job job{ .id = sStringField( answer, "id" ) };
    const std::string statusText = sStringField( answer, "status" );
    const auto status = magic_enum::enum_cast<Status>( statusText );
    if ( !status )
        return MR::unexpected( fmt::format( "job {} has unknown status '{}'", job.id, statusText ) );
    job.status = *status;
    job.error = sStringField( answer, "error" );

    const Json::Value& output = answer["output"];
    if ( !output.isNull() && !output.isArray() )
        return MR::unexpected( fmt::format( "job {}: 'output' is not array", job.id ) );
    for ( const auto& file : output )
        job.output.push_back(
            { .name = sStringField( file, "name" ), .downloadUrl = sStringField( file, "downloadUrl" ) } );
    return job;
}

MR::Expected<std::vector<ModelInfo>> parseModels( const Json::Value& answer )
{
    const Json::Value& models = answer.isObject() ? answer["models"] : Json::Value::nullSingleton();
    if ( !models.isArray() )
        return MR::unexpected( std::string( "answer has no list of models" ) );

    std::vector<ModelInfo> out;
    for ( const auto& model : models )
        out.push_back(
            { .id = sStringField( model, "id" ),
              .type = sStringField( model, "type" ),
              .name = sStringField( model, "name" ),
              .deprecated = sBoolField( model, "deprecated" ),
              .isDefault = sBoolField( model, "default" ) } );
    return out;
}

MR::Expected<CreatedJob> createJob( const Service& service, const Json::Value& body, const std::string& idempotencyKey )
{
    std::unordered_map<std::string, std::string> headers;
    if ( !idempotencyKey.empty() )
        headers["Idempotency-Key"] = idempotencyKey;
    auto req = makeAuthorizedRequest( service.url, service.timeoutMs, headers );
    if ( !req )
        return MR::unexpected( fmt::format( "{}: can't create job: {}", service.name, req.error() ) );
    req->request.setBody( serializeJson( body ) );
    req->request.setLogName( service.name + " job create" );
    Logs::Sensitive::info( "{}: create job: {}", service.name, body.toStyledString() );

    const auto response = req->post();
    Logs::Sensitive::info( "{}: create job answer: {}", service.name, response.toStyledString() );
    auto created = sPayload( response, cCreatedCodes ).and_then( parseCreatedJob );
    if ( !created )
        return MR::unexpected( fmt::format( "{}: can't create job: {}", service.name, created.error() ) );
    Logs::info( "{}: job {} created", service.name, created->id );
    return created;
}

MR::Expected<void> startJob( const Service& service, const std::string& jobId, const Json::Value& body )
{
    auto req = makeAuthorizedRequest(
        service.url + "/" + jobId + "/start", service.timeoutMs, { { "Idempotency-Key", jobId } } );
    if ( !req )
        return MR::unexpected( fmt::format( "{}: can't start job {}: {}", service.name, jobId, req.error() ) );
    req->request.setBody( serializeJson( body ) );
    req->request.setLogName( service.name + " job start" );
    Logs::Sensitive::info( "{}: start job {}: {}", service.name, jobId, body.toStyledString() );

    const auto response = req->post();
    Logs::Sensitive::info( "{}: start job answer: {}", service.name, response.toStyledString() );
    if ( auto res = parseResponseWithRequiredCode( response ); !res )
        return MR::unexpected( fmt::format( "{}: can't start job {}: {}", service.name, jobId, res.error() ) );
    Logs::info( "{}: job {} started", service.name, jobId );
    return {};
}

MR::Expected<Job> getJob( const Service& service, const std::string& jobId )
{
    auto req = makeAuthorizedRequest( service.url + "/" + jobId, service.timeoutMs );
    if ( !req )
        return MR::unexpected( fmt::format( "{}: can't read job {}: {}", service.name, jobId, req.error() ) );
    req->request.setLogName( service.name + " job read" );
    const auto response = req->get();
    Logs::Sensitive::info( "{}: job {} answer: {}", service.name, jobId, response.toStyledString() );

    auto job = parseResponsePayloadWithRequiredCode( response ).and_then( parseJob );
    if ( !job )
        return MR::unexpected( fmt::format( "{}: can't read job {}: {}", service.name, jobId, job.error() ) );
    job->id = jobId;
    return job;
}

MR::Expected<std::vector<ModelInfo>> listModels( const Service& service )
{
    auto req = makeAuthorizedRequest( service.url + "/models", service.timeoutMs );
    if ( !req )
        return MR::unexpected( fmt::format( "{}: can't list models: {}", service.name, req.error() ) );
    req->request.setLogName( service.name + " models" );
    auto models = parseResponsePayloadWithRequiredCode( req->get() ).and_then( parseModels );
    if ( !models )
        return MR::unexpected( fmt::format( "{}: can't list models: {}", service.name, models.error() ) );
    return models;
}

MR::Expected<Job> waitForJob(
    const Service& service, const std::string& jobId, const WaitParams& params, const std::function<bool()>& keepGoing )
{
    const auto deadline = std::chrono::steady_clock::now() + params.timeout;
    for ( ;; )
    {
        if ( !keepGoing() )
            return MR::unexpectedOperationCanceled();

        auto job = getJob( service, jobId );
        if ( !job )
            return MR::unexpected( job.error() );
        if ( job->status == Status::Failed )
            return MR::unexpected( fmt::format( "{}: job {} failed: {}", service.name, jobId, job->error ) );
        if ( job->status == Status::Completed )
            return job;

        if ( std::chrono::steady_clock::now() >= deadline )
            return MR::unexpected(
                fmt::format(
                    "{}: job {} is still {} after {} ms; try again later.", service.name, jobId,
                    magic_enum::enum_name( job->status ), params.timeout.count() ) );
        if ( !waitCancelable( params.pollInterval, params.cancelSlice, keepGoing ) )
            return MR::unexpectedOperationCanceled();
    }
}

const OutputFile* findOutput(
    const std::vector<OutputFile>& output, const std::function<bool( const std::string& name )>& isWanted )
{
    const auto found = std::find_if(
        output.begin(), output.end(),
        [&isWanted]( const OutputFile& file ) { return !file.downloadUrl.empty() && isWanted( file.name ); } );
    return found == output.end() ? nullptr : &*found;
}

MR::Expected<void> uploadStream( std::istream& data, const std::string& url )
{
    // [todo] upload stream itself once WebRequest takes one
    const auto tempFolder = MR::UniqueTemporaryFolder();
    const std::filesystem::path tempFile = tempFolder / u8"upload.tmp";
    {
        std::ofstream file( tempFile, std::ios::binary );
        file << data.rdbuf();
    }
    return uploadFile( tempFile, url );
}

MR::Expected<void> downloadToStream( const std::string& url, std::ostream& output, const int timeoutMs )
{
    // [todo] download into stream itself once WebRequest gives one
    const auto tempFolder = MR::UniqueTemporaryFolder();
    const std::filesystem::path tempFile = tempFolder / u8"download.tmp";
    if ( auto res = downloadFile( url, tempFile, {}, {}, timeoutMs ); !res )
        return MR::unexpected( res.error() );

    std::ifstream file( tempFile, std::ios::binary );
    if ( !file.good() )
        return MR::unexpected( fmt::format( "Can't read downloaded {}", PathUtils::pathToString( tempFile ) ) );
    output << file.rdbuf();
    output.flush();
    return {};
}

std::filesystem::path debugFolder( const std::string& prefix, const std::string& jobId )
{
    std::error_code ec;
    auto folder = std::filesystem::temp_directory_path( ec ) / fmt::format( "{}_{}", prefix, jobId );
    std::filesystem::create_directories( folder, ec );
    return folder;
}

bool saveDebugOutputs(
    const Service& service, const std::vector<OutputFile>& output, const OutputFile* skip,
    const std::filesystem::path& folder )
{
    bool saved = false;
    for ( const auto& file : output )
    {
        if ( &file == skip || file.downloadUrl.empty() )
            continue;
        const auto savePath = folder / std::filesystem::path( file.name ).filename();
        if ( auto res = downloadFile( file.downloadUrl, savePath, {}, {}, service.timeoutMs ) )
        {
            Logs::info( "{}: debug output saved: {}", service.name, PathUtils::pathToString( savePath ) );
            saved = true;
        }
        else
            Logs::error( "{}: can't download debug output {}: {}", service.name, file.name, res.error() );
    }
    return saved;
}

} // namespace WebServices::WorkflowJobs
