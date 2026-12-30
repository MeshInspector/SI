#ifndef MESHLIB_NO_MCP

#include "McpCaseOperation.h"
#include "McpHelpers.h"

#include "DataModelUtils/CaseSummaryJson.h"
#include "DataModelUtils/CaseValidation.h"

#include "MRMcp/MRMcp.h"
#include "MRMesh/MROnInit.h"

#include <json/writer.h>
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

MR::Expected<nlohmann::json> sCaseInfo()
{
    auto caseInfo = DataModel::isCaseOpened() ? sOpenCaseInfo() : nlohmann::json::object( { { "open", false } } );
    if ( auto lastOperation = McpCaseOperation::lastOperation(); !lastOperation.is_null() )
        caseInfo["lastOperation"] = std::move( lastOperation );
    return caseInfo;
}

nlohmann::json sCaseGetInfo( const nlohmann::json& )
{
    return McpHelpers::runOnMainThreadOrThrow( sCaseInfo );
}

std::string sSeverityName( const CaseValidation::Checker::Severity severity )
{
    return severity == CaseValidation::Checker::Severity::Blocking ? "blocking" : "warning";
}

nlohmann::json sRevisionChecks( const Utils::CaseType caseType, const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    auto checks = nlohmann::json::array();
    for ( const auto& checkerOutcome : CaseValidation::runEveryChecker( caseType, jawPair ) )
        checks.push_back(
            nlohmann::json::object( {
                { "check", checkerOutcome.checker.name },
                { "step", std::string( magic_enum::enum_name( checkerOutcome.workflowType ) ) },
                { "severity", sSeverityName( checkerOutcome.checker.severity ) },
                { "status", checkerOutcome.error.empty() ? std::string( "ok" ) : "failed: " + checkerOutcome.error },
            } ) );
    return checks;
}

nlohmann::json sActiveRevisionReport()
{
    const auto& openCase = DataModel::Case::instance();
    const auto& activeJawPair = DataModel::getActiveJawPair();
    return nlohmann::json::object( {
        { "revision", openCase.getActiveJawPairIndex() },
        { "name", activeJawPair->getRevisionName() },
        { "checks", sRevisionChecks( openCase.getCaseType(), activeJawPair ) },
    } );
}

MR::Expected<nlohmann::json> sValidateActiveRevision()
{
    return McpHelpers::checkCaseOpen().transform( sActiveRevisionReport );
}

nlohmann::json sCaseValidate( const nlohmann::json& )
{
    return McpHelpers::runOnMainThreadOrThrow( sValidateActiveRevision );
}

MR::Expected<nlohmann::json> sSummaryOfOpenCase()
{
    MR::Expected<nlohmann::json> summary = MR::unexpected( std::string( "The case summary could not be built." ) );
    Json::StreamWriterBuilder compactWriter;
    compactWriter["indentation"] = "";
    const std::string summaryText = Json::writeString(
        compactWriter, CaseSummaryJson::buildSummaryJson( CaseSummaryJson::PersonalFields::Omitted ) );
    if ( auto parsedSummary = nlohmann::json::parse( summaryText, nullptr, /*allow_exceptions*/ false );
         !parsedSummary.is_discarded() )
        summary = std::move( parsedSummary );
    return summary;
}

MR::Expected<nlohmann::json> sOpenCaseSummary()
{
    MR::Expected<nlohmann::json> summary;
    const auto caseOpen = McpHelpers::checkCaseOpen();
    if ( !caseOpen )
        summary = MR::unexpected( caseOpen.error() );
    else if ( DataModel::Case::instance().getCaseType() == Utils::CaseType::Veneer )
        summary = MR::unexpected( std::string( "SmileInspector makes no case summary for a veneer case." ) );
    else
        summary = sSummaryOfOpenCase();
    return summary;
}

nlohmann::json sCaseGetSummary( const nlohmann::json& )
{
    return McpHelpers::runOnMainThreadOrThrow( sOpenCaseSummary );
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
        .addMemberOpt( "revisions", MR::Mcp::Schema::Array( sRevisionSchema() ) )
        .addMemberOpt(
            "lastOperation",
            MR::Mcp::Schema::Object{}
                .addMember( "tool", MR::Mcp::Schema::String{} )
                .addMember( "state", MR::Mcp::Schema::String( { "running", "succeeded", "failed" } ) )
                .addMemberOpt( "error", MR::Mcp::Schema::String{} ) );
}

MR::Mcp::Schema::Object sCheckSchema()
{
    return MR::Mcp::Schema::Object{}
        .addMember( "check", MR::Mcp::Schema::String{} )
        .addMember( "step", MR::Mcp::Schema::String{} )
        .addMember( "severity", MR::Mcp::Schema::String( { "blocking", "warning" } ) )
        .addMember( "status", MR::Mcp::Schema::String{} );
}

MR::Mcp::Schema::Object sCaseValidationSchema()
{
    return MR::Mcp::Schema::Object{}
        .addMember( "revision", MR::Mcp::Schema::Number{} )
        .addMember( "name", MR::Mcp::Schema::String{} )
        .addMember( "checks", MR::Mcp::Schema::Array( sCheckSchema() ) );
}

MR::Mcp::Schema::Object sCaseSummarySchema()
{
    const auto summaryHeader = MR::Mcp::Schema::Object{}
                                   .addMember( "Order", MR::Mcp::Schema::String{} )
                                   .addMember( "CaseCloudCMSId", MR::Mcp::Schema::String{} )
                                   .addMember( "Setups count", MR::Mcp::Schema::Number{} )
                                   .addMember( "Main Setup", MR::Mcp::Schema::String{} );
    const auto summarySetup =
        MR::Mcp::Schema::Object{}
            .addMember( "Name", MR::Mcp::Schema::String{} )
            .addMember( "Uid", MR::Mcp::Schema::String{} )
            .addMember( "Main", MR::Mcp::Schema::Bool{} )
            .addMember( "Status", MR::Mcp::Schema::String{} )
            .addMember( "CreatedAt", MR::Mcp::Schema::String{} )
            .addMember( "Parent", MR::Mcp::Schema::String{} )
            .addMember( "ParentUid", MR::Mcp::Schema::String{} )
            .addMember( "Maxillary aligners number", MR::Mcp::Schema::Number{} )
            .addMember( "Mandibular aligners number", MR::Mcp::Schema::Number{} )
            .addMember( "IPRSection", MR::Mcp::Schema::Object{} )
            .addMember( "AttachmentsSection", MR::Mcp::Schema::Array( MR::Mcp::Schema::Object{} ) )
            .addMember( "AlignersSpecificationSection", MR::Mcp::Schema::Array( MR::Mcp::Schema::Object{} ) );
    return MR::Mcp::Schema::Object{}
        .addMember( "Header", summaryHeader )
        .addMember( "Setups", MR::Mcp::Schema::Array( summarySetup ) );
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
        "the doctor are not given, though the name of a case and the name of its file may hold the name of its patient. "
        "`lastOperation` is the last of the long tools (`case_open`, `case_save`, `case_close`, "
        "`workflow_fastForward`, `export_case`, `case_importData`, `case_addRevision`, `case_resetToNew`, "
        "`case_screenshots`), with its `error` when it failed: the result of one that answered `busy`.",
        MR::Mcp::Schema::Object{}, sCaseInfoSchema(), sCaseGetInfo, /*readOnly*/ true );
    MR::Mcp::getDefaultServer().addTool(
        "case_validate", "Check the active setup",
        "Runs on the active setup of the open case the checks SmileInspector runs on the data of a case: those of "
        "the steps of its workflow - the attachments for an orthodontic case, over every stage; the trim lines and "
        "the crowns for veneers. Only the active setup is checked, as the checks read the stages the application "
        "shows: make another setup active in SmileInspector to check it. `revision` is its index as `case_getInfo` "
        "lists the setups. `status` is `ok` or `failed: <reason>`; a reason may be in the language of the "
        "application. `severity` blocking: SmileInspector refuses the data, its step discards it when left and the "
        "case is not saved with it; warning: the user may accept it and go on. A step with no checks lists none, so "
        "an empty list says nothing was checked, not that the case is ready. The attachment check may take seconds.",
        MR::Mcp::Schema::Object{}, sCaseValidationSchema(), sCaseValidate, /*readOnly*/ true );
    MR::Mcp::getDefaultServer().addTool(
        "case_getSummary", "Get the case summary",
        "The summary of the open case that SmileInspector writes beside it as case_summary_info_<id>.json, built in "
        "memory: per setup the aligner count of each jaw, the IPR between neighbouring teeth by stage "
        "(`IPRSection`, its `ContactIPR` null when there is none), the attachments of each tooth with their stages (`AttachmentsSection`) and the stages each "
        "tooth moves on (`AlignersSpecificationSection`); teeth by FDI number. The names of the patient and of the "
        "doctor and the comments of the doctor are left out; `Order` is the name of the case and `Name`, `Parent` and "
        "`Main Setup` names of setups, all typed by the user, so they may hold the name of the patient. The status strings of the teeth may be in the language of the application. No summary is "
        "made for a veneer case.",
        MR::Mcp::Schema::Object{}, sCaseSummarySchema(), sCaseGetSummary, /*readOnly*/ true );
};

} // namespace

#endif
