#include "Settings/global_config.h"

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

TEST( SmileInspectorTests_GlobalConfig, FieldOfNoFileThrows )
{
    const SplitConfig files;
    EXPECT_THROW( sCombine( { { files.base, false } } ), std::exception );
}
