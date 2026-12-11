#include "RegisterShortcuts.h"

#include "FinalPosPlugin.h"
#include "ManualFillersPlugin.h"
#include "SculptingPlugin.h"
#include "WorkflowPlugin.h"

#include "SmileInspectorCommonPlugins/ActiveJaw.h"
#include "SmileInspectorCommonPlugins/ShortcutsCommands.h"

namespace Shortcuts
{

static void callManualFillers( void ( ManualFillersPlugin::*method )() )
{
    if ( auto* plugin = ManualFillersPlugin::instance(); plugin && plugin->isActive() )
        ( plugin->*method )();
}

void registerShortcuts( const std::shared_ptr<Shortcuts::ShortcutManager>& shortcutManager )
{
    // register ribbon item shortcuts specific for application
#ifndef EMSCRIPTEN
    // Pressing Alt+N call double action for button "Next" in wasm (temporary disable this shortcut)
    registerShortcutRibbonItem( WorkflowPlugin::instance()->name() );
    // Pressing Ctrl+S call browser dialog for saving page as html in wasm (temporary disable this shortcut)
    registerShortcutRibbonItem( "Save" );
#endif
    registerShortcutRibbonItem( ActiveJaw::cMenuItemName );
    // register defaults shortcuts for all applications (SI, Viewer,...)
    registerDefaultShortcutCommands();

    // register shortcuts specific for SI application
    registerShortcutCommand(
        "EnableSculptTools",
        []()
        {
            auto sculptingPlugin = SculptingPlugin::instance();
            if ( sculptingPlugin && sculptingPlugin->isAvailable() )
                sculptingPlugin->action(); // switches on/off
        } );

    registerShortcutCommand( "SculptingFreeFormTool", [] {} );
    registerShortcutCommand( "SculptingSmoothTool", [] {} );
    registerShortcutCommand( "SculptingAddTool", [] {} );
    registerShortcutCommand( "SculptingRemoveTool", [] {} );
    registerShortcutCommand( "SculptingPatchTool", [] {} );

    registerShortcutCommand(
        "ManualFillerHideOtherFillers", [] { callManualFillers( &ManualFillersPlugin::toggleHideOtherFillers ); } );

    registerShortcutCommand(
        "ManualFillerHideCentralPlane", [] { callManualFillers( &ManualFillersPlugin::toggleRemoveCentralPlane ); } );

    registerShortcutCommand(
        "ManualFillerAddMode", [] { callManualFillers( &ManualFillersPlugin::switchToAddFillerMode ); } );

    for ( const auto& name : getUserShortcutNames() )
    {
        addUserShortcut( name, shortcutManager );
    }
}

} // namespace Shortcuts
