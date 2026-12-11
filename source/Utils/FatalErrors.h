#pragma once

#include "exports.h"

#include "MRPch/MRFmt.h"

#include <concepts>
#include <exception>
#include <functional>
#include <string>
#include <string_view>

namespace MLHelpers
{
[[noreturn]] UTILS_API void fatalError( const std::string& message );
} // namespace MLHelpers
