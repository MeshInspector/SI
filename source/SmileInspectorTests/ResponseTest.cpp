#include "DataModelUtils/ml/FinalPosPredictionUtils.h"
#include "DataModelUtils/WebServices/Response.h"
#include "DataModelUtils/WebServices/WebSettings.h"

#include <gtest/gtest.h>
#include <json/json.h>

#include <string>

// How response of server is read: which one is answer, and which text of error caller gets

namespace
{

constexpr const char* URL = "https://api/v1/cases";

WebServices::Response sResponse( const int code, const std::string& text, const std::string& error = {} )
{
    return { .url = URL, .code = code, .text = text, .error = error };
}

std::string sParseError( const WebServices::Response& response )
{
    const auto parsed = WebServices::parseResponse( response );
    return parsed ? "no error" : parsed.error();
}

std::string sCodeError( const WebServices::Response& response, const int expectedCode )
{
    const auto checked = WebServices::parseResponseWithRequiredCode( response, expectedCode );
    return checked ? "no error" : checked.error();
}

std::string sPayloadError( const WebServices::Response& response )
{
    const auto payload = WebServices::parseResponsePayloadWithRequiredCode( response );
    return payload ? "no error" : payload.error();
}

} // namespace

TEST( ServerResponse, BodyIsParsedAsJson )
{
    const auto parsed = WebServices::parseResponse( sResponse( 200, R"({ "id": 7 })" ) );
    ASSERT_TRUE( parsed.has_value() ) << parsed.error();
    EXPECT_EQ( ( *parsed )["id"].asInt(), 7 );
}

TEST( ServerResponse, RequestThatDidNotHappenGivesItsError )
{
    EXPECT_EQ( sParseError( sResponse( 0, "", "Timeout" ) ), "Timeout" );
    EXPECT_EQ( sParseError( sResponse( 0, "" ) ), "Bad internet connection." );
    EXPECT_EQ( sCodeError( sResponse( 0, "", "Timeout" ), 200 ), "Timeout" );
    EXPECT_EQ( sPayloadError( sResponse( 0, "" ) ), "Bad internet connection." );
}

TEST( ServerResponse, BodyThatIsNotJsonIsError )
{
    EXPECT_EQ( sParseError( sResponse( 200, "" ) ), "Unknown error." );
    EXPECT_EQ( sParseError( sResponse( 200, "<html>" ) ), "Unknown error." );
    EXPECT_EQ( sParseError( sResponse( 200, "<html>", "Transfer broke" ) ), "Transfer broke" );
    EXPECT_TRUE( sPayloadError( sResponse( 200, "<html>" ) ).starts_with( "Could not parse response: <html>\n" ) );
}

// "message" is how services tell error, but payload may have field of that name
TEST( ServerResponse, MessageOfBodyIsErrorButNotInPayload )
{
    const auto response = sResponse( 200, R"({ "message": "Case is locked" })" );
    EXPECT_EQ( sParseError( response ), "Case is locked" );

    const auto payload = WebServices::parseResponsePayloadWithRequiredCode( response );
    ASSERT_TRUE( payload.has_value() ) << payload.error();
    EXPECT_EQ( ( *payload )["message"].asString(), "Case is locked" );
}

TEST( ServerResponse, ErrorOfTransportGoesBeforeMessageOfBody )
{
    const std::string body = R"({ "message": "Case is locked" })";
    EXPECT_EQ( sParseError( sResponse( 423, body ) ), "Case is locked" );
    EXPECT_EQ( sParseError( sResponse( 423, body, "Locked" ) ), "Locked" );
}

TEST( ServerResponse, ForbiddenAndNotFoundAreNamedWhereServerSaysNothing )
{
    EXPECT_EQ( sParseError( sResponse( 403, "" ) ), std::string( "Connection to " ) + URL + " is forbidden (403)." );
    EXPECT_EQ( sParseError( sResponse( 404, "<html>" ) ), "Not found (404)" );
    EXPECT_EQ( sParseError( sResponse( 403, R"({ "message": "No rights" })" ) ), "No rights" );
    EXPECT_EQ( sParseError( sResponse( 404, R"({ "message": "No case" })" ) ), "No case" );
}

TEST( ServerResponse, ForbiddenIsErrorWhateverJsonComesWithIt )
{
    const std::string forbidden = std::string( "Connection to " ) + URL + " is forbidden (403).";
    EXPECT_EQ( sParseError( sResponse( 403, R"({ "error": "forbidden" })" ) ), forbidden );
    EXPECT_EQ( sParseError( sResponse( 403, "[]" ) ), forbidden );
    EXPECT_EQ( sParseError( sResponse( 403, "null" ) ), forbidden );
}

// parseResponse alone takes json of failed request for answer: code is checked by those that require one
TEST( ServerResponse, FailedRequestWithPlainJsonIsErrorOnlyWhereCodeIsRequired )
{
    const auto response = sResponse( 500, R"({"id":7})" );
    EXPECT_TRUE( WebServices::parseResponse( response ).has_value() );
    EXPECT_EQ( sCodeError( response, 200 ), "Received HTTP code 500\n{\"id\":7}" );
    EXPECT_EQ( sPayloadError( response ), "Received HTTP code 500\n{\"id\":7}" );
}

TEST( ServerResponse, RequiredCodeNeedsNoBody )
{
    EXPECT_EQ( sCodeError( sResponse( 204, "" ), 204 ), "no error" );
    EXPECT_EQ( sCodeError( sResponse( 200, "[]" ), 204 ), "Received HTTP code 200\n[]" );
    EXPECT_EQ( sCodeError( sResponse( 200, "" ), 204 ), "Unknown error." );

    EXPECT_TRUE( WebServices::parseResponseWithRequiredCodes( sResponse( 201, "" ), { 200, 201 } ).has_value() );
    EXPECT_FALSE( WebServices::parseResponseWithRequiredCodes( sResponse( 202, "" ), { 200, 201 } ).has_value() );
}

// Wasm: error is null for request that succeeded
TEST( ServerResponse, NullErrorIsNoError )
{
    Json::Value json;
    json["url"] = URL;
    json["code"] = 200;
    json["text"] = R"({ "id": 7 })";
    json["error"] = Json::nullValue;
    EXPECT_TRUE( WebServices::parseResponse( WebServices::responseFromJson( json ) ).has_value() );

    json["text"] = "";
    EXPECT_EQ( sParseError( WebServices::responseFromJson( json ) ), "Unknown error." );
}

// Response made here for request that got none has no url and no text
TEST( ServerResponse, ResponseWithNoTextGivesItsError )
{
    const WebServices::Response response{ .error = "The request got no response" };
    EXPECT_EQ( sParseError( response ), "The request got no response" );
    EXPECT_EQ( sCodeError( response, 200 ), "The request got no response" );
}

TEST( ServerResponse, FieldsAreReadFromJsonOfWebRequest )
{
    Json::Value json;
    json["url"] = URL;
    json["code"] = 404;
    json["text"] = "no case";
    json["error"] = "Not Found";
    const auto response = WebServices::responseFromJson( json );
    EXPECT_EQ( response.url, URL );
    EXPECT_EQ( response.code, 404 );
    EXPECT_EQ( response.text, "no case" );
    EXPECT_EQ( response.error, "Not Found" );
    EXPECT_FALSE( response.requestStillRunning );
    // masking of log goes by these keys
    EXPECT_EQ( response.toString(), json.toStyledString() );

    const auto nothing = WebServices::responseFromJson( Json::Value{} );
    EXPECT_EQ( nothing.code, 0 );
    EXPECT_TRUE( nothing.error.empty() );
}

TEST( ServerResponse, BodyOfPredictionIsTakenOutOfResponse )
{
    const auto body = FinalPosPredictionUtils::extractWebRequestBody( sResponse( 202, R"({ "status": "running" })" ) );
    EXPECT_EQ( body["status"].asString(), "running" );
    EXPECT_TRUE( FinalPosPredictionUtils::extractWebRequestBody( sResponse( 202, "<html>" ) ).isNull() );

    EXPECT_TRUE( FinalPosPredictionUtils::extractWebRequestBody( sResponse( 202, "" ) ).isNull() );
}
