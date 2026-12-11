#pragma once
#include "exports.h"

#include "MRMesh/MRBitSet.h"
#include "MRMesh/MRMesh.h"
#include "MRViewer/MRPalette.h"

#include <functional>
#include <map>
#include <optional>

namespace MR
{
class Palette;
class PointsToMeshProjector;
} // namespace MR

namespace Json
{
class Value;
}

namespace Coloring
{

class DistanceColorMap
{
public:
    BASICUTILS_API DistanceColorMap( const std::map<float, float>& distanceMap, const std::vector<MR::Color>& colors );
    BASICUTILS_API MR::Color operator()( const float x ) const;

    const std::map<float, float>& getDistanceMap() const { return distanceMap_; }
    MR::Palette& getPalette() { return palette_; };
    void setPaletteFilterType( MR::FilterType type ) { palette_.setFilterType( type ); }

    BASICUTILS_API void update(
        const std::map<float, float>& distanceMapconst, const int discretization, const std::string& filter,
        const std::vector<MR::Color>& colors, const int labelsDiscretization );
private:
    std::map<float, float> distanceMap_;
    MR::Palette palette_;
};

class IScansColoringComputer
{
public:
    IScansColoringComputer();
    virtual BASICUTILS_API void calculateColoring(
        const MR::Mesh& meshA, const MR::Mesh& meshB, MR::VertColors& colorsForA, MR::VertColors& colorsForB,
        const MR::AffineXf3f& meshATransform, const MR::AffineXf3f& meshBTransform ) = 0;
    BASICUTILS_API void updateSettings(
        const std::map<float, float>& points, const int discretization, const std::string& filter,
        const std::vector<MR::Color>& colors, int labelsDiscretization );
    // Distance at @p point of meshA (@p onA) or of meshB as colour shows it: mixed from coloured corners of its
    // triangle, their weights renormalized, as colour blends across it; none with no corner coloured. Not every
    // computer can say: those that cannot answer none
    virtual BASICUTILS_API std::optional<float> distanceAt(
        const MR::MeshTriPoint& point, const bool onA, const MR::Mesh& meshA, const MR::Mesh& meshB,
        const MR::AffineXf3f& meshATransform, const MR::AffineXf3f& meshBTransform ) const;
protected:
    std::map<float, float> points_ = { { -0.5f, 0.0f }, { 0.5f, 1.0f } };
    float searchLimit_ = 0.5f;
    float searchLimitSq_ = 0.25f;
public:
    std::shared_ptr<MR::Palette> palette_;
};

class ScansColoringComputerByMRProjector : public IScansColoringComputer
{
public:
    BASICUTILS_API ScansColoringComputerByMRProjector();
    BASICUTILS_API virtual void calculateColoring(
        const MR::Mesh& meshA, const MR::Mesh& meshB, MR::VertColors& colorsForA, MR::VertColors& colorsForB,
        const MR::AffineXf3f& meshATransform, const MR::AffineXf3f& meshBTransform ) override;
private:
    void processScan_(
        const std::shared_ptr<MR::PointsToMeshProjector>& projector, const MR::AffineXf3f& pointsTransform,
        const MR::AffineXf3f& oppositeMeshTransform, const MR::Mesh& coloredMesh, const MR::Mesh& oppositeMesh,
        MR::VertColors& colorsComputed );

    const std::shared_ptr<MR::PointsToMeshProjector> cpuProjectorOntoB_;
    const std::shared_ptr<MR::PointsToMeshProjector> cpuProjectorOntoA_;
};

class ScansColoringComputerBBoxOptimized : public IScansColoringComputer
{
public:
    // Bounding boxes for "open" (i.e. having a hole) meshes are extended,
    // so all points "above upper" mesh are inside it, and all points "below lower" mesh are inside it.
    // Usually, index A corresponds to Upper scans, and B to lower scans, but it is customisable.
    BASICUTILS_API ScansColoringComputerBBoxOptimized(
        const MR::Vector3f& worldBboxMinDeltaA, const MR::Vector3f& worldBboxMaxDeltaA,
        const MR::Vector3f& worldBboxMinDeltaB, const MR::Vector3f& worldBboxMaxDeltaB );
    BASICUTILS_API virtual void calculateColoring(
        const MR::Mesh& meshA, const MR::Mesh& meshB, MR::VertColors& colorsForA, MR::VertColors& colorsForB,
        const MR::AffineXf3f& meshATransform, const MR::AffineXf3f& meshBTransform ) override;
    BASICUTILS_API virtual std::optional<float> distanceAt(
        const MR::MeshTriPoint& point, const bool onA, const MR::Mesh& meshA, const MR::Mesh& meshB,
        const MR::AffineXf3f& meshATransform, const MR::AffineXf3f& meshBTransform ) const override;
private:
    // the opposite mesh as the points of the coloured one are tested against it
    struct Opposite
    {
        const MR::Mesh& mesh;
        MR::AffineXf3f pointsToMesh; // from the space of the coloured mesh
        MR::Box3f bbox;
        MR::Box3f bboxExtended;
    };
    Opposite opposite_(
        const MR::AffineXf3f& pointsTransform, const MR::AffineXf3f& oppositeMeshTransform,
        const MR::Mesh& oppositeMesh, const MR::Vector3f& minBboxDeltaOppositeMesh,
        const MR::Vector3f& maxBboxDeltaOppositeMesh ) const;
    // distance of @p localPoint of coloured mesh to @p opposite, when the point is coloured
    std::optional<float> coloredDistance_(
        const MR::Vector3f& localPoint, const MR::AffineXf3f& pointsTransform, const Opposite& opposite ) const;
    void processScan_(
        const MR::AffineXf3f& pointsTransform, const MR::AffineXf3f& oppositeMeshTransform, const MR::Mesh& coloredMesh,
        const MR::Mesh& oppositeMesh, const MR::Vector3f& minBboxDeltaOppositeMesh,
        const MR::Vector3f& maxBboxDeltaOppositeMesh, MR::VertColors& colorsComputed );

    const MR::Vector3f worldBboxMinDeltaA_;
    const MR::Vector3f worldBboxMaxDeltaA_;
    const MR::Vector3f worldBboxMinDeltaB_;
    const MR::Vector3f worldBboxMaxDeltaB_;
};

// A normal palette requires equal intervals in distance between all colors for correct display. The specificity of this
// task is that our upper limit of the acceptable interval differs (more in the case of veneers) from the lower one.
// Therefore, we generate a ColorMap from a larger number of colors than 3,  dividing a wider interval into several
// parts with a step equal to the lower interval.
// LIMITATION.The larger of the `float cMinDist`,  `float cMaxDist` values must be a strict multiple of the lower one.
BASICUTILS_API std::shared_ptr<Coloring::DistanceColorMap> prepareBalanced3ColorDistanceColorMap(
    float middleDistValue, float minDist, float maxDist, std::vector<MR::Color> colours );

// Create labels for Palette, from start to end point, and discretization number
BASICUTILS_API std::vector<MR::Palette::Label> createPaletteLabels(
    float startPoint, float endPoint, int labelsDiscretization );

// Value at @p point as colour shows it, for occlusograms alike: mixed from corners of its triangle @p valueAt gives a
// value for - the coloured ones - their weights renormalized, as colour blends across triangle; none with no such
// corner
BASICUTILS_API std::optional<float> blendColoredCorners(
    const MR::MeshTriPoint& point, const MR::MeshTopology& topology,
    const std::function<std::optional<float>( MR::VertId )>& valueAt );

} // namespace Coloring
