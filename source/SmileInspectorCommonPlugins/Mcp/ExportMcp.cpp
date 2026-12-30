#ifndef MESHLIB_NO_MCP

#include "McpCaseOperation.h"
#include "McpHelpers.h"

#include "DataModelUtils/Console/MlExportMode.h"

#include "MRMcp/MRMcp.h"
#include "MRMesh/MROnInit.h"

#include <nlohmann/json.hpp>

namespace
{

struct MlExportRequest
{
    std::filesystem::path folder;
    bool mlBasis = false;
    Ml::ExportForMlOptions options;
};

struct FlagArgument
{
    const char* name;
    bool Ml::ExportForMlOptions::* option;
};

// as the keys of the `save` console scenario, `no_meshes` and the like, without their negation
constexpr std::array cFlagArguments = {
    FlagArgument{ "meshes", &Ml::ExportForMlOptions::exportMeshes },
    FlagArgument{ "clouds", &Ml::ExportForMlOptions::exportClouds },
    FlagArgument{ "bases", &Ml::ExportForMlOptions::exportBases },
    FlagArgument{ "finalTransforms", &Ml::ExportForMlOptions::exportFinalXfs },
    FlagArgument{ "crownsInFinalPose", &Ml::ExportForMlOptions::exportCrownsInFinalPose },
    FlagArgument{ "mainRevisionOnly", &Ml::ExportForMlOptions::exportMainRevisionOnly },
    FlagArgument{ "staging", &Ml::ExportForMlOptions::exportStaging },
    FlagArgument{ "stagingOnly", &Ml::ExportForMlOptions::stagingOnly },
};

MR::Expected<void> sReadFlags( const nlohmann::json& args, Ml::ExportForMlOptions& options )
{
    for ( const auto& flag : cFlagArguments )
    {
        if ( !args.contains( flag.name ) )
            continue;
        if ( !args[flag.name].is_boolean() )
            return MR::unexpected( fmt::format( "`{}` is true or false; got {}", flag.name, args[flag.name].dump() ) );
        options.*flag.option = args[flag.name].get<bool>();
    }
    if ( options.stagingOnly && !options.exportStaging )
        return MR::unexpected(
            std::string( "`stagingOnly` writes the staging alone: it cannot go with `staging` false." ) );
    return {};
}

MR::Expected<std::filesystem::path> sPathArgument( const nlohmann::json& args, const char* name )
{
    const auto& value = args[name];
    if ( !value.is_string() || value.get<std::string>().empty() )
        return MR::unexpected( fmt::format( "`{}` is a non-empty path; got {}", name, value.dump() ) );
    return PathUtils::stringToPath( value.get<std::string>() );
}

MR::Expected<MlExportRequest> sRequestFromArguments( const nlohmann::json& args )
{
    MlExportRequest request;
    const auto folder = sPathArgument( args, "folder" );
    if ( !folder )
        return MR::unexpected( folder.error() );
    std::error_code ec;
    // relative to the working folder of the application, which the agent does not know
    request.folder = std::filesystem::absolute( *folder, ec );
    if ( args.contains( "mlBasis" ) && !args["mlBasis"].is_boolean() )
        return MR::unexpected( fmt::format( "`mlBasis` is true or false; got {}", args["mlBasis"].dump() ) );
    request.mlBasis = args.value( "mlBasis", false );
    if ( const auto flags = sReadFlags( args, request.options ); !flags )
        return MR::unexpected( flags.error() );
    if ( args.contains( "revisionsJson" ) )
    {
        const auto revisionsJson = sPathArgument( args, "revisionsJson" );
        if ( !revisionsJson )
            return MR::unexpected( revisionsJson.error() );
        if ( !std::filesystem::is_regular_file( *revisionsJson, ec ) )
            return MR::unexpected( "`revisionsJson` is not a file: " + PathUtils::pathToString( *revisionsJson ) );
        request.options.revisionsJsonForMetadata = *revisionsJson;
    }
    return request;
}

MR::Expected<nlohmann::json> sExportOpenCase( const MlExportRequest& request )
{
    const auto caseFolder = ConsoleTask::mlExportFolderOfOpenCase( request.folder );
    const auto startedAt = ConsoleTask::fileSystemNow( caseFolder );
    if ( !startedAt )
        return MR::unexpected( "Cannot write into " + PathUtils::pathToString( caseFolder ) );
    const auto exported = ConsoleTask::exportOpenCaseForMl( request.folder, request.mlBasis, request.options );
    if ( !exported )
        return MR::unexpected( exported.error() );
    if ( *exported == Ml::ExportOutcome::NoFinalPosSignal )
        return MR::unexpected(
            std::string( "No setup of the case moves any tooth from its initial position: nothing was written." ) );
    auto files = nlohmann::json::array();
    for ( const auto& file : ConsoleTask::filesWrittenSince( caseFolder, *startedAt ) )
        files.push_back( PathUtils::pathToString( file ) );
    return nlohmann::json::object(
        { { "folder", PathUtils::pathToString( caseFolder ) }, { "files", std::move( files ) } } );
}

using ExportResult = std::shared_ptr<MR::Expected<nlohmann::json>>;

void sExportUnderProgress( const MlExportRequest& request, const ExportResult& result )
{
    *result = sExportOpenCase( request );
}

void sDeliverExport( const McpCaseOperation::Finish& finish, const ExportResult& result )
{
    finish( std::move( *result ) );
}

MR::Expected<void> sCheckCaseCanExport()
{
    MR::Expected<void> canExport = McpHelpers::checkCaseOpen();
    if ( canExport && DataModel::Case::instance().getCaseFileName().empty() )
        canExport = MR::unexpected(
            std::string(
                "The case has no file name yet, which names the folder it goes into: save it with `case_save`." ) );
    return canExport;
}

MR::Expected<void> sStartExport( const nlohmann::json& args, const McpCaseOperation::Finish& finish )
{
    const auto request = sRequestFromArguments( args );
    if ( !request )
        return MR::unexpected( request.error() );
    if ( const auto canExport = sCheckCaseCanExport(); !canExport )
        return canExport;
    // reads the case alone, under a modal dialog nobody changes it behind
    const auto result = std::make_shared<MR::Expected<nlohmann::json>>();
    McpCaseOperation::runUnderProgress(
        _tr( "Export" ), std::bind( sExportUnderProgress, *request, result ),
        std::bind( sDeliverExport, finish, result ) );
    return {};
}

nlohmann::json sExportCase( const nlohmann::json& args )
{
    return McpCaseOperation::run( "export_case", std::bind_front( sStartExport, args ) );
}

MR::Mcp::Schema::Object sExportArgumentsSchema()
{
    auto schema = MR::Mcp::Schema::Object{}
                      .addMember( "folder", MR::Mcp::Schema::String{} )
                      .addMemberOpt( "mlBasis", MR::Mcp::Schema::Bool{} )
                      .addMemberOpt( "revisionsJson", MR::Mcp::Schema::String{} );
    for ( const auto& flag : cFlagArguments )
        schema.addMemberOpt( flag.name, MR::Mcp::Schema::Bool{} );
    return schema;
}

MR_ON_INIT
{
    MR::Mcp::getDefaultServer().addTool(
        "export_case", "Export the case for ML",
        "Writes the open case as the `save` console scenario does (Final Position ML pack) into a folder named as "
        "its case file under `folder`: crowns `meshes`, `clouds`, `bases`, `finalTransforms` of each setup "
        "(`mainRevisionOnly` - of the main one), `metadata.json` and the `staging` of the main setup, all true by "
        "default; `crownsInFinalPose` adds the crowns moved to the final position, `stagingOnly` writes the staging "
        "alone, `mlBasis` maps all into the basis of the ML model, `revisionsJson` is a file whose "
        "status_block.statuses go into metadata.json. Teeth marked extracted are left out; a case whose setups move "
        "no tooth is refused, nothing written. Files already in the folder stay, those written again are replaced. "
        "The case itself is neither changed nor saved. Writing runs under a progress dialog; busy after 20 s as "
        "`case_open`. `files` are the files written, relative to `folder` of the answer.",
        sExportArgumentsSchema(),
        MR::Mcp::Schema::Object{}
            .addMemberOpt( "folder", MR::Mcp::Schema::String{} )
            .addMemberOpt( "files", MR::Mcp::Schema::Array( MR::Mcp::Schema::String{} ) )
            .addMemberOpt( "busy", MR::Mcp::Schema::Bool{} )
            .addMemberOpt( "message", MR::Mcp::Schema::String{} ),
        sExportCase, /*readOnly*/ false );
};

} // namespace

#endif
