#include "DataModelUtils/ExternalStorage.h"
#include "DataModelUtils/LocalStorage.h"

#include <gtest/gtest.h>

#include <fstream>

namespace
{

// Takes every file and only says whether the local folder is a destination of its own
struct StubExternalStorage : iExternalStorage
{
    explicit StubExternalStorage( const bool keepLocalFiles ) : keepLocalFiles_( keepLocalFiles ) {}

    bool initStorage( const std::filesystem::path&, std::optional<std::string>& ) override { return true; }
    std::optional<std::string> saveToStorage( const std::string& fileName ) override
    {
        savedFiles.push_back( fileName );
        return std::nullopt;
    }
    std::optional<std::string> readFromStorage( const std::string& fileName ) override
    {
        readFiles.push_back( fileName );
        return std::nullopt;
    }
    std::optional<std::string> deleteInStorage( const std::string& fileName ) override
    {
        deletedFiles.push_back( fileName );
        return std::nullopt;
    }
    std::optional<std::string> deinitStorage( const std::vector<std::string>& ) override { return std::nullopt; }
    bool keepsLocalFiles() const override { return keepLocalFiles_; }

    std::vector<std::string> savedFiles;
    std::vector<std::string> readFiles;
    std::vector<std::string> deletedFiles;
private:
    const bool keepLocalFiles_;
};

std::filesystem::path writeFile( const LocalStorage& storage, const std::string& fileName )
{
    const auto path = storage.getFolderPath() / fileName;
    std::ofstream( path ) << "export";
    return path;
}

} // namespace

TEST( SmileInspectorTests_LocalStorage, FileStaysWithoutExternalStorage )
{
    LocalStorage storage( nullptr );
    const auto path = writeFile( storage, "model.stl" );

    ASSERT_TRUE( storage.indexStoredFile( "model.stl" ).has_value() );
    EXPECT_TRUE( storage.hasStoredFile( "model.stl" ) );
    EXPECT_TRUE( std::filesystem::exists( path ) );
}

TEST( SmileInspectorTests_LocalStorage, FileIsRemovedOnceSavedToExternalStorage )
{
    auto external = std::make_unique<StubExternalStorage>( /*keepLocalFiles*/ false );
    const auto* externalPtr = external.get();
    LocalStorage storage( std::move( external ) );
    const auto path = writeFile( storage, "model.stl" );

    ASSERT_TRUE( storage.indexStoredFile( "model.stl" ).has_value() );
    EXPECT_EQ( externalPtr->savedFiles, std::vector<std::string>{ "model.stl" } );
    EXPECT_TRUE( storage.hasStoredFile( "model.stl" ) );
    EXPECT_FALSE( std::filesystem::exists( path ) );
}

TEST( SmileInspectorTests_LocalStorage, FileStaysWhenTheExternalStorageKeepsLocalFiles )
{
    auto external = std::make_unique<StubExternalStorage>( /*keepLocalFiles*/ true );
    const auto* externalPtr = external.get();
    LocalStorage storage( std::move( external ) );
    const auto path = writeFile( storage, "model.stl" );

    ASSERT_TRUE( storage.indexStoredFile( "model.stl" ).has_value() );
    EXPECT_EQ( externalPtr->savedFiles, std::vector<std::string>{ "model.stl" } );
    EXPECT_TRUE( storage.hasStoredFile( "model.stl" ) );
    EXPECT_TRUE( std::filesystem::exists( path ) );
}

TEST( SmileInspectorTests_LocalStorage, FreedFileIsNotReadBackWhenTheExternalStorageKeepsLocalFiles )
{
    auto external = std::make_unique<StubExternalStorage>( /*keepLocalFiles*/ true );
    const auto* externalPtr = external.get();
    LocalStorage storage( std::move( external ) );
    const auto path = writeFile( storage, "model.stl" );
    ASSERT_TRUE( storage.indexStoredFile( "model.stl" ).has_value() );

    const auto freedPath = storage.freeStoredFile( "model.stl" );
    ASSERT_TRUE( freedPath.has_value() );
    EXPECT_EQ( *freedPath, path );
    EXPECT_TRUE( externalPtr->readFiles.empty() );
    EXPECT_EQ( externalPtr->deletedFiles, std::vector<std::string>{ "model.stl" } );
    EXPECT_FALSE( storage.hasStoredFile( "model.stl" ) );
    EXPECT_TRUE( std::filesystem::exists( path ) );
}

// The tests run without LCS, so a local export has no cloud part and a cloud export never keeps the files
TEST( SmileInspectorTests_LocalStorage, ExportTargetKeepsLocalFilesOnlyForALocalExport )
{
    EXPECT_EQ( getExternalExportTarget( /*useLocalStorage*/ true ), nullptr );

    const auto cloudTarget = getExternalExportTarget( /*useLocalStorage*/ false );
    ASSERT_NE( cloudTarget, nullptr );
    EXPECT_FALSE( cloudTarget->keepsLocalFiles() );
}
