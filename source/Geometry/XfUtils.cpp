#include "XfUtils.h"

#include "MRMesh/MRAffineXf.h"
#include "MRMesh/MRMatrix3.h"
#include "MRMesh/MRVector2.h"

namespace XfUtils
{

MR::AffineXf3f worldToBasis(
    const MR::Vector3f& directionMapToY, const MR::Vector3f& directionMapToZ, const MR::Vector3f& basisOrigin )
{
    const auto directionMapToX = MR::cross( directionMapToY, directionMapToZ );
    MR::Matrix3f rotation;
    rotation[0] = directionMapToX;
    rotation[1] = directionMapToY;
    rotation[2] = directionMapToZ;
    rotation = rotation.transposed();
    return { rotation, basisOrigin };
}

bool isOrthonormal( const MR::Matrix3f& m )
{
    constexpr float eps = 1e-5f;

    float det = m.det();
    if ( abs( det - 1.f ) >= eps )
        return false;

    return ( m * m.transposed() - MR::Matrix3f() ).normSq() < eps;
}

MR::AffineXf3f toReferenceBasis( const MR::AffineXf3f& referenceBasis, const MR::AffineXf3f& xf )
{
    return referenceBasis.inverse() * xf * referenceBasis;
}

MR::AffineXf3f fromReferenceBasis(
    const MR::AffineXf3f& referenceBasis, const MR::AffineXf3f& xfRespectedToReferenceBasis )
{
    return referenceBasis * xfRespectedToReferenceBasis * referenceBasis.inverse();
}

MR::AffineXf3f getDeltaXf( const MR::AffineXf3f& targetXf, const MR::AffineXf3f& sourceXf )
{
    return sourceXf.inverse() * targetXf;
}

MR::AffineXf3f getDeltaXfInReferenceBasis(
    const MR::AffineXf3f& referenceBasis, const MR::AffineXf3f& targetXf, const MR::AffineXf3f& sourceXf )
{
    if ( sourceXf == targetXf )
        return MR::AffineXf3f{}; // not different

    return toReferenceBasis( referenceBasis, getDeltaXf( targetXf, sourceXf ) );
}

float findMinRotationAngle(
    const MR::AffineXf3f& referenceBasis, const MR::AffineXf3f& targetXf, const MR::AffineXf3f& sourceXf )
{
    return MR::Quaternionf( XfUtils::getDeltaXfInReferenceBasis( referenceBasis, targetXf, sourceXf ).A ).angle();
}

float findMinSignedRotationAngle(
    const MR::Vector3f& target, const MR::Vector3f& source, const MR::Vector3f& reference )
{
    const auto sourceTargetCross = cross( source, target );
    const float angleValue = std::atan2( sourceTargetCross.length(), dot( source, target ) );
    const float sign = dot( reference, sourceTargetCross ) < 0.0f ? -1.0f : 1.0f;
    return sign * angleValue;
}

MR::AffineXf3f addDeltaXfInReferenceBasisToXf(
    const MR::AffineXf3f& referenceBasis, const MR::AffineXf3f& deltaXfInReferenceBasis,
    const MR::AffineXf3f& sourceXf )
{
    return sourceXf * fromReferenceBasis( referenceBasis, deltaXfInReferenceBasis );
}

float angleSigned( const MR::Vector2f& A, const MR::Vector2f& B )
{
    return std::atan2( MR::cross( A, B ), MR::dot( A, B ) );
}

MR::AffineXf3f alignTwoBasis( const MR::AffineXf3f& origin, const MR::AffineXf3f& target )
{
    // TODO: check matrix A is a basis matrix
    return target * origin.inverse();
}

MR::AffineXf3f alignTwoOrtogonalVectors(
    const MR::Vector3f& originA, const MR::Vector3f& originB, const MR::Vector3f& targetA, const MR::Vector3f& targetB )
{
    // TODO: check vectors is perpendicular
    // TODO: check vectors is unity

    return alignTwoBasis( basisXfbyYZ( originA, originB ), basisXfbyYZ( targetA, targetB ) );
}

bool closeEnough( const MR::AffineXf3f& xf1, const MR::AffineXf3f& xf2, const float epsilon )
{
    // check A
    for ( int i = 0; i < 3; ++i )
    {
        for ( int j = 0; j < 3; ++j )
        {
            if ( std::abs( xf2.A[i][j] - xf1.A[i][j] ) > epsilon )
            {
                return false;
            }
        }
    }

    // check b
    for ( int i = 0; i < 3; ++i )
    {
        if ( std::abs( xf2.b[i] - xf1.b[i] ) > epsilon )
        {
            return false;
        }
    }
    return true;
}

void applyXf( MR::Contour3f& contour, const MR::AffineXf3f& xf )
{
    for ( auto& p : contour )
    {
        p = xf( p );
    }
}

void applyXf( MR::Contours3f& contours, const MR::AffineXf3f& xf )
{
    for ( auto& contour : contours )
    {
        applyXf( contour, xf );
    }
}

MR::Vector3f calculateScalingVectorFromXf( const MR::AffineXf3f& xf )
{
    // extract per-axis scale from the linear transformation matrix
    const MR::Vector3f ex = xf.A * MR::Vector3f::plusX();
    const MR::Vector3f ey = xf.A * MR::Vector3f::plusY();
    const MR::Vector3f ez = xf.A * MR::Vector3f::plusZ();
    return MR::Vector3f{ ex.length(), ey.length(), ez.length() };
}

MR::AffineXf3f slerp( const MR::AffineXf3f& xf0, const MR::AffineXf3f& xf1, float w, const MR::Vector3f& p )
{
    // SP:: possible optimization
    // if ( w == 1.f )
    // {
    //     return xf1;
    // }
    // else if ( w == 0.f )
    // {
    //     return xf0;
    // }

    w = std::clamp( w, 0.f, 1.f );

    //  Exact QR-based interpolation: A = Q * R_tri, where Q is orthogonal and R_tri is
    //  upper triangular (its diagonal is the per-axis scale, the entries above it are
    //  shear). Q is slerped as a rotation; R_tri is interpolated linearly element-wise.
    //  Because the decomposition is exact, at w=0 / w=1 we recover xf0.A / xf1.A
    //  bit-for-bit (no information is lost - unlike R*diag(s) decompositions which
    //  assume orthogonal columns and break for non-uniform world-space scaling or shear).
    //
    //  QR from MR::Matrix3 guarantees R_tri diagonals are non-negative, so det(Q) carries
    //  the sign of det(A). If A has negative determinant (reflection), det(Q) = -1 and a
    //  unit quaternion can't represent it - we fold that sign into column 0 of Q and row 0
    //  of R_tri (their product is unchanged) so Q becomes a proper rotation for slerp.
    auto qrOriented = []( const MR::Matrix3f& A )
    {
        auto qr = A.qr();
        if ( qr.q.det() < 0.0f )
        {
            qr.q.x.x = -qr.q.x.x;
            qr.q.y.x = -qr.q.y.x;
            qr.q.z.x = -qr.q.z.x;
            qr.r.x = -qr.r.x;
        }
        return qr;
    };

    const auto qr0 = qrOriented( xf0.A );
    const auto qr1 = qrOriented( xf1.A );

    const MR::Matrix3f Qw = MR::Quaternionf::slerp( qr0.q, qr1.q, w );
    const MR::Matrix3f Rw = ( 1.0f - w ) * qr0.r + w * qr1.r;
    const MR::Matrix3f Aw = Qw * Rw;

    return { Aw, ( 1.0f - w ) * xf0( p ) + w * xf1( p ) - Aw * p };
}

} // namespace XfUtils
