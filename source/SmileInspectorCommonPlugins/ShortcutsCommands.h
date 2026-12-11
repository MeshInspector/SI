#pragma once
#include "exports.h"

#include "ShortcutManager.h"

using ShortcutCommands = std::unordered_map<std::string, std::function<void()>>;

COREPLUGINS_API const std::set<std::string>& getRibbonItemShortcutNames();
COREPLUGINS_API std::vector<std::string> getUserShortcutNames();
COREPLUGINS_API void addUserShortcut(
    const std::string& name, const std::shared_ptr<Shortcuts::ShortcutManager>& shortcutManager );
COREPLUGINS_API void registerDefaultShortcutCommands();
COREPLUGINS_API void registerShortcutCommand( const std::string& name, std::function<void()> command );
COREPLUGINS_API void registerShortcutRibbonItem( const std::string& ribbonItemName );
