#include "Settings/AppConfig.h"

#include "MRMesh/MRSystemPath.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <gtest/gtest.h>
#include <json/value.h>

#include <fstream>

namespace
{

using MLHelpers::GlobalConfig::Source;

// Every load here is a dry run: the config the other tests read stays as it is
Json::Value sCombine( const std::vector<Source>& sources )
{
    Json::Value combined;
    MLHelpers::GlobalConfig::JsonLoadResults results;
    results.combinedJson = &combined;
    results.dryRun = true;
    MLHelpers::GlobalConfig::loadFromJson( sources, {}, results );
    return combined;
}

// The shipped config without technical.LogLevel, which this binary reads, and a file that has only that field
struct SplitConfig
{
    SplitConfig()
    {
        auto config = sCombine( { { MR::SystemPath::getResourcesDirectory() / "GeneralConfig.json", false } } );
        config["technical"].removeMember( "LogLevel" );
        std::ofstream( base ) << config.toStyledString();

        Json::Value own;
        own["technical"]["LogLevel"] = "warn";
        std::ofstream( added ) << own.toStyledString();
    }

    MR::UniqueTemporaryFolder folder;
    std::filesystem::path base = folder / "Base.json";
    std::filesystem::path added = folder / "Added.json";
};

// Files of the application for one test, those of the run are back however it ends
struct ApplicationFiles
{
    explicit ApplicationFiles( std::vector<std::string> files ) { AppConfig::Files::setConfig( std::move( files ) ); }
    ~ApplicationFiles() { AppConfig::Files::setConfig( std::move( filesOfRun ) ); }

    std::vector<std::string> filesOfRun = AppConfig::Files::config();
};

} // namespace

TEST( SmileInspectorTests_GlobalConfig, FileThatMayAddFieldsBringsOneTheBaseLacks )
{
    const SplitConfig files;
    Json::Value combined;
    ASSERT_NO_THROW( combined = sCombine( { { files.base, false }, { files.added, false, true } } ) );
    EXPECT_EQ( combined["technical"]["LogLevel"].asString(), "warn" );
    // the object it was added to keeps what the base has
    EXPECT_GT( combined["technical"].size(), 1u );
}

TEST( SmileInspectorTests_GlobalConfig, OtherFileOnlyOverrides )
{
    const SplitConfig files;
    EXPECT_THROW( sCombine( { { files.base, false }, { files.added, false } } ), std::exception );
    // a field an earlier file added is there to be overridden
    EXPECT_NO_THROW( sCombine( { { files.base, false }, { files.added, false, true }, { files.added, false } } ) );
}

TEST( SmileInspectorTests_GlobalConfig, UnusedFieldThrowsOnlyInCheckedFile )
{
    const SplitConfig files;
    const auto misspelled = files.folder / "Misspelled.json";
    std::ofstream( misspelled ) << R"({ "technical": { "LogLevell": "warn" } })";
    EXPECT_NO_THROW( sCombine( { { files.base, false }, { files.added, false, true }, { misspelled, false, true } } ) );
    EXPECT_THROW(
        sCombine( { { files.base, false }, { files.added, false, true }, { misspelled, true, true } } ),
        std::exception );
}

// The file that brings an object the base lacks is checked inside that object too
TEST( SmileInspectorTests_GlobalConfig, UnusedFieldOfAddedObjectThrows )
{
    const SplitConfig files;
    auto config = sCombine( { { files.base, false }, { files.added, false, true } } );
    Json::Value own;
    own["technical"]["NewCase"] = config["technical"]["NewCase"];
    config["technical"].removeMember( "NewCase" );

    const auto base = files.folder / "BaseWithoutObject.json";
    const auto added = files.folder / "AddedObject.json";
    std::ofstream( base ) << config.toStyledString();
    std::ofstream( added ) << own.toStyledString();
    EXPECT_NO_THROW( sCombine( { { base, false }, { added, true, true } } ) );

    own["technical"]["NewCase"]["keepOriginalScansInCasee"] = true;
    std::ofstream( added ) << own.toStyledString();
    EXPECT_NO_THROW( sCombine( { { base, false }, { added, false, true } } ) );
    EXPECT_THROW( sCombine( { { base, false }, { added, true, true } } ), std::exception );
}

// Such a field is read by another application, or by another build of this one
TEST( SmileInspectorTests_GlobalConfig, UnusedFieldOfEarlierFileDoesNotThrow )
{
    const SplitConfig files;
    auto config = sCombine( { { files.base, false }, { files.added, false, true } } );
    config["technical"]["ReadByNobody"]["Field"] = 1;
    Json::Value own;
    own["technical"]["ReadByNobody"]["Field"] = 2;

    const auto base = files.folder / "BaseWithUnread.json";
    const auto same = files.folder / "SameUnread.json";
    std::ofstream( base ) << config.toStyledString();
    std::ofstream( same ) << own.toStyledString();
    EXPECT_NO_THROW( sCombine( { { base, false }, { same, true, true } } ) );

    own["technical"]["ReadByNobody"]["Fieldd"] = 2;
    std::ofstream( same ) << own.toStyledString();
    EXPECT_THROW( sCombine( { { base, false }, { same, true, true } } ), std::exception );
}

TEST( SmileInspectorTests_GlobalConfig, FieldOfNoFileThrows )
{
    const SplitConfig files;
    EXPECT_THROW( sCombine( { { files.base, false } } ), std::exception );
}

// The two below hold AppConfig to the rule: the files are absolute here, so the folder of resources does not matter

TEST( SmileInspectorTests_GlobalConfig, FileOfApplicationMayAddFields )
{
    const SplitConfig files;
    const ApplicationFiles application( { files.base.string(), files.added.string() } );
    EXPECT_FALSE( AppConfig::currentJson().empty() );
    // and what it added is there for the file of an account to override
    EXPECT_EQ( AppConfig::validateJson( R"({ "technical": { "LogLevel": "err" } })" ), "" );
}

TEST( SmileInspectorTests_GlobalConfig, FileOfAccountOnlyOverrides )
{
    const SplitConfig files;
    const ApplicationFiles application( { files.base.string() } );
    const auto error = AppConfig::validateJson( R"({ "technical": { "LogLevel": "err" } })" );
    EXPECT_NE( error.find( "missing from the previous files" ), std::string::npos ) << error;
}
