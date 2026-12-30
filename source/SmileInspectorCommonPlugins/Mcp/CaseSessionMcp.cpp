#ifndef MESHLIB_NO_MCP

#include "McpCaseOperation.h"

#include "SmileInspectorCommonPlugins/CaseManagementWithProgress.h"

#include "DataModelUtils/Console/CaseSession.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"

#include "MRMcp/MRMcp.h"
#include "MRMesh/MROnInit.h"

#include <nlohmann/json.hpp>

namespace
{

MR::Expected<void> sCheckSignedIn( const std::string& what )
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

MR::Expected<std::string> sTextArgument( const nlohmann::json& args, const char* name, const bool numberToo = false )
{
    MR::Expected<std::string> text;
    const auto& value = args[name];
    if ( value.is_string() && !value.get<std::string>().empty() )
        text = value.get<std::string>();
    else if ( numberToo && value.is_number_unsigned() )
        text = std::to_string( value.get<unsigned long long>() );
    else
        text = MR::unexpected( fmt::format( "`{}` is a non-empty string; got {}", name, value.dump() ) );
    return text;
}

MR::Expected<ConsoleTask::JawScans> sScansFromArguments( const nlohmann::json& scans )
{
    MR::Expected<ConsoleTask::JawScans> jawScans = ConsoleTask::JawScans{};
    if ( !scans.is_object() )
        return MR::unexpected( fmt::format( "`scans` is an object {{upper, lower}}; got {}", scans.dump() ) );
    for ( const auto& [jawName, scanPath] :
          { std::pair{ "upper", &jawScans->upper }, std::pair{ "lower", &jawScans->lower } } )
    {
        if ( !scans.contains( jawName ) )
            continue;
        const auto path = sTextArgument( scans, jawName );
        if ( !path )
            return MR::unexpected( "scans: " + path.error() );
        *scanPath = PathUtils::stringToPath( *path );
        std::error_code ec;
        if ( !std::filesystem::is_regular_file( *scanPath, ec ) )
            return MR::unexpected( fmt::format( "the {} scan is not a file: {}", jawName, *path ) );
    }
    if ( jawScans->empty() )
        jawScans = MR::unexpected( std::string( "`scans` gives neither `upper` nor `lower`." ) );
    return jawScans;
}

MR::Expected<ConsoleTask::CaseSource> sSourceFromArguments( const nlohmann::json& args )
{
    const int sourceCount =
        int( args.contains( "filePath" ) ) + int( args.contains( "cmsId" ) ) + int( args.contains( "scans" ) );
    if ( sourceCount != 1 )
        return MR::unexpected( std::string( "Give exactly one of `filePath`, `cmsId` and `scans`." ) );
    if ( args.contains( "caseName" ) && !args.contains( "scans" ) )
        return MR::unexpected(
            std::string( "`caseName` names a case made of `scans`; a case of a file or of the service has its own." ) );
    ConsoleTask::CaseSource source;
    if ( args.contains( "filePath" ) )
    {
        const auto path = sTextArgument( args, "filePath" );
        if ( !path )
            return MR::unexpected( path.error() );
        source.file = PathUtils::stringToPath( *path );
        std::error_code ec;
        if ( !std::filesystem::is_regular_file( source.file, ec ) )
            return MR::unexpected( "`filePath` is not a file: " + *path );
    }
    else if ( args.contains( "cmsId" ) )
    {
        const auto cmsId = sTextArgument( args, "cmsId", /*numberToo*/ true );
        if ( !cmsId )
            return MR::unexpected( cmsId.error() );
        source.cmsId = *cmsId;
    }
    else
    {
        const auto scans = sScansFromArguments( args["scans"] );
        if ( !scans )
            return MR::unexpected( scans.error() );
        source.scans = *scans;
        source.names.caseName = args.value( "caseName", std::string() );
    }
    return source;
}

MR::Expected<void> sCheckNoCaseOpen()
{
    MR::Expected<void> noCase;
    if ( DataModel::isCaseOpened() )
        noCase = MR::unexpected(
            std::string( "A case is open in SmileInspector already: close it with `case_close` first." ) );
    return noCase;
}

void sOnCaseOpened( const McpCaseOperation::Finish& finish, const MR::Expected<ConsoleTask::CaseOpening>& opened )
{
    if ( !opened || !opened->skipped.empty() )
    {
        McpCaseOperation::dropSession();
        finish( MR::unexpected( opened ? opened->skipped : opened.error() ) );
        return;
    }
    const auto& openCase = DataModel::Case::instance();
    finish(
        nlohmann::json::object( {
            { "opened", true },
            { "cloudId", openCase.getCloudCMSId() },
            { "revisionCount", openCase.getJawPairs().size() },
        } ) );
}

MR::Expected<void> sStartOpen( const nlohmann::json& args, const McpCaseOperation::Finish& finish )
{
    const auto source = sSourceFromArguments( args );
    if ( !source )
        return MR::unexpected( source.error() );
    if ( const auto noCase = sCheckNoCaseOpen(); !noCase )
        return noCase;
    if ( !source->cmsId.empty() )
        if ( const auto signedIn = sCheckSignedIn( "Opening a case by `cmsId`" ); !signedIn )
            return signedIn;
    McpCaseOperation::startSession( _tr( "Load case" ) ).open( *source, std::bind_front( sOnCaseOpened, finish ) );
    return {};
}

nlohmann::json sCaseOpen( const nlohmann::json& args )
{
    return McpCaseOperation::run( "case_open", std::bind_front( sStartOpen, args ) );
}

MR::Expected<ConsoleTask::CaseSession*> sSessionOfOpenCase()
{
    MR::Expected<ConsoleTask::CaseSession*> session = McpCaseOperation::session();
    if ( !DataModel::isCaseOpened() )
        session = MR::unexpected( std::string( "No case is open in SmileInspector." ) );
    else if ( !*session )
        session = MR::unexpected(
            std::string(
                "The open case was not opened by `case_open`: save it in SmileInspector, or close it with "
                "`case_close` and open it with `case_open`." ) );
    return session;
}

nlohmann::json sStoredCaseAnswer( const ConsoleTask::StoredCase& stored )
{
    auto files = nlohmann::json::array();
    for ( const auto& file : stored.files )
        files.push_back( PathUtils::pathToString( file ) );
    auto answer = nlohmann::json::object( { { "files", std::move( files ) }, { "warnings", stored.warnings } } );
    if ( const auto session = McpCaseOperation::session(); session && session->settings().uploadResult )
        answer["cloudId"] = DataModel::Case::instance().getCloudCMSId();
    return answer;
}

void sOnCaseSaved( const McpCaseOperation::Finish& finish, const MR::Expected<ConsoleTask::StoredCase>& stored )
{
    if ( !stored )
        return finish( MR::unexpected( stored.error() ) );
    McpCaseOperation::setSavedByAgent( true );
    finish( sStoredCaseAnswer( *stored ) );
}

MR::Expected<std::optional<CaseManagement::CaseStatus>> sStatusFromArguments( const nlohmann::json& args )
{
    MR::Expected<std::optional<CaseManagement::CaseStatus>> status = std::optional<CaseManagement::CaseStatus>{};
    if ( !args.contains( "status" ) )
        return status;
    const auto& requested = args["status"];
    if ( requested == "IN_PROGRESS" )
        status = CaseManagement::CaseStatus::IN_PROGRESS;
    else if ( requested == "DONE" )
        status = CaseManagement::CaseStatus::DONE;
    else
        status = MR::unexpected( fmt::format( "`status` is \"IN_PROGRESS\" or \"DONE\"; got {}", requested.dump() ) );
    return status;
}

// Target, folder and status of arguments set on session; error - refused
MR::Expected<std::filesystem::path> sSetSaveTarget( ConsoleTask::CaseSession& session, const nlohmann::json& args )
{
    const auto target = args.value( "target", std::string() );
    if ( target != "local" && target != "cms" )
        return MR::unexpected(
            fmt::format(
                "`target` is \"local\" or \"cms\"; got {}", args.value( "target", nlohmann::json() ).dump() ) );
    const auto status = sStatusFromArguments( args );
    if ( !status )
        return MR::unexpected( status.error() );
    std::filesystem::path folder;
    if ( args.contains( "folder" ) )
    {
        const auto folderText = sTextArgument( args, "folder" );
        if ( !folderText )
            return MR::unexpected( folderText.error() );
        folder = PathUtils::stringToPath( *folderText );
    }
    const bool toCms = target == "cms";
    if ( toCms )
    {
        if ( const auto signedIn = sCheckSignedIn( "Saving to the case management service" ); !signedIn )
            return MR::unexpected( signedIn.error() );
        if ( const auto& cloudId = DataModel::Case::instance().getCloudCMSId();
             session.cmsCloudId().empty() && !cloudId.empty() )
            return MR::unexpected(
                fmt::format(
                    "The case came from a file that is a copy of case {} of the service: saving it there would "
                    "make another case. Open {} with `cmsId` to save to it.",
                    cloudId, cloudId ) );
    }
    else if ( folder.empty() && !session.openedFromFile() )
        return MR::unexpected( std::string( "The case was not opened from a file: give `folder` to save it into." ) );
    auto& settings = session.settings();
    settings.uploadResult = toCms;
    settings.createCmsCase = toCms;
    settings.caseStatus = *status;
    return folder;
}

MR::Expected<void> sStartSave( const nlohmann::json& args, const McpCaseOperation::Finish& finish )
{
    const auto session = sSessionOfOpenCase();
    if ( !session )
        return MR::unexpected( session.error() );
    const auto folder = sSetSaveTarget( **session, args );
    if ( !folder )
        return MR::unexpected( folder.error() );
    McpCaseOperation::setProgressTitle( _tr( "Save case" ) );
    ( *session )->store( *folder, std::bind_front( sOnCaseSaved, finish ) );
    return {};
}

nlohmann::json sCaseSave( const nlohmann::json& args )
{
    return McpCaseOperation::run( "case_save", std::bind_front( sStartSave, args ) );
}

void sOnCaseClosed( const McpCaseOperation::Finish& finish )
{
    finish( nlohmann::json::object( { { "closed", true } } ) );
}

MR::Expected<void> sStartClose( const nlohmann::json& args, const McpCaseOperation::Finish& finish )
{
    if ( !DataModel::isCaseOpened() )
        return MR::unexpected( std::string( "No case is open in SmileInspector." ) );
    if ( !args.value( "discardChanges", false ) && !McpCaseOperation::savedByAgent() &&
         CaseManagement::isCaseHasUnsavedChanges() )
        return MR::unexpected(
            std::string(
                "SmileInspector cannot tell whether the case has changes not saved: save it with `case_save` first, "
                "or pass `discardChanges: true` to lose them." ) );
    CaseManagement::disablePluginsAndCloseCaseWithProgress( std::bind_front( sOnCaseClosed, finish ) );
    return {};
}

nlohmann::json sCaseClose( const nlohmann::json& args )
{
    return McpCaseOperation::run( "case_close", std::bind_front( sStartClose, args ) );
}

MR::Mcp::Schema::Object sBusySchemaInto( MR::Mcp::Schema::Object schema )
{
    return schema.addMemberOpt( "busy", MR::Mcp::Schema::Bool{} ).addMemberOpt( "message", MR::Mcp::Schema::String{} );
}

MR::Mcp::Schema::Object sOpenArgumentsSchema()
{
    return MR::Mcp::Schema::Object{}
        .addMemberOpt( "filePath", MR::Mcp::Schema::String{} )
        .addMemberOpt( "cmsId", MR::Mcp::Schema::String{} )
        .addMemberOpt(
            "scans",
            MR::Mcp::Schema::Object{}
                .addMemberOpt( "upper", MR::Mcp::Schema::String{} )
                .addMemberOpt( "lower", MR::Mcp::Schema::String{} ) )
        .addMemberOpt( "caseName", MR::Mcp::Schema::String{} );
}

MR::Mcp::Schema::Object sOpenAnswerSchema()
{
    return sBusySchemaInto(
        MR::Mcp::Schema::Object{}
            .addMemberOpt( "opened", MR::Mcp::Schema::Bool{} )
            .addMemberOpt( "cloudId", MR::Mcp::Schema::String{} )
            .addMemberOpt( "revisionCount", MR::Mcp::Schema::Number{} ) );
}

MR::Mcp::Schema::Object sSaveArgumentsSchema()
{
    return MR::Mcp::Schema::Object{}
        .addMember( "target", MR::Mcp::Schema::String( { "local", "cms" } ) )
        .addMemberOpt( "folder", MR::Mcp::Schema::String{} )
        .addMemberOpt( "status", MR::Mcp::Schema::String( { "IN_PROGRESS", "DONE" } ) );
}

MR::Mcp::Schema::Object sSaveAnswerSchema()
{
    return sBusySchemaInto(
        MR::Mcp::Schema::Object{}
            .addMemberOpt( "files", MR::Mcp::Schema::Array( MR::Mcp::Schema::String{} ) )
            .addMemberOpt( "warnings", MR::Mcp::Schema::Array( MR::Mcp::Schema::String{} ) )
            .addMemberOpt( "cloudId", MR::Mcp::Schema::String{} ) );
}

MR_ON_INIT
{
    MR::Mcp::getDefaultServer().addTool(
        "case_open", "Open a case",
        "Opens a case in SmileInspector, as Open Case does: give exactly one of `filePath`, a case file (.zip) on this "
        "computer; `cmsId`, the id of a case in the case management service, which needs the application signed in; "
        "or `scans` {`upper`, `lower`}, paths of jaw scans (STL, PLY, OBJ, CTM) the case is made of in memory, named "
        "`caseName`. A case of the service is locked for this account until `case_close`; a NEW one is made of its "
        "scans. Refused while a case is open: close it with `case_close` first. Opening takes long: when it has not "
        "ended in 20 s the answer is `busy`; wait with `ui_progressStatus`, then read `lastOperation` and the case in "
        "`case_getInfo`.",
        sOpenArgumentsSchema(), sOpenAnswerSchema(), sCaseOpen, /*readOnly*/ false );
    MR::Mcp::getDefaultServer().addTool(
        "case_save", "Save the case",
        "Saves the case opened by `case_open`. `target` local: into `folder` as <case>.zip with its viewer preview "
        "(.otps), or without `folder` over the case file it was opened from. `target` cms: into the case management "
        "service with `status` IN_PROGRESS or DONE; without `status` it keeps the one it had, a NEW case becomes "
        "IN_PROGRESS. A case made of scans is created there first, its scans uploaded; a case file that is a copy of "
        "a case of the service is refused - open that case by `cmsId` instead. With `folder` a copy goes there too. "
        "The lock stays until `case_close`. This save writes the case alone: it makes none of the screenshots and "
        "summaries that Save of SmileInspector puts beside it. `files` are the files written, `warnings` what did not "
        "stop the save. Busy after 20 s as `case_open`.",
        sSaveArgumentsSchema(), sSaveAnswerSchema(), sCaseSave, /*readOnly*/ false );
    MR::Mcp::getDefaultServer().addTool(
        "case_close", "Close the case",
        "Closes the case open in SmileInspector, as Don't save of Close Case does: tools of the case close and the "
        "lock of a case of the service is given back. SmileInspector cannot tell whether a case has changes, so it "
        "refuses unless `case_save` saved the case since it opened, or `discardChanges` is true; changes the user "
        "made in SmileInspector after that save are not known either. Busy after 20 s as `case_open`.",
        MR::Mcp::Schema::Object{}.addMemberOpt( "discardChanges", MR::Mcp::Schema::Bool{} ),
        sBusySchemaInto( MR::Mcp::Schema::Object{}.addMemberOpt( "closed", MR::Mcp::Schema::Bool{} ) ), sCaseClose,
        /*readOnly*/ false );
};

} // namespace

#endif
