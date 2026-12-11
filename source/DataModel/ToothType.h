#pragma once
#include "ToothId.h"

namespace DataModel
{

enum class ToothType
{
    Invalid,
    Incisor, // 1-2
    Canine, // 3
    Premolar, // 4-5
    Molar // 6-7-8
};

inline ToothType getToothType( const ToothID tid )
{
    assert( tid.isValid() );

    if ( tid.isIncisor() )
        return ToothType::Incisor;
    else if ( tid.isCanine() )
        return ToothType::Canine;
    else if ( tid.isPremolar() )
        return ToothType::Premolar;
    else if ( tid.isMolar() )
        return ToothType::Molar;
    return ToothType::Invalid;
}

} // namespace DataModel
