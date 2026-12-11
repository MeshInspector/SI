#pragma once

enum class MergeType
{
    None = 0,
    Subtractive = -1,
    Additive = 1,

    Default = None
};

inline constexpr std::string toString( MergeType t )
{
    return std::string( magic_enum::enum_name( t ) );
}
