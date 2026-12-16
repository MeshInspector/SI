#pragma once
#include "exports.h"

#include "DentalGeometry/ColorizeGum.h"

#include <optional>

namespace Coloring
{

MR::Expected<MR::Image, std::string> getEnvironmentMapImage();

BASICUTILS_API bool isColorizeGingiva();
BASICUTILS_API void setColorizeGingiva( const std::shared_ptr<DataModel::JawPair>& jawPair, const bool on );

BASICUTILS_API ColorGumParams& getColorGumParamsRef();
BASICUTILS_API void resetColorGumParams();
// What a gingiva built now is coloured with, a copy for a worker to read; none while colouring is off
BASICUTILS_API std::optional<ColorGumParams> gingivaColoring();

BASICUTILS_API void colorizeGingiva(
    DataModel::DentalMeshObject& gingiva, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalContainer<MR::AffineXf3f>& transforms,
    const DentalBitset& rangeModified );

BASICUTILS_API void setGingivaColorMap(
    DataModel::DentalMeshObject& gingiva, MR::Vector<MR::UVCoord, MR::VertId> colorMap );

BASICUTILS_API void setGingivaColorDefault( DataModel::DentalMeshObject& gingiva );

// colorize gingiva with current teeth transforms
BASICUTILS_API void colorizeCurrentGingiva( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType );
BASICUTILS_API void setCurrentGingivaColorDefault(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType );

} // namespace Coloring
