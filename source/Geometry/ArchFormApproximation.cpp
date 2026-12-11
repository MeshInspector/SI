
#include "ArchFormApproximation.h"

#include "ArchFormBSpline.h"
#include "ArchFormPolynomial4.h"
#include "ArchLengthMap.h"
#include "XfUtils.h"

#include "Utils/Logs.h"

#include "MRMesh/MRBestFit.h"
#include "MRMesh/MRMatrix2.h"
#include "MRMesh/MRVector2.h"

#include <fmt/ranges.h>

#include <algorithm>

ArchFormBezier3ShapeLimits ArchFormBezier3::limits_;

std::shared_ptr<IArchForm> createBezier3Arch( const ArchInputParams& params )
{
    return std::make_shared<ArchFormBezier3>( params );
}

std::shared_ptr<IArchForm> createBezier3Arch( const DualArchInputParams& params )
{
    auto arch = std::make_shared<ArchFormBezier3>( params );
    // Under three points on a side the least-squares inverse fills the fit with infinities.
    if ( !arch->isUsable() )
        return {};
    return arch;
}

std::shared_ptr<IArchForm> createArch( const ArchType type, const DualArchInputParams& params )
{
    switch ( type )
    {
    case ArchType::Bezier3:
        return createBezier3Arch( params );
    case ArchType::BSpline:
        return createBSplineArch( params );
    case ArchType::Polynomial4Symmetric:
        return createPolynomial4Arch( params, true );
    case ArchType::Polynomial4:
        return createPolynomial4Arch( params, false );
    default:
        Logs::error( "createArch: Bad arch type" );
        return nullptr;
    }
}

ArchBasis2D buildArchBasis2D( const DualArchInputParams& params )
{
    ArchBasis2D out;
    if ( params.pointsA.empty() && params.pointsB.empty() )
        return out;

    // 1) Best-fit plane through all input points; flip its normal so it agrees with the
    //    canonical occlusal direction. A point-fitted plane is more robust to mild
    //    articulation problems than a single-point plane: when the occlusal axis from
    //    DataModel doesn't quite match the actual plane the teeth lie in, best-fit gives
    //    a representative surface to project to and the partition stays stable.
    MR::PointAccumulator pointsAcc;
    MR::accumulatePoints( pointsAcc, params.pointsA );
    MR::accumulatePoints( pointsAcc, params.pointsB );
    MR::Plane3f plane = pointsAcc.getBestPlanef();
    if ( MR::dot( params.localOcclusialDir, plane.n ) < 0.0f )
        plane = -plane;
    out.plane = plane;

    // 2) In-plane basis: yDir = projection of -facialDir, xDir = plane.n x yDir.
    out.yDir = ( plane.project( -params.facialDir ) - plane.project( MR::Vector3f{} ) ).normalized();
    out.xDir = MR::cross( plane.n.normalized(), out.yDir ).normalized();

    // 3) basisOrigin = midpoint of plane.project(last(pointsA)) and plane.project(first(pointsB)).
    //    These are the most-medial points on each side after TeethArch::buildDualArchParams,
    //    so their midpoint is the anatomical front midpoint. If only one side has points,
    //    use the available anchor alone.
    const bool hasA = !params.pointsA.empty();
    const bool hasB = !params.pointsB.empty();
    if ( hasA && hasB )
    {
        const auto lastPointAProjected = plane.project( params.pointsA.back() );
        const auto firstPointBProjected = plane.project( params.pointsB.front() );
        out.basisOrigin = 0.5f * ( lastPointAProjected + firstPointBProjected );
    }
    else if ( hasA )
    {
        out.basisOrigin = plane.project( params.pointsA.back() );
    }
    else
    {
        out.basisOrigin = plane.project( params.pointsB.front() );
    }

    // 4) Project all input points to 2D in the (xDir, yDir) frame.
    std::vector<MR::Vector2f> points2D;
    points2D.reserve( params.pointsA.size() + params.pointsB.size() );
    auto project2D = [&]( const MR::Vector3f& p )
    {
        const auto delta = plane.project( p ) - out.basisOrigin;
        points2D.emplace_back( MR::dot( delta, out.xDir ), MR::dot( delta, out.yDir ) );
    };
    for ( const auto& p : params.pointsA )
        project2D( p );
    for ( const auto& p : params.pointsB )
        project2D( p );

    // 5) Walk along the arch, re-partitioning by the sign of x in the arch's own frame to absorb 3D/2D drift.
    for ( const auto& [walkKey, index] : orderArchPointsByWalkKey( points2D, params.ordering, &out.ordering ) )
    {
        const MR::Vector2f& p2d = points2D[index];
        if ( p2d.x < 0.f )
            out.sideA2D.push_back( p2d );
        else
            out.sideB2D.push_back( p2d );
    }

    return out;
}

// resolve system by less-square method
// x = a3 * t^3 + a2 * t^2 + a1 * t
// y = b3 * t^3 + b2 * t^2
std::array<MR::Vector2f, 4> resolveBezier3PolynomByLessSquare(
    const std::vector<float>& x, const std::vector<float>& y, const std::vector<float>& t )
{
    // sums of t^2, t^3, t^4, t^5, t^6;
    float st2{ 0 }, st3{ 0 }, st4{ 0 }, st5{ 0 }, st6{ 0 };
    // sums of x*t, x*t^2, x*t^3
    float sxt{ 0 }, sxt2{ 0 }, sxt3{ 0 };
    // sums of y*t^2, y*t^3
    float syt2{ 0 }, syt3{ 0 };
    // sum (t^3 - 3*t^2)^2
    float st3m3t2sq{ 0 };
    // sum x*(t^3 - 3*t^2)
    float sxt3m3t2{ 0 };
    // sum t*(t^3 - 3*t^2)
    float stt3m3t2{ 0 };

    for ( int i = 0; i < t.size(); ++i )
    {
        const auto t2 = t[i] * t[i];
        const auto t3 = t2 * t[i];

        st2 += t2;
        st3 += t3;
        st4 += t2 * t2;
        st5 += t3 * t2;
        st6 += t3 * t3;

        sxt += x[i] * t[i];
        sxt2 += x[i] * t2;
        sxt3 += x[i] * t3;

        syt2 += y[i] * t2;
        syt3 += y[i] * t3;

        const float t3m3t2 = t3 - 3.f * t2;
        st3m3t2sq += t3m3t2 * t3m3t2;
        sxt3m3t2 += x[i] * t3m3t2;
        stt3m3t2 += t[i] * t3m3t2;
    }

    // resolve
    // a3 * st4 + a2 * st3 + a1 * st2 = sxt
    // a3 * st5 + a2 * st4 + a1 * st3 = sxt2
    // a3 * st6 + a2 * st5 + a1 * st4 = sxt3
    // => ST*A = SXT
    const MR::Matrix3f ST = { { st4, st3, st2 }, { st5, st4, st3 }, { st6, st5, st4 } };
    if ( std::fabs( ST.det() ) < 0.00001f )
        Logs::warn( "Determinant close to zero" );
    const MR::Vector3f SXT = { sxt, sxt2, sxt3 };
    const MR::Vector3f A = ST.inverse() * SXT;

    float a1 = A[2];
    float a2 = A[1];
    float a3 = A[0];

    if ( a3 < 0.00001f )
        Logs::warn( "a3 close to zero" );

    // check and fix second derivative by x if it is zero on t interval [0, 1] ( could be inflection or undefined point
    // )
    const float der2X0 = -a2 / ( 3.f * a3 );
    if ( der2X0 > 0.f && der2X0 < 1.f )
    {
        // move der2X0 to t = 1.f
        // a2 = -3 * a3;
        // x = a3 * t^3 + a2 * t^2 + a1 * t => x = a3 * ( t^3 - 3 * t^2 ) + a1 * t

        // resolve
        // a3 * st3m3t2sq + a1 * stt3m3t2 = sxt3m3t2
        // a3 * stt3m3t2 + a1 * st2 = sxt

        const MR::Matrix2f ST2 = { { st3m3t2sq, stt3m3t2 }, { stt3m3t2, st2 } };
        if ( std::fabs( ST2.det() ) < 0.00001f )
            Logs::warn( "Determinant close to zero" );
        const MR::Vector2f SXT2 = { sxt3m3t2, sxt };
        const MR::Vector2f A2 = ST2.inverse() * SXT2;

        a3 = A2[0];
        a1 = A2[1];
        a2 = -3.f * a3;
    }

    // resolve
    // b3 * st6 + b2 * st5 = syt3
    // b3 * st5 + b2 * st4 = syt2

    const MR::Matrix2f STY = { { st6, st5 }, { st5, st4 } };
    if ( std::fabs( STY.det() ) < 0.00001f )
        Logs::warn( "Determinant close to zero" );
    const MR::Vector2f SYT = { syt3, syt2 };
    const MR::Vector2f B = STY.inverse() * SYT;
    const float b3 = B[0];
    const float b2 = B[1];

    // points of bezier curve
    MR::Vector2f p0 = { 0, 0 }; // (t = 0 point)
    MR::Vector2f p1 = { a1 / 3.f, 0 };
    MR::Vector2f p2 = { a2 / 3.f + 2.f * a1 / 3.f, b2 / 3.f };
    MR::Vector2f p3 = { a1 + a2 + a3, b2 + b3 }; // (t = 1 point)

    // check first derivative is zero
    const float der1Y0 = -2.f * b2 / ( 3.f * b3 );

    // 3*a3*t^2 + 2*a2*t + a1 = 0 // first derivative
    const float b = a2 / ( 3.f * a3 );
    const float D = b * b - a1 / ( 3.f * a3 );
    bool der1X0 = false;
    if ( D > 0 )
    {
        const float solution1 = -b + sqrt( D );
        const float solution2 = -b - sqrt( D );
        if ( ( solution1 > 0.f && solution1 < 1.f ) || ( solution2 > 0.f && solution2 < 1.f ) )
            der1X0 = true;
    }

    if ( der1X0 || ( der1Y0 > 0.f && der1Y0 <= 1.f ) )
    {
        p2 = p3 + MR::Vector2f{ 0.f, -1.f } * ( p3 - p2 ).length();
        if ( p1.x > p2.x )
            p1.x = p2.x;
    }

    return { p0, p1, p2, p3 };
}

void splitVectors(
    const std::vector<float>& xs, const std::vector<float>& ys, const std::vector<float>& ts, size_t xSignChangeIndex,
    std::vector<float>& xsBefore, std::vector<float>& ysBefore, std::vector<float>& tsBefore,
    std::vector<float>& xsAfter, std::vector<float>& ysAfter, std::vector<float>& tsAfter )
{
    if ( xSignChangeIndex <= 0 )
    {
        xsBefore = xs;
        ysBefore = ys;
        tsBefore = ts;
        xsAfter = xs;
        ysAfter = ys;
        tsAfter = ts;
        return;
    }
    xsBefore.assign( xs.begin(), xs.begin() + xSignChangeIndex );
    ysBefore.assign( ys.begin(), ys.begin() + xSignChangeIndex );
    tsBefore.assign( ts.begin(), ts.begin() + xSignChangeIndex );

    xsAfter.assign( xs.begin() + xSignChangeIndex, xs.end() );
    ysAfter.assign( ys.begin() + xSignChangeIndex, ys.end() );
    tsAfter.assign( ts.begin() + xSignChangeIndex, ts.end() );
}

// Compute the per-side bezier-fit input from already-projected 2D points. xs are folded
// to |x| (the symmetric / asymmetric Bezier3 fits both consume positive x). ts is the
// cumulative arc length, normalised to [0, 1] over the side. The first input point is
// taken as the apex (t = 0) -- callers must order their side accordingly (front-medial
// first, back-distal last).
void prepareData2D(
    const std::vector<MR::Vector2f>& points2D, std::vector<float>& xs, std::vector<float>& ys, std::vector<float>& ts,
    float& length )
{
    xs.clear();
    ys.clear();
    ts.clear();
    length = 0.0f;

    MR::Vector2f prevPoint;

    for ( const auto& point : points2D )
    {
        xs.push_back( std::abs( point.x ) );
        ys.push_back( point.y );
        length += ( point - prevPoint ).length();
        ts.push_back( length );
        prevPoint = point;
    }
    if ( length > 0.0f )
    {
        for ( auto& t : ts )
            t /= length;
    }
}

ArchFormBezier3::ArchFormBezier3( const ArchInputParams& params )
{
    if ( !params.points.size() )
        return;

    MR::PointAccumulator pointsAcc;
    MR::accumulatePoints( pointsAcc, params.points );
    MR::Plane3f plane = pointsAcc.getBestPlanef();
    if ( MR::dot( params.localOcclusialDir, plane.n ) < 0.0f )
    {
        plane = -plane;
    }

    yDir_ = ( plane.project( -params.facialDir ) - plane.project( MR::Vector3f{} ) ).normalized();
    xDir_ = MR::cross( plane.n.normalized(), yDir_ ).normalized();

    basisOrigin_ = MR::Line3f{ plane.project( params.originPoint ), yDir_ }.project( params.crownsCenter );
    basePlane_ = plane;

    int xSignChangeIndex = 0;
    std::vector<float> xs( params.points.size() );
    std::vector<float> ys( params.points.size() );

    for ( int i = 0; i < params.points.size(); ++i )
    {
        auto point3d = plane.project( params.points[i] ) - basisOrigin_;
        xs[i] = MR::dot( point3d, xDir_ );
        ys[i] = MR::dot( point3d, yDir_ );
        if ( xs[i] * xs[xSignChangeIndex] < 0.f )
            xSignChangeIndex = i;
    }

    std::vector<float> ts( xs.size() );

    if ( xSignChangeIndex > 0 )
    {
        ts[xSignChangeIndex - 1] = MR::Vector2f{ xs[xSignChangeIndex - 1], ys[xSignChangeIndex - 1] }.length();
        for ( int i = xSignChangeIndex - 2; i > -1; --i )
        {
            ts[i] = ts[i + 1] + MR::Vector2f{ xs[i] - xs[i + 1], ys[i] - ys[i + 1] }.length();
        }
    }

    if ( xSignChangeIndex < xs.size() )
    {
        ts[xSignChangeIndex] = MR::Vector2f{ xs[xSignChangeIndex], ys[xSignChangeIndex] }.length();
        for ( int i = xSignChangeIndex + 1; i < xs.size(); ++i )
        {
            ts[i] = ts[i - 1] + MR::Vector2f{ xs[i] - xs[i - 1], ys[i] - ys[i - 1] }.length();
        }
    }

    halfLength_ = std::max( ts[0], ts[ts.size() - 1] );
    // normalize data
    for ( int i = 0; i < xs.size(); ++i )
    {
        ts[i] = ts[i] / halfLength_;
        xs[i] = std::fabs( xs[i] );
    }

    const auto bezierPoints = resolveBezier3PolynomByLessSquare( xs, ys, ts );
    setBezierPoints_( false, bezierPoints );
    setBezierPoints_( true, bezierPoints );
}

bool ArchFormBezier3::isUsable() const
{
    return bezierPoints_.size() == 8 &&
        std::ranges::all_of( bezierPoints_, []( const MR::Vector2f& point ) { return point.isFinite(); } );
}

ArchFormBezier3::ArchFormBezier3( const DualArchInputParams& params )
{
    if ( params.pointsA.empty() && params.pointsB.empty() )
        return;

    // Plane fit, 2D basis, basisOrigin and per-side classification all live in the shared
    // buildArchBasis2D helper -- BSpline and Bezier3 use identical preprocessing.
    auto basis = buildArchBasis2D( params );
    xDir_ = basis.xDir;
    yDir_ = basis.yDir;
    basisOrigin_ = basis.basisOrigin;
    basePlane_ = basis.plane;

    std::vector<float> xs, ys, ts;
    halfLength_ = 0;

    if ( !basis.sideA2D.empty() )
    {
        // sideA2D arrives in back-to-medial order (DentalContainer iteration order on the
        // left half). Reverse so the cumulative-arc-length parameter t goes 0 -> 1 from
        // the front midpoint outward to the back molar -- prepareData2D treats the first
        // entry as the apex.
        std::vector<MR::Vector2f> reversedSideA( basis.sideA2D.rbegin(), basis.sideA2D.rend() );
        prepareData2D( reversedSideA, xs, ys, ts, halfLength_ );
        setBezierPoints_( false, resolveBezier3PolynomByLessSquare( xs, ys, ts ) );
    }

    if ( !basis.sideB2D.empty() )
    {
        // sideB2D is already in medial-to-back order (iteration order on the right half).
        float length;
        prepareData2D( basis.sideB2D, xs, ys, ts, length );
        halfLength_ = std::max( halfLength_, length );
        setBezierPoints_( true, resolveBezier3PolynomByLessSquare( xs, ys, ts ) );
    }
}

MR::Vector3f ArchFormBezier3::operator()( const float t ) const
{
    const auto pt2d = point2D_( t );
    return project_( pt2d );
};

bool ArchFormBezier3::operator==( const IArchForm& other ) const
{
    const ArchFormBezier3* otherTyped = static_cast<const ArchFormBezier3*>( &other );
    if ( !otherTyped )
    {
        return false;
    }
    return bezierPoints_ == otherTyped->bezierPoints_ && halfLength_ == otherTyped->halfLength_ &&
        xDir_ == otherTyped->xDir_ && yDir_ == otherTyped->yDir_ && basisOrigin_ == otherTyped->basisOrigin_;
}

std::shared_ptr<IArchForm> ArchFormBezier3::clone() const
{
    return std::make_shared<ArchFormBezier3>( *this );
}

std::shared_ptr<MR::Polyline3> ArchFormBezier3::buildPolyline( float step )
{
    auto polyline = std::make_shared<MR::Polyline3>();
    std::vector<MR::Vector3f> points;
    for ( float t = -1.f; t <= 1.f; t += step )
    {
        points.push_back( operator()( t ) );
    }

    polyline->addFromPoints( points.data(), points.size(), false );
    return polyline;
}

MR::Vector2f ArchFormBezier3::point2D_( const float t ) const
{
    const auto bezierPoints = getBezierPoints_( t );

    const float abs_t = std::fabs( t );
    MR::Vector2f pt;
    if ( abs_t > 1.f )
    {
        const float ext_t = abs_t - 1.f;
        pt = bezierPoints[3] +
            ( 3.f * bezierPoints[3] - 3.f * bezierPoints[2] + 6.f * bezierPoints[0] ).normalized() * ext_t *
                halfLength_;
    }
    else
    {
        pt = ( bezierPoints[3] - 3.f * bezierPoints[2] + 3.f * bezierPoints[1] - bezierPoints[0] ) * abs_t * abs_t *
                abs_t +
            ( 3.f * bezierPoints[0] - 6.f * bezierPoints[1] + 3.f * bezierPoints[2] ) * abs_t * abs_t +
            3.f * ( bezierPoints[1] - bezierPoints[0] ) * abs_t + bezierPoints[0];
    }

    if ( t < 0.f )
        pt.x = -pt.x;

    return pt;
}

MR::Vector2f ArchFormBezier3::project_( const MR::Vector3f& point, const bool isVector ) const
{
    const auto movedPoint = isVector ? point : point - basisOrigin_;
    return { MR::dot( movedPoint, xDir_ ), MR::dot( movedPoint, yDir_ ) };
}

MR::Vector3f ArchFormBezier3::project_( const MR::Vector2f& point, const bool isVector ) const
{
    const auto vector3d = point.x * xDir_ + point.y * yDir_;
    return isVector ? vector3d : basisOrigin_ + vector3d;
}

void ArchFormBezier3::setBezierPoints_( const bool isPositiveSide, const std::array<MR::Vector2f, 4>& points )
{
    if ( bezierPoints_.size() != 8 )
    {
        if ( bezierPoints_.size() != 4 )
        {
            bezierPoints_ = { points[0], points[1], points[2], points[3], points[0], points[1], points[2], points[3] };
            return;
        }
        std::copy( bezierPoints_.begin(), bezierPoints_.end(), std::back_inserter( bezierPoints_ ) );
    }
    std::copy( points.begin(), points.end(), isPositiveSide ? bezierPoints_.begin() : ( bezierPoints_.begin() + 4 ) );
}

std::span<const MR::Vector2f> ArchFormBezier3::getBezierPoints_( const float t ) const
{
    return std::span<const MR::Vector2f>( bezierPoints_ ).subspan( ( t >= 0 || bezierPoints_.size() < 8 ) ? 0 : 4, 4 );
}

MR::Vector3f ArchFormBezier3::tangentNorm( const float t ) const
{
    const auto bezierPoints = getBezierPoints_( t );
    const float abs_t = std::fabs( t );
    MR::Vector2f tan;
    if ( abs_t > 1.f )
    {
        tan = 3.f * bezierPoints[3] - 3.f * bezierPoints[2] + 6.f * bezierPoints[0];
    }
    else
    {
        tan = 3.f * ( bezierPoints[3] - 3.f * bezierPoints[2] + 3.f * bezierPoints[1] - bezierPoints[0] ) * abs_t *
                abs_t +
            2.f * ( 3.f * bezierPoints[0] - 6.f * bezierPoints[1] + 3.f * bezierPoints[2] ) * abs_t +
            3.f * ( bezierPoints[1] - bezierPoints[0] );
    }

    if ( t < 0.f )
        tan.y = -tan.y;

    return project_( tan, true ).normalized();
}

MR::Vector3f ArchFormBezier3::outerOrthoNorm( const float t ) const
{
    const MR::Vector3f zDir = MR::cross( xDir_, yDir_ );
    return MR::cross( tangentNorm( t ), zDir ).normalized();
}

float ArchFormBezier3::getClosestPoint(
    const MR::Vector3f& point, const float* limitAbs, const float coordTolerance ) const
{
    float error = FLT_MAX;

    float start = limitAbs ? -( *limitAbs ) : -1.f;
    float end = limitAbs ? *limitAbs : 1.f;
    float current = 0.f;

    for ( int i = 0; i < 10 && ( point - ( *this )( start ) ).lengthSq() < ( point - ( *this )( 0 ) ).lengthSq(); ++i )
    {
        start = start + start;
    }

    for ( int i = 0; i < 10 && ( point - ( *this )( end ) ).lengthSq() < ( point - ( *this )( 0 ) ).lengthSq(); ++i )
    {
        end = end + end;
    }

    for ( float step = ( end - start ) * 0.1f; step >= coordTolerance; step = ( end - start ) * 0.1f )
    {
        for ( float t = start + step * 0.5f; t < end; t += step )
        {
            const float err = ( point - ( *this )( t ) ).lengthSq();
            if ( err < error )
            {
                error = err;
                current = t;
            }
        }

        start = current - step;
        end = current + step;
    }

    return current;
}

void ArchFormBezier3::setScaleY( float scaleFactor )
{
    const auto oldTerminalPointY = std::max( getBezierPoints_( -1.0f )[3].y, getBezierPoints_( 1.0f )[3].y );
    modifyArchKeypoint( KeyPoint::Center, -yDir_ * oldTerminalPointY * ( scaleFactor - 1.0f ) );
    const auto newTerminalPointY = std::max( getBezierPoints_( -1.0f )[3].y, getBezierPoints_( 1.0f )[3].y );
    const auto diffY = newTerminalPointY - oldTerminalPointY;
    applyTransform( MR::AffineXf3f::translation( -diffY * yDir_ ) );
}

std::map<float, float> ArchFormBezier3::buildLengthMap(
    const float tStep, const bool reversed, const float start, const float stop ) const
{
    return ArchUtils::buildArchLengthMap(
        tStep, reversed, start, stop, [this]( const float t ) { return point2D_( t ); } );
}

void ArchFormBezier3::modifyArchKeypoint( const KeyPoint point, const MR::Vector3f& shift )
{
    const auto negativeBezierPoints = getBezierPoints_( -1.0f );
    const auto positiveBezierPoints = getBezierPoints_( 1.0f );
    if ( point == KeyPoint::Center )
    {
        MR::Vector2f shift2 = -project_( shift, true );

        if ( shift2.y < -negativeBezierPoints[3].y + ArchFormBezier3::limits_.minKeyPointDistance )
        {
            shift2.y = -negativeBezierPoints[3].y + ArchFormBezier3::limits_.minKeyPointDistance;
        }
        if ( shift2.y < -positiveBezierPoints[3].y + ArchFormBezier3::limits_.minKeyPointDistance )
        {
            shift2.y = -positiveBezierPoints[3].y + ArchFormBezier3::limits_.minKeyPointDistance;
        }
        if ( shift2.x > negativeBezierPoints[3].x - ArchFormBezier3::limits_.minKeyPointDistance )
        {
            shift2.x = negativeBezierPoints[3].x - ArchFormBezier3::limits_.minKeyPointDistance;
        }
        if ( shift2.x < -positiveBezierPoints[3].x + ArchFormBezier3::limits_.minKeyPointDistance )
        {
            shift2.x = -positiveBezierPoints[3].x + ArchFormBezier3::limits_.minKeyPointDistance;
        }

        applyTransform( MR::AffineXf3f::translation( project_( -shift2, true ) ) );

        for ( bool side : { true, false } )
        {
            const auto bezierPoints = getBezierPoints_( side ? 1.0f : -1.0f );
            std::array<MR::Vector2f, 4> newPoints;
            newPoints[0] = bezierPoints[0];
            newPoints[3] = bezierPoints[3] + shift2;
            newPoints[2] = MR::mult( bezierPoints[2], MR::div( newPoints[3], bezierPoints[3] ) );
            newPoints[1] = MR::mult( bezierPoints[1], MR::div( newPoints[3], bezierPoints[3] ) );
            setBezierPoints_( side, newPoints );
            shift2.x = -shift2.x;
        }

        return;
    }
    else
    {
        MR::Vector2f shift2 = project_( shift, true );
        if ( point == KeyPoint::Negative )
        {
            shift2.x = -shift2.x;
        }
        const auto& bezierPoints = ( point == KeyPoint::Negative ) ? negativeBezierPoints : positiveBezierPoints;

        if ( shift2.y < -bezierPoints[3].y + ArchFormBezier3::limits_.minKeyPointDistance )
        {
            shift2.y = -bezierPoints[3].y + ArchFormBezier3::limits_.minKeyPointDistance;
        }
        if ( shift2.x < -bezierPoints[3].x +
                 ( -bezierPoints[3].x < 0.0f ? ArchFormBezier3::limits_.minKeyPointDistance
                                             : -ArchFormBezier3::limits_.minKeyPointDistance ) )
        {
            shift2.x = -bezierPoints[3].x +
                ( -bezierPoints[3].x < 0.0f ? ArchFormBezier3::limits_.minKeyPointDistance
                                            : -ArchFormBezier3::limits_.minKeyPointDistance );
        }

        std::array<MR::Vector2f, 4> newPoints;
        newPoints[0] = bezierPoints[0];
        newPoints[3] = bezierPoints[3] + shift2;
        const MR::Vector2f scale = MR::div( newPoints[3], bezierPoints[3] );
        newPoints[2] = MR::mult( bezierPoints[2], scale );
        newPoints[1] = MR::mult( bezierPoints[1], scale );
        setBezierPoints_( point == KeyPoint::Positive, newPoints );
        return;
    }
}

void ArchFormBezier3::modifyArchShape( const float t, const MR::Vector3f& shift )
{
    assert( std::abs( t ) > 0 && std::abs( t ) < 1 );
    if ( t == 0.0f )
    {
        modifyArchKeypoint( KeyPoint::Center, shift );
        return;
    }
    if ( std::abs( t ) >= 1.0f )
    {
        modifyArchKeypoint( t < 0.0f ? KeyPoint::Negative : KeyPoint::Positive, shift );
        return;
    }

    const auto bezierPoints = getBezierPoints_( t );
    MR::Vector2f oldPoint = point2D_( t );
    MR::Vector2f shift2 = project_( shift, true );

    if ( t < 0.0f )
    {
        shift2.x = -shift2.x;
        oldPoint.x = -oldPoint.x;
    }

    const float tAbs = std::abs( t );
    MR::Vector2f newPoint = oldPoint + shift2;

    const float tAbs2 = tAbs * tAbs;
    const float tAbs3 = tAbs2 * tAbs;
    const float tFactor = tAbs * ( tAbs - 1.0f ) * ( tAbs - 2.0f );
    const float yFactor = tAbs2 - tAbs3;

    const float xMinFactor = 0.5f * ( 3.0f * ArchFormBezier3::limits_.x1MinPos - 1.0f ) * tFactor;
    const float xMaxFactor = 0.5f * ( 3.0f * ArchFormBezier3::limits_.x1MaxPos - 1.0f ) * tFactor;

    const float yMinFactor = 3.0f * ArchFormBezier3::limits_.y2MinPos * yFactor;
    const float yMaxFactor = 3.0f * ArchFormBezier3::limits_.y2MaxPos * yFactor;

    newPoint.x = std::max( newPoint.x, bezierPoints[3].x * ( tAbs + xMinFactor ) );
    newPoint.x = std::min( newPoint.x, bezierPoints[3].x * ( tAbs + xMaxFactor ) );

    newPoint.y = std::max( newPoint.y, bezierPoints[3].y * ( yMinFactor + tAbs3 ) );
    newPoint.y = std::min( newPoint.y, bezierPoints[3].y * ( yMaxFactor + tAbs3 ) );

    const float b2 = ( newPoint.y - bezierPoints[3].y * tAbs3 ) / yFactor;

    const float a3 = ( newPoint.x - bezierPoints[3].x * tAbs ) / tFactor;
    const float a2 = -3.0f * a3;
    const float a1 = bezierPoints[3].x - a3 - a2;

    std::array<MR::Vector2f, 4> newPoints;

    newPoints[0] = bezierPoints[0];
    newPoints[1] = { a1 / 3.f, 0.f };
    newPoints[2] = { a2 / 3.f + 2.f * a1 / 3.f, b2 / 3.f };
    newPoints[3] = bezierPoints[3];

    setBezierPoints_( t >= 0, newPoints );
}

void ArchFormBezier3::applyTransform( const MR::AffineXf3f& xf )
{
    basisOrigin_ += xf.b;
    xDir_ = xf.linearOnly( xDir_ ).normalized();
    yDir_ = xf.linearOnly( yDir_ ).normalized();
    basePlane_ = MR::Plane3f::fromDirAndPt( xf.linearOnly( basePlane_.n ).normalized(), basisOrigin_ );
}

const std::vector<float> ArchFormBezier3::getControlsPoints( const int numberOfControls ) const
{
    const int numberOfSideControls = numberOfControls + 1;
    std::vector<float> points;
    points.reserve( numberOfSideControls + numberOfSideControls + 1 );
    for ( int i = -numberOfSideControls; i <= numberOfSideControls; ++i )
    {
        const float archPos = static_cast<float>( i ) / static_cast<float>( numberOfSideControls );
        points.push_back( archPos );
    }
    return points;
}

namespace ArchUtils
{

namespace
{

constexpr int cShapePassCount = 8;
constexpr float cShapeSettledMm = 1e-4f;

MR::AffineXf3f moveToothToArchOnce(
    const std::shared_ptr<IArchForm>& archForm, MovementType movement, const MR::Vector3f& rotateAround,
    const MR::Vector3f& toothBuccal, const MR::Vector3f& point, const MR::Vector3f* pivotPoint )
{
    MR::Plane3f plane = archForm->getBasePlane();

    MR::AffineXf3f movementXf;

    if ( movement & MovementType::Rotation )
    {
        // SP:: Here want to rotate tooth buccal direction to the arch normal, but only around the occlusal direction.
        // I.e. we want to rotate the tooth around occlusal direction to the position where buccal direction projection
        // onto the arch plane will be collinear with the arch normal. So (to exclude tooth occlusal direction rotation)
        // we get arch normal and find it's part only normal to the tooth occlucal direction.
        // Then rotate tooth buccal direction to the adjusted arch normal part which is normal to  the tooth occlusal
        // direction

        const auto center = ( pivotPoint ) ? *pivotPoint : point;
        // the arch where the placed point lands, so a tooth already on the arch is not turned again around its pivot
        const float archPoint = archForm->getClosestPoint( point );
        const MR::Vector3f archDir = archForm->tangentNorm( archPoint );
        const MR::Vector3f archBuccal = cross( plane.n, archDir );
        const MR::Vector3f x = cross( archBuccal, rotateAround );
        const MR::Vector3f newDir = cross( rotateAround, x ).normalized();

        movementXf = MR::AffineXf3f::translation( center ) *
            MR::AffineXf3f::linear( MR::Matrix3f::rotation( toothBuccal, newDir ) ) *
            MR::AffineXf3f::translation( -center );
    }

    if ( movement & MovementType::Translation )
    {
        // the point as the rotation left it is what goes onto the arch, inside the arch plane
        const MR::Vector3f turnedPoint = movementXf( point );
        movementXf = MR::AffineXf3f::translation( putPointOnArch( *archForm, turnedPoint ) - turnedPoint ) * movementXf;
    }

    return movementXf;
}

} // namespace

MR::AffineXf3f moveToothToArch(
    const std::shared_ptr<IArchForm>& archForm, MovementType movement, const MR::AffineXf3f& transform,
    const MR::Vector3f& rotateAround, const MR::Vector3f& toothBuccal, const MR::Vector3f& point,
    const MR::Vector3f* pivotPoint )
{
    MR::AffineXf3f movementXf;
    // a turn moves the point along the arch to where the normal differs, so Shape turns and moves again until it rests
    const int passCount = movement == MovementType::Complex ? cShapePassCount : 1;
    for ( int pass = 0; pass < passCount; ++pass )
    {
        const MR::Vector3f movedPoint = movementXf( point );
        const MR::Vector3f movedPivot = pivotPoint ? movementXf( *pivotPoint ) : movedPoint;
        const MR::AffineXf3f step = moveToothToArchOnce(
            archForm, movement, movementXf.A * rotateAround, movementXf.A * toothBuccal, movedPoint,
            pivotPoint ? &movedPivot : nullptr );
        movementXf = step * movementXf;
        const float stepMove =
            std::max( ( step( movedPoint ) - movedPoint ).length(), ( step( movedPivot ) - movedPivot ).length() );
        if ( stepMove < cShapeSettledMm )
            break;
    }
    return movementXf * transform;
}

MR::AffineXf3f moveFromArchToArch(
    const std::shared_ptr<IArchForm>& fromArch, const std::shared_ptr<IArchForm>& toArch,
    const MR::AffineXf3f& transform, float pointFrom, float pointTo )
{
    const auto fromDir1 = fromArch->outerOrthoNorm( pointFrom );
    const auto fromDir2 = fromArch->tangentNorm( pointFrom );
    const auto toDir1 = toArch->outerOrthoNorm( pointTo );
    const auto toDir2 = toArch->tangentNorm( pointTo );

    const auto rotate = XfUtils::alignTwoOrtogonalVectors( fromDir1, fromDir2, toDir1, toDir2 );

    return MR::AffineXf3f::translation( ( *toArch )( pointTo ) ) * rotate *
        MR::AffineXf3f::translation( -( *fromArch )( pointFrom ) ) * transform;
}

constexpr int cHoldingPointsPassCount = 8;
constexpr float cHoldingPointsToleranceMm = 0.01f;

std::shared_ptr<IArchForm> fitArchHoldingPoints(
    std::vector<MR::Vector3f> points, const std::vector<bool>& movable, const ArchFitter& fitArch )
{
    assert( points.size() == movable.size() );
    std::shared_ptr<IArchForm> arch;
    for ( int pass = 0; pass < cHoldingPointsPassCount; ++pass )
    {
        arch = fitArch( points );
        if ( !arch )
            return {};
        float maxMove = 0.f;
        for ( size_t i = 0; i < points.size(); ++i )
        {
            if ( !movable[i] )
                continue;
            const MR::Vector3f pointOnArch = putPointOnArch( *arch, points[i] );
            maxMove = std::max( maxMove, ( pointOnArch - points[i] ).length() );
            points[i] = pointOnArch;
        }
        if ( maxMove < cHoldingPointsToleranceMm )
            break;
    }
    return arch;
}

MR::Vector3f putPointOnArch( const IArchForm& arch, const MR::Vector3f& point )
{
    return point + ( arch( arch.getClosestPoint( point ) ) - arch.getBasePlane().project( point ) );
}

std::shared_ptr<MR::Polyline3> buildArchPolyline(
    const IArchForm& arch, const float step, const float start, const float stop )
{
    std::vector<MR::Vector3f> points;
    points.reserve( size_t( ( stop - start ) / step ) + 2 );
    for ( float t = start; t <= stop; t += step )
        points.push_back( arch( t ) );
    auto polyline = std::make_shared<MR::Polyline3>();
    polyline->addFromPoints( points.data(), points.size(), false );
    return polyline;
}

std::vector<float> uniformControlPoints( const int numberOfControls )
{
    const int numberOfSideControls = numberOfControls + 1;
    std::vector<float> points;
    points.reserve( 2 * numberOfSideControls + 1 );
    for ( int i = -numberOfSideControls; i <= numberOfSideControls; ++i )
        points.push_back( float( i ) / float( numberOfSideControls ) );
    return points;
}

int uniformOriginIndex( const int numberOfControls )
{
    return numberOfControls + 1;
}

std::optional<std::vector<std::pair<float, int>>> orderPointsAlongArch(
    const IArchForm& arch, const std::vector<MR::Vector3f>& points )
{
    const MR::Plane3f archBasePlane = arch.getBasePlane();
    std::vector<std::pair<float, int>> alongArch;
    alongArch.reserve( points.size() );
    for ( int index = 0; index < int( points.size() ); ++index )
    {
        const float archCoord = arch.getClosestPoint( archBasePlane.project( points[index] ) );
        // A comparator fed a NaN is not a strict weak ordering, which makes the sort itself unsafe.
        if ( !std::isfinite( archCoord ) )
            return std::nullopt;
        alongArch.emplace_back( archCoord, index );
    }
    std::ranges::sort( alongArch );
    return alongArch;
}

} // namespace ArchUtils
