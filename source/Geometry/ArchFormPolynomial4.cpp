#include "ArchFormPolynomial4.h"

#include "ArchLengthMap.h"
#include "HuberLeastSquares.h"

#include "Utils/Logs.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRPch/MREigen.h"

namespace
{

constexpr int cPolynomialDegree = 4;
constexpr float cMinHalfSpanMm = 1.f;
// a pivot of the normal equations this small against the largest means the lateral coordinates do not span the powers
constexpr float cDegeneratePivotRatio = 1e-6f;
// the axis of a symmetric arch is looked for this far from the incisors' midpoint, as a fraction of the half span
constexpr float cAxisSearchSpanFraction = 0.25f;
constexpr float cAxisSearchToleranceMm = 0.01f;

float integerPower( const float base, const int exponent )
{
    float power = 1.f;
    for ( int i = 0; i < exponent; ++i )
        power *= base;
    return power;
}

} // namespace

std::shared_ptr<IArchForm> createPolynomial4Arch( const DualArchInputParams& params, const bool symmetric )
{
    auto arch = std::make_shared<ArchFormPolynomial4>( params, symmetric );
    if ( !arch->isUsable() )
        return {};
    return arch;
}

ArchFormPolynomial4::ArchFormPolynomial4( const DualArchInputParams& params, const bool symmetric )
  : symmetric_( symmetric )
{
    if ( params.pointsA.empty() && params.pointsB.empty() )
        return;

    const auto basis = buildArchBasis2D( params );
    xDir_ = basis.xDir;
    yDir_ = basis.yDir;
    zDir_ = basis.plane.n.normalized();
    basisOrigin_ = basis.basisOrigin;

    std::vector<MR::Vector2f> archPoints = basis.sideA2D;
    archPoints.insert( archPoints.end(), basis.sideB2D.begin(), basis.sideB2D.end() );
    if ( !fit_( archPoints, params.polynomialFit ) )
        halfSpan_ = 0.f;
}

bool ArchFormPolynomial4::isUsable() const
{
    if ( halfSpan_ <= 0.f )
        return false;
    for ( const float coefficient : coefficients_ )
        if ( !std::isfinite( coefficient ) )
            return false;
    return true;
}

std::vector<int> ArchFormPolynomial4::powers_() const
{
    if ( symmetric_ )
        return { 0, 2, 4 };
    return { 0, 1, 2, 3, 4 };
}

bool ArchFormPolynomial4::fit_( const std::vector<MR::Vector2f>& archPoints, const HuberFitParams& fitParams )
{
    const int pointCount = int( archPoints.size() );
    if ( pointCount < int( powers_().size() ) )
    {
        Logs::warn( "ArchFormPolynomial4: not enough points {} (required {})", pointCount, powers_().size() );
        return false;
    }
    axisOffset_ = 0.f;
    halfSpan_ = 0.f;
    for ( const auto& point : archPoints )
        halfSpan_ = std::max( halfSpan_, std::abs( point.x ) );
    if ( halfSpan_ < cMinHalfSpanMm )
    {
        Logs::warn( "ArchFormPolynomial4: the points span {} mm laterally, too little for an arch", halfSpan_ );
        return false;
    }
    if ( !symmetric_ )
        return solveCoefficients_( archPoints, fitParams, nullptr ) && setReaches_( archPoints );

    // the axis of a symmetric arch is where the fit is best, not the midpoint of two incisors: a golden section
    const float goldenRatio = ( std::sqrt( 5.f ) - 1.f ) / 2.f;
    float low = -halfSpan_ * cAxisSearchSpanFraction;
    float high = halfSpan_ * cAxisSearchSpanFraction;
    float lowProbe = high - goldenRatio * ( high - low );
    float highProbe = low + goldenRatio * ( high - low );
    float lowProbeResidualSq = 0.f;
    float highProbeResidualSq = 0.f;
    axisOffset_ = lowProbe;
    if ( !solveCoefficients_( archPoints, fitParams, &lowProbeResidualSq ) )
        return false;
    axisOffset_ = highProbe;
    if ( !solveCoefficients_( archPoints, fitParams, &highProbeResidualSq ) )
        return false;
    while ( high - low > cAxisSearchToleranceMm )
    {
        if ( lowProbeResidualSq < highProbeResidualSq )
        {
            high = highProbe;
            highProbe = lowProbe;
            highProbeResidualSq = lowProbeResidualSq;
            lowProbe = high - goldenRatio * ( high - low );
            axisOffset_ = lowProbe;
            if ( !solveCoefficients_( archPoints, fitParams, &lowProbeResidualSq ) )
                return false;
        }
        else
        {
            low = lowProbe;
            lowProbe = highProbe;
            lowProbeResidualSq = highProbeResidualSq;
            highProbe = low + goldenRatio * ( high - low );
            axisOffset_ = highProbe;
            if ( !solveCoefficients_( archPoints, fitParams, &highProbeResidualSq ) )
                return false;
        }
    }
    axisOffset_ = 0.5f * ( low + high );
    if ( std::abs( axisOffset_ ) >= cAxisSearchSpanFraction * halfSpan_ - cAxisSearchToleranceMm )
        Logs::warn( "ArchFormPolynomial4: the axis of the symmetric arch ran to the edge of its search window" );
    halfSpan_ = 0.f;
    for ( const auto& point : archPoints )
        halfSpan_ = std::max( halfSpan_, std::abs( point.x - axisOffset_ ) );
    return solveCoefficients_( archPoints, fitParams, nullptr ) && setReaches_( archPoints );
}

bool ArchFormPolynomial4::setReaches_( const std::vector<MR::Vector2f>& archPoints )
{
    negativeReach_ = cMinHalfSpanMm;
    positiveReach_ = cMinHalfSpanMm;
    for ( const auto& point : archPoints )
    {
        if ( point.x < axisOffset_ )
            negativeReach_ = std::max( negativeReach_, axisOffset_ - point.x );
        else
            positiveReach_ = std::max( positiveReach_, point.x - axisOffset_ );
    }
    // a molar standing behind the last lateral coordinate is reached along the ray, which the drawn arch follows to it
    negativeEndT_ = -1.f;
    positiveEndT_ = 1.f;
    for ( const auto& point : archPoints )
    {
        const float t = getClosestPoint( toSpace_( point ) );
        negativeEndT_ = std::min( negativeEndT_, t );
        positiveEndT_ = std::max( positiveEndT_, t );
    }
    return true;
}

bool ArchFormPolynomial4::solveCoefficients_(
    const std::vector<MR::Vector2f>& archPoints, const HuberFitParams& fitParams, float* weightedResidualSq )
{
    const auto powers = powers_();
    std::vector<std::vector<float>> basisRows;
    std::vector<float> distalCoords;
    for ( const auto& point : archPoints )
    {
        const float u = ( point.x - axisOffset_ ) / halfSpan_;
        std::vector<float> row;
        for ( const int power : powers )
            row.push_back( integerPower( u, power ) );
        basisRows.push_back( std::move( row ) );
        distalCoords.push_back( point.y );
    }

    const auto fit = fitHuberLeastSquares( basisRows, distalCoords, fitParams );
    if ( !fit )
    {
        Logs::warn( "ArchFormPolynomial4: degenerate fit of {} points", archPoints.size() );
        return false;
    }
    coefficients_.fill( 0.f );
    for ( size_t k = 0; k < powers.size(); ++k )
        coefficients_[powers[k]] = fit->coefficients[k];
    if ( weightedResidualSq )
        *weightedResidualSq = fit->weightedResidualSq;
    return true;
}

float ArchFormPolynomial4::valueAt_( const float u ) const
{
    float value = 0.f;
    for ( int power = cPolynomialDegree; power >= 0; --power )
        value = value * u + coefficients_[power];
    return value;
}

float ArchFormPolynomial4::derivativeAt_( const float u ) const
{
    float derivative = 0.f;
    for ( int power = cPolynomialDegree; power >= 1; --power )
        derivative = derivative * u + coefficients_[power] * float( power );
    return derivative;
}

MR::Vector2f ArchFormPolynomial4::tangent2D_( const float t ) const
{
    return velocity2D_( std::clamp( t, -1.f, 1.f ) ).normalized();
}

float ArchFormPolynomial4::sideReach_( const float t ) const
{
    return t < 0.f ? negativeReach_ : positiveReach_;
}

float ArchFormPolynomial4::lateralAt_( const float t ) const
{
    return axisOffset_ + t * sideReach_( t );
}

float ArchFormPolynomial4::variableAt_( const float lateral ) const
{
    return ( lateral - axisOffset_ ) / halfSpan_;
}

MR::Vector2f ArchFormPolynomial4::velocity2D_( const float t ) const
{
    const float reach = sideReach_( t );
    return { reach, derivativeAt_( variableAt_( lateralAt_( t ) ) ) * reach / halfSpan_ };
}

MR::Vector2f ArchFormPolynomial4::point2D_( const float t ) const
{
    const float clampedT = std::clamp( t, -1.f, 1.f );
    const float lateral = lateralAt_( clampedT );
    const MR::Vector2f onCurve{ lateral, valueAt_( variableAt_( lateral ) ) };
    if ( t == clampedT )
        return onCurve;
    // past the ends the arch goes on straight at the speed it had there, so t stays continuous in its first derivative
    return onCurve + velocity2D_( clampedT ) * ( t - clampedT );
}

MR::Vector3f ArchFormPolynomial4::toSpace_( const MR::Vector2f& point ) const
{
    return basisOrigin_ + point.x * xDir_ + point.y * yDir_;
}

MR::Vector2f ArchFormPolynomial4::toPlane_( const MR::Vector3f& point, const bool isVector ) const
{
    const MR::Vector3f moved = isVector ? point : point - basisOrigin_;
    return { MR::dot( moved, xDir_ ), MR::dot( moved, yDir_ ) };
}

std::shared_ptr<IArchForm> ArchFormPolynomial4::clone() const
{
    return std::make_shared<ArchFormPolynomial4>( *this );
}

std::shared_ptr<MR::Polyline3> ArchFormPolynomial4::buildPolyline( const float step )
{
    return ArchUtils::buildArchPolyline( *this, step, negativeEndT_, positiveEndT_ );
}

MR::Vector3f ArchFormPolynomial4::operator()( const float t ) const
{
    return toSpace_( point2D_( t ) );
}

bool ArchFormPolynomial4::operator==( const IArchForm& other ) const
{
    const auto* otherArch = dynamic_cast<const ArchFormPolynomial4*>( &other );
    return otherArch && symmetric_ == otherArch->symmetric_ && coefficients_ == otherArch->coefficients_ &&
        halfSpan_ == otherArch->halfSpan_ && axisOffset_ == otherArch->axisOffset_ &&
        negativeReach_ == otherArch->negativeReach_ && positiveReach_ == otherArch->positiveReach_ &&
        negativeEndT_ == otherArch->negativeEndT_ && positiveEndT_ == otherArch->positiveEndT_ &&
        xDir_ == otherArch->xDir_ && yDir_ == otherArch->yDir_ && basisOrigin_ == otherArch->basisOrigin_;
}

MR::Vector3f ArchFormPolynomial4::tangentNorm( const float t ) const
{
    const MR::Vector2f tangent = tangent2D_( t );
    return ( tangent.x * xDir_ + tangent.y * yDir_ ).normalized();
}

MR::Vector3f ArchFormPolynomial4::outerOrthoNorm( const float t ) const
{
    // zDir_ is cross( yDir_, xDir_ ), so this equals the Bezier3's cross( tangent, cross( xDir_, yDir_ ) )
    return MR::cross( zDir_, tangentNorm( t ) ).normalized();
}

float ArchFormPolynomial4::getClosestPoint(
    const MR::Vector3f& point, const float* limitAbs, const float coordTolerance ) const
{
    const MR::Vector2f target = toPlane_( point );
    const float limit = limitAbs ? *limitAbs : FLT_MAX;
    const float gridLimit = std::min( limit, 1.f );
    float bestT = 0.f;
    float bestDistanceSq = FLT_MAX;
    auto consider = [&]( const float t )
    {
        const float distanceSq = ( point2D_( t ) - target ).lengthSq();
        if ( distanceSq < bestDistanceSq )
        {
            bestDistanceSq = distanceSq;
            bestT = t;
        }
    };
    // beyond an end the arch is a ray, whose closest point needs no search
    if ( limit >= 1.f )
        for ( const float end : { -1.f, 1.f } )
        {
            const MR::Vector2f velocity = velocity2D_( end );
            const float footT = end + MR::dot( target - point2D_( end ), velocity ) / velocity.lengthSq();
            if ( footT * end > 1.f )
                consider( std::clamp( footT, -limit, limit ) );
        }
    float searchStart = -gridLimit;
    float searchEnd = gridLimit;
    for ( const float step : { 0.1f, 0.01f, 0.001f, 0.0001f } )
    {
        for ( float t = searchStart; t <= searchEnd; t += step )
            consider( t );
        consider( searchEnd );
        if ( step <= coordTolerance )
            break;
        searchStart = std::max( -gridLimit, bestT - step );
        searchEnd = std::min( gridLimit, bestT + step );
    }
    return bestT;
}

MR::Plane3f ArchFormPolynomial4::getBasePlane() const
{
    return MR::Plane3f::fromDirAndPt( zDir_, basisOrigin_ );
}

MR::Matrix3f ArchFormPolynomial4::getBasis() const
{
    return { xDir_, yDir_, zDir_ };
}

std::map<float, float> ArchFormPolynomial4::buildLengthMap(
    const float tStep, const bool reversed, const float start, const float stop ) const
{
    return ArchUtils::buildArchLengthMap(
        tStep, reversed, start, stop, [this]( const float t ) { return point2D_( t ); } );
}

void ArchFormPolynomial4::modifyArchKeypoint( const KeyPoint point, const MR::Vector3f& shift )
{
    const float t = point == KeyPoint::Negative ? -1.f : point == KeyPoint::Positive ? 1.f : 0.f;
    modifyArchShape( t, shift );
}

void ArchFormPolynomial4::modifyArchShape( const float t, const MR::Vector3f& shift )
{
    const MR::Vector2f shift2D = toPlane_( shift, true );
    const float clampedT = std::clamp( t, -1.f, 1.f );
    const bool atEnd = std::abs( clampedT ) == 1.f;
    // an end dragged sideways takes its side farther out or in, the apex takes the arch along, the rest only lift
    if ( atEnd )
    {
        float& reach = clampedT < 0.f ? negativeReach_ : positiveReach_;
        reach = std::max( cMinHalfSpanMm, reach + clampedT * shift2D.x );
    }
    else if ( clampedT == 0.f )
        axisOffset_ += shift2D.x;

    // the curve stays put at the ends under an inner handle, and at the apex and the other end under an end one
    std::vector<float> heldAt = atEnd ? std::vector<float>{ 0.f, -clampedT } : std::vector<float>{ -1.f, 1.f };
    // the symmetric curve holds one point and its mirror image: the apex under an end, else the farther end
    if ( symmetric_ )
        heldAt = { atEnd ? 0.f : ( negativeReach_ >= positiveReach_ ? -1.f : 1.f ) };
    for ( float& held : heldAt )
        held = variableAt_( lateralAt_( held ) );
    liftHoldingPoints_( variableAt_( lateralAt_( clampedT ) ), shift2D.y, heldAt );
}

void ArchFormPolynomial4::liftHoldingPoints_( const float u, const float lift, const std::vector<float>& heldAt )
{
    // the smallest change of the coefficients that lifts the curve at u and leaves it where it is at heldAt
    const auto powers = powers_();
    const int constraintCount = 1 + int( heldAt.size() );
    Eigen::MatrixXf constraintBasis( constraintCount, int( powers.size() ) );
    Eigen::VectorXf constraintLifts = Eigen::VectorXf::Zero( constraintCount );
    for ( int k = 0; k < int( powers.size() ); ++k )
    {
        constraintBasis( 0, k ) = integerPower( u, powers[k] );
        for ( int held = 0; held < int( heldAt.size() ); ++held )
            constraintBasis( held + 1, k ) = integerPower( heldAt[held], powers[k] );
    }
    constraintLifts( 0 ) = lift;
    const Eigen::LDLT<Eigen::MatrixXf> solver( constraintBasis * constraintBasis.transpose() );
    const Eigen::VectorXf pivots = solver.vectorD();
    if ( solver.info() != Eigen::Success || pivots.minCoeff() <= cDegeneratePivotRatio * pivots.maxCoeff() )
        return;
    const Eigen::VectorXf coefficientLifts = constraintBasis.transpose() * solver.solve( constraintLifts );
    for ( int k = 0; k < int( powers.size() ); ++k )
        coefficients_[powers[k]] += coefficientLifts( k );
}

void ArchFormPolynomial4::applyTransform( const MR::AffineXf3f& xf )
{
    // the editor turns an arch about its apex, which stands off the basis origin by the axis offset and the constant
    const MR::Vector3f apex = operator()( 0.f );
    basisOrigin_ = apex + xf.linearOnly( basisOrigin_ - apex ) + xf.b;
    xDir_ = xf.linearOnly( xDir_ ).normalized();
    yDir_ = xf.linearOnly( yDir_ ).normalized();
    zDir_ = xf.linearOnly( zDir_ ).normalized();
}

const std::vector<float> ArchFormPolynomial4::getControlsPoints( const int numberOfControls ) const
{
    auto controls = ArchUtils::uniformControlPoints( numberOfControls );
    for ( float& control : controls )
        control *= control < 0.f ? -negativeEndT_ : positiveEndT_;
    return controls;
}

int ArchFormPolynomial4::getOriginIndex( const int numberOfControls ) const
{
    return ArchUtils::uniformOriginIndex( numberOfControls );
}
