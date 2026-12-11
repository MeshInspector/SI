#pragma once
#include "exports.h"

#include "GenerateGingiva.h"

#include "DataModel/FakeGingiva.h"

namespace SI
{

// The generator's parameters of the fake gingiva on this base, its occlusal direction tilted by the bottom inclination.
DENTALGEOMETRY_API DentalUtils::GingivaGeneratorParams toGingivaGeneratorParams(
    const FakeGingivaGeneratorParams& from, const DataModel::GingivaBaseSettings& base );

// The jaw's own frame, which the gingiva is built in, written into its base.
DENTALGEOMETRY_API void setJawBasis(
    DataModel::GingivaBaseSettings& base, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType );

// Whether the occlusal and the facial direction of the base make a frame: neither zero nor parallel.
DENTALGEOMETRY_API bool hasValidBasis( const DataModel::GingivaBaseSettings& base );

// The base the jaw's gingiva stands on: the jaw's own, else the one its fake gingiva kept before, else the preset's.
DENTALGEOMETRY_API DataModel::GingivaBaseSettings getGingivaBaseOfJaw(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType );

// The occlusal direction of the base tilted by the bottom inclination: the axis the base is laid out along.
DENTALGEOMETRY_API MR::Vector3f tiltedOcclusalDirection( const DataModel::GingivaBaseSettings& base );

// The frame of the gingiva built on this base: the tilted occlusal, the facial made square to it, the origin.
DENTALGEOMETRY_API DataModel::GingivaBasis makeGingivaBasis( const DataModel::GingivaBaseSettings& base );

// The jaw's fake gingiva parameters, else the default preset; the base is the jaw's, from getGingivaBaseOfJaw.
DENTALGEOMETRY_API FakeGingivaGeneratorParams
getFakeGingivaParamsOfJaw( const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType );

// wrapper for MR::generateGingivaMesh
// EK: we don't want to subdivide bottom and check for self-intersections in run-time, only in Export
DENTALGEOMETRY_API MR::Expected<MR::Mesh> generateGingivaMeshAndPostprocess(
    const MR::Contours3f& marginGrids, const DentalUtils::GingivaGeneratorParams& mrParams,
    const FakeGingivaGeneratorParams& params, const DataModel::GingivaBaseSettings& base, const bool isRealTime,
    const std::shared_ptr<IArchForm>& archForm = nullptr );

DENTALGEOMETRY_API DentalContainer<MR::Contour3f> calculateMargins(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth );

DENTALGEOMETRY_API MR::Expected<DataModel::GingivaResult> generateFakeGingivaMesh(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<MR::Contour3f>& initMargins, const FakeGingivaGeneratorParams& params,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, const bool isRealTime );

} // namespace SI
