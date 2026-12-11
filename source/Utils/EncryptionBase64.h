#pragma once
#include "exports.h"

#include "MRMesh/MRExpected.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace MLHelpers::Base64
{

// PADDING
// Base64 strings are sometimes padded with 1 or 2 `=`s to make the size a multiple of 4.
// The padding is mostly useless.
// The functions below DON'T write padding, and refuse to read it.

// Determines the size of the buffer needed to encode `srcSize` bytes.
// The size doesn't include padding.
[[nodiscard]] UTILS_API std::size_t encodeBufSize( std::size_t srcSize );

// Encodes `srcSize` bytes from `src` to base64, writing to `dest`.
// `dest` must point to at least `encodeBufSize( srcSize )` bytes.
// Doesn't write padding.
UTILS_API void encode( const std::uint8_t* src, size_t srcSize, char* dest );

// Determines the size of the buffer needed to decode `srcSize` bytes from `src`.
// Throws on failure.
// Expects `srcSize` to not include padding, see note at the beginning of this file.
[[nodiscard]] UTILS_API std::size_t decodeBufSize( std::size_t srcSize );

// Decodes `srcSize` base64 characters from `src`, writing to `dest`.
// `dest` must point to at least `decodeBufSize( srcSize )` bytes.
// Throws on failure.
// Expects `src` to not include padding, see note at the beginning of this file.
UTILS_API void decode( const char* src, std::size_t srcSize, std::uint8_t* dest );

// The two below take padding and report a bad input as an error instead of throwing: they are called on data
// that came over the network, and in the wasm build, built without exception support, a throw ends the process.

// base64url (RFC 4648 section 5) is base64 with '-' and '_' in place of '+' and '/'.
[[nodiscard]] UTILS_API MR::Expected<std::vector<std::uint8_t>> decodeBase64Url( std::string value );

// Returns the payload of a JWT, the part between the two dots, as it was before base64url encoding.
[[nodiscard]] UTILS_API MR::Expected<std::string> decodeJWT( const std::string& token );

} // namespace MLHelpers::Base64
