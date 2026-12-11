#pragma once
#include "exports.h"

#include "DataModel/PrintableModel.h"

#include "MRMesh/MRMarkedContour.h"

namespace TrimlineExportUtils
{

// teethBasis: x - mesial, y - buccal, z - occlusal
DENTALGEOMETRY_API MR::Expected<std::vector<MR::MeshTriPoint>> makeMinimalTrimline(
    const DentalContainer<std::shared_ptr<MR::Mesh>>& teeth,
    const DentalContainer<MR::Matrix3f>& teethBasis, // x - mesial, y - buccal, z - occlusal
    const MR::Mesh& gingivaMesh, const MR::Mesh& gingivaWithTeethMesh, const float backSidePointVerticalShift,
    const MR::FaceBitSet& allowedRegion );

enum class POINT_COMPUTE_METHOD
{
    BLACK_TRIANGLES,
    DIRECTIONS
};

DENTALGEOMETRY_API MR::Expected<std::vector<MR::MeshTriPoint>> makeMinimalTrimlineFeaturedByGingivaTeethBoundary(
    const DentalContainer<std::shared_ptr<MR::Mesh>>& teeth,
    const DentalContainer<MR::Matrix3f>& teethBasis, // x - mesial, y - buccal, z - occlusal,
    const MR::Mesh& gingivaWithTeethMesh, const float backSidePointVerticalShift,
    const POINT_COMPUTE_METHOD pointsComputeMethod, const DentalContainer<std::optional<MR::FaceBitSet>>& crownParts,
    const MR::FaceBitSet& allowedRegion,
    const std::optional<DentalContainer<MR::FaceBitSet>>& precalculatedTeethFaces = {} );

DENTALGEOMETRY_API MR::Expected<std::vector<MR::MeshTriPoint>> makeMinimalTrimlineFeaturedByTeeth(
    const DentalContainer<std::shared_ptr<MR::Mesh>>& teeth,
    const DentalContainer<MR::Matrix3f>& teethBasis, // x - mesial, y - buccal, z - occlusal,
    const MR::Mesh& gingivaMesh, const MR::Mesh& gingivaWithTeethMesh, const float backSidePointVerticalShift,
    const DentalContainer<std::optional<MR::FaceBitSet>>& crownParts, const MR::FaceBitSet& allowedRegion );

DENTALGEOMETRY_API MR::Expected<std::vector<MR::MeshTriPoint>> makeMinimalTrimlineFeaturedByMarkedPrintableModel(
    const MR::Mesh& pmMesh, const float backSidePointVerticalShift, const DentalContainer<MR::FaceBitSet>& teethAreas,
    const MR::FaceBitSet fillersFaces, const DentalContainer<MR::Matrix3f>& teethBasis,
    const MR::FaceBitSet& allowedRegion );

DENTALGEOMETRY_API MR::Expected<std::vector<MR::MeshTriPoint>> makeParametrisedScallopedTrimline(
    const MR::Mesh& pmMesh, const float backSidePointVerticalShift, const DentalContainer<MR::FaceBitSet>& teethAreas,
    const MR::FaceBitSet& fillersFaces, const DentalContainer<MR::Matrix3f>& teethBasis,
    const DataModel::ScallopedTrimlineParams& trimlineParams, const MR::FaceBitSet& allowedRegion );

// Exported trimlines: may be in the 3d space, not only on mesh surface
DENTALGEOMETRY_API MR::MarkedContour3f makeExportedTrimlineBySpline(
    const MR::Contour3f& trimlineKeyPoints, const MR::Mesh& mesh, const MR::FaceBitSet& allowedRegion,
    const bool projectOntoMesh );
DENTALGEOMETRY_API MR::MarkedContour3f makeExportedTrimlineBySpline(
    const std::vector<MR::MeshTriPoint>& trimlineKeyVerts, const MR::Mesh& mesh, const MR::FaceBitSet& allowedRegion,
    const bool projectOntoMesh );
DENTALGEOMETRY_API MR::Expected<MR::Polyline3> makeExportedTrimlineBySurfacePath(
    const std::vector<MR::MeshTriPoint>& trimlineKeyVerts, const MR::Mesh& mesh );

// Compute trimline normals by projecting every point to the mesh surface
// and calculating an average normal for area arount the projection
DENTALGEOMETRY_API MR::Expected<MR::PointCloud> computeTrimlineNormals(
    const MR::Mesh& printableModel, const MR::Polyline3& trimline, const MR::FaceBitSet& allowedRegion,
    const int normalAveragingHops );

// Compute trimline normals by only projecting key points of the trimline
// and interpolating normals for points in between
DENTALGEOMETRY_API MR::Expected<MR::PointCloud> computeTrimlineNormalsWithInterpolation(
    const MR::Mesh& printableModel, const MR::MarkedContour3f& markedPolyline, const MR::FaceBitSet& allowedRegion,
    const int normalAveragingHops );

// Calculate and return valid region for trimline on PM
DENTALGEOMETRY_API MR::FaceBitSet getPrintableModelAllowedRegionForTrimline(
    const std::shared_ptr<DataModel::PrintableModel>& printableModel );

DENTALGEOMETRY_API void smoothContourNormalsMovingAverage( MR::PointCloud& contourWithNormals, int windowSize );

struct TrimlineNormalAngleLimits
{
    bool enabled = false;
    float minAngleDeg = 30.0f;
    float maxAngleDeg = 70.0f;

    bool operator==( const TrimlineNormalAngleLimits& other ) const = default;

    MLHELPERS_REFLECTED(
        ("Enabled", enabled)
        ("MinAngleDeg", minAngleDeg)
        ("MaxAngleDeg", maxAngleDeg)
    )
};

DENTALGEOMETRY_API void limitTrimlineNormalsByOcclusalDirection(
    MR::PointCloud& trimlineWithNormals, const MR::Vector3f& occlusalDirection,
    const TrimlineNormalAngleLimits& limits );

} // namespace TrimlineExportUtils
