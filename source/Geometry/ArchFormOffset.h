#pragma once

#include "exports.h"

#include "ArchFormApproximation.h"

// The arch running a constant distance outside another one in its base plane, along its outer normal
class ArchFormOffset : public IArchForm
{
public:
    GEOMETRY_API ArchFormOffset( const std::shared_ptr<IArchForm>& baseArch, float offset );
    // a copy would share the base arch, so its shape edits would reach the original: use clone()
    ArchFormOffset( const ArchFormOffset& ) = delete;
    ArchFormOffset& operator=( const ArchFormOffset& ) = delete;

    // The arch this one runs outside; the shape edits of this one go there
    const std::shared_ptr<IArchForm>& getBaseArch() const { return baseArch_; }
    float getOffset() const { return offset_; }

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
    GEOMETRY_API virtual const std::vector<float> getControlsPoints( const int numberOfControls ) const override;
    GEOMETRY_API virtual int getOriginIndex( const int numberOfControls ) const override;
private:
    std::shared_ptr<IArchForm> baseArch_;
    float offset_ = 0.f;
};

// The base arch of an offset arch, or the arch itself when it is not an offset one
GEOMETRY_API std::shared_ptr<IArchForm> baseArchOf( const std::shared_ptr<IArchForm>& archForm );
// newBaseArch offset as archForm is offset from its base, or newBaseArch itself when archForm is not an offset arch
GEOMETRY_API std::shared_ptr<IArchForm> replaceBaseArch(
    const std::shared_ptr<IArchForm>& archForm, const std::shared_ptr<IArchForm>& newBaseArch );
