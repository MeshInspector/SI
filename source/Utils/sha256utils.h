#pragma once
#include "exports.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

UTILS_API std::optional<std::string> getSHA256File( const std::filesystem::path& path );

// Checks a file against the sha256 it is expected to have. Nothing to compare against is not a
// mismatch: an empty expectation means there is no answer to give
UTILS_API bool checksumMatches( const std::filesystem::path& path, const std::string& checksum );

UTILS_API std::optional<std::string> calculateSHA256( const void* const memoryContent, const size_t contentLength );
UTILS_API std::optional<std::string> calculateSHA256( const std::vector<std::byte>& content );

class SHA256Accumulator
{
public:
    UTILS_API SHA256Accumulator();
    UTILS_API ~SHA256Accumulator();
    UTILS_API bool init();
    UTILS_API bool addData( const void* const memoryContent, const size_t contentLength );

    UTILS_API std::optional<std::string> finalize();
private:
    struct ImplementationWrapper;
    std::unique_ptr<ImplementationWrapper> implPtr_;
};
