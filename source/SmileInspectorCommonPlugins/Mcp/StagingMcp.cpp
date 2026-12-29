#ifndef MESHLIB_NO_MCP

#include "McpHelpers.h"

#include "DataModel/Attachment.h"
#include "DataModel/CaseObjects.h"
#include "DataModel/TeethIPRUtils.h"
#include "DataModel/ToothStagesUtils.h"

#include "Utils/FatalErrors.h"

#include "MRMcp/MRMcp.h"
#include "MRMesh/MROnInit.h"

#include <nlohmann/json.hpp>

#include <utility>

namespace
{

std::string sVolumeModification( const DataModel::Attachment& attachment )
{
    std::string volumeModification;
    switch ( attachment.getVolumeModificationType() )
    {
    case DataModel::Attachment::VolumeModificationType::NO_VOLUME_MODIFICATION:
        volumeModification = "none";
        break;
    case DataModel::Attachment::VolumeModificationType::VOLUME_ADD:
        volumeModification = "additive";
        break;
    case DataModel::Attachment::VolumeModificationType::VOLUME_SUBTRACT:
        volumeModification = "subtractive";
        break;
    default:
        MLHelpers::fatalError( "Unknown volume modification type of attachment" );
    }
    return volumeModification;
}

nlohmann::json sJawAttachments(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const int alignerCount )
{
    const auto teeth = DataModel::getTeeth( jawPair, jawType );
    auto jawAttachments = nlohmann::json::array();
    for ( const auto& toothId : DentalBitset::Presets::jawTeeth( jawType ) )
    {
        const auto tooth = McpHelpers::valueOrEmpty( teeth, toothId );
        if ( !tooth )
            continue;
        for ( const auto& attachment : DataModel::getAttachments( tooth ) )
        {
            const auto& availabilityRange = attachment->getAvailabilityRange();
            const int lastStage = std::min( alignerCount, availabilityRange.stageEnd );
            // range cut by shorter plan, or stored empty: no aligner carries it
            if ( availabilityRange.stageStart > lastStage )
                continue;
            jawAttachments.push_back(
                nlohmann::json::object( {
                    { "fdi", toothId.fdi() },
                    { "library", attachment->getLibraryName() },
                    { "shape", attachment->getShapeName() },
                    { "volumeModification", sVolumeModification( *attachment ) },
                    { "firstStage", availabilityRange.stageStart },
                    { "lastStage", lastStage },
                } ) );
        }
    }
    return jawAttachments;
}

nlohmann::json sJawIpr( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    auto jawIpr = nlohmann::json::array();
    for ( const auto& [toothPairId, iprByStage] : TeethIPRUtils::getIPRForJaw( *jawPair, jawType ) )
    {
        for ( const auto& [stageIndex, iprMm] : iprByStage )
            jawIpr.push_back(
                nlohmann::json::object( {
                    { "fdi", toothPairId.toothId.fdi() },
                    { "nextFdi", toothPairId.nextToothId.fdi() },
                    { "stage", stageIndex },
                    { "mm", McpHelpers::rounded( iprMm ) },
                } ) );
    }
    return jawIpr;
}

nlohmann::json sRevisionStaging(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::vector<JawType>& jawTypes )
{
    const int longestAlignerCount = std::max(
        DataModel::getAlignersCount( jawPair, JawType::Upper ),
        DataModel::getAlignersCount( jawPair, JawType::Lower ) );
    auto jaws = nlohmann::json::array();
    for ( const auto jawType : jawTypes )
    {
        const int alignerCount = DataModel::getAlignersCount( jawPair, jawType );
        jaws.push_back(
            nlohmann::json::object( {
                { "jaw", McpHelpers::jawName( jawType ) },
                { "aligners", alignerCount },
                { "passiveAligners", longestAlignerCount - alignerCount },
                { "ipr", sJawIpr( jawPair, jawType ) },
                { "attachments", sJawAttachments( jawPair, jawType, alignerCount ) },
            } ) );
    }
    auto staging = nlohmann::json::object( {
        { "revision", DataModel::getJawPairIndex( jawPair ) },
        { "name", jawPair->getRevisionName() },
        { "jaws", std::move( jaws ) },
    } );
    if ( jawPair == DataModel::getActiveJawPair() )
    {
        staging["shownStage"] = DataModel::StageController::instance().getActive().index;
        staging["onBiteJumpStage"] = jawPair->isOnBiteJumpStage();
    }
    return staging;
}

nlohmann::json sSetupStaging( const McpHelpers::SetupJaws& setupJaws )
{
    return sRevisionStaging( setupJaws.jawPair, setupJaws.jawTypes );
}

MR::Expected<nlohmann::json> sStagingOfArguments( const nlohmann::json& args )
{
    return McpHelpers::setupJawsFromArguments( args ).transform( sSetupStaging );
}

nlohmann::json sStagingGetInfo( const nlohmann::json& args )
{
    return McpHelpers::runOnMainThreadOrThrow( [&args] { return sStagingOfArguments( args ); } );
}

MR::Mcp::Schema::Object sStagingSchema()
{
    const auto ipr = MR::Mcp::Schema::Object{}
                         .addMember( "fdi", MR::Mcp::Schema::Number{} )
                         .addMember( "nextFdi", MR::Mcp::Schema::Number{} )
                         .addMember( "stage", MR::Mcp::Schema::Number{} )
                         .addMember( "mm", MR::Mcp::Schema::Number{} );
    const auto attachment =
        MR::Mcp::Schema::Object{}
            .addMember( "fdi", MR::Mcp::Schema::Number{} )
            .addMember( "library", MR::Mcp::Schema::String{} )
            .addMember( "shape", MR::Mcp::Schema::String{} )
            .addMember( "volumeModification", MR::Mcp::Schema::String( { "none", "additive", "subtractive" } ) )
            .addMember( "firstStage", MR::Mcp::Schema::Number{} )
            .addMember( "lastStage", MR::Mcp::Schema::Number{} );
    const auto jaw = MR::Mcp::Schema::Object{}
                         .addMember( "jaw", MR::Mcp::Schema::String( { "upper", "lower" } ) )
                         .addMember( "aligners", MR::Mcp::Schema::Number{} )
                         .addMember( "passiveAligners", MR::Mcp::Schema::Number{} )
                         .addMember( "ipr", MR::Mcp::Schema::Array( ipr ) )
                         .addMember( "attachments", MR::Mcp::Schema::Array( attachment ) );
    return MR::Mcp::Schema::Object{}
        .addMember( "revision", MR::Mcp::Schema::Number{} )
        .addMember( "name", MR::Mcp::Schema::String{} )
        .addMember( "jaws", MR::Mcp::Schema::Array( jaw ) )
        .addMemberOpt( "shownStage", MR::Mcp::Schema::Number{} )
        .addMemberOpt( "onBiteJumpStage", MR::Mcp::Schema::Bool{} );
}

MR_ON_INIT
{
    MR::Mcp::getDefaultServer().addTool(
        "staging_getInfo", "Read the staging of a setup",
        "The treatment plan of a setup of the open case, per jaw. `aligners` is the number of aligners of the jaw, as "
        "the Case Summary counts them: stage 0 is the initial position, the last stage the final one; a jaw without "
        "movement, and every jaw of a veneer case, has none. `passiveAligners` is how many aligners the jaw wears "
        "without movement because the other jaw's plan is longer. `ipr` lists the interproximal reductions: the "
        "contact between `fdi` and `nextFdi`, in mm, applied on `stage` - stage 0 is before the first aligner. "
        "`attachments` lists the attachments by tooth with the shape of the library, whether it adds to the tooth or "
        "cuts into it, and the stages it is on, inclusive; one no aligner carries is left out. `shownStage` is the "
        "stage the screen shows and `onBiteJumpStage` whether it shows the bite jump after the final stage instead, "
        "both present for the active setup only. Overcorrection is not reported: the plan has no such stages yet. "
        "`revision` is the index of the setup as `case_getInfo` lists them, the active one by default; `jaw` is "
        "`upper` or `lower`, both by default.",
        MR::Mcp::Schema::Object{}
            .addMemberOpt( "revision", MR::Mcp::Schema::Number{} )
            .addMemberOpt( "jaw", MR::Mcp::Schema::String( { "upper", "lower" } ) ),
        sStagingSchema(), sStagingGetInfo, /*readOnly*/ true );
};

} // namespace

#endif
