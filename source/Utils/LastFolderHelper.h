#pragma once
#include "exports.h"

#include <filesystem>

// Utils to remember and restore last used folders.
// When using openFileDialog() user can take and use hint for folder to browse.
// If application has several places where user opens something usually it is
// convenient to remember last folders separately for all those dialogs.
// One need to pass special key for that like "DialogForSelectingCatsForAppBackground"
namespace LastFolderHelper
{
// Empty if nothing saved
UTILS_API std::filesystem::path getLastFolder( const char key[] );
UTILS_API void setLastFolder( const char key[], const std::filesystem::path& lastFolder );
} // namespace LastFolderHelper
