#ifndef EMSCRIPTEN

#include "RegisterShortcuts.h"

#include "InitialFinal.h"

#include "SmileInspectorCommonPlugins/ShortcutsCommands.h"

namespace Shortcuts
{

void registerShortcuts( const std::shared_ptr<Shortcuts::ShortcutManager>& shortcutManager )
{
    // register defaults shortcuts for all applications (SI, Viewer,...)
    registerDefaultShortcutCommands();

    registerShortcutCommand(
        "InitialFinal",
        []()
        {
            if ( InitialFinal::instance().isEnabled() )
                InitialFinal::instance().disable();
            else
                InitialFinal::instance().enable();
        } );

    for ( const auto& name : getUserShortcutNames() )
    {
        addUserShortcut( name, shortcutManager );
    }
}

} // namespace Shortcuts

#endif
