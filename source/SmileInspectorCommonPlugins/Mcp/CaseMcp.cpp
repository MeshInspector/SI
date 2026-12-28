#ifndef MESHLIB_NO_MCP

#include "MRMcp/MRMcp.h"
#include "MRMesh/MROnInit.h"
#include "MRViewer/MRMcpCommon.h"

#include <magic_enum/magic_enum.hpp>
#include <nlohmann/json.hpp>

#include <string>
#include <utility>
#include <vector>

namespace
{

using namespace MR::Mcp;

nlohmann::json revisionInfo( const DataModel::JawPair& jawPair )
{
    return nlohmann::json::object( {
        { "name", jawPair.getRevisionName() },
        { "uid", jawPair.getUid() },
        { "status", std::string( magic_enum::enum_name( jawPair.getRevisionStatus() ) ) },
        { "locked", jawPair.isRevisionLocked() },
    } );
}

std::string caseFile( const DataModel::Case& openCase )
{
    std::string file;
    if ( !openCase.getCasePath().empty() && !openCase.getCaseFileName().empty() )
        file = PathUtils::pathToString( openCase.getCasePath() / openCase.getCaseFileName() );
    return file;
}

nlohmann::json openCaseInfo()
{
    const auto& openCase = DataModel::Case::instance();
    auto revisions = nlohmann::json::array();
    for ( const auto& jawPair : openCase.getJawPairs() )
        revisions.push_back( revisionInfo( *jawPair ) );
    return nlohmann::json::object( {
        { "open", true },
        { "name", openCase.getCaseName() },
        { "type", std::string( magic_enum::enum_name( openCase.getCaseType() ) ) },
        { "cloudId", openCase.getCloudCMSId() },
        { "status", openCase.getCaseStatus() },
        { "file", caseFile( openCase ) },
        { "activeRevision", openCase.getActiveJawPairIndex() },
        { "mainRevision", openCase.getMainJawPairIndex() },
        { "revisions", std::move( revisions ) },
    } );
}

nlohmann::json caseGetInfo( const nlohmann::json& )
{
    auto info = nlohmann::json::object( { { "open", false } } );
    runOnMainThread(
        [&info]
        {
            if ( DataModel::isCaseOpened() )
                info = openCaseInfo();
        } );
    return info;
}

Schema::String revisionStatusSchema()
{
    std::vector<std::string> statuses;
    for ( const auto status : magic_enum::enum_names<DataModel::RevisionStatus>() )
        statuses.emplace_back( status );
    return Schema::String( std::move( statuses ) );
}

Schema::Object revisionSchema()
{
    return Schema::Object{}
        .addMember( "name", Schema::String{} )
        .addMember( "uid", Schema::String{} )
        .addMember( "status", revisionStatusSchema() )
        .addMember( "locked", Schema::Bool{} );
}

Schema::Object caseInfoSchema()
{
    return Schema::Object{}
        .addMember( "open", Schema::Bool{} )
        .addMemberOpt( "name", Schema::String{} )
        .addMemberOpt( "type", Schema::String{} )
        .addMemberOpt( "cloudId", Schema::String{} )
        .addMemberOpt( "status", Schema::String{} )
        .addMemberOpt( "file", Schema::String{} )
        .addMemberOpt( "activeRevision", Schema::Number{} )
        .addMemberOpt( "mainRevision", Schema::Number{} )
        .addMemberOpt( "revisions", Schema::Array( revisionSchema() ) );
}

MR_ON_INIT
{
    getDefaultServer().addTool(
        "case_getInfo", "Get the open case",
        "The case open in SmileInspector. `open` is false when there is none, and then nothing else is given. "
        "`name` is the name of the case, `type` its kind (Orthodontical, Retainer, ...), `cloudId` its id in the case "
        "management service and `status` its status there, both empty for a case that is not there. `file` is the "
        "local file the case was opened from, empty for a case opened from the service. `revisions` are the setups "
        "of the case in the order the application lists them: `status` is the approval of the setup, `locked` says "
        "whether it may be edited. `activeRevision` is the index of the setup shown, `mainRevision` of the one the "
        "case is exported with. The patient and the doctor are never given.",
        Schema::Object{}, caseInfoSchema(), caseGetInfo, /*readOnly*/ true );
};

} // namespace

#endif
