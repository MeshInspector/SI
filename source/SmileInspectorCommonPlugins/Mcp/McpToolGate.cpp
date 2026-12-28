#ifndef MESHLIB_NO_MCP

#include "MRMcp/MRMcp.h"
#include "MRMesh/MROnInit.h"
#include "MRPch/MRFmt.h"
#include "MRViewer/MRMcpCommon.h"

#include <algorithm>
#include <array>
#include <stdexcept>
#include <string>
#include <string_view>

namespace
{

// a case keeps its objects in a structure of its own, which these change past it
constexpr std::array<std::string_view, 3> cSceneMutatingTools{
    "scene_addObject", "scene_removeObject", "scene_setObjectState" };

bool isSceneMutatingTool( const std::string& toolId )
{
    return std::ranges::find( cSceneMutatingTools, toolId ) != cSceneMutatingTools.end();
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
        allowed = MR::unexpected( std::string(
            "viewer_shutdown is refused while a case is open in SmileInspector: it would skip the prompt to save the "
            "case and leave the case locked in the case management service. Close the case in SmileInspector first." ) );
    return allowed;
}

MR::Expected<void> checkToolAllowed( const std::string& toolId )
{
    MR::Expected<void> allowed;
    if ( isSceneMutatingTool( toolId ) )
        allowed = MR::unexpected(
            fmt::format(
                "{} is not available in SmileInspector: it changes objects of the scene past the case they belong to, "
                "which leaves the case broken. Use the tools of SmileInspector instead, `tools_listAll` lists them.",
                toolId ) );
    else if ( toolId == "viewer_shutdown" )
        allowed = checkShutdownAllowed();
    return allowed;
}

} // namespace

MR_ON_INIT
{
    MR::Mcp::getDefaultServer().setToolValidator( checkToolAllowed );
};

#endif
