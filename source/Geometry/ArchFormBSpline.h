#pragma once

#include "exports.h"

#include "ArchFormApproximation.h"

class ArchFormBSpline : public IArchForm
{
public:
    ArchFormBSpline() = default;
    // Builds the spline from two anatomical halves of the arch (DentalContainer order
    // expected within each half: e.g. for upper jaw pointsA = FDI 17..11, pointsB = FDI 21..27).
    // The boundary between pointsA and pointsB defines the apex stitch and is preserved.
    GEOMETRY_API ArchFormBSpline( const DualArchInputParams& params, const int rank = 2 );

    // False when the point set was too small to build a spline; such an arch must not be used.
    GEOMETRY_API bool isUsable() const;

    GEOMETRY_API std::shared_ptr<IArchForm> clone() const override;
    GEOMETRY_API std::shared_ptr<MR::Polyline3> buildPolyline( float step = 0.01f ) override;

    GEOMETRY_API MR::Vector3f operator()( const float t ) const override;
    GEOMETRY_API bool operator==( const IArchForm& other ) const override;
    GEOMETRY_API MR::Vector3f tangentNorm( const float t ) const override;
    GEOMETRY_API MR::Vector3f outerOrthoNorm( const float t ) const override;
    GEOMETRY_API float getClosestPoint(
        const MR::Vector3f& point, const float* limitAbs = nullptr,
        float coordTolerance = cDefaultArchCoordTolerance ) const override;

    MR::Plane3f getBasePlane() const override { return MR::Plane3f::fromDirAndPt( zDir_, basisOrigin_ ); }
    MR::Matrix3f getBasis() const override { return { xDir_, yDir_, zDir_ }; }

    GEOMETRY_API std::map<float, float> buildLengthMap(
        const float tStep = 0.01f, const bool reversed = false, const float start = -1.0f,
        const float stop = 1.0f ) const override;

    GEOMETRY_API void modifyArchKeypoint( const KeyPoint point, const MR::Vector3f& shift ) override;
    GEOMETRY_API void modifyArchShape( const float t, const MR::Vector3f& shift ) override;
    GEOMETRY_API void applyTransform( const MR::AffineXf3f& xf ) override;

    GEOMETRY_API const std::vector<float> getControlsPoints( int numberOfControls ) const override;
    int getOriginIndex( const int ) const override { return originIndex_; }
private:
    int rank_;
    MR::Vector3f xDir_; // mesial
    MR::Vector3f yDir_; // buccal
    MR::Vector3f zDir_; // occlusal
    MR::Vector3f basisOrigin_;

    std::vector<MR::Vector2f> guidePoints_;
    float brokenLineLength_ = 0.f;
    std::set<float> uniqueNodes_;
    std::vector<float> nodes_;
    std::vector<float> controlsPoints_;

    float originCoord_ = 0.5f;
    int originIndex_ = 0;

    void initControls_();
    int getSegmentIndex_( const float t ) const;
    MR::Vector2f getFirstDerivative_( const float t ) const;
    float getSplineFirstDerivative_( const int rank, const int index, const float t ) const;
    float getSpline_( const int rank, const int index, const float t ) const;
    MR::Vector2f point2D_( const float t ) const;
    MR::Vector2f point2DEx_( const float t ) const;

    float externalT_( const float t ) const;
    float internalT_( const float t ) const;

    MR::Vector3f pointOnArch_( const float t ) const;
    float getClosestPoint_(
        const MR::Vector3f& point, const float* limitAbs = nullptr,
        float coordTolerance = cDefaultArchCoordTolerance ) const;

    // Diagnostics for trimline outerOrthoNorm misalignment at the arch apex (FDI 11/21).
    // Each method is gated on trace log level and skips its extra computation otherwise.
    void logConstructorDiagnostics_() const;
    void logTangent_(
        const float tExternal, const float tInternal, const MR::Vector2f& der, const MR::Vector3f& result ) const;
    void logOuter_(
        const float tExternal, const MR::Vector3f& zDirLocal, const MR::Vector3f& tangent,
        const MR::Vector3f& result ) const;
public:
    MLHELPERS_REFLECTED(("rank", rank_) ("xDir", xDir_) ("yDir", yDir_) ("zDir", zDir_) 
        ("basisOrigin", basisOrigin_) 
        ("guidePoints", guidePoints_)
        ("brokenLineLength", brokenLineLength_)
    ("uniqueNodes", uniqueNodes_)("nodes", nodes_)("controlsPoints", controlsPoints_)
        ("originCoord", originCoord_) ("originIndex", originIndex_)
    )
};

GEOMETRY_API std::shared_ptr<IArchForm> createBSplineArch( const DualArchInputParams& params );
