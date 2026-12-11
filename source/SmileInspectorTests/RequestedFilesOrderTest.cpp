#include "DataModelUtils/WebServices/CMSCommunication.h"
#include "DataModelUtils/WebServices/RequestedFilesOrder.h"

#include <gtest/gtest.h>

namespace WebServices
{

TEST( SmileInspectorTests_RequestedFilesOrder, TheAnswerIsPutInTheOrderOfTheRequest )
{
    // the order the local cache service answered in when it swapped the jaws of a new case
    const std::vector<S3FileDataResult> answeredEntries = {
        { .uid = "lower-uid", .filePath = "lower.stl", .url = "lower-url" },
        { .uid = "upper-uid", .filePath = "upper.stl", .url = "upper-url" } };

    const auto orderedEntries = orderByRequestedFilePaths( answeredEntries, { "upper.stl", "lower.stl" } );
    ASSERT_TRUE( orderedEntries ) << orderedEntries.error();
    ASSERT_EQ( orderedEntries->size(), 2u );
    EXPECT_EQ( ( *orderedEntries )[0].url, "upper-url" );
    EXPECT_EQ( ( *orderedEntries )[1].url, "lower-url" );
}

TEST( SmileInspectorTests_RequestedFilesOrder, APathRequestedTwiceTakesBothOfItsEntries )
{
    const std::vector<S3FileDataResult> answeredEntries = {
        { .uid = "first-uid", .filePath = "scan.stl", .url = "first-url" },
        { .uid = "second-uid", .filePath = "scan.stl", .url = "second-url" } };

    const auto orderedEntries = orderByRequestedFilePaths( answeredEntries, { "scan.stl", "scan.stl" } );
    ASSERT_TRUE( orderedEntries ) << orderedEntries.error();
    ASSERT_EQ( orderedEntries->size(), 2u );
    EXPECT_EQ( ( *orderedEntries )[0].uid, "first-uid" );
    EXPECT_EQ( ( *orderedEntries )[1].uid, "second-uid" );
}

TEST( SmileInspectorTests_RequestedFilesOrder, AFileMissingFromTheAnswerIsAnError )
{
    const std::vector<S3FileDataResult> answeredEntries = {
        { .uid = "lower-uid", .filePath = "lower.stl", .url = "lower-url" },
        { .uid = "other-uid", .filePath = "other.stl", .url = "other-url" } };

    const auto orderedEntries = orderByRequestedFilePaths( answeredEntries, { "upper.stl", "lower.stl" } );
    ASSERT_FALSE( orderedEntries );
    EXPECT_NE( orderedEntries.error().find( "upper.stl" ), std::string::npos );
    EXPECT_NE( orderedEntries.error().find( "[other.stl]" ), std::string::npos ) << orderedEntries.error();
}

TEST( SmileInspectorTests_RequestedFilesOrder, OneEntryDoesNotAnswerAPathRequestedTwice )
{
    const std::vector<S3FileDataResult> answeredEntries = {
        { .uid = "scan-uid", .filePath = "scan.stl", .url = "scan-url" } };

    EXPECT_FALSE( orderByRequestedFilePaths( answeredEntries, { "scan.stl", "scan.stl" } ) );
}

} // namespace WebServices
