#include "DataModelUtils/WebServices/WorkflowJobs.h"

#include "MRMesh/MRSerializer.h"

#include <gtest/gtest.h>

#include <chrono>

// Answers of workflow-jobs-service read without network, and cancelable wait between polls

namespace
{

Json::Value sJson( const std::string& text )
{
    auto parsed = MR::deserializeJsonValue( text );
    EXPECT_TRUE( parsed.has_value() ) << text;
    return parsed ? *parsed : Json::Value{};
}

bool sIsBin( const std::string& name )
{
    return name.ends_with( ".bin" );
}

} // namespace

TEST( WorkflowJobs, CreatedJobGivesUploadUrlsByName )
{
    const auto created = WebServices::WorkflowJobs::parseCreatedJob( sJson( R"({ "id": "j1", "files": [
        { "name": "upper.ctm", "uploadUrl": "https://s3/u" },
        { "name": "lower.ctm", "uploadUrl": "https://s3/l" },
        { "name": "broken", "uploadUrl": { "url": "x" } },
        "not an object"
    ] })" ) );
    ASSERT_TRUE( created.has_value() ) << created.error();
    EXPECT_EQ( created->id, "j1" );
    EXPECT_EQ( created->uploads.size(), 2u );
    EXPECT_EQ( created->uploadUrl( "lower.ctm" ), "https://s3/l" );
    EXPECT_EQ( created->uploadUrl( "broken" ), "" );
}

TEST( WorkflowJobs, CreatedJobWithoutFilesIsAccepted )
{
    const auto created = WebServices::WorkflowJobs::parseCreatedJob( sJson( R"({ "id": "j1" })" ) );
    ASSERT_TRUE( created.has_value() ) << created.error();
    EXPECT_TRUE( created->uploads.empty() );
}

TEST( WorkflowJobs, CreatedJobWithMalformedFieldsIsRefused )
{
    EXPECT_FALSE( WebServices::WorkflowJobs::parseCreatedJob( sJson( R"({ "files": [] })" ) ).has_value() );
    EXPECT_FALSE( WebServices::WorkflowJobs::parseCreatedJob( sJson( R"({ "id": { "v": 1 } })" ) ).has_value() );
    EXPECT_FALSE( WebServices::WorkflowJobs::parseCreatedJob( sJson( R"({ "id": "j1", "files": {} })" ) ).has_value() );
    EXPECT_FALSE( WebServices::WorkflowJobs::parseCreatedJob( sJson( R"([ "j1" ])" ) ).has_value() );
}

TEST( WorkflowJobs, EveryStatusIsRead )
{
    for ( const auto& [text, status] :
          { std::pair{ "Created", WebServices::WorkflowJobs::Status::Created },
            std::pair{ "Started", WebServices::WorkflowJobs::Status::Started },
            std::pair{ "Completed", WebServices::WorkflowJobs::Status::Completed },
            std::pair{ "Failed", WebServices::WorkflowJobs::Status::Failed } } )
    {
        Json::Value answer( Json::objectValue );
        answer["status"] = text;
        const auto job = WebServices::WorkflowJobs::parseJob( answer );
        ASSERT_TRUE( job.has_value() ) << text << ": " << job.error();
        EXPECT_EQ( job->status, status ) << text;
    }
}

TEST( WorkflowJobs, UnknownOrMalformedStatusIsError )
{
    EXPECT_FALSE( WebServices::WorkflowJobs::parseJob( sJson( R"({ "status": "Queued" })" ) ).has_value() );
    EXPECT_FALSE( WebServices::WorkflowJobs::parseJob( sJson( R"({ "status": "completed" })" ) ).has_value() );
    EXPECT_FALSE( WebServices::WorkflowJobs::parseJob( sJson( R"({ "status": { "v": "Completed" } })" ) ).has_value() );
    EXPECT_FALSE( WebServices::WorkflowJobs::parseJob( sJson( R"({ "id": "j1" })" ) ).has_value() );
    EXPECT_FALSE( WebServices::WorkflowJobs::parseJob( sJson( R"("Completed")" ) ).has_value() );
}

TEST( WorkflowJobs, CompletedJobGivesItsOutput )
{
    const auto job = WebServices::WorkflowJobs::parseJob( sJson( R"({ "id": "j1", "status": "Completed", "output": [
        { "name": "debug.ply", "downloadUrl": "https://s3/d" },
        { "name": "expired.bin" },
        { "name": "result.bin", "downloadUrl": "https://s3/r" },
        { "name": 5, "downloadUrl": [] }
    ] })" ) );
    ASSERT_TRUE( job.has_value() ) << job.error();
    ASSERT_EQ( job->output.size(), 4u );
    EXPECT_EQ( job->output[3].name, "" );

    const auto* result = WebServices::WorkflowJobs::findOutput( job->output, sIsBin );
    ASSERT_NE( result, nullptr );
    EXPECT_EQ( result->name, "result.bin" ); // expired.bin has no url left
    EXPECT_EQ(
        WebServices::WorkflowJobs::findOutput( job->output, []( const std::string& ) { return false; } ), nullptr );
}

TEST( WorkflowJobs, FailedJobGivesItsError )
{
    const auto job = WebServices::WorkflowJobs::parseJob( sJson( R"({ "status": "Failed", "error": "no teeth" })" ) );
    ASSERT_TRUE( job.has_value() ) << job.error();
    EXPECT_EQ( job->error, "no teeth" );

    const auto noText =
        WebServices::WorkflowJobs::parseJob( sJson( R"({ "status": "Failed", "error": { "c": 1 } })" ) );
    ASSERT_TRUE( noText.has_value() ) << noText.error();
    EXPECT_EQ( noText->error, "" );
}

TEST( WorkflowJobs, OutputNotArrayIsError )
{
    EXPECT_FALSE(
        WebServices::WorkflowJobs::parseJob( sJson( R"({ "status": "Completed", "output": "x.bin" })" ) ).has_value() );
}

TEST( WorkflowJobs, ModelsAreRead )
{
    const auto models = WebServices::WorkflowJobs::parseModels( sJson( R"({ "models": [
        { "id": "a", "type": "occlusal", "name": "A", "default": true },
        { "id": "b", "deprecated": "yes" },
        "junk"
    ] })" ) );
    ASSERT_TRUE( models.has_value() ) << models.error();
    ASSERT_EQ( models->size(), 3u );
    EXPECT_EQ( ( *models )[0].type, "occlusal" );
    EXPECT_TRUE( ( *models )[0].isDefault );
    EXPECT_FALSE( ( *models )[1].deprecated );
    EXPECT_EQ( ( *models )[2].id, "" );
    EXPECT_FALSE( WebServices::WorkflowJobs::parseModels( sJson( R"({ "models": {} })" ) ).has_value() );
    EXPECT_FALSE( WebServices::WorkflowJobs::parseModels( sJson( R"([])" ) ).has_value() );
}

TEST( WorkflowJobs, WaitEndsOnCancelWithinSlice )
{
    int asked = 0;
    const auto start = std::chrono::steady_clock::now();
    const bool waited = WebServices::waitCancelable(
        std::chrono::seconds( 10 ), std::chrono::milliseconds( 10 ), [&asked] { return ++asked < 3; } );
    EXPECT_FALSE( waited );
    EXPECT_EQ( asked, 3 );
    EXPECT_LT( std::chrono::steady_clock::now() - start, std::chrono::seconds( 2 ) );
}

TEST( WorkflowJobs, WaitPastDeadlineAsksNothing )
{
    int asked = 0;
    EXPECT_TRUE(
        WebServices::waitCancelable(
            std::chrono::milliseconds( -5 ), std::chrono::milliseconds( 10 ), [&asked] { return ++asked > 0; } ) );
    EXPECT_EQ( asked, 0 );
    EXPECT_TRUE(
        WebServices::waitCancelable(
            std::chrono::milliseconds( 30 ), std::chrono::milliseconds( 10 ), [&asked] { return ++asked > 0; } ) );
    EXPECT_GE( asked, 1 );
}
