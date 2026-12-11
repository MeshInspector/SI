#pragma once
#include "exports.h"

class DentalBitset;
namespace DataModel
{
class DentalMeshObject;
}

struct ColorGumParams
{
    std::filesystem::path textureName;
    float distanceLimit = 6.f;
    float borderLimit = 1.f;
    float borderGradientMaxCoeff = 0.1f;
    float diffuseCoef = 0.25;
    bool beerLambertJaw = true;

    bool operator==( const ColorGumParams& ) const = default;

    MLHELPERS_REFLECTED( (textureName) ("DistanceLimit", distanceLimit) ("BorderLimit", borderLimit) ("UseBeerLambertJaw", beerLambertJaw) ("BeerLambertDiffuseCoef", diffuseCoef) )
};

DENTALGEOMETRY_API MR::Vector<MR::UVCoord, MR::VertId> getColorMap(
    const MR::Mesh& meshGum, const JawType jawType, const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& transforms, const DentalBitset& rangeModified,
    const MR::Vector<MR::UVCoord, MR::VertId>& uvMapSource, const ColorGumParams& params );
// For points without a built mesh; with previousTransforms, also recolours where the modified teeth stood before.
DENTALGEOMETRY_API MR::Vector<MR::UVCoord, MR::VertId> getColorMap(
    const MR::VertCoords& gumPoints, const MR::VertBitSet& gumVerts, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalContainer<MR::AffineXf3f>& transforms,
    const DentalBitset& rangeModified, const MR::Vector<MR::UVCoord, MR::VertId>& uvMapSource,
    const ColorGumParams& params, const DentalContainer<MR::AffineXf3f>* previousTransforms = nullptr );
// The same from the tooth meshes alone, so that a worker reads no tooth object.
DENTALGEOMETRY_API MR::Vector<MR::UVCoord, MR::VertId> getColorMap(
    const MR::VertCoords& gumPoints, const MR::VertBitSet& gumVerts, const JawType jawType,
    const DentalContainer<const MR::Mesh*>& toothMeshes, const DentalContainer<MR::AffineXf3f>& transforms,
    const DentalBitset& rangeModified, const MR::Vector<MR::UVCoord, MR::VertId>& uvMapSource,
    const ColorGumParams& params, const DentalContainer<MR::AffineXf3f>* previousTransforms = nullptr );
