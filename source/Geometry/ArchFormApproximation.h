#pragma once

#include "exports.h"

#include "ArchPointOrdering.h"
#include "HuberLeastSquares.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRMatrix3.h"
#include "MRMesh/MRPlane3.h"
#include "MRMesh/MRVector2.h"
#include "MRMesh/MRVector3.h"

#include <functional>
#include <span>
#include <vector>

// any class implementing this interface must take into account that the increase of the arch parameter (scalar)
// [ IArchForm::getClosestPoint() ] must generally correspond to the increase of the Universal index of the teeth
// defining it.

// In other words, when iterating over DentealContainer, each subsequent tooth in the container (for a given jaw) must
// have a higher arch scalar value [ IArchForm::getClosestPoint() ] than the previous one.

// Default refinement limit of the arch-coordinate search, see IArchForm::getClosestPoint.
constexpr float cDefaultArchCoordTolerance = 1e-4f;

class IArchForm
{
public:
    enum class KeyPoint
    {
        Negative,
        Center,
        Positive
    };

    virtual ~IArchForm() = default;
    virtual std::shared_ptr<IArchForm> clone() const = 0;

    virtual std::shared_ptr<MR::Polyline3> buildPolyline( float step = 0.01f ) = 0;

    // For coord on arch t, compute corresponding point of arch
    virtual MR::Vector3f operator()( const float t ) const = 0;
    virtual bool operator==( const IArchForm& other ) const = 0;
    // For coord on arch t, compute tangent direction (normalized, pointing to the direction of t increase)
    virtual MR::Vector3f tangentNorm( const float t ) const = 0;
    // For coord on arch t, compute orthogonal direction (normalized, pointing away from the jaw mesh bbox center)
    virtual MR::Vector3f outerOrthoNorm( const float t ) const = 0;
    // Closest point on arch. The search refines the arch coordinate by successive tenfold
    // passes, so coordTolerance is how far it goes: every tenfold coarser value drops one whole
    // pass. The default resolves the coordinate to ~1e-4 of the arch, i.e. hundredths of a
    // millimetre; a caller that only needs to tell teeth apart can ask for much less.
    virtual float getClosestPoint(
        const MR::Vector3f& point, const float* limitAbs = nullptr,
        float coordTolerance = cDefaultArchCoordTolerance ) const = 0;
    // Arch base plane
    virtual MR::Plane3f getBasePlane() const = 0;
    virtual MR::Matrix3f getBasis() const = 0;

    // association between coord on arch t and real length
    virtual std::map<float, float> buildLengthMap(
        const float tStep = 0.01f, const bool reversed = false, const float start = -1.0f,
        const float stop = 1.0f ) const = 0;

    // point: -1 - negative point, 0 - center, 1 - positive point
    virtual void modifyArchKeypoint( const KeyPoint point, const MR::Vector3f& shift ) = 0;
    virtual void modifyArchShape( const float t, const MR::Vector3f& shift ) = 0;
    // apply transform to arch
    // the linear part turns the arch about its apex and b moves it; the editor sends a pure turn or a pure move
    virtual void applyTransform( const MR::AffineXf3f& xf ) = 0;
    // True when the arch fitted again through its own points gives itself back, so a tool can refit it until it holds
    virtual bool holdsItsPointsOnRefit() const { return false; }

    // control points for arch
    virtual const std::vector<float> getControlsPoints( const int numberOfControls ) const = 0;
    // index of origin point
    virtual int getOriginIndex( const int numberOfControls ) const = 0;
};

enum class ArchType
{
    Bezier3,
    BSpline,
    Polynomial4Symmetric,
    Polynomial4
};

struct ArchInputParams
{
    std::vector<MR::Vector3f> points;
    MR::Vector3f originPoint;
    MR::Vector3f facialDir;
    MR::Vector3f localOcclusialDir;
    MR::Vector3f crownsCenter;
};

struct DualArchInputParams
{
    std::vector<MR::Vector3f> pointsA;
    std::vector<MR::Vector3f> pointsB;
    MR::Vector3f facialDir;
    MR::Vector3f localOcclusialDir;
    // Set by the caller from the config; the default keeps this struct usable in tests as is.
    ArchPointOrdering ordering = ArchPointOrdering::ByPolarAngle;
    HuberFitParams polynomialFit; // how a polynomial arch is fitted; the other arches do not read it
};

// 2D arch basis derived from a DualArchInputParams. Shared by both arch implementations
// (BSpline + Bezier3) so they project, compute their basis origin and re-partition the
// same way.
struct ArchBasis2D
{
    MR::Plane3f plane;
    MR::Vector3f xDir; // lateral axis in the arch plane
    MR::Vector3f yDir; // back direction in the arch plane (= -facialDir projected)
    MR::Vector3f basisOrigin; // 3D origin on the plane: front midpoint of the two sides
    std::vector<MR::Vector2f> sideA2D; // 2D points with x < 0
    std::vector<MR::Vector2f> sideB2D; // 2D points with x >= 0
    ArchPointOrdering ordering = ArchPointOrdering::ByToothIndex; // as actually applied
};

GEOMETRY_API ArchBasis2D buildArchBasis2D( const DualArchInputParams& params );

struct ArchFormBezier3ShapeLimits
{
    // These parameters should be strictly less than one and strictly more than zero !!!
    float minKeyPointDistance = 0.001f;
    float x1MinPos = 0.001f; // x1MinPos * x3 <= x1
    float x1MaxPos = 0.999f; // x1 <= x1MaxPos * x3
    float y2MinPos = 0.001f; // y2MinPos * y3 <= y2
    float y2MaxPos = 0.999f; // y2 <= y2MaxPos * y3
};

GEOMETRY_API std::shared_ptr<IArchForm> createArch( ArchType type, const DualArchInputParams& params );

GEOMETRY_API std::shared_ptr<IArchForm> createBezier3Arch( const ArchInputParams& params );
GEOMETRY_API std::shared_ptr<IArchForm> createBezier3Arch( const DualArchInputParams& params );

class ArchFormBezier3 : public IArchForm
{
    static GEOMETRY_API ArchFormBezier3ShapeLimits limits_;
public:
    static void setGlobalLimits( const ArchFormBezier3ShapeLimits& limits ) { limits_ = limits; }

    ArchFormBezier3() = default;
    ArchFormBezier3( const ArchInputParams& params );
    ArchFormBezier3( const DualArchInputParams& params );

    // False when the fit produced non-finite control points; such an arch must not be used.
    bool isUsable() const;
    GEOMETRY_API virtual std::shared_ptr<IArchForm> clone() const override;
    GEOMETRY_API virtual std::shared_ptr<MR::Polyline3> buildPolyline( float step = 0.01f ) override;
    GEOMETRY_API virtual MR::Vector3f operator()( const float t ) const override;
    GEOMETRY_API virtual bool operator==( const IArchForm& other ) const override;
    GEOMETRY_API virtual MR::Vector3f tangentNorm( const float t ) const override;
    GEOMETRY_API virtual MR::Vector3f outerOrthoNorm( const float t ) const override;
    GEOMETRY_API virtual float getClosestPoint(
        const MR::Vector3f& point, const float* limitAbs = nullptr,
        float coordTolerance = cDefaultArchCoordTolerance ) const override;
    virtual MR::Plane3f getBasePlane() const override { return basePlane_; }
    virtual MR::Matrix3f getBasis() const override { return { xDir_, yDir_, basePlane_.n }; }

    GEOMETRY_API void setScaleY( float scaleFactor );

    GEOMETRY_API virtual std::map<float, float> buildLengthMap(
        const float tStep = 0.01f, const bool reversed = false, const float start = -1.0f,
        const float stop = 1.0f ) const override;
    GEOMETRY_API virtual void modifyArchKeypoint( const KeyPoint point, const MR::Vector3f& shift ) override;
    GEOMETRY_API virtual void modifyArchShape( const float t, const MR::Vector3f& shift ) override;
    GEOMETRY_API virtual void applyTransform( const MR::AffineXf3f& xf ) override;
    GEOMETRY_API virtual const std::vector<float> getControlsPoints( const int numberOfControls ) const override;
    GEOMETRY_API virtual int getOriginIndex( const int numberOfControls ) const override
    {
        return numberOfControls + 1;
    }
private:
    MR::Vector2f project_( const MR::Vector3f& point, const bool isVector = false ) const;
    MR::Vector3f project_( const MR::Vector2f& point, const bool isVector = false ) const;
    void setBezierPoints_( const bool isPositiveSide, const std::array<MR::Vector2f, 4>& points );
    MR::Vector2f point2D_( const float t ) const;
    std::span<const MR::Vector2f> getBezierPoints_( const float t ) const;

    std::vector<MR::Vector2f> bezierPoints_;
    float halfLength_ = 1.0f;
    MR::Vector3f xDir_; // mesial
    MR::Vector3f yDir_; // buccal
    MR::Plane3f basePlane_; // this plane store correct normal direction
    MR::Vector3f basisOrigin_;
public:
    MLHELPERS_REFLECTED(("ps", bezierPoints_) ("halfLength", halfLength_) ("xDir", xDir_) ("yDir", yDir_) ("basisOrigin", basisOrigin_) ("basePlane", basePlane_))
};

namespace ArchUtils
{

enum class MovementType
{
    Rotation = 1,
    Translation = 2,
    Complex = Rotation | Translation
};

inline constexpr int operator&( MovementType x, MovementType y )
{
    return static_cast<int>( x ) & static_cast<int>( y );
}

/*
 * Calculate transform for moving tooth to the arch and orient it by direction
 * archForm - arch form for teeth
 * archPoint - point on the arch
 * movement - type of movement (could by rotate only, translate only or cpmplex movement to rotate and translate)
 * transform - current transform of the tooth
 * direction - direction to orient tooth (will be placed parallel to arch)
 * point - point that will e placed on arch
 * pivotPoint - pivot point for rotation if it does not equal to point
 */
GEOMETRY_API MR::AffineXf3f moveToothToArch(
    const std::shared_ptr<IArchForm>& archForm, MovementType movement, const MR::AffineXf3f& transform,
    const MR::Vector3f& rotateAround, const MR::Vector3f& direction, const MR::Vector3f& point,
    const MR::Vector3f* pivotPoint = nullptr );

/*
 * Calculate transform for moving tooth from current arch to the new one
 * fromArch - current arch
 * toArch - new arch
 * transform - current transform
 * pointFrom - point on the current arch
 * pointTo - point on the target arch
 */
GEOMETRY_API MR::AffineXf3f moveFromArchToArch(
    const std::shared_ptr<IArchForm>& fromArch, const std::shared_ptr<IArchForm>& toArch,
    const MR::AffineXf3f& transform, float pointFrom, float pointTo );

using ArchFitter = std::function<std::shared_ptr<IArchForm>( const std::vector<MR::Vector3f>& points )>;
// The arch that holds its movable points: fitted through them, they are put on it and it is fitted again until it stays
GEOMETRY_API std::shared_ptr<IArchForm> fitArchHoldingPoints(
    std::vector<MR::Vector3f> points, const std::vector<bool>& movable, const ArchFitter& fitArch );

// Where Translate puts a point: onto the arch where it comes closest, moving the point inside the arch plane only
GEOMETRY_API MR::Vector3f putPointOnArch( const IArchForm& arch, const MR::Vector3f& point );

// The arch sampled every step of t over [start, stop], as a polyline
GEOMETRY_API std::shared_ptr<MR::Polyline3> buildArchPolyline(
    const IArchForm& arch, float step, float start = -1.f, float stop = 1.f );
// The handles of an arch that has no control points of its own: numberOfControls per side between the keypoints
GEOMETRY_API std::vector<float> uniformControlPoints( int numberOfControls );
GEOMETRY_API int uniformOriginIndex( int numberOfControls );

// (arch coordinate, index) of the points sorted along the arch; nothing when a point has no arch coordinate.
GEOMETRY_API std::optional<std::vector<std::pair<float, int>>> orderPointsAlongArch(
    const IArchForm& arch, const std::vector<MR::Vector3f>& points );

} // namespace ArchUtils
