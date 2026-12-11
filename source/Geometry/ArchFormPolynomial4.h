#pragma once

#include "exports.h"

#include "ArchFormApproximation.h"

// The arch as a degree four polynomial over its lateral axis, each side running to its outermost tooth
class ArchFormPolynomial4 : public IArchForm
{
public:
    ArchFormPolynomial4() = default;
    GEOMETRY_API ArchFormPolynomial4( const DualArchInputParams& params, bool symmetric );

    // False when the teeth were too few for the powers fitted or the fit came out non-finite
    GEOMETRY_API bool isUsable() const;
    bool isSymmetric() const { return symmetric_; }

    GEOMETRY_API virtual std::shared_ptr<IArchForm> clone() const override;
    GEOMETRY_API virtual std::shared_ptr<MR::Polyline3> buildPolyline( float step = 0.01f ) override;
    GEOMETRY_API virtual MR::Vector3f operator()( const float t ) const override;
    GEOMETRY_API virtual bool operator==( const IArchForm& other ) const override;
    GEOMETRY_API virtual MR::Vector3f tangentNorm( const float t ) const override;
    GEOMETRY_API virtual MR::Vector3f outerOrthoNorm( const float t ) const override;
    GEOMETRY_API virtual float getClosestPoint(
        const MR::Vector3f& point, const float* limitAbs = nullptr,
        float coordTolerance = cDefaultArchCoordTolerance ) const override;
    GEOMETRY_API virtual MR::Plane3f getBasePlane() const override;
    GEOMETRY_API virtual MR::Matrix3f getBasis() const override;
    GEOMETRY_API virtual std::map<float, float> buildLengthMap(
        const float tStep = 0.01f, const bool reversed = false, const float start = -1.0f,
        const float stop = 1.0f ) const override;
    GEOMETRY_API virtual void modifyArchKeypoint( const KeyPoint point, const MR::Vector3f& shift ) override;
    GEOMETRY_API virtual void modifyArchShape( const float t, const MR::Vector3f& shift ) override;
    GEOMETRY_API virtual void applyTransform( const MR::AffineXf3f& xf ) override;
    bool holdsItsPointsOnRefit() const override { return true; }
    GEOMETRY_API virtual const std::vector<float> getControlsPoints( const int numberOfControls ) const override;
    GEOMETRY_API virtual int getOriginIndex( const int numberOfControls ) const override;
private:
    std::vector<int> powers_() const;
    bool fit_( const std::vector<MR::Vector2f>& archPoints, const HuberFitParams& fitParams );
    bool solveCoefficients_(
        const std::vector<MR::Vector2f>& archPoints, const HuberFitParams& fitParams, float* weightedResidualSq );
    bool setReaches_( const std::vector<MR::Vector2f>& archPoints );
    float valueAt_( float u ) const;
    float derivativeAt_( float u ) const;
    float sideReach_( float t ) const;
    float lateralAt_( float t ) const;
    float variableAt_( float lateral ) const;
    void liftHoldingPoints_( float u, float lift, const std::vector<float>& heldAt );
    MR::Vector2f velocity2D_( float t ) const;
    MR::Vector2f point2D_( float t ) const;
    MR::Vector2f tangent2D_( float t ) const;
    MR::Vector3f toSpace_( const MR::Vector2f& point ) const;
    MR::Vector2f toPlane_( const MR::Vector3f& point, bool isVector = false ) const;

    bool symmetric_ = false;
    std::array<float, 5> coefficients_{}; // of u^0 .. u^4, the odd ones zero when symmetric
    float halfSpan_ = 0.f; // the polynomial's scale, fixed by the fit: u = ( x - axisOffset_ ) / halfSpan_
    float axisOffset_ = 0.f; // where the axis of a symmetric arch crosses the lateral axis; zero when asymmetric
    float negativeReach_ = 0.f; // how far the polynomial runs from the axis to t = -1, the last lateral coordinate
    float positiveReach_ = 0.f; // the same for t = 1
    float negativeEndT_ = -1.f; // where the drawn arch and its handles end: the outermost tooth's foot on the ray
    float positiveEndT_ = 1.f;
    MR::Vector3f xDir_; // lateral
    MR::Vector3f yDir_; // distal
    MR::Vector3f zDir_; // occlusal, as the base plane normal of every arch: cross( yDir_, xDir_ )
    MR::Vector3f basisOrigin_;
public:
    MLHELPERS_REFLECTED( ( "symmetric", symmetric_ )( "coefficients", coefficients_ )( "halfSpan", halfSpan_ )(
        "axisOffset", axisOffset_ )( "negativeReach", negativeReach_ )( "positiveReach", positiveReach_ )(
        "negativeEndT", negativeEndT_ )( "positiveEndT", positiveEndT_ )( "xDir", xDir_ )( "yDir", yDir_ )(
        "zDir", zDir_ )( "basisOrigin", basisOrigin_ ) )
};

// The polynomial arch through the points, symmetric or not; empty when they are too few
GEOMETRY_API std::shared_ptr<IArchForm> createPolynomial4Arch( const DualArchInputParams& params, bool symmetric );
