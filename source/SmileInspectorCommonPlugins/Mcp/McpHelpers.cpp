#ifndef MESHLIB_NO_MCP

#include "McpHelpers.h"

#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "DataModelUtils/WebServices/WebAuthorization.h"

#include "MRViewer/MRMcpCommon.h"

#include <cmath>
#include <stdexcept>

namespace
{

MR::Expected<std::shared_ptr<DataModel::JawPair>> sRevisionFromArguments( const nlohmann::json& args )
{
    const auto& jawPairs = DataModel::Case::instance().getJawPairs();
    MR::Expected<std::shared_ptr<DataModel::JawPair>> revision = DataModel::getActiveJawPair();
    if ( args.contains( "revision" ) )
    {
        const auto& requested = args["revision"];
        if ( const auto index = McpHelpers::wholeNumberInRange( requested, 0, int( jawPairs.size() ) - 1 ) )
            revision = jawPairs[size_t( *index )];
        else
            revision = MR::unexpected(
                fmt::format(
                    "`revision` is the index of a setup as `case_getInfo` lists them, below {}; got {}",
                    jawPairs.size(), requested.dump() ) );
    }
    return revision;
}

} // namespace

namespace McpHelpers
{

MR::Expected<void> checkCaseOpen()
{
    MR::Expected<void> caseOpen;
    if ( !DataModel::isCaseOpened() )
        caseOpen = MR::unexpected(
            std::string(
                "No case is open in SmileInspector. Open one first: `case_getInfo` tells whether one is open." ) );
    return caseOpen;
}

MR::Expected<void> checkNoStepDialogOpen()
{
    MR::Expected<void> noDialog;
    const auto& plugins = PluginsManager::getAllWorkflowPlugins();
    const auto openStepPlugin = std::find_if(
        plugins.begin(), plugins.end(),
        []( const SmileBasePlugin* plugin ) { return plugin->isActive() || plugin->isInProgress(); } );
    if ( openStepPlugin != plugins.end() )
        noDialog = MR::unexpected(
            fmt::format(
                "The step {} is open or running in SmileInspector: ask the user to finish or close it first.",
                ( *openStepPlugin )->name() ) );
    return noDialog;
}

MR::Expected<void> checkSignedIn( const std::string& what )
{
    MR::Expected<void> signedIn;
    if ( !WebServices::isWebAuthorizationEnabled() || !WebServices::WebAuthorization::instance().isAuthorized() )
        signedIn = MR::unexpected(
            fmt::format(
                "{} needs the case management service, and SmileInspector is not signed in to it. Ask the user to "
                "sign in in SmileInspector.",
                what ) );
    return signedIn;
}

MR::Expected<SetupJaws> setupJawsFromArguments( const nlohmann::json& args )
{
    MR::Expected<SetupJaws> setupJaws;
    const auto caseOpen = checkCaseOpen();
    if ( !caseOpen )
        setupJaws = MR::unexpected( caseOpen.error() );
    else if ( const auto jawPair = sRevisionFromArguments( args ); !jawPair )
        setupJaws = MR::unexpected( jawPair.error() );
    else if ( const auto jawTypes = jawsFromArguments( args ); !jawTypes )
        setupJaws = MR::unexpected( jawTypes.error() );
    else
        setupJaws = SetupJaws{ *jawPair, *jawTypes };
    return setupJaws;
}

MR::Expected<std::vector<JawType>> jawsFromArguments( const nlohmann::json& args )
{
    MR::Expected<std::vector<JawType>> jaws = std::vector<JawType>{ JawType::Upper, JawType::Lower };
    if ( args.contains( "jaw" ) )
    {
        const auto& requested = args["jaw"];
        if ( requested == "upper" )
            jaws = std::vector<JawType>{ JawType::Upper };
        else if ( requested == "lower" )
            jaws = std::vector<JawType>{ JawType::Lower };
        else
            jaws = MR::unexpected( fmt::format( "`jaw` is \"upper\" or \"lower\"; got {}", requested.dump() ) );
    }
    return jaws;
}

std::optional<int> wholeNumberInRange( const nlohmann::json& requested, const int minValue, const int maxValue )
{
    std::optional<int> wholeNumber;
    const double number = requested.is_number() ? requested.get<double>() : std::nan( "" );
    if ( number >= minValue && number <= maxValue && number == std::floor( number ) )
        wholeNumber = int( number );
    return wholeNumber;
}

std::string jawName( const JawType jawType )
{
    return jawType == JawType::Upper ? "upper" : "lower";
}

double rounded( const double measure )
{
    return std::round( measure * 1000.0 ) / 1000.0 + 0.0; // + 0.0 turns -0.0 into 0.0
}

nlohmann::json runOnMainThreadOrThrow( const std::function<MR::Expected<nlohmann::json>()>& answer )
{
    MR::Expected<nlohmann::json> answered;
    MR::Mcp::runOnMainThread( [&answered, &answer] { answered = answer(); } );
    if ( !answered )
        throw std::runtime_error( answered.error() );
    return std::move( *answered );
}

} // namespace McpHelpers

#endif
