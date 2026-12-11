#pragma once
#include "exports.h"

namespace Shortcuts
{

class ShortcutManager;
VIEWERPLUGINS_API void registerShortcuts( const std::shared_ptr<Shortcuts::ShortcutManager>& shortcutManager );

} // namespace Shortcuts
