#include "Utils/SensitiveLogger.h"
#include "Utils/WebLogger.h"

#include <gtest/gtest.h>
#include <json/json.h>
#include <spdlog/sinks/base_sink.h>

#include <algorithm>
#include <mutex>

namespace
{

// Card of case as the service sends it: who patient and doctor are, and what may stay in log
Json::Value sCaseCard()
{
    Json::Value card;
    card["code"] = "3059170535";
    card["caseName"] = "pashem";
    card["patientFirstName"] = "Иван";
    card["patientLastName"] = "O\"Neil \\ Jr";
    card["externalId"] = "EXT-77";
    card["doctorFirstName"] = "Gregory";
    card["doctorLastName"] = "House";
    card["description"] = Json::nullValue;
    return card;
}

// Response as WebRequest hands it over: body of the answer is a string of the wrapper, escaped once
std::string sResponseDump( const Json::Value& body, const std::string& url )
{
    Json::Value resp;
    resp["code"] = 200;
    resp["error"] = "";
    resp["url"] = url;
    resp["text"] = body.toStyledString();
    return resp.toStyledString();
}

void sExpectNoPersonalData( const std::string& text )
{
    for ( const char* secret : { "Иван", "Neil", "Jr", "EXT-77", "Gregory", "House" } )
        EXPECT_EQ( text.find( secret ), std::string::npos ) << secret << " left in: " << text;
    // jsoncpp may write non-ASCII as \uXXXX: letters of the name are not there in that form either
    EXPECT_EQ( text.find( "u0418" ), std::string::npos ) << text;
}

} // namespace

TEST( SensitiveLogger, MasksPersonalFieldsOfPlainJson )
{
    const auto text = Logs::Sensitive::sanitize( sCaseCard().toStyledString() );
    sExpectNoPersonalData( text );
    EXPECT_NE( text.find( "\"patientFirstName\" : \"_MASKED_\"" ), std::string::npos ) << text;
    EXPECT_NE( text.find( "\"externalId\" : \"_MASKED_\"" ), std::string::npos ) << text;
}

TEST( SensitiveLogger, KeepsNameAndCodeOfCase )
{
    const auto text = Logs::Sensitive::sanitize( sResponseDump( sCaseCard(), "https://api/v1/cases/3059170535" ) );
    EXPECT_NE( text.find( "3059170535" ), std::string::npos ) << text;
    EXPECT_NE( text.find( "pashem" ), std::string::npos ) << text;
}

TEST( SensitiveLogger, MasksPersonalFieldsOfResponseBody )
{
    const auto text = Logs::Sensitive::sanitize( sResponseDump( sCaseCard(), "https://api/v1/cases/3059170535" ) );
    sExpectNoPersonalData( text );
    EXPECT_NE( text.find( "\\\"patientLastName\\\" : \\\"_MASKED_\\\"" ), std::string::npos ) << text;
}

TEST( SensitiveLogger, MasksEveryCardOfList )
{
    Json::Value list;
    list["items"].append( sCaseCard() );
    list["items"].append( sCaseCard() );
    const auto text = Logs::Sensitive::sanitize( sResponseDump( list, "https://api/v1/cases" ) );
    sExpectNoPersonalData( text );
}

TEST( SensitiveLogger, MasksExternalIdOfUrl )
{
    const auto text = Logs::Sensitive::sanitize(
        sResponseDump( Json::Value( Json::arrayValue ), "https://api/v1/cases?accountUids=a1&externalId=EXT-77" ) );
    EXPECT_EQ( text.find( "EXT-77" ), std::string::npos ) << text;
    EXPECT_NE( text.find( "accountUids=a1" ), std::string::npos ) << text;
}

TEST( SensitiveLogger, LeavesNullEmptyAndOtherKeys )
{
    Json::Value card;
    card["patientFirstName"] = Json::nullValue;
    card["patientLastName"] = "";
    card["externalIdSource"] = "crm";
    const auto text = Logs::Sensitive::sanitize( card.toStyledString() );
    EXPECT_EQ( text.find( "_MASKED_" ), std::string::npos ) << text;
    EXPECT_NE( text.find( "crm" ), std::string::npos ) << text;
}

TEST( SensitiveLogger, MasksSearchTextOfUrl )
{
    const auto text = Logs::Sensitive::sanitize(
        sResponseDump( Json::Value( Json::arrayValue ), "https://api/v1/cases?accountUids=a1&q=Ivanov&size=15" ) );
    EXPECT_EQ( text.find( "Ivanov" ), std::string::npos ) << text;
    EXPECT_NE( text.find( "size=15" ), std::string::npos ) << text;
}

// What sending of request writes of a presigned url of S3
TEST( SensitiveLogger, MasksCredentialsOfPresignedUrl )
{
    const auto text = Logs::Sensitive::maskUrlSecrets(
        "WebRequest  S3: https://files.s3.amazonaws.com/1/upper.ply?X-Amz-Security-Token=IQoJb3&"
        "X-Amz-Algorithm=AWS4-HMAC-SHA256&X-Amz-Credential=ASIAT%2F20261222&X-Amz-Expires=900&X-Amz-Signature=e0a2" );
    for ( const char* secret : { "IQoJb3", "ASIAT", "e0a2" } )
        EXPECT_EQ( text.find( secret ), std::string::npos ) << secret << " left in: " << text;
    EXPECT_NE(
        text.find( "upper.ply?X-Amz-Security-Token=_MASKED_&X-Amz-Algorithm=AWS4-HMAC-SHA256" ), std::string::npos )
        << text;
    EXPECT_NE( text.find( "X-Amz-Expires=900" ), std::string::npos ) << text;
}

// Line sending of request writes, its url whole
TEST( SensitiveLogger, KeepsUrlOfRequestReadable )
{
    const std::string line = "WebRequest  CMS Lock Case: https://api.dev.meshlib.io/v1/cases/3059170535/lock";
    EXPECT_EQ( Logs::Sensitive::sanitize( line ), line );
}

TEST( Logs, MessageForFileOnlyIsNotInWebLog )
{
    auto& webLog = Logs::WebLogger::instance();
    webLog.extractBatch( 1 );
    Logs::warn( Logs::Target::FileOnly, "for {} only", "file" );
    EXPECT_TRUE( webLog.extractBatch( 1 ).empty() );
    Logs::warn( "for {}", "both" );
    const auto batch = webLog.extractBatch( 1 );
    ASSERT_EQ( batch.size(), 1 );
    EXPECT_EQ( batch.front().message, "for both" );
}

// Formats each line as the color sink does: the formatter tells where the level stands in the message it is given
class FormattingSink : public spdlog::sinks::base_sink<std::mutex>
{
public:
    std::string text;
    std::string level;
protected:
    void sink_it_( const spdlog::details::log_msg& msg ) override
    {
        spdlog::memory_buf_t formatted;
        formatter_->format( msg, formatted );
        text.assign( formatted.data(), formatted.size() );
        level = text.substr( msg.color_range_start, msg.color_range_end - msg.color_range_start );
    }
    void flush_() override {}
};

TEST( SensitiveLogger, FormatterMasksLinesAndKeepsColorOfLevel )
{
    auto sink = std::make_shared<FormattingSink>();
    sink->set_formatter( Logs::Sensitive::makeUrlSecretsFormatter() );
    spdlog::logger logger( "test", sink );

    logger.info(
        "WebRequest  S3: https://files.s3.amazonaws.com/1/upper.ply?X-Amz-Security-Token=IQoJb3&X-Amz-Expires=900" );
    EXPECT_EQ( sink->text.find( "IQoJb3" ), std::string::npos ) << sink->text;
    EXPECT_NE( sink->text.find( "?X-Amz-Security-Token=_MASKED_&X-Amz-Expires=900" ), std::string::npos ) << sink->text;
    EXPECT_EQ( sink->level, "info" ) << sink->text;

    logger.warn( "no url here" );
    EXPECT_NE( sink->text.find( "no url here" ), std::string::npos ) << sink->text;
    EXPECT_EQ( sink->level, "warning" ) << sink->text;
}

TEST( SensitiveLogger, WebLogGetsUrlsMasked )
{
    auto& webLogger = Logs::WebLogger::instance();
    webLogger.log(
        "WebRequest  S3: https://files.s3.amazonaws.com/1/lower.ply?X-Amz-Signature=e0a2", spdlog::level::err );
    const auto batch = webLogger.extractBatch( 1 );
    const auto sent = std::find_if(
        batch.begin(), batch.end(),
        []( const auto& log ) { return log.message.find( "lower.ply" ) != std::string::npos; } );
    ASSERT_NE( sent, batch.end() );
    EXPECT_EQ( sent->message.find( "e0a2" ), std::string::npos ) << sent->message;
    EXPECT_NE( sent->message.find( "X-Amz-Signature=_MASKED_" ), std::string::npos ) << sent->message;
}

TEST( SensitiveLogger, MasksOtherSpellingsOfKeys )
{
    const auto text = Logs::Sensitive::sanitize(
        R"({"ExternalID":"EXT-77","patient_first_name":"Ivan","Patient Last Name":"Ivanov","externalId":12345})" );
    for ( const char* secret : { "EXT-77", "Ivan", "12345" } )
        EXPECT_EQ( text.find( secret ), std::string::npos ) << secret << " left in: " << text;
}

// Author of a comment, and both names in one value as case summary has them
TEST( SensitiveLogger, MasksNamesUnderOtherKeys )
{
    Json::Value comment;
    comment["content"] = "approved";
    comment["createdByUid"] = "17310dd1";
    comment["createdByName"] = "Gregory House";
    Json::Value body;
    body["items"].append( comment );
    body["patient_name"] = "Ivan Ivanov";
    body["doctorName"] = "James Wilson";
    const auto text = Logs::Sensitive::sanitize( sResponseDump( body, "https://api/v1/cases/1/comments" ) );
    for ( const char* secret : { "Gregory", "House", "Ivan", "James", "Wilson" } )
        EXPECT_EQ( text.find( secret ), std::string::npos ) << secret << " left in: " << text;
    EXPECT_NE( text.find( "approved" ), std::string::npos ) << text;
    EXPECT_NE( text.find( "17310dd1" ), std::string::npos ) << text;
}

TEST( SensitiveLogger, MasksValueCutShort )
{
    const auto text = Logs::Sensitive::sanitize( R"({"code":"1","patientLastName" : "Ivano)" );
    EXPECT_EQ( text.find( "Ivano" ), std::string::npos ) << text;
    EXPECT_NE( text.find( "\"code\":\"1\"" ), std::string::npos ) << text;
}

// A parameter of url used to be masked up to the next space, key of the next field and all: the name after
// it stayed
TEST( SensitiveLogger, MasksFieldAfterSignedUrl )
{
    Json::Value body;
    body["link"] = "https://h/x?X-Amz-Signature=abcdef&X-Amz-Expires=300";
    body["patientLastName"] = "Van Damme";
    Json::StreamWriterBuilder compact;
    compact["indentation"] = "";
    Json::Value resp;
    resp["text"] = Json::writeString( compact, body );
    const auto text = Logs::Sensitive::sanitize( Json::writeString( compact, resp ) );
    for ( const char* secret : { "abcdef", "Van", "Damme" } )
        EXPECT_EQ( text.find( secret ), std::string::npos ) << secret << " left in: " << text;
    EXPECT_NE( text.find( "X-Amz-Expires=300" ), std::string::npos ) << text;
}

TEST( SensitiveLogger, MasksSignatureOfDownloadLine )
{
    const auto text = Logs::Sensitive::sanitize(
        "Downloading file: C:/TEMP/a.zip, url: https://s3/a.zip?X-Amz-Credential=AKIA42&X-Amz-Signature=sig123..." );
    EXPECT_EQ( text.find( "AKIA42" ), std::string::npos ) << text;
    EXPECT_EQ( text.find( "sig123" ), std::string::npos ) << text;
    EXPECT_NE( text.find( "C:/TEMP/a.zip" ), std::string::npos ) << text;
}

TEST( SensitiveLogger, MasksTokenWithEscapedCharacter )
{
    Json::Value resp;
    resp["text"] = R"({"accessToken":"ab\/cd==","expiresIn":300})";
    const auto text = Logs::Sensitive::sanitize( resp.toStyledString() );
    EXPECT_EQ( text.find( "cd==" ), std::string::npos ) << text;
    EXPECT_NE( text.find( "300" ), std::string::npos ) << text;
}

TEST( SensitiveLogger, MasksTokenOfResponseBody )
{
    Json::Value body;
    body["publicToken"] = "eyJhbGciOiJIUzI1NiJ9.payload.signature";
    body["expiresIn"] = 300;
    const auto text = Logs::Sensitive::sanitize( sResponseDump( body, "https://api/v1/cases/1/public-token" ) );
    EXPECT_EQ( text.find( "eyJhbGciOiJIUzI1NiJ9" ), std::string::npos ) << text;
    EXPECT_NE( text.find( "300" ), std::string::npos ) << text;
}

// What the configuration service answers about the keys of services: the Jira login masked with the key it goes with
TEST( SensitiveLogger, MasksKeysOfServices )
{
    Json::Value body;
    body["jira_api_user"] = "fake-jira-login";
    body["jira_api_key"] = "fake-jira-api-key";
    body["dentalmesh_api_key"] = "fake-dentalmesh-api-key";
    const auto text =
        Logs::Sensitive::sanitize( sResponseDump( body, "https://api/v1/configurations/smileinspector-keys" ) );
    for ( const char* secret : { "fake-jira-login", "fake-jira-api-key", "fake-dentalmesh-api-key" } )
        EXPECT_EQ( text.find( secret ), std::string::npos ) << secret << " left in: " << text;
    EXPECT_NE( text.find( "smileinspector-keys" ), std::string::npos ) << text;
}

TEST( SensitiveLogger, MasksSecretWordsInsideKeys )
{
    const auto text = Logs::Sensitive::sanitize(
        R"({"clientSecret":"example-one","userPassword":"example-two","x-api-key":"example-three","keyName":"kept"})" );
    for ( const char* secret : { "example-one", "example-two", "example-three" } )
        EXPECT_EQ( text.find( secret ), std::string::npos ) << secret << " left in: " << text;
    EXPECT_NE( text.find( "kept" ), std::string::npos ) << text;
}
