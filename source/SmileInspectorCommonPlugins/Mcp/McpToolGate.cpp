#ifndef MESHLIB_NO_MCP

#include "MRMcp/MRMcp.h"
#include "MRMesh/MROnInit.h"
#include "MRPch/MRFmt.h"
#include "MRViewer/MRMcpCommon.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <string_view>

namespace
{

struct RefusedTool
{
    std::string_view toolId;
    std::string_view reason;
};

constexpr std::string_view cChangesSceneReason =
    "it changes objects of the scene past the case they belong to, which leaves the case broken. Work through what "
    "SmileInspector shows instead: `ui_listEntries` lists it";

constexpr std::array<RefusedTool, 5> cRefusedTools{ {
    { "scene_addObject", cChangesSceneReason },
    { "scene_removeObject", cChangesSceneReason },
    { "scene_setObjectState", cChangesSceneReason },
    { "tools_action",
      "it runs any item MeshLib registers, among them items SmileInspector does not show, such as Open files, which "
      "loads a mesh past the case. Press the button of the item with `ui_pressButton` instead: `ui_listEntries` "
      "lists what SmileInspector shows" },
    { "tools_reset",
      "it replaces the tool with a new instance, while SmileInspector keeps pointers to the old one: the next check of "
      "the tools reads freed memory. Close the tool with `ui_pressButton` instead" },
} };

const RefusedTool* findRefusedTool( const std::string& toolId )
{
    const auto found = std::ranges::find( cRefusedTools, toolId, &RefusedTool::toolId );
    return found != cRefusedTools.end() ? &*found : nullptr;
}

MR::Expected<void> checkShutdownAllowed()
{
    MR::Expected<void> allowed;
    bool caseOpen = false;
    // MRMcp calls the validator outside its own try, so a busy main thread must not escape it as an exception
    try
    {
        MR::Mcp::runOnMainThread( [&caseOpen] { caseOpen = DataModel::isCaseOpened(); } );
    }
    catch ( const std::runtime_error& busy )
    {
        allowed = MR::unexpected( std::string( busy.what() ) );
    }
    if ( caseOpen )
        allowed = MR::unexpected(
            std::string(
                "viewer_shutdown is refused while a case is open in SmileInspector: it would skip the prompt to save the "
                "case and leave the case locked in the case management service. Close the case in SmileInspector first." ) );
    return allowed;
}

MR::Expected<void> checkToolAllowed( const std::string& toolId )
{
    MR::Expected<void> allowed;
    if ( const auto refusedTool = findRefusedTool( toolId ) )
        allowed =
            MR::unexpected( fmt::format( "{} is not available in SmileInspector: {}.", toolId, refusedTool->reason ) );
    else if ( toolId == "viewer_shutdown" )
        allowed = checkShutdownAllowed();
    return allowed;
}

MR_ON_INIT
{
    MR::Mcp::getDefaultServer().setToolValidator( checkToolAllowed );
};

} // namespace

#endif
