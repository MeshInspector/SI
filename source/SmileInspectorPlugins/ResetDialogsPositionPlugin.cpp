#include "ResetDialogsPositionPlugin.h"

#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRRibbonRegisterItem.h"

ResetDialogsPositionPlugin* sInstance{ nullptr };

// Global variable holding old window positions
// ASCII-only, english comments
std::unordered_map<std::string, ImVec2> g_oldPositions;

ResetDialogsPositionPlugin::ResetDialogsPositionPlugin() : SmileBasePlugin( "Reset Dialogs Position" )
{
    sInstance = this;
}

ResetDialogsPositionPlugin::~ResetDialogsPositionPlugin()
{
    sInstance = nullptr;
}

ResetDialogsPositionPlugin* ResetDialogsPositionPlugin::instance()
{
    return sInstance;
}

// ============================================================================
// Namespace with all dialog-related utilities
// ============================================================================
namespace DialogsUtilities
{

static void logWindowInfo( const char* prefix, const ImGuiWindow* w )
{
    if ( !w )
        return;
    Logs::trace(
        "[DialogsUtilities] {} '{}' pos=({},{}) size=({},{}) collapsed={} hidden={} flags={}", prefix,
        w->Name ? w->Name : "<null>", w->Pos.x, w->Pos.y, w->SizeFull.x, w->SizeFull.y, w->Collapsed ? 1 : 0,
        w->Hidden ? 1 : 0, (unsigned)w->Flags );
}

// Check if window is outside viewport
bool isWindowOutsideViewport( const ImGuiWindow* w, const ImGuiViewport* vp )
{
    if ( !w || !vp )
        return false;

    const float wx0 = w->Pos.x;
    const float wy0 = w->Pos.y;
    const float wx1 = wx0 + w->SizeFull.x;
    const float wy1 = wy0 + w->SizeFull.y;

    const float vx0 = vp->Pos.x;
    const float vy0 = vp->Pos.y;
    const float vx1 = vx0 + vp->Size.x;
    const float vy1 = vy0 + vp->Size.y;

    return !( ( vx0 <= wx0 ) && ( vy0 <= wy0 ) && ( wx1 <= vx1 ) && ( wy1 <= vy1 ) );
}

// Identify dialog windows
bool isDialogWindow( const ImGuiWindow* w )
{
    if ( !w )
        return false;
    if ( w->Hidden )
        return false;
    if ( w->Flags & ImGuiWindowFlags_ChildWindow )
        return false;
    if ( w->Flags & ImGuiWindowFlags_Tooltip )
        return false;

    const char* name = w->Name;
    if ( !name || !name[0] )
        return false;

    bool pluginWindow = strstr( name, "#Window" ) != nullptr;
    bool customState = strstr( name, "##CustomStatePlugin" ) != nullptr;

    return pluginWindow || customState;
}

// Collect dialog windows from context
std::vector<ImGuiWindow*> collectDialogs( ImGuiContext* ctx )
{
    std::vector<ImGuiWindow*> out;
    if ( !ctx )
        return out;

    out.reserve( ctx->Windows.Size );
    for ( int i = 0; i < ctx->Windows.Size; ++i )
    {
        ImGuiWindow* w = ctx->Windows[i];
        logWindowInfo( "Inspect", w );
        if ( isDialogWindow( w ) )
            out.push_back( w );
    }
    return out;
}

// Save old positions for all dialogs
void saveOldPositions( const std::vector<ImGuiWindow*>& dialogs )
{
    g_oldPositions.clear();
    for ( auto* w : dialogs )
    {
        if ( w && w->Name )
        {
            g_oldPositions[w->Name] = w->Pos;
            logWindowInfo( "SavedPos", w );
        }
    }
}

// Move outside dialogs to main viewport
void repositionDialogs( const std::vector<ImGuiWindow*>& dialogs, const ImGuiViewport* mainVp )
{
    if ( !mainVp )
        return;

    const float padding = 8.0f;
    const float spacing = 6.0f;
    const float colGap = 12.0f;

    const ImVec2 vpPos = mainVp->Pos;
    const ImVec2 vpSize = mainVp->Size;

    float rightX = vpPos.x + vpSize.x - padding;
    float curX = rightX;
    float curY = vpPos.y + padding;

    for ( ImGuiWindow* w : dialogs )
    {
        if ( !w )
            continue;

        // Only reposition windows that are outside
        if ( !isWindowOutsideViewport( w, mainVp ) )
            continue;
        logWindowInfo( "BeforeMove", w );
        float h = w->SizeFull.y;

        if ( curY + h > vpPos.y + vpSize.y - padding )
        {
            curX -= ( w->SizeFull.x + colGap );
            curY = vpPos.y + padding;
        }

        ImVec2 newPos{ curX - w->SizeFull.x, curY };
        w->Collapsed = false;
        ImGui::SetWindowPos( w, newPos, ImGuiCond_Always );
        logWindowInfo( "AfterMove", w );

        curY += h + spacing;
    }
}

// Restore positions from global storage
void restorePositions( ImGuiContext* ctx )
{
    if ( !ctx )
        return;

    for ( int i = 0; i < ctx->Windows.Size; ++i )
    {
        ImGuiWindow* w = ctx->Windows[i];
        if ( !w || !w->Name )
            continue;
        logWindowInfo( "BeforeRestore", w );

        auto it = g_oldPositions.find( w->Name );
        if ( it != g_oldPositions.end() )
        {
            ImGui::SetWindowPos( w, it->second, ImGuiCond_Always );
            logWindowInfo( "AfterRestore", w );
        }
    }
}

} // namespace DialogsUtilities

// ============================================================================
// Plugin API
// ============================================================================

// Reset windows by calling utilities only
void ResetDialogsPositionPlugin::resetAllDialogsPositions()
{
    ImGuiContext* ctx = ImGui::GetCurrentContext();
    ImGuiViewport* mainVp = ImGui::GetMainViewport();
    if ( !ctx || !mainVp )
        return;

    // Collect all dialogs
    auto dialogs = DialogsUtilities::collectDialogs( ctx );

    // Save old positions (always rewrite)
    DialogsUtilities::saveOldPositions( dialogs );

    // Reposition only outside dialogs
    DialogsUtilities::repositionDialogs( dialogs, mainVp );
}

// Restore windows by calling utility only
void ResetDialogsPositionPlugin::restoreDialogsPositions()
{
    ImGuiContext* ctx = ImGui::GetCurrentContext();
    if ( !ctx )
        return;

    DialogsUtilities::restorePositions( ctx );
}

bool ResetDialogsPositionPlugin::onSmilePluginEnable_()
{
    MR::CommandLoop::appendCommand( [this]() { resetAllDialogsPositions(); } );

    return false;
}

MR_REGISTER_RIBBON_ITEM( ResetDialogsPositionPlugin )

std::string ResetDialogsPositionPlugin::disableReason_() const
{
    return {};
}
