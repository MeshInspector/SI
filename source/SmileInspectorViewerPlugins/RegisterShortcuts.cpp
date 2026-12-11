#include "RegisterShortcuts.h"

#include "SmileInspectorCommonPlugins/ShortcutsCommands.h"

namespace Shortcuts
{

void registerShortcuts( const std::shared_ptr<Shortcuts::ShortcutManager>& shortcutManager )
{
    // register defaults shortcuts for all applications (SI, Viewer,...)
    registerDefaultShortcutCommands();

    for ( const auto& name : getUserShortcutNames() )
    {
        addUserShortcut( name, shortcutManager );
    }
}

} // namespace Shortcuts
