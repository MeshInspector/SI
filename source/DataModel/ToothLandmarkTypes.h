#pragma once
#include "ToothType.h"

#include "magic_enum/magic_enum.hpp"

#include <map>
#include <set>
#include <string>
#include <unordered_map>

namespace DataModel
{

template <typename E>
constexpr size_t toothLandmarksEnumCount()
{
    return static_cast<size_t>( E::_count );
}

enum class ToothLandmarkAxis : size_t
{
    FACC, // Facial axis of clinical crown
    AXR, // Root axis
    AXM, // Mesiodistal axis
    AXV, // Vestibular axis
    AXC, // Axis of anatomic crown
    CLN, // Contact line normal

    _count [[maybe_unused]]
};

inline const std::unordered_map<ToothLandmarkAxis, std::string> toothLandmarkAxisToMeaningMap{
    { ToothLandmarkAxis::FACC, "Facial axis of clinical crown" },
    { ToothLandmarkAxis::AXR, "Root axis" },
    { ToothLandmarkAxis::AXM, "Mesiodistal axis" },
    { ToothLandmarkAxis::AXV, "Vestibular axis" },
    { ToothLandmarkAxis::AXC, "Axis of anatomic crown" },
    { ToothLandmarkAxis::CLN, "Contact line normal" } };

inline constexpr std::string toString( ToothLandmarkAxis a )
{
    return std::string( magic_enum::enum_name( a ) );
}

enum class ToothLandmarkPoint : size_t
{
    // all
    CRE, // Center of resistance
    RAP, // Root apex point
    GMP, // Gingival margin point
    GCP, // Gingival center point
    MIP, // Mesial interproximal point
    DIP, // Distal interproximal point
    CMP, // Contact midpoint
    IPT, // Incisal point

    // incisor
    IEP, // Incisal edge point

    // canine
    CTP, // Cusp tip point

    // premolar
    BCT, // Buccal cusp tip
    LCT, // Lingual cusp tip

    // molar
    DCT, // Distal cusp tip
    DBC, // Distobuccal cusp
    DLC, // Distolingual cusp
    MBC, // Mesiobuccal cusp
    MLC, // Mesiolingual cusp

    _count [[maybe_unused]],
    INVALID // default
};

inline const std::unordered_map<ToothLandmarkPoint, std::string> toothLandmarkPointToMeaningMap = {
    { ToothLandmarkPoint::CRE, "Center of resistance" },
    { ToothLandmarkPoint::RAP, "Root apex point" },
    { ToothLandmarkPoint::GMP, "Gingival margin point" },
    { ToothLandmarkPoint::GCP, "Gingival center point" },
    { ToothLandmarkPoint::MIP, "Mesial interproximal point" },
    { ToothLandmarkPoint::DIP, "Distal interproximal point" },
    { ToothLandmarkPoint::CMP, "Contact midpoint" },
    { ToothLandmarkPoint::IPT, "Incisal point" },
    { ToothLandmarkPoint::IEP, "Incisal edge point" },
    { ToothLandmarkPoint::CTP, "Cusp tip point" },
    { ToothLandmarkPoint::BCT, "Buccal cusp tip" },
    { ToothLandmarkPoint::LCT, "Lingual cusp tip" },
    { ToothLandmarkPoint::DCT, "Distal cusp tip" },
    { ToothLandmarkPoint::DBC, "Distobuccal cusp" },
    { ToothLandmarkPoint::DLC, "Distolingual cusp" },
    { ToothLandmarkPoint::MBC, "Mesiobuccal cusp" },
    { ToothLandmarkPoint::MLC, "Mesiolingual cusp" },
};

inline constexpr std::string toString( ToothLandmarkPoint p )
{
    return std::string( magic_enum::enum_name( p ) );
}

// the other ones have to be calculated automatically
inline const std::set<ToothLandmarkPoint> toothLandmarkPointsToPlaceManually = {
    ToothLandmarkPoint::MIP, ToothLandmarkPoint::DIP, ToothLandmarkPoint::IEP, ToothLandmarkPoint::CTP,
    ToothLandmarkPoint::BCT, ToothLandmarkPoint::LCT, ToothLandmarkPoint::DCT, ToothLandmarkPoint::DBC,
    ToothLandmarkPoint::DLC, ToothLandmarkPoint::MBC, ToothLandmarkPoint::MLC };

inline const std::map<ToothType, std::set<ToothLandmarkPoint>> toothTypeToAllowedLandmarkPoints = {
    { ToothType::Invalid, {} },
    { ToothType::Incisor,
      { ToothLandmarkPoint::CRE, ToothLandmarkPoint::RAP, ToothLandmarkPoint::GMP, ToothLandmarkPoint::GCP,
        ToothLandmarkPoint::MIP, ToothLandmarkPoint::DIP, ToothLandmarkPoint::CMP, ToothLandmarkPoint::IPT,
        ToothLandmarkPoint::IEP } },
    { ToothType::Canine,
      { ToothLandmarkPoint::CRE, ToothLandmarkPoint::RAP, ToothLandmarkPoint::GMP, ToothLandmarkPoint::GCP,
        ToothLandmarkPoint::MIP, ToothLandmarkPoint::DIP, ToothLandmarkPoint::CMP, ToothLandmarkPoint::IPT,
        ToothLandmarkPoint::CTP } },
    { ToothType::Premolar,
      { ToothLandmarkPoint::CRE, ToothLandmarkPoint::RAP, ToothLandmarkPoint::GMP, ToothLandmarkPoint::GCP,
        ToothLandmarkPoint::MIP, ToothLandmarkPoint::DIP, ToothLandmarkPoint::CMP, ToothLandmarkPoint::IPT,
        ToothLandmarkPoint::BCT, ToothLandmarkPoint::LCT } },
    { ToothType::Molar,
      { ToothLandmarkPoint::CRE, ToothLandmarkPoint::RAP, ToothLandmarkPoint::GMP, ToothLandmarkPoint::GCP,
        ToothLandmarkPoint::MIP, ToothLandmarkPoint::DIP, ToothLandmarkPoint::CMP, ToothLandmarkPoint::IPT,
        ToothLandmarkPoint::DCT, ToothLandmarkPoint::DBC, ToothLandmarkPoint::DLC, ToothLandmarkPoint::MBC,
        ToothLandmarkPoint::MLC } } };

} // namespace DataModel
