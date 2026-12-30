#pragma once

#include "JsonReflections.h"

#include <optional>
#include <string>

namespace Utils
{

enum class CaseType
{
    Orthodontical, // PrintableModels // EK: rename to Orthodontic !!
    Retainer,
    Veneer,
    Nightguards,
    Braces,
    ModelPreparation,
    _count,
    Invalid,
};

// Type product works by, one revision may have: ModelPreparation is type of CMS case only
inline bool isProductCaseType( const CaseType type )
{
    return type == CaseType::Orthodontical || type == CaseType::Retainer || type == CaseType::Veneer ||
        type == CaseType::Nightguards || type == CaseType::Braces;
}

inline std::optional<CaseType> getCaseTypeByString( const std::string& strType )
{
    if ( strType.empty() )
        return {};

    if ( strType == "Orthodontic" || strType == "ORTHODONTIC" || strType == "Orthodontical" ||
         strType == "ORTHODONTICAL" )
        return CaseType::Orthodontical;

    if ( strType == "Retainer" || strType == "RETAINER" )
        return CaseType::Retainer;

    if ( strType == "Veneer" || strType == "VENEER" )
        return CaseType::Veneer;

    if ( strType == "Nightguards" || strType == "NIGHTGUARDS" )
        return CaseType::Nightguards;

    if ( strType == "Braces" || strType == "BRACES" )
        return CaseType::Braces;

    if ( strType == "ModelPreparation" || strType == "MODEL_PREPARATION" )
        return CaseType::ModelPreparation;

    return {};
}

inline std::string getStringByCaseType( const CaseType& type )
{
    switch ( type )
    {
    case CaseType::Orthodontical:
        return "Orthodontic";
    case CaseType::Retainer:
        return "Retainer";
    case CaseType::Veneer:
        return "Veneer";
    case CaseType::Nightguards:
        return "Nightguards";
    case CaseType::Braces:
        return "Braces";
    case CaseType::ModelPreparation:
        return "ModelPreparation";
    default:
        MR_UNREACHABLE
    };
}

inline std::string getStringByCaseTypeUpper( const CaseType& type )
{
    switch ( type )
    {
    case CaseType::Orthodontical:
        return "ORTHODONTIC";
    case CaseType::Retainer:
        return "RETAINER";
    case CaseType::Veneer:
        return "VENEER";
    case CaseType::Nightguards:
        return "NIGHTGUARDS";
    case CaseType::Braces:
        return "BRACES";
    case CaseType::ModelPreparation:
        return "MODEL_PREPARATION";
    default:
        MR_UNREACHABLE
    };
}

} // namespace Utils
