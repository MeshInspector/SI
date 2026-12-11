#pragma once
#include "exports.h"

#include <string>

namespace Utils
{
namespace Random
{

// 8-4-4-4-12, base 36
UTILS_API std::string generateUuidStr();

} // namespace Random
} // namespace Utils
