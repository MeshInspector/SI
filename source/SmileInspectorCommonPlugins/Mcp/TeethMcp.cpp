#ifndef MESHLIB_NO_MCP

#include "McpHelpers.h"

#include "DataModel/ToothStagesUtils.h"

#include "Utils/FatalErrors.h"

#include "MRMcp/MRMcp.h"
#include "MRMesh/MROnInit.h"

#include <nlohmann/json.hpp>

#include <utility>

namespace
{

std::string sToothStatus( const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID toothId )
{
    std::string status;
    switch ( DataModel::getToothStatus( jawPair, toothId ) )
    {
    case ToothChartStatus::Exist:
        status = "present";
        break;
    case ToothChartStatus::NotExist:
        status = "missing";
        break;
    case ToothChartStatus::Extracted:
        if ( const auto extractionStage = DataModel::getToothExtractionStage( jawPair, toothId ) )
            status = fmt::format( "extracted on stage {}", *extractionStage );
        else
            status = "extracted";
        break;
    case ToothChartStatus::Locked:
        status = "locked: does not move";
        break;
    case ToothChartStatus::LockedFinPos:
        status = "locked in the final position";
        break;
    default:
        MLHelpers::fatalError( "Unknown tooth chart status" );
    }
    return status;
}

nlohmann::json sToothMovement( const std::shared_ptr<DataModel::Tooth>& tooth )
{
    const auto delta = DataModel::getToothTransformDeltaInitialToFinal( tooth );
    return nlohmann::json::object( {
        { "mesialMm", McpHelpers::rounded( delta.transforms.mesial.mm() ) },
        { "buccalMm", McpHelpers::rounded( delta.transforms.buccal.mm() ) },
        { "occlusalMm", McpHelpers::rounded( delta.transforms.occlusal.mm() ) },
        { "inclinationDeg", McpHelpers::rounded( delta.transforms.inclination.degrees() ) },
        { "angulationDeg", McpHelpers::rounded( delta.transforms.angulation.degrees() ) },
        { "rotationDeg", McpHelpers::rounded( delta.transforms.rotation.degrees() ) },
    } );
}

nlohmann::json sJawTeeth( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    const auto teeth = DataModel::getTeeth( jawPair, jawType );
    const auto crowns = DataModel::getCrowns( jawPair, jawType );
    auto jawTeeth = nlohmann::json::array();
    for ( const auto& toothId : DentalBitset::Presets::jawTeeth( jawType ) )
    {
        auto toothInfo = nlohmann::json::object( {
            { "fdi", toothId.fdi() },
            { "universal", toothId.universal() },
            { "status", sToothStatus( jawPair, toothId ) },
            { "crown", McpHelpers::valueOrEmpty( crowns, toothId ) != nullptr },
        } );
        if ( const auto tooth = McpHelpers::valueOrEmpty( teeth, toothId ) )
        {
            toothInfo["matchedToLibrary"] = tooth->isMatchedToLibraryTooth();
            toothInfo["movement"] = sToothMovement( tooth );
        }
        jawTeeth.push_back( std::move( toothInfo ) );
    }
    return jawTeeth;
}

nlohmann::json sPontics( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    auto pontics = nlohmann::json::array();
    for ( const auto& ponticId : DataModel::getPonticsIds( jawPair, jawType ) )
        pontics.push_back( ponticId.linkedFdi() );
    return pontics;
}

nlohmann::json sRevisionTeeth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::vector<JawType>& jawTypes )
{
    auto jaws = nlohmann::json::array();
    for ( const auto jawType : jawTypes )
        jaws.push_back(
            nlohmann::json::object( {
                { "jaw", McpHelpers::jawName( jawType ) },
                { "teeth", sJawTeeth( jawPair, jawType ) },
                { "pontics", sPontics( jawPair, jawType ) },
            } ) );
    return nlohmann::json::object( {
        { "revision", DataModel::getJawPairIndex( jawPair ) },
        { "name", jawPair->getRevisionName() },
        { "jaws", std::move( jaws ) },
    } );
}

nlohmann::json sSetupTeeth( const McpHelpers::SetupJaws& setupJaws )
{
    return sRevisionTeeth( setupJaws.jawPair, setupJaws.jawTypes );
}

MR::Expected<nlohmann::json> sListTeeth( const nlohmann::json& args )
{
    return McpHelpers::setupJawsFromArguments( args ).transform( sSetupTeeth );
}

nlohmann::json sTeethList( const nlohmann::json& args )
{
    return McpHelpers::runOnMainThreadOrThrow( [&args] { return sListTeeth( args ); } );
}

MR::Mcp::Schema::Object sToothSchema()
{
    const auto movement = MR::Mcp::Schema::Object{}
                              .addMember( "mesialMm", MR::Mcp::Schema::Number{} )
                              .addMember( "buccalMm", MR::Mcp::Schema::Number{} )
                              .addMember( "occlusalMm", MR::Mcp::Schema::Number{} )
                              .addMember( "inclinationDeg", MR::Mcp::Schema::Number{} )
                              .addMember( "angulationDeg", MR::Mcp::Schema::Number{} )
                              .addMember( "rotationDeg", MR::Mcp::Schema::Number{} );
    return MR::Mcp::Schema::Object{}
        .addMember( "fdi", MR::Mcp::Schema::Number{} )
        .addMember( "universal", MR::Mcp::Schema::Number{} )
        .addMember( "status", MR::Mcp::Schema::String{} )
        .addMember( "crown", MR::Mcp::Schema::Bool{} )
        .addMemberOpt( "matchedToLibrary", MR::Mcp::Schema::Bool{} )
        .addMemberOpt( "movement", movement );
}

MR::Mcp::Schema::Object sTeethListSchema()
{
    const auto jaw = MR::Mcp::Schema::Object{}
                         .addMember( "jaw", MR::Mcp::Schema::String( { "upper", "lower" } ) )
                         .addMember( "teeth", MR::Mcp::Schema::Array( sToothSchema() ) )
                         .addMember( "pontics", MR::Mcp::Schema::Array( MR::Mcp::Schema::Number{} ) );
    return MR::Mcp::Schema::Object{}
        .addMember( "revision", MR::Mcp::Schema::Number{} )
        .addMember( "name", MR::Mcp::Schema::String{} )
        .addMember( "jaws", MR::Mcp::Schema::Array( jaw ) );
}

MR_ON_INIT
{
    MR::Mcp::getDefaultServer().addTool(
        "teeth_list", "List the teeth of a setup",
        "The sixteen tooth positions of each jaw of a setup of the open case, by FDI number with the Universal one "
        "beside it. `status` is present, missing, `extracted on stage N` (stage 0: gone before the treatment), "
        "`extracted` (no tooth object left to tell the stage), `locked: does not move` or `locked in the final "
        "position`. `crown` says whether segmentation has cut a crown for the position. A tooth the case holds an "
        "object for has `matchedToLibrary` - its crown completed by a library tooth - and `movement`, from the "
        "initial to the final position in the basis of the tooth: mesial, buccal and occlusal in mm, inclination, "
        "angulation and rotation in degrees, to a thousandth, signed as the tooth movement table of the application "
        "signs them - the configuration sets the sign of each value per quadrant. `pontics` are the FDI numbers of "
        "the positions a pontic fills. `revision` is the index of the setup as `case_getInfo` lists them, the active "
        "one by default; `jaw` is `upper` or `lower`, both by default.",
        MR::Mcp::Schema::Object{}
            .addMemberOpt( "revision", MR::Mcp::Schema::Number{} )
            .addMemberOpt( "jaw", MR::Mcp::Schema::String( { "upper", "lower" } ) ),
        sTeethListSchema(), sTeethList, /*readOnly*/ true );
};

} // namespace

#endif
