#pragma once

#ifndef EMSCRIPTEN

#include "exports.h"

namespace Shortcuts
{

class ShortcutManager;
PATIENTVIEWERPLUGINS_API void registerShortcuts( const std::shared_ptr<Shortcuts::ShortcutManager>& shortcutManager );

} // namespace Shortcuts

#endif
