#pragma once

#include "Geometry/exports.h"

#include "MRMesh/MRColor.h"
#include "MRMesh/MRDistanceMapParams.h"
#include "MRMesh/MRImage.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRVector.h"
#include "MRMesh/MRVector3.h"

#include <functional>
#include <vector>

namespace Geometry::MLSegmentation
{

GEOMETRY_API std::vector<MR::FaceBitSet> computePartRegions(
    const MR::Mesh& scan, const std::vector<MR::Mesh>& parts, int closeHops );

GEOMETRY_API MR::MeshToDistanceMapParams makeOcclusalProjection(
    const MR::Mesh& mesh, const MR::Vector3f& viewDir, const MR::Vector3f& up, const MR::Vector2i& resolution );

struct ProjectedScan
{
    MR::Image heightMap;
    MR::Vector<MR::FaceId, MR::PixelId> pixelFaces;
};

GEOMETRY_API ProjectedScan projectScanOcclusal( const MR::Mesh& mesh, const MR::MeshToDistanceMapParams& params );

GEOMETRY_API std::vector<MR::FaceBitSet> decodeLabelsToRegions(
    const MR::Mesh& mesh, const MR::Vector<MR::FaceId, MR::PixelId>& pixelFaces, const MR::Image& labels,
    const std::function<int( MR::Color )>& classify, int classCount );

} // namespace Geometry::MLSegmentation
