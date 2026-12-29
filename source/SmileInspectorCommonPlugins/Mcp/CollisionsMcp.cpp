#ifndef MESHLIB_NO_MCP

#include "McpHelpers.h"

#include "DentalGeometry/StagingCollisions.h"
#include "DentalGeometry/StagingPlanState.h"

#include "DataModel/CaseObjects.h"

#include "MRMcp/MRMcp.h"
#include "MRMesh/MROnInit.h"

#include <nlohmann/json.hpp>

#include <utility>

namespace
{

nlohmann::json sCollisionsJson( const std::vector<StagingCollisions::StageCollision>& collisions )
{
    auto collisionsJson = nlohmann::json::array();
    for ( const auto& collision : collisions )
        collisionsJson.push_back(
            nlohmann::json::object( {
                { "stage", collision.stage },
                { "fdi", collision.toothPair.toothId.fdi() },
                { "nextFdi", collision.toothPair.nextToothId.fdi() },
                { "signedDistanceMm", McpHelpers::rounded( collision.signedDistance ) },
                { "depthMm", McpHelpers::rounded( collision.depth ) },
            } ) );
    return collisionsJson;
}

nlohmann::json sJawCollisions( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    StagingCollisions::DetectParams detectParams;
    detectParams.jawType = jawType;
    // cache measures each pose pair of whole plan once, in one parallel pass
    StagingCollisions::ContactCache contactCache;
    const auto stageCollisions = StagingCollisions::detectStageCollisions( jawPair, detectParams, &contactCache );
    const auto finalPositionCollisions = StagingCollisions::detectFinalPositionCollisions( jawPair, detectParams );
    const auto summary = StagingPlanState::summarize( stageCollisions );
    return nlohmann::json::object( {
        { "jaw", McpHelpers::jawName( jawType ) },
        { "problemTeeth", summary.problemTeeth },
        { "maxDepthMm", McpHelpers::rounded( summary.maxDepth ) },
        { "collisions", sCollisionsJson( stageCollisions ) },
        { "finalPosition", sCollisionsJson( finalPositionCollisions ) },
    } );
}

nlohmann::json sActiveRevisionCollisions( const std::vector<JawType>& jawTypes )
{
    const auto& activeJawPair = DataModel::getActiveJawPair();
    auto jaws = nlohmann::json::array();
    for ( const auto jawType : jawTypes )
        jaws.push_back( sJawCollisions( activeJawPair, jawType ) );
    return nlohmann::json::object( {
        { "revision", DataModel::Case::instance().getActiveJawPairIndex() },
        { "name", activeJawPair->getRevisionName() },
        { "thresholdMm", McpHelpers::rounded( StagingCollisions::collisionThreshold() ) },
        { "jaws", std::move( jaws ) },
    } );
}

MR::Expected<nlohmann::json> sMeasureCollisions( const nlohmann::json& args )
{
    MR::Expected<nlohmann::json> collisions;
    const auto caseOpen = McpHelpers::checkCaseOpen();
    if ( !caseOpen )
        collisions = MR::unexpected( caseOpen.error() );
    else if ( !DataModel::hasTeeth( DataModel::getActiveJawPair() ) )
        collisions = MR::unexpected( std::string( "The active setup has no teeth: segment the scans first." ) );
    else
        collisions = McpHelpers::jawsFromArguments( args ).transform( sActiveRevisionCollisions );
    return collisions;
}

nlohmann::json sCollisionsMeasure( const nlohmann::json& args )
{
    return McpHelpers::runOnMainThreadOrThrow( [&args] { return sMeasureCollisions( args ); } );
}

MR::Mcp::Schema::Object sCollisionsSchema()
{
    const auto collision = MR::Mcp::Schema::Object{}
                               .addMember( "stage", MR::Mcp::Schema::Number{} )
                               .addMember( "fdi", MR::Mcp::Schema::Number{} )
                               .addMember( "nextFdi", MR::Mcp::Schema::Number{} )
                               .addMember( "signedDistanceMm", MR::Mcp::Schema::Number{} )
                               .addMember( "depthMm", MR::Mcp::Schema::Number{} );
    const auto jaw = MR::Mcp::Schema::Object{}
                         .addMember( "jaw", MR::Mcp::Schema::String( { "upper", "lower" } ) )
                         .addMember( "problemTeeth", MR::Mcp::Schema::Number{} )
                         .addMember( "maxDepthMm", MR::Mcp::Schema::Number{} )
                         .addMember( "collisions", MR::Mcp::Schema::Array( collision ) )
                         .addMember( "finalPosition", MR::Mcp::Schema::Array( collision ) );
    return MR::Mcp::Schema::Object{}
        .addMember( "revision", MR::Mcp::Schema::Number{} )
        .addMember( "name", MR::Mcp::Schema::String{} )
        .addMember( "thresholdMm", MR::Mcp::Schema::Number{} )
        .addMember( "jaws", MR::Mcp::Schema::Array( jaw ) );
}

MR_ON_INIT
{
    MR::Mcp::getDefaultServer().addTool(
        "collisions_measure", "Measure collisions between neighbouring teeth",
        "The collisions between neighbouring teeth over every stage of the active setup of the open case, by the "
        "criterion of the red cells of the staging table and as the console collision report measures them. "
        "`signedDistanceMm` is the gap between the two teeth on the stage, negative for an overlap, with the IPR "
        "planned up to that stage counted as already removed - so IPR widens it. A contact collides when that gap "
        "is below `thresholdMm`; `depthMm` is how far below. `problemTeeth` is the number of teeth taking part in "
        "any collision of the jaw - the measure to bring down - and `maxDepthMm` the deepest one. `finalPosition` "
        "lists the pairs that collide in the final position itself, which no staging can clear. The active setup "
        "only: the IPR is always read from it. `jaw` is `upper` or `lower`, both by default. Measuring takes up to "
        "a few seconds on a long plan.",
        MR::Mcp::Schema::Object{}.addMemberOpt( "jaw", MR::Mcp::Schema::String( { "upper", "lower" } ) ),
        sCollisionsSchema(), sCollisionsMeasure, /*readOnly*/ true );
};

} // namespace

#endif
