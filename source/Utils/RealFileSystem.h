#pragma once

#include "exports.h"

#include <functional>
#include <optional>
#include <string>

namespace RealFileSystem
{

UTILS_API void initRealFolder(
    const std::string& virtualFolderPath, const std::function<void()>& successCallback = nullptr,
    const std::function<void( const std::optional<std::string>& error )>& failureCallback = nullptr );
UTILS_API void saveToRealFolder(
    const std::string& virtualFolderFileName,
    const std::function<void( const std::optional<std::string>& error )>& callback = nullptr );
UTILS_API void readFromRealFolder(
    const std::string& virtualFolderFileName,
    const std::function<void( const std::optional<std::string>& error )>& callback = nullptr );
UTILS_API void deleteInRealFolder(
    const std::string& virtualFolderFileName,
    const std::function<void( const std::optional<std::string>& error )>& callback = nullptr );

} // namespace RealFileSystem
