#pragma once
#include "exports.h"

#include <cstdint>
#include <filesystem>
#include <iosfwd>
#include <vector>

// Wrappers for LZMA compression/uncompression, the counterpart of Compression.h.

namespace MLHelpers::LzmaCompression
{

UTILS_API bool extractLzma( const std::filesystem::path& filename, std::vector<uint8_t>& output );

UTILS_API bool extractLzma( std::istream& is, std::vector<uint8_t>& output );

UTILS_API bool compressLzma( const std::vector<uint8_t>& input, std::ostream& os );

} // namespace MLHelpers::LzmaCompression
