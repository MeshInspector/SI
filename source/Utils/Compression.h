#pragma once
#include "exports.h"

#include <cstddef>
#include <cstdint>

// Wrappers for ZLIB compression/uncompression.

namespace MLHelpers::ZlibCompression
{

enum class Mode
{
    zlib,
    gzip,
};

// Returns the max buffer size that could be necessary to compress `srcSize` bytes.
// Throws if `srcSize` is too large.
[[nodiscard]] UTILS_API std::size_t compressMaxBufSize( std::size_t srcSize, Mode mode = Mode::zlib );

// Compresses `srcSize` bytes from `src` and writes them to `dest`.
// `dest` must point to at least `compressMaxBufSize( dest )` bytes.
// Returns the number of bytes written, which be less or equal to `compressMaxBufSize( dest )`.
// You must save this number somewhere, since it's necessary for uncompressing the data.
// Throws on failure.
[[nodiscard]] UTILS_API std::size_t compress(
    const std::uint8_t* src, std::size_t srcSize, std::uint8_t* dest, Mode mode = Mode::zlib );

// Uncompresses `srcSize` bytes from `src`, and writes `destSize` bytes to `dest`.
// `destSize` must exactly match the value previously returned by `compress`.
// Throws on failure.
// Throws if `destSize` doesn't match the value returned by `compress`.
// Assumes `mode == zlib`. Decompressing gzip is not supported yet, but should be easy to add.
UTILS_API void uncompress( const std::uint8_t* src, std::size_t srcSize, std::uint8_t* dest, std::size_t destSize );

} // namespace MLHelpers::ZlibCompression
