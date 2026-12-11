#pragma once
#include "exports.h"

#include "JawType.h"

#include "Utils/PlatformDepended.h"

#include <string>

// A stage of one jaw: what the per-stage objects of a case are keyed by.
struct StageAndJaw
{
    int stageIndex = -1;
    JawType jawType = JawType::Unknown;
    bool operator<( const StageAndJaw& other ) const
    {
        return stageIndex == other.stageIndex ? jawType < other.jawType : stageIndex < other.stageIndex;
    }

    bool operator==( const StageAndJaw& other ) const = default;
};

DATAMODEL_API std::string toString( const StageAndJaw& sj );

namespace std
{
template <>
struct hash<StageAndJaw>
{
    std::size_t operator()( const StageAndJaw& sj ) const
    {
        std::size_t h1 = std::hash<int>{}( sj.stageIndex );
        std::size_t h2 = std::hash<std::underlying_type<JawType>::type>{}(
            static_cast<std::underlying_type<JawType>::type>( sj.jawType ) );
        return Utils::Platform::combineHash( h1, h2 );
    }
};
} // namespace std
