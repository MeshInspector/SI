#include "SubmitJiraBug.h"

#include <iostream>

// #pragma optimize( "", off )

using json = nlohmann::json;

namespace SubmitJiraBug
{

size_t WriteCallback( void* contents, size_t size, size_t nmemb, void* userp )
{
    const size_t totalSize = size * nmemb;
    auto* buffer = static_cast<std::string*>( userp );
    buffer->append( static_cast<char*>( contents ), totalSize );
    return totalSize;
}

std::string TrimTrailingSlash( std::string s )
{
    while ( !s.empty() && s.back() == '/' )
    {
        s.pop_back();
    }
    return s;
}

[[nodiscard]] bool EnsureCurlOk( CURLcode code )
{
    return code == CURLE_OK;
}

JiraIssueResult PerformJsonRequest(
    const std::string& method, const std::string& url, const std::string& username, const std::string& password,
    const std::optional<json>& body = std::nullopt, const std::vector<std::string>& extraHeaders = {} )
{
    CURL* curl = curl_easy_init();
    if ( !curl )
    {
        return { "Failed to initialize CURL" };
    }

    std::string responseBody;
    std::string requestBody;
    long httpCode = 0;

    struct curl_slist* headers = nullptr;
    headers = curl_slist_append( headers, "Accept: application/json" );
    for ( const auto& h : extraHeaders )
    {
        headers = curl_slist_append( headers, h.c_str() );
    }

    if ( body.has_value() )
    {
        requestBody = body->dump();
        headers = curl_slist_append( headers, "Content-Type: application/json" );
    }

    curl_easy_setopt( curl, CURLOPT_URL, url.c_str() );
    curl_easy_setopt( curl, CURLOPT_HTTPHEADER, headers );
    curl_easy_setopt( curl, CURLOPT_USERPWD, ( username + ":" + password ).c_str() );
    curl_easy_setopt( curl, CURLOPT_WRITEFUNCTION, WriteCallback );
    curl_easy_setopt( curl, CURLOPT_WRITEDATA, &responseBody );
    curl_easy_setopt( curl, CURLOPT_FOLLOWLOCATION, 1L );

    curl_easy_setopt( curl, CURLOPT_SSL_VERIFYPEER, 1L );
    curl_easy_setopt( curl, CURLOPT_SSL_VERIFYHOST, 2L );
    // Use the OS-native CA store (Windows cert store) for verification. Without this, a curl built
    // with the OpenSSL backend has no default CA bundle on Windows and every TLS verify fails with
    // CURLE_PEER_FAILED_VERIFICATION. Harmless/no-op for the Schannel backend and on other platforms.
    curl_easy_setopt( curl, CURLOPT_SSL_OPTIONS, (long)CURLSSLOPT_NATIVE_CA );

    if ( method == "POST" )
    {
        curl_easy_setopt( curl, CURLOPT_POST, 1L );
        if ( body.has_value() )
        {
            curl_easy_setopt( curl, CURLOPT_POSTFIELDS, requestBody.c_str() );
            curl_easy_setopt( curl, CURLOPT_POSTFIELDSIZE, requestBody.size() );
        }
    }
    else if ( method == "PUT" )
    {
        curl_easy_setopt( curl, CURLOPT_CUSTOMREQUEST, "PUT" );
        if ( body.has_value() )
        {
            curl_easy_setopt( curl, CURLOPT_POSTFIELDS, requestBody.c_str() );
            curl_easy_setopt( curl, CURLOPT_POSTFIELDSIZE, requestBody.size() );
        }
    }
    else if ( method == "GET" )
    {
        // nothing
    }
    else
    {
        curl_slist_free_all( headers );
        curl_easy_cleanup( curl );
        throw std::runtime_error( "Unsupported HTTP method: " + method );
    }

    CURLcode res = curl_easy_perform( curl );
    if ( !EnsureCurlOk( res ) )
    {
        return { std::string( "HTTP request failed: " ) + curl_easy_strerror( res ) };
    }

    curl_easy_getinfo( curl, CURLINFO_RESPONSE_CODE, &httpCode );

    curl_slist_free_all( headers );
    curl_easy_cleanup( curl );

    if ( httpCode < 200 || httpCode >= 300 )
    {
        std::ostringstream oss;
        oss << "Jira returned HTTP " << httpCode << " for " << url << ". Response: " << responseBody;
        throw std::runtime_error( oss.str() );
    }

    if ( responseBody.empty() )
    {
        return { "responseBody is empty" };
    }

    JiraIssueResult result;
    json responseJson = json::parse( responseBody );
    if ( !responseJson.empty() )
    {
        result.id = responseJson.value( "id", "" );
        result.key = responseJson.value( "key", "" );
        result.self = responseJson.value( "self", "" );
        if ( result.key.empty() )
        {
            return { "Jira did not return issue key. Response: " + responseJson.dump() };
        }
        return result;
    }
    else
    {
        return { std::string( "Failed to parse Jira JSON response. Raw response: " + responseBody ) };
    }
}

std::string UploadAttachment(
    const std::string& jiraBaseUrl, const std::string& issueKey, const std::string& username,
    const std::string& password, const std::string& filePath )
{
    if ( !std::filesystem::exists( filePath ) )
    {
        return std::string( "Attachment file does not exist: " + filePath + ";" );
    }

    const std::string url = TrimTrailingSlash( jiraBaseUrl ) + "/rest/api/3/issue/" + issueKey + "/attachments";

    CURL* curl = curl_easy_init();
    if ( !curl )
    {
        return std::string( "Failed to initialize CURL for attachment upload;" );
    }

    std::string responseBody;
    long httpCode = 0;

    struct curl_slist* headers = nullptr;
    headers = curl_slist_append( headers, "Accept: application/json" );
    headers = curl_slist_append( headers, "X-Atlassian-Token: no-check" );

    curl_mime* mime = curl_mime_init( curl );
    curl_mimepart* part = curl_mime_addpart( mime );
    curl_mime_name( part, "file" );
    curl_mime_filedata( part, filePath.c_str() );

    curl_easy_setopt( curl, CURLOPT_URL, url.c_str() );
    curl_easy_setopt( curl, CURLOPT_HTTPHEADER, headers );
    curl_easy_setopt( curl, CURLOPT_USERPWD, ( username + ":" + password ).c_str() );
    curl_easy_setopt( curl, CURLOPT_MIMEPOST, mime );
    curl_easy_setopt( curl, CURLOPT_WRITEFUNCTION, WriteCallback );
    curl_easy_setopt( curl, CURLOPT_WRITEDATA, &responseBody );
    curl_easy_setopt( curl, CURLOPT_FOLLOWLOCATION, 1L );

    curl_easy_setopt( curl, CURLOPT_SSL_VERIFYPEER, 1L );
    curl_easy_setopt( curl, CURLOPT_SSL_VERIFYHOST, 2L );
    // Use the OS-native CA store (Windows cert store) for verification. Without this, a curl built
    // with the OpenSSL backend has no default CA bundle on Windows and every TLS verify fails with
    // CURLE_PEER_FAILED_VERIFICATION. Harmless/no-op for the Schannel backend and on other platforms.
    curl_easy_setopt( curl, CURLOPT_SSL_OPTIONS, (long)CURLSSLOPT_NATIVE_CA );

    CURLcode res = curl_easy_perform( curl );
    if ( !EnsureCurlOk( res ) )
    {
        return "Attachment upload failed;";
    }

    curl_easy_getinfo( curl, CURLINFO_RESPONSE_CODE, &httpCode );

    curl_mime_free( mime );
    curl_slist_free_all( headers );
    curl_easy_cleanup( curl );

    if ( httpCode < 200 || httpCode >= 300 )
    {
        std::ostringstream oss;
        oss << "Attachment upload failed for file '" << filePath << "', HTTP " << httpCode
            << ". Response: " << responseBody;
        return oss.str();
    }
    return {};
}

JiraIssueResult toJira( const JiraSubmitBugParams& params )
{
    if ( params.summary.empty() )
    {
        return { "summary must not be empty" };
    }
    if ( params.projectKey.empty() )
    {
        return { "projectKey must not be empty" };
    }
    if ( params.jiraBaseUrl.empty() )
    {
        return { "jiraBaseUrl must not be empty" };
    }
    if ( params.username.empty() )
    {
        return { "username must not be empty" };
    }
    if ( params.password.empty() )
    {
        return { "password must not be empty" };
    }

    json fields = {
        { "project", { { "key", params.projectKey } } },
        { "summary", params.summary },
        { "description", params.description },
        { "issuetype", { { "name", params.issueTypeName } } } };

    if ( !params.priority.empty() )
    {
        fields["priority"] = { { "name", params.priority } };
    }

    for ( const auto& [fieldKey, fieldValue] : params.customFields )
    {
        fields[fieldKey] = fieldValue;
    }

    const json requestBody = { { "fields", fields } };

    const std::string createIssueUrl = TrimTrailingSlash( params.jiraBaseUrl ) + "/rest/api/2/issue";

    curl_global_init( CURL_GLOBAL_DEFAULT );

    auto result = PerformJsonRequest( "POST", createIssueUrl, params.username, params.password, { requestBody } );

    // Only attach files if the issue was actually created. Otherwise result.key is empty and every
    // upload fails, appending "Attachment upload failed;" and masking the real error from above.
    if ( result.error.empty() && !result.key.empty() )
    {
        for ( const auto& filePath : params.files )
        {
            auto uploadRes =
                UploadAttachment( params.jiraBaseUrl, result.key, params.username, params.password, filePath );
            if ( !uploadRes.empty() )
            {
                result.error += uploadRes;
            }
        }
    }

    curl_global_cleanup();

    return result;
}

} // namespace SubmitJiraBug
