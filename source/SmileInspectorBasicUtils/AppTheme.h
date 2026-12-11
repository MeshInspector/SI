#pragma once
#include "exports.h"

#include <filesystem>

// How the application looks from outside its own window: the colours it is painted with, and the
// marks the browser and the desktop show for it. Not MR::ColorTheme, which this one hands its
// result to.
namespace AppTheme
{

BASICUTILS_API void load();

// The icon the application is known by, from an svg: the tab of the browser. The desktop keeps the icon of the
// executable for now, the window and the taskbar alike.
BASICUTILS_API void setApplicationIcon( const std::filesystem::path& svgFile );

// The window takes the icon of the executable by its resource id, both sizes: Windows sets none on its own, and GLFW
// looks for a resource named GLFW_ICON, which ours is not. Nothing outside Windows.
typedef int IconID;
BASICUTILS_API void setWindowIcon( IconID iconId );

// The file of the square mark, the one an account replaces through the configuration service
inline constexpr char cLogoIcon[] = "logo.svg";

// The square mark: the account's once it has been downloaded, ours before that.
BASICUTILS_API std::filesystem::path iconFile();

} // namespace AppTheme
