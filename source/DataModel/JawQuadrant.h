#pragma once
#include "magic_enum/magic_enum.hpp"

#include <array>

// value in this enum must be as a first digit for consequent ToothID in FDI.
enum class JawQuadrant
{
    UpperRight = 1,
    UpperLeft = 2,
    LowerLeft = 3,
    LowerRight = 4
};

inline constexpr std::string toString( JawQuadrant quadrant )
{
    return std::string( magic_enum::enum_name( quadrant ) );
}

namespace DataModel
{
constexpr std::array allQuadrants = {
    JawQuadrant::UpperRight, JawQuadrant::UpperLeft, JawQuadrant::LowerLeft, JawQuadrant::LowerRight };
constexpr std::array upperQuadrants = { JawQuadrant::UpperRight, JawQuadrant::UpperLeft };
constexpr std::array lowerQuadrants = { JawQuadrant::LowerLeft, JawQuadrant::LowerRight };
} // namespace DataModel
