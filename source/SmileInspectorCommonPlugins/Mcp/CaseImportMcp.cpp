#ifndef MESHLIB_NO_MCP

#include "McpCaseOperation.h"
#include "McpHelpers.h"

#include "SmileInspectorCommonPlugins/PluginsManager.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/Console/CaseConsoleOps.h"
#include "DataModelUtils/DataModelCheckers.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/JawPair.h"
#include "DataModel/OriginalScan.h"

#include "MRMcp/MRMcp.h"
#include "MRMesh/MROnInit.h"
#include "MRViewer/MRHistoryStore.h"

#include <nlohmann/json.hpp>

namespace
{

constexpr const char* CHANGE_NOTES =
    " Runs in the window's thread: the window does not respond until it ends, and the answer comes then, never `busy`. "
    "Refused in the doctor viewer, on a locked case and while a dialog of a step or a tool that keeps the case from "
    "saving is open. The case is not saved. The undo history of SmileInspector is cleared: what it held was done on the "
    "case before this change.";

MR::Expected<std::optional<std::filesystem::path>> sOptionalPathArgument( const nlohmann::json& args, const char* name )
{
    MR::Expected<std::optional<std::filesystem::path>> path = std::optional<std::filesystem::path>{};
    if ( !args.contains( name ) )
        return path;
    const auto& value = args[name];
    if ( !value.is_string() || value.get<std::string>().empty() )
        path = MR::unexpected( fmt::format( "`{}` is a non-empty path; got {}", name, value.dump() ) );
    else
        path = PathUtils::stringToPath( value.get<std::string>() );
    return path;
}

MR::Expected<void> sReadLandmarks( const nlohmann::json& args, ConsoleTask::CaseImport& import )
{
    const auto landmarks = sOptionalPathArgument( args, "landmarks" );
    if ( !landmarks )
        return MR::unexpected( landmarks.error() );
    std::error_code ec;
    if ( *landmarks && std::filesystem::is_directory( **landmarks, ec ) )
        import.landmarksDir = *landmarks;
    else if ( *landmarks && std::filesystem::is_regular_file( **landmarks, ec ) )
        import.landmarksFile = *landmarks;
    else if ( *landmarks )
        return MR::unexpected(
            fmt::format( "`landmarks` is neither a folder nor a file: {}", PathUtils::pathToString( **landmarks ) ) );
    return {};
}

// the console functions skip a missing file with a warning in the log, which the agent does not read
MR::Expected<void> sCheckPathKind(
    const std::optional<std::filesystem::path>& path, const char* name, const bool folderExpected )
{
    std::error_code ec;
    const bool found = !path ||
        ( folderExpected ? std::filesystem::is_directory( *path, ec ) : std::filesystem::is_regular_file( *path, ec ) );
    MR::Expected<void> checked;
    if ( !found )
        checked = MR::unexpected(
            fmt::format(
                "`{}` is not {}: {}", name, folderExpected ? "a folder" : "a file",
                PathUtils::pathToString( *path ) ) );
    return checked;
}

MR::Expected<ConsoleTask::CaseImport> sImportFromArguments( const nlohmann::json& args )
{
    ConsoleTask::CaseImport import;
    for ( const auto& [name, path] :
          { std::pair{ "upperGingiva", &import.upperGingiva }, std::pair{ "lowerGingiva", &import.lowerGingiva },
            std::pair{ "teeth", &import.teethDir } } )
    {
        const auto argument = sOptionalPathArgument( args, name );
        if ( !argument )
            return MR::unexpected( argument.error() );
        if ( const auto kind = sCheckPathKind( *argument, name, path == &import.teethDir ); !kind )
            return MR::unexpected( kind.error() );
        *path = *argument;
    }
    if ( const auto landmarks = sReadLandmarks( args, import ); !landmarks )
        return MR::unexpected( landmarks.error() );
    if ( !import.upperGingiva && !import.lowerGingiva && !import.teethDir && !import.landmarksDir &&
         !import.landmarksFile )
        return MR::unexpected(
            std::string( "Give at least one of `upperGingiva`, `lowerGingiva`, `teeth` and `landmarks`." ) );
    return import;
}

MR::Expected<void> sCheckCaseCanChange()
{
    MR::Expected<void> canChange;
    if ( Application::isDoctorViewer() )
        canChange = MR::unexpected( std::string( "The doctor viewer does not change a case." ) );
    if ( canChange )
        canChange = DataModel::checkCaseOpenedAndEditable();
    if ( canChange )
        canChange = DataModel::checkJawPairsExists();
    if ( canChange )
        canChange = McpHelpers::checkNoStepDialogOpen();
    // a tool outside the steps may hold objects of the case that the change deletes
    if ( canChange )
        canChange = PluginsManager::checkSaveAvailable( false );
    return canChange;
}

std::shared_ptr<DataModel::JawPair> sMainJawPair()
{
    return DataModel::getJawPair( DataModel::Case::instance().getMainJawPairIndex() );
}

MR::Expected<std::string> sCheckImportAllowed( const ConsoleTask::CaseImport& import )
{
    const auto mainJawPair = sMainJawPair();
    MR::Expected<std::string> allowed = std::string();
    if ( const auto editable = DataModel::checkRevisionEditable( mainJawPair ); !editable )
        allowed = MR::unexpected( editable.error() );
    // teeth of files go by the console's premise of a fresh case: nothing downstream of the old teeth is undone
    if ( allowed && import.teethDir &&
         ( DataModel::hasTeethOrCrowns( mainJawPair, JawType::Upper ) ||
           DataModel::hasTeethOrCrowns( mainJawPair, JawType::Lower ) ) )
        allowed = MR::unexpected(
            std::string(
                "The main setup already has teeth: `teeth` loads into a setup without any; "
                "`case_resetToNew` takes them away." ) );
    return allowed;
}

MR::Expected<void> sImportIntoMainSetup( const ConsoleTask::CaseImport& import )
{
    // gingiva goes to the active setup and teeth to the main one: one setup for both
    if ( const int mainIndex = DataModel::Case::instance().getMainJawPairIndex();
         mainIndex != DataModel::Case::instance().getActiveJawPairIndex() )
        PluginsManager::openSetup( mainIndex );
    return ConsoleTask::importIntoOpenCase( import );
}

// the console's reset keeps the jaws as they are where a scan is missing, and so does the tool, with a warning
MR::Expected<std::string> sCheckResetAllowed()
{
    MR::Expected<std::string> warning;
    for ( const auto& jawPair : DataModel::Case::instance().getJawPairs() )
        if ( warning && DataModel::isRevisionLocked( jawPair ) )
            warning = MR::unexpected(
                fmt::format(
                    "Setup {} is locked: the reset deletes every setup but the first.", jawPair->getRevisionName() ) );
    const auto firstJawPair = DataModel::getJawPair( 0 );
    for ( const auto jawType : DataModel::getJawTypes( firstJawPair ) )
    {
        const auto originalScan = DataModel::getOriginalScan( firstJawPair, jawType );
        if ( warning && warning->empty() && ( !originalScan || !originalScan->meshPtr() ) )
            *warning =
                "A jaw of the first setup has no original scan (technical.NewCase.keepOriginalScansInCase is "
                "off): the jaws and their directions stayed as they were, the rest was reset.";
    }
    return warning;
}

MR::Expected<std::string> sNoMoreChecks()
{
    return std::string();
}

// Changes of the console functions go around the history: undoing what was before them would break the case
void sAfterCaseChanged()
{
    if ( const auto history = MR::HistoryStore::getViewerInstance() )
        history->clear();
    McpCaseOperation::setSavedByAgent( false );
}

nlohmann::json sRevisionsAnswer( const std::string& warning )
{
    auto answer = nlohmann::json::object( {
        { "activeRevision", DataModel::getJawPairIndex( DataModel::getActiveJawPair() ) },
        { "revisionCount", DataModel::getJawPairCount() },
    } );
    if ( !warning.empty() )
        answer["warning"] = warning;
    return answer;
}

MR::Expected<void> sStartChange(
    const std::function<MR::Expected<std::string>()>& checkChange, const std::function<MR::Expected<void>()>& change,
    const McpCaseOperation::Finish& finish )
{
    if ( const auto canChange = sCheckCaseCanChange(); !canChange )
        return canChange;
    const auto warning = checkChange();
    if ( !warning )
        return MR::unexpected( warning.error() );
    const auto changed = change();
    sAfterCaseChanged();
    if ( changed )
        finish( sRevisionsAnswer( *warning ) );
    else
        finish( MR::unexpected( changed.error() ) );
    return {};
}

MR::Expected<void> sStartImport( const nlohmann::json& args, const McpCaseOperation::Finish& finish )
{
    const auto import = sImportFromArguments( args );
    if ( !import )
        return MR::unexpected( import.error() );
    return sStartChange(
        std::bind( sCheckImportAllowed, *import ), std::bind( sImportIntoMainSetup, *import ), finish );
}

nlohmann::json sCaseImportData( const nlohmann::json& args )
{
    return McpCaseOperation::run( "case_importData", std::bind_front( sStartImport, args ) );
}

nlohmann::json sCaseAddRevision( const nlohmann::json& )
{
    return McpCaseOperation::run(
        "case_addRevision",
        std::bind_front( sStartChange, std::function( sNoMoreChecks ), std::function( ConsoleTask::addRevision ) ) );
}

nlohmann::json sCaseResetToNew( const nlohmann::json& )
{
    return McpCaseOperation::run(
        "case_resetToNew",
        std::bind_front(
            sStartChange, std::function( sCheckResetAllowed ),
            std::function( ConsoleTask::resetCaseToNewLocalState ) ) );
}

MR::Mcp::Schema::Object sRevisionsSchema()
{
    return MR::Mcp::Schema::Object{}
        .addMemberOpt( "activeRevision", MR::Mcp::Schema::Number{} )
        .addMemberOpt( "revisionCount", MR::Mcp::Schema::Number{} )
        .addMemberOpt( "warning", MR::Mcp::Schema::String{} )
        .addMemberOpt( "busy", MR::Mcp::Schema::Bool{} )
        .addMemberOpt( "message", MR::Mcp::Schema::String{} );
}

MR_ON_INIT
{
    MR::Mcp::getDefaultServer().addTool(
        "case_importData", "Load meshes into the case",
        std::string(
            "Loads files on this computer into the main setup of the open case, made active first, as the `open` "
            "console scenario does, in this order: `upperGingiva` and `lowerGingiva` meshes into a jaw that has no "
            "gingiva yet; the default occlusal and facial directions, which take the scans as +Y occlusal and +Z "
            "facial, into setups that have none; `teeth`, a folder of meshes named with `tooth_<N>`, N the universal "
            "number 1-32, in the coordinates of the scans, into a main setup without teeth; `landmarks`, a folder of "
            "`Landmarks_<U>` files or one landmarks json with seven points per tooth. Give at least one; every path "
            "is checked before anything loads. A step that fails stops the rest, what was loaded before it stays. "
            "Refused on a locked main setup." ) +
            CHANGE_NOTES,
        MR::Mcp::Schema::Object{}
            .addMemberOpt( "upperGingiva", MR::Mcp::Schema::String{} )
            .addMemberOpt( "lowerGingiva", MR::Mcp::Schema::String{} )
            .addMemberOpt( "teeth", MR::Mcp::Schema::String{} )
            .addMemberOpt( "landmarks", MR::Mcp::Schema::String{} ),
        sRevisionsSchema(), sCaseImportData, /*readOnly*/ false );
    MR::Mcp::getDefaultServer().addTool(
        "case_addRevision", "Add a setup",
        std::string(
            "Adds a setup to the open case, a copy of the first one with its staging cleared, and makes it active; "
            "the answer gives its index and the count of setups, as `case_getInfo` lists them." ) +
            CHANGE_NOTES,
        MR::Mcp::Schema::Object{}, sRevisionsSchema(), sCaseAddRevision, /*readOnly*/ false );
    MR::Mcp::getDefaultServer().addTool(
        "case_resetToNew", "Reset the case to its scans",
        std::string(
            "Puts the open case back to what it was when made of its scans, as the `reset` console scenario does: one "
            "setup, the jaws from their original scans with the default occlusal and facial directions, no teeth, "
            "trim line, staging or other setups; the card of the case stays. Where a jaw has no original scan, the jaws "
            "stay as they were and `warning` says so. Refused while a setup is locked." ) +
            CHANGE_NOTES,
        MR::Mcp::Schema::Object{}, sRevisionsSchema(), sCaseResetToNew, /*readOnly*/ false );
};

} // namespace

#endif
