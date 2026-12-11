#pragma once
#include "exports.h"

#include "MRMesh/MRExpected.h"

#include <json/forwards.h>

#include <filesystem>

namespace Utils
{
namespace FileIO
{

UTILS_API bool saveJsonToFile( const Json::Value& jsonValue, const std::filesystem::path& filePath );
UTILS_API bool saveUTF8JsonToFile( const Json::Value& jsonValue, const std::filesystem::path& filePath );
UTILS_API MR::Expected<Json::Value> loadJsonFromFile( const std::filesystem::path& filePath );

// returns false on error
UTILS_API bool saveTextToFile( const std::string& text, const std::filesystem::path& filePath );

// returns false on error
UTILS_API bool copyFile(
    const std::filesystem::path& sourceFile, const std::filesystem::path& destFile,
    std::filesystem::copy_options options = std::filesystem::copy_options::none );

} // namespace FileIO
} // namespace Utils
