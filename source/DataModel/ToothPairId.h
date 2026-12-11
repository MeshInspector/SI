#pragma once

#include "ToothId.h"

#include "Utils/Reflection.h"

namespace DataModel
{

struct ToothPairId
{
    ToothID toothId;
    ToothID nextToothId;

    bool operator<( const ToothPairId& other ) const
    {
        return std::tie( toothId, nextToothId ) < std::tie( other.toothId, other.nextToothId );
    }

    bool operator==( const ToothPairId& other ) const = default;

    MLHELPERS_REFLECTED(("Tid", toothId)("NextTid", nextToothId))
};

} // namespace DataModel
