#pragma once
#include "exports.h"

#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRQuaternion.h"

namespace XfUtils
{

// get transform from world coordinates to basis with map Z axis to directionMapToZ, Y axis to directionMapToY
[[nodiscard]] GEOMETRY_API MR::AffineXf3f worldToBasis(
    const MR::Vector3f& directionMapToY, const MR::Vector3f& directionMapToZ, const MR::Vector3f& basisOrigin );

// Check is given matrix orthonormal within eps.
GEOMETRY_API bool isOrthonormal( const MR::Matrix3f& m );

// OrthoNormalize matrix
template <typename T>
[[nodiscard]] MR::Matrix3<T> matrixOrthoNormalize( const MR::Matrix3<T>& A )
{
    auto a = MR::orthonormalized( A );
    assert( isOrthonormal( A ) );
    return a;
}

// OrthoNormalize A matrix in xf
template <typename T>
[[nodiscard]] MR::AffineXf3<T> xfOrthoNormalize( const MR::AffineXf3<T>& xf )
{
    auto a = matrixOrthoNormalize( xf.A );
    return MR::AffineXf3<T>( a, xf.b );
}

// decompose transform respect to basis (change basis from identity to new reference basis)
[[nodiscard]] GEOMETRY_API MR::AffineXf3f toReferenceBasis(
    const MR::AffineXf3f& referenceBasis, const MR::AffineXf3f& xf );
// reverse transform (change basis to identity basis)
[[nodiscard]] GEOMETRY_API MR::AffineXf3f fromReferenceBasis(
    const MR::AffineXf3f& referenceBasis, const MR::AffineXf3f& xfRespectedToReferenceBasis );

// return difference (delta) between targetXf and sourceXf
[[nodiscard]] GEOMETRY_API MR::AffineXf3f getDeltaXf( const MR::AffineXf3f& targetXf, const MR::AffineXf3f& sourceXf );
// return delta transform in reference basis, targetXf and sourceXf in identity basis
[[nodiscard]] GEOMETRY_API MR::AffineXf3f getDeltaXfInReferenceBasis(
    const MR::AffineXf3f& referenceBasis, const MR::AffineXf3f& targetXf, const MR::AffineXf3f& sourceXf );
// return minimal angle of rotation between 2 Xfs
[[nodiscard]] GEOMETRY_API float findMinRotationAngle(
    const MR::AffineXf3f& referenceBasis, const MR::AffineXf3f& targetXf, const MR::AffineXf3f& sourceXf );
// returns the minimal signed angle (in radians) to rotate `source` to `target` around `reference` axis.
[[nodiscard]] GEOMETRY_API float findMinSignedRotationAngle(
    const MR::Vector3f& target, const MR::Vector3f& source, const MR::Vector3f& reference );
// add delta xf in reference basis to source xf in identity basis, return target xf
[[nodiscard]] GEOMETRY_API MR::AffineXf3f addDeltaXfInReferenceBasisToXf(
    const MR::AffineXf3f& referenceBasis, const MR::AffineXf3f& deltaXfInReferenceBasis,
    const MR::AffineXf3f& sourceXf );

constexpr MR::Vector3f cross( const MR::Vector3f& a, const MR::Vector3f& b )
{
    return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x };
}

constexpr MR::Matrix3f basisMatrixByYZ( const MR::Vector3f& Y, const MR::Vector3f& Z )
{
    return MR::Matrix3f( cross( Y, Z ), Y, Z );
}

constexpr MR::AffineXf3f basisXfbyYZ( const MR::Vector3f& Y, const MR::Vector3f& Z )
{
    return MR::AffineXf3f::linear( basisMatrixByYZ( Y, Z ).transposed() );
}

GEOMETRY_API float angleSigned( const MR::Vector2f& A, const MR::Vector2f& B );

// return Xf transformation for align two orthonormal basis. For most of cases better use `alignTwoOrtogonalVectors` or
// be sure that given Xf is a basis ( i.e. matrix A is transposed ).
GEOMETRY_API MR::AffineXf3f alignTwoBasis( const MR::AffineXf3f& origin, const MR::AffineXf3f& target );

// return Xf rotational transformation for align two unity and orthogonal vectors in original position with another two
// unity and orthogonal vectors
GEOMETRY_API MR::AffineXf3f alignTwoOrtogonalVectors(
    const MR::Vector3f& originA, const MR::Vector3f& originB, const MR::Vector3f& targetA,
    const MR::Vector3f& targetB );

// fuzzy compare of two xfs, element-wise
GEOMETRY_API bool closeEnough( const MR::AffineXf3f& xf1, const MR::AffineXf3f& xf2, const float epsilon );

// apply xf to contours
GEOMETRY_API void applyXf( MR::Contour3f& contour, const MR::AffineXf3f& xf );
GEOMETRY_API void applyXf( MR::Contours3f& contours, const MR::AffineXf3f& xf );

GEOMETRY_API MR::Vector3f calculateScalingVectorFromXf( const MR::AffineXf3f& xf );

GEOMETRY_API MR::AffineXf3f slerp(
    const MR::AffineXf3f& xf0, const MR::AffineXf3f& xf1, float w, const MR::Vector3f& p = {} );

} // namespace XfUtils
