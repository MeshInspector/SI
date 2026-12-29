#ifndef MESHLIB_NO_MCP

#include "McpHelpers.h"

#include "MRViewer/MRMcpCommon.h"

#include <cmath>
#include <stdexcept>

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

MR::Expected<std::shared_ptr<DataModel::JawPair>> revisionFromArguments( const nlohmann::json& args )
{
    const auto& jawPairs = DataModel::Case::instance().getJawPairs();
    MR::Expected<std::shared_ptr<DataModel::JawPair>> revision = DataModel::getActiveJawPair();
    if ( args.contains( "revision" ) )
    {
        const auto& requested = args["revision"];
        const double index = requested.is_number() ? requested.get<double>() : -1.0;
        if ( index >= 0.0 && index < double( jawPairs.size() ) && index == std::floor( index ) )
            revision = jawPairs[size_t( index )];
        else
            revision = MR::unexpected(
                fmt::format(
                    "`revision` is the index of a setup as `case_getInfo` lists them, below {}; got {}",
                    jawPairs.size(), requested.dump() ) );
    }
    return revision;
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
