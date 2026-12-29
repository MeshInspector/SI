#ifndef MESHLIB_NO_MCP

#include "MRMcp/MRMcp.h"
#include "MRMesh/MROnInit.h"
#include "MRViewer/MRMcpCommon.h"

#include <magic_enum/magic_enum.hpp>
#include <nlohmann/json.hpp>

#include <utility>

namespace
{

nlohmann::json sRevisionInfo( const DataModel::JawPair& jawPair )
{
    return nlohmann::json::object( {
        { "name", jawPair.getRevisionName() },
        { "uid", jawPair.getUid() },
        { "status", std::string( magic_enum::enum_name( jawPair.getRevisionStatus() ) ) },
        { "locked", jawPair.isRevisionLocked() },
    } );
}

nlohmann::json sOpenCaseInfo()
{
    const auto& openCase = DataModel::Case::instance();
    auto revisions = nlohmann::json::array();
    for ( const auto& jawPair : openCase.getJawPairs() )
        revisions.push_back( sRevisionInfo( *jawPair ) );
    return nlohmann::json::object( {
        { "open", true },
        { "name", openCase.getCaseName() },
        { "type", std::string( magic_enum::enum_name( openCase.getCaseType() ) ) },
        { "cloudId", openCase.getCloudCMSId() },
        { "status", openCase.getCaseStatus() },
        { "fileName", openCase.isFromCMS() ? std::string() : PathUtils::pathToString( openCase.getCaseFileName() ) },
        { "activeRevision", openCase.getActiveJawPairIndex() },
        { "mainRevision", openCase.getMainJawPairIndex() },
        { "revisions", std::move( revisions ) },
    } );
}

nlohmann::json sCaseGetInfo( const nlohmann::json& )
{
    auto info = nlohmann::json::object( { { "open", false } } );
    MR::Mcp::runOnMainThread(
        [&info]
        {
            if ( DataModel::isCaseOpened() )
                info = sOpenCaseInfo();
        } );
    return info;
}

MR::Mcp::Schema::String sRevisionStatusSchema()
{
    std::vector<std::string> statuses;
    for ( const auto status : magic_enum::enum_names<DataModel::RevisionStatus>() )
        statuses.emplace_back( status );
    return MR::Mcp::Schema::String( std::move( statuses ) );
}

MR::Mcp::Schema::Object sRevisionSchema()
{
    return MR::Mcp::Schema::Object{}
        .addMember( "name", MR::Mcp::Schema::String{} )
        .addMember( "uid", MR::Mcp::Schema::String{} )
        .addMember( "status", sRevisionStatusSchema() )
        .addMember( "locked", MR::Mcp::Schema::Bool{} );
}

MR::Mcp::Schema::Object sCaseInfoSchema()
{
    return MR::Mcp::Schema::Object{}
        .addMember( "open", MR::Mcp::Schema::Bool{} )
        .addMemberOpt( "name", MR::Mcp::Schema::String{} )
        .addMemberOpt( "type", MR::Mcp::Schema::String{} )
        .addMemberOpt( "cloudId", MR::Mcp::Schema::String{} )
        .addMemberOpt( "status", MR::Mcp::Schema::String{} )
        .addMemberOpt( "fileName", MR::Mcp::Schema::String{} )
        .addMemberOpt( "activeRevision", MR::Mcp::Schema::Number{} )
        .addMemberOpt( "mainRevision", MR::Mcp::Schema::Number{} )
        .addMemberOpt( "revisions", MR::Mcp::Schema::Array( sRevisionSchema() ) );
}

MR_ON_INIT
{
    MR::Mcp::getDefaultServer().addTool(
        "case_getInfo", "Get the open case",
        "The case open in SmileInspector. `open` is false when there is none, and then nothing else is given. "
        "`name` is the name the user gave the case, `type` its kind (Orthodontical, Retainer, ...), `cloudId` its id "
        "in the case management service and `status` its status there, both empty for a case that was never there "
        "and kept by a local copy of one that was. "
        "`fileName` is the name of the local file the case was opened from, without its folder, empty for a case "
        "opened from the service. `revisions` are the setups of the case in the order the application lists them: "
        "`status` is the approval of the setup, `locked` says whether it may be edited. `activeRevision` is the index "
        "of the setup shown, `mainRevision` of the one the case is exported with. The fields of the patient and of "
        "the doctor are not given, though the name of a case and the name of its file may hold the name of its patient.",
        MR::Mcp::Schema::Object{}, sCaseInfoSchema(), sCaseGetInfo, /*readOnly*/ true );
};

} // namespace

#endif
