#include "TestMainLoop.h"

#include <gtest/gtest.h>

#define MLHELPERS_IGNORE_UNUSED_CONFIG_FIELDS 1

#include "Utils/LoadDll.h"
#include "Utils/Logs.h"
#include "Settings/AppConfig.h"
#include "Settings/global_config.h"
#include "DataModelUtils/LoadDLL.h"
#include "DentalGeometry/LoadDll.h"

int main( int argc, char** argv )
{
    SI::loadDataModelUtilsDll();
    SI::loadDentalGeometryDll();
    SI::loadUtilsDll();

    // this thread is main one: before anything is posted to it
    Threading::installMainLoop( testMainLoop() );

    // Override any config field from the command line via -config.<dotted.key> <value>,
    // or load an extra config file via -config.file <path>. Examples:
    //   SmileInspectorTests.exe -config.technical.LogLevel trace      // verbose logs
    //   SmileInspectorTests.exe -config.file path\to\override.json    // extra overlay
    AppConfig::Files::setConfigFromCommandLine( argc, argv );

    AppConfig::load( true );

    Logs::setupConsoleLogLevel( MLHelpers::getConfig<spdlog::level::level_enum, "technical.LogLevel">() );

    ::testing::InitGoogleTest( &argc, argv );
    return RUN_ALL_TESTS();
}
