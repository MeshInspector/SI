
#include "CommentsApi.h"

#include "Request.h"
#include "RequestSending.h"
#include "WebAuthorization.h"
#include "WebSettings.h"

#include "Utils/SensitiveLogger.h"
#include "Utils/StringUtils.h"

namespace
{

MR::Expected<std::string> getAccessToken()
{
    std::string accessToken;
    const auto res = WebServices::WebAuthorization::instance().getAccessTokenRefreshIfNeeded();
    if ( res.has_value() )
        accessToken = res.value();
    else
    {
        Logs::error( "{}", res.error() );
        return MR::unexpected( res.error() );
    }
    return accessToken;
}

// A request of the comments of the case, signed by @p accessToken; what is wrong with its arguments, instead
MR::Expected<WebServices::Request> sCommentsRequest(
    const std::string& accessToken, const std::string& codeCMSId, const size_t page, const size_t count )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    const auto& url = WebServices::getEnvironment().webCaseManagementServiceUrl;
    WebServices::Request req( url + "/" + codeCMSId + "/comments" );
    req.setParameters(
        { { "page", std::to_string( page ) }, { "size", std::to_string( count ) }, { "sort", "createdAt" } } );
    req.setMethod( WebServices::Request::Method::Get );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken } } );
    return req;
}

MR::Expected<WebServices::CommentsPage> sParseCommentsPage( const WebServices::Response& resp )
{
    Logs::Sensitive::info( "Response: {}", resp.toString() );

    const auto parseRes = WebServices::parseResponse( resp );
    if ( !parseRes.has_value() )
        return MR::unexpected( parseRes.error() );

    WebServices::CommentsPage result;
    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
        result, parseRes.value() );
    return result;
}

MR::Expected<WebServices::Request> sPostCommentRequest(
    const std::string& accessToken, const std::string& codeCMSId, const std::string& content )
{
    if ( codeCMSId.empty() )
    {
        Logs::error( "postComment error CASE_CMS_CODE_NOT_SET" );
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );
    }
    if ( content.empty() )
    {
        Logs::error( "postComment error NO_VALID_COMMENT" );
        return MR::unexpected( NO_VALID_COMMENT );
    }
    Json::Value body;
    body["content"] = content;

    const auto& url = WebServices::getEnvironment().webCaseManagementServiceUrl;
    WebServices::Request req( url + "/" + codeCMSId + "/comments" );
    req.setMethod( WebServices::Request::Method::Post );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken } } );
    req.setBody( body.toStyledString() );
    Logs::Sensitive::info( "Request: {}", body.toStyledString() );
    return req;
}

MR::Expected<WebServices::CommentRecord> sParseComment( const WebServices::Response& resp )
{
    Logs::Sensitive::info( "Response: {}", resp.toString() );

    const auto parseRes = WebServices::parseResponse( resp );
    if ( !parseRes.has_value() )
    {
        Logs::error( "postComment error: {}", parseRes.error() );
        return MR::unexpected( parseRes.error() );
    }
    WebServices::CommentRecord result;
    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
        result, parseRes.value() );
    return result;
}

MR::Expected<WebServices::Request> sPostTagsRequest(
    const std::string& accessToken, const std::string& codeCMSId, const std::string& commentId,
    const std::vector<WebServices::CommentTag>& tags )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );
    if ( commentId.empty() )
        return MR::unexpected( NO_VALID_COMMENT_ID );
    if ( tags.empty() )
        return MR::unexpected( NO_VALID_COMMENT );

    Json::Value body;
    for ( const auto& tag : tags )
    {
        Json::Value tagBody;
        tagBody["name"] = tag.name;
        tagBody["value"] = tag.value;
        tagBody["isHidden"] = tag.isHidden;
        body.append( tagBody );
    }

    const auto& url = WebServices::getEnvironment().webCaseManagementServiceUrl;
    WebServices::Request req( url + "/" + codeCMSId + "/comments/" + commentId + "/tags" );
    req.setMethod( WebServices::Request::Method::Post );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken } } );
    req.setBody( body.toStyledString() );
    Logs::Sensitive::info( "Request: {}", body.toStyledString() );
    return req;
}

MR::Expected<void> sParseTagsPosted( const WebServices::Response& resp )
{
    Logs::Sensitive::info( "Response: {}", resp.toString() );
    return WebServices::parseResponseWithRequiredCodes( resp, { 200, 201 } );
}

// Without waiting, the request made with the session's token by sendRequestWithoutWaiting. @p onDone gets what
// @p parse makes of the response, or why there was none - the token among it -, on the main thread
template <typename T>
void sSendWithToken(
    std::function<MR::Expected<WebServices::Request>( const std::string& accessToken )> makeRequest,
    std::function<MR::Expected<T>( const WebServices::Response& resp )> parse,
    std::function<void( const MR::Expected<T>& outcome )> onDone )
{
    WebServices::sendRequestWithoutWaiting(
        std::move( makeRequest ), {},
        [parse = std::move( parse ), onDone = std::move( onDone )]( const WebServices::Response& resp )
        {
            // parsed for nobody too: what came is logged there
            const auto outcome = parse( resp );
            if ( onDone )
                onDone( outcome );
        } );
}

} // namespace

namespace WebServices
{
const std::string CommonTags::rejectTag = "rejected_tag";
const std::string CommonTags::rejectByNameTag = "rejected_by_name_tag";
const std::string CommonTags::userTag = "user_tag";

std::string CommentRecord::getCreationDateFormated() const
{
    const std::string badTimeRecord = "-";
    const auto date = getCreationTime();
    if ( !date.has_value() )
        return badTimeRecord;

    std::ostringstream oss; // rely on default local
    oss << std::put_time( &date.value(), "%d %B %Y" ); // "27 August 2025"

    return oss.str();
}

std::optional<std::tm> CommentRecord::getCreationTime() const
{
    if ( creationTime.empty() )
        return {};
    if ( auto tm = Utils::Strings::parseIso8601ToLocalTm( creationTime ) )
        return tm;
    Logs::error( "Cannot parse creation time \"{}\" for comment {}", creationTime, messageUID );
    return {};
}

std::string CommentRecord::getCreationTimeLocal() const
{
    const std::string badTimeRecord = "-";
    const auto date = getCreationTime();
    if ( !date.has_value() )
        return badTimeRecord;

    std::ostringstream oss; // rely on default local
    oss << std::put_time( &date.value(), "%H:%M" ); // "09:33"

    return oss.str();
}

std::string CommentRecord::getAuthor() const
{
    auto mailSymbol = authorName.find( "@" );
    if ( mailSymbol != std::string::npos )
    {
        return authorName.substr( 0, mailSymbol );
    }
    return authorName;
}

MR::Expected<CommentRecord> postComment( const std::string& codeCMSId, const std::string& content )
{
    const auto accessToken = getAccessToken();
    if ( !accessToken )
    {
        Logs::error( "postComment error accessToken.error: {}", accessToken.error() );
        return MR::unexpected( accessToken.error() );
    }
    auto req = sPostCommentRequest( *accessToken, codeCMSId, content );
    if ( !req )
        return MR::unexpected( req.error() );
    return sParseComment( sendRequestAndWait( std::move( *req ), {} ) );
}

void postCommentAsync( const std::string& codeCMSId, const std::string& content, OnCommentPosted onDone )
{
    sSendWithToken<CommentRecord>(
        [codeCMSId, content]( const std::string& accessToken )
        { return sPostCommentRequest( accessToken, codeCMSId, content ); }, sParseComment, std::move( onDone ) );
}

MR::Expected<CommentRecord> modifyComment(
    const std::string& codeCMSId, const std::string& commentUID, const std::string& content )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    if ( commentUID.empty() )
        return MR::unexpected( NO_VALID_COMMENT_ID );

    if ( content.empty() )
        return MR::unexpected( NO_VALID_COMMENT );

    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    Json::Value body;
    body["content"] = content;

    const auto& url = WebServices::getEnvironment().webCaseManagementServiceUrl;
    WebServices::Request req( url + "/" + codeCMSId + "/comments/" + commentUID );
    req.setMethod( WebServices::Request::Method::Post );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken.value() } } );
    req.setBody( body.toStyledString() );
    Logs::Sensitive::info( "Request: {}", body.toStyledString() );

    const auto resp = sendRequestAndWait( std::move( req ), {} );

    Logs::Sensitive::info( "Response: {}", resp.toString() );

    const auto parseRes = parseResponse( resp );
    if ( !parseRes.has_value() )
        return MR::unexpected( parseRes.error() );

    CommentRecord result;
    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
        result, parseRes.value() );

    return result;
}

MR::Expected<CommentsPage> receiveComments( const std::string& codeCMSId, size_t page, size_t count )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    auto req = sCommentsRequest( *accessToken, codeCMSId, page, count );
    if ( !req )
        return MR::unexpected( req.error() );
    // polled from a worker too (Autoupdate): a synchronous request there would be a synchronous XHR proxied to the
    // browser's thread in wasm, and wait for good when the network drops
    return sParseCommentsPage( sendRequestAndWait( std::move( *req ), {} ) );
}

MR::Expected<CommentsPage> receiveAllComments( const std::string& codeCMSId )
{
    return receiveComments( codeCMSId, 0, 100 /*max*/ );
}

void receiveAllCommentsAsync( const std::string& codeCMSId, OnCommentsPage onDone )
{
    sSendWithToken<CommentsPage>(
        [codeCMSId]( const std::string& accessToken )
        { return sCommentsRequest( accessToken, codeCMSId, 0, 100 /*max*/ ); }, sParseCommentsPage,
        std::move( onDone ) );
}

MR::Expected<bool> deleteComment( const std::string& codeCMSId, const std::string& commentUID )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    if ( commentUID.empty() )
        return MR::unexpected( NO_VALID_COMMENT_ID );

    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    const auto& url = WebServices::getEnvironment().webCaseManagementServiceUrl;
    WebServices::Request req( url + "/" + codeCMSId + "/comments/" + commentUID );
    req.setMethod( WebServices::Request::Method::Delete );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken.value() } } );

    const auto resp = sendRequestAndWait( std::move( req ), {} );

    Logs::Sensitive::info( "Response: {}", resp.toString() );

    if ( resp.code != 204 )
    {
        return MR::unexpected( "not valid response code" );
    }

    return {};
}

MR::Expected<bool> postTag(
    const std::string& codeCMSId, const std::string& commentId, const std::string& tagName, const std::string& tagValue,
    bool isHidden )
{
    CommentTag tag;
    tag.isHidden = isHidden;
    tag.name = tagName;
    tag.value = tagValue;

    return postTags( codeCMSId, commentId, { tag } );
}

MR::Expected<bool> postTags(
    const std::string& codeCMSId, const std::string& commentId, const std::vector<CommentTag>& tags )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    auto req = sPostTagsRequest( *accessToken, codeCMSId, commentId, tags );
    if ( !req )
        return MR::unexpected( req.error() );
    if ( const auto posted = sParseTagsPosted( sendRequestAndWait( std::move( *req ), {} ) ); !posted )
        return MR::unexpected( posted.error() );
    return {};
}

void postTagsAsync(
    const std::string& codeCMSId, const std::string& commentId, const std::vector<CommentTag>& tags,
    OnTagsPosted onDone )
{
    sSendWithToken<void>(
        [codeCMSId, commentId, tags]( const std::string& accessToken )
        { return sPostTagsRequest( accessToken, codeCMSId, commentId, tags ); }, sParseTagsPosted,
        std::move( onDone ) );
}

void postTagAsync(
    const std::string& codeCMSId, const std::string& commentId, const std::string& tagName, const std::string& tagValue,
    const bool isHidden, OnTagsPosted onDone )
{
    CommentTag tag;
    tag.isHidden = isHidden;
    tag.name = tagName;
    tag.value = tagValue;
    postTagsAsync( codeCMSId, commentId, { tag }, std::move( onDone ) );
}

MR::Expected<bool> deleteTags( const std::string& codeCMSId, const std::string& commentUID )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    if ( commentUID.empty() )
        return MR::unexpected( NO_VALID_COMMENT_ID );

    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    const auto& url = WebServices::getEnvironment().webCaseManagementServiceUrl;
    WebServices::Request req( url + "/" + codeCMSId + "/comments/" + commentUID + "/tags" );
    req.setMethod( WebServices::Request::Method::Delete );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken.value() } } );

    const auto resp = sendRequestAndWait( std::move( req ), {} );

    Logs::Sensitive::info( "Response: {}", resp.toString() );

    const auto parseRes = WebServices::parseResponseWithRequiredCodes( resp, { 200, 204 } );
    if ( !parseRes )
        return MR::unexpected( parseRes.error() );

    return {};
}

MR::Expected<CommentTagItems> getTags( const std::string& codeCMSId, const std::string& commentUID )
{
    if ( codeCMSId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    if ( commentUID.empty() )
        return MR::unexpected( NO_VALID_COMMENT_ID );

    const auto accessToken = getAccessToken();
    if ( !accessToken )
        return MR::unexpected( accessToken.error() );

    const auto& url = WebServices::getEnvironment().webCaseManagementServiceUrl;
    WebServices::Request req( url + "/" + codeCMSId + "/comments/" + commentUID + "/tags" );
    req.setMethod( WebServices::Request::Method::Get );
    req.setHeaders( { { "Content-Type", "application/json" }, { "Authorization", "Bearer " + accessToken.value() } } );

    const auto resp = sendRequestAndWait( std::move( req ), {} );

    Logs::Sensitive::info( "Response: {}", resp.toString() );

    const auto parseRes = parseResponse( resp );
    if ( !parseRes.has_value() )
        return MR::unexpected( parseRes.error() );

    MR::Expected<CommentTagItems> result;

    MLHelpers::JsonReflection::deserializeObject<MLHelpers::JsonReflection::Flags::allowUnusedItems>(
        result, parseRes.value() );

    return result;
}

} // namespace WebServices
