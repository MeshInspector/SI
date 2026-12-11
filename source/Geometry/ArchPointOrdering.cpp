#include "ArchPointOrdering.h"

#include "Utils/Logs.h"

#include "MRMesh/MRBestFitParabola.h"
#include "MRMesh/MRBestFitPolynomial.h"
#include "MRMesh/MRBox.h"

#include <magic_enum/magic_enum.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{

// Any three points admit a monotone walk in every key, so geometry cannot beat anatomy below this.
constexpr size_t cMinPointsForGeometricKey = 4;
// Share of the point-cloud diagonal every point must keep clear of the polar pole.
constexpr float cMinPoleClearanceFraction = 0.15f;
// Below this the parabola is a straight line and its arc length degrades to a scaling of x.
constexpr float cMinParabolaCurvature = 1e-6f;
// A cubic always has a real root; this only has to absorb the solver's round-off, in mm.
constexpr double cNormalRootTolerance = 1e-3;

const MR::Vector2f cBackDir{ 0.f, 1.f };

MR::Box2f sBoundingBox( const std::vector<MR::Vector2f>& points )
{
    MR::Box2f box;
    for ( const MR::Vector2f& point : points )
        box.include( point );
    return box;
}

bool sAllFinite( const std::vector<MR::Vector2f>& points )
{
    return std::ranges::all_of( points, []( const MR::Vector2f& point ) { return point.isFinite(); } );
}

bool sEnoughPointsForGeometricKey( const std::vector<MR::Vector2f>& points, const ArchPointOrdering requested )
{
    if ( points.size() >= cMinPointsForGeometricKey )
        return true;

    Logs::debug(
        "[Arch][ordering] {} asked for {} points, keeping the anatomical order", magic_enum::enum_name( requested ),
        points.size() );
    return false;
}

} // namespace

ArchPointOrderer::ArchPointOrderer( const ArchPointOrdering requested, const std::vector<MR::Vector2f>& allPoints )
{
    if ( allPoints.empty() )
        return;

    // A comparator fed a NaN is not a strict weak ordering, which makes the sort itself unsafe.
    if ( !sAllFinite( allPoints ) )
    {
        Logs::error( "[Arch][ordering] non-finite guide point, keeping the anatomical order" );
        return;
    }

    if ( setUp_( requested, allPoints ) )
        effective_ = requested;
}

bool ArchPointOrderer::setUp_( const ArchPointOrdering requested, const std::vector<MR::Vector2f>& allPoints )
{
    switch ( requested )
    {
    case ArchPointOrdering::ByDepth:
        return setUpDepth_( allPoints );
    case ArchPointOrdering::ByPolarAngle:
        return setUpPolarAngle_( allPoints );
    case ArchPointOrdering::ByToothIndex:
        return setUpToothIndex_( allPoints );
    case ArchPointOrdering::ByParabolaProjection:
        return setUpParabolaProjection_( allPoints );
    case ArchPointOrdering::ByArchProjectionBezier3:
        // The arch is what these points are about to define, so there is nothing to project onto.
        Logs::debug( "[Arch][ordering] ByArchProjectionBezier3 needs an existing arch, keeping the anatomical order" );
        return false;
    }
    Logs::error( "[Arch][ordering] unknown key requested, keeping the anatomical order" );
    return false;
}

bool ArchPointOrderer::setUpDepth_( [[maybe_unused]] const std::vector<MR::Vector2f>& allPoints )
{
    return true;
}

bool ArchPointOrderer::setUpToothIndex_( [[maybe_unused]] const std::vector<MR::Vector2f>& allPoints )
{
    return true;
}

bool ArchPointOrderer::setUpPolarAngle_( const std::vector<MR::Vector2f>& allPoints )
{
    if ( !sEnoughPointsForGeometricKey( allPoints, ArchPointOrdering::ByPolarAngle ) )
        return false;

    const MR::Box2f box = sBoundingBox( allPoints );
    // On the midline, one half-width deep into the arch: anatomically the tongue, so never a tooth.
    pole_ = MR::Vector2f{ 0.f, 0.5f * box.size().x };

    float minPoleDistance = ( allPoints.front() - pole_ ).length();
    for ( const MR::Vector2f& point : allPoints )
        minPoleDistance = std::min( minPoleDistance, ( point - pole_ ).length() );

    // A point close to the pole has no stable angle about it, and a whole side would ride on that.
    const float requiredClearance = cMinPoleClearanceFraction * box.diagonal();
    if ( minPoleDistance < requiredClearance )
    {
        Logs::warn(
            "[Arch][ordering] pole clearance {:.2f}mm below the required {:.2f}mm, keeping the anatomical order",
            minPoleDistance, requiredClearance );
        return false;
    }

    return true;
}

bool ArchPointOrderer::setUpParabolaProjection_( const std::vector<MR::Vector2f>& allPoints )
{
    if ( !sEnoughPointsForGeometricKey( allPoints, ArchPointOrdering::ByParabolaProjection ) )
        return false;

    MR::BestFitParabola<double> fitter;
    for ( const MR::Vector2f& point : allPoints )
        fitter.addPoint( point.x, point.y );

    // Solved through a pseudoinverse, so collinear points give a line instead of failing.
    parabola_ = MR::Parabola<float>( fitter.getBestParabola() );
    if ( !std::isfinite( parabola_.a ) || !std::isfinite( parabola_.b ) )
    {
        Logs::warn( "[Arch][ordering] parabola fit is not finite, keeping the anatomical order" );
        return false;
    }

    return true;
}

float ArchPointOrderer::depthKey_( const MR::Vector2f& point, const bool backToMedial ) const
{
    // Side A walks out of the arch as the depth falls, side B as it grows.
    return backToMedial ? -point.y : point.y;
}

float ArchPointOrderer::polarAngleKey_( const MR::Vector2f& point, const bool backToMedial ) const
{
    // The sides are split by the sign of x, so an unsigned angle needs no branch cut here.
    const float angle = MR::angle( point - pole_, cBackDir );
    return backToMedial ? angle : -angle;
}

float ArchPointOrderer::parabolaFootX_( const MR::Vector2f& point ) const
{
    const double a = parabola_.a;
    const double b = parabola_.b;
    const double dy = double( parabola_.c ) - point.y;

    if ( std::abs( a ) < cMinParabolaCurvature )
        return float( ( point.x - b * dy ) / ( 1.0 + b * b ) );

    // d|P - F|^2 / dx = 0 over the parabola, i.e. P - F along the normal at F, is a cubic in F.x.
    MR::Polynomial<double, 3> normalCondition;
    normalCondition.a << b * dy - point.x, 1.0 + b * b + 2.0 * a * dy, 3.0 * a * b, 2.0 * a * a;

    double footX = point.x;
    double bestDistSq = std::numeric_limits<double>::max();
    // Inside the evolute the normal has three feet; the nearest one is the projection.
    for ( const double x : normalCondition.solve( cNormalRootTolerance ) )
    {
        const double toFootX = x - point.x;
        const double toFootY = a * x * x + b * x + dy;
        const double distSq = toFootX * toFootX + toFootY * toFootY;
        if ( distSq < bestDistSq )
        {
            bestDistSq = distSq;
            footX = x;
        }
    }
    return float( footX );
}

float ArchPointOrderer::parabolaProjectionKey_(
    const MR::Vector2f& point, [[maybe_unused]] const bool backToMedial ) const
{
    // The nearest point, not the one above: x alone reverses a converging posterior segment.
    const float footX = parabolaFootX_( point );

    // Arc length grows with x for either sign of the curvature, so both sides walk the same way.
    if ( std::abs( parabola_.a ) < cMinParabolaCurvature )
        return footX * std::sqrt( 1.f + parabola_.b * parabola_.b );

    const float slope = 2.f * parabola_.a * footX + parabola_.b;
    return ( slope * std::sqrt( 1.f + slope * slope ) + std::asinh( slope ) ) / ( 4.f * parabola_.a );
}

float ArchPointOrderer::walkKey( const MR::Vector2f& point, const bool backToMedial ) const
{
    switch ( effective_ )
    {
    case ArchPointOrdering::ByToothIndex:
    case ArchPointOrdering::ByArchProjectionBezier3:
        return 0.f;
    case ArchPointOrdering::ByDepth:
        return depthKey_( point, backToMedial );
    case ArchPointOrdering::ByPolarAngle:
        return polarAngleKey_( point, backToMedial );
    case ArchPointOrdering::ByParabolaProjection:
        return parabolaProjectionKey_( point, backToMedial );
    }
    return 0.f;
}

namespace
{

void sSortSideByWalkKey(
    std::vector<std::pair<float, int>>& side, const std::vector<MR::Vector2f>& archBasisPoints,
    const ArchPointOrderer& orderer, const bool backToMedial )
{
    // Keyed once per point: solving for the foot of a normal costs far more than a comparison.
    for ( auto& [key, index] : side )
        key = orderer.walkKey( archBasisPoints[index], backToMedial );
    // Stable, so two points the key cannot separate keep the anatomical order between them.
    std::ranges::stable_sort( side, {}, &std::pair<float, int>::first );

    if ( !std::ranges::is_sorted( side, {}, &std::pair<float, int>::second ) )
    {
        Logs::info(
            "[Arch][ordering] {} reordered a side of {} points away from the anatomical order",
            magic_enum::enum_name( orderer.effective() ), side.size() );
    }
}

} // namespace

std::vector<std::pair<float, int>> orderArchPointsByWalkKey(
    const std::vector<MR::Vector2f>& archBasisPoints, const ArchPointOrdering requested,
    ArchPointOrdering* outEffective )
{
    const ArchPointOrderer orderer( requested, archBasisPoints );
    if ( outEffective )
        *outEffective = orderer.effective();

    if ( orderer.effective() == ArchPointOrdering::ByToothIndex )
    {
        std::vector<std::pair<float, int>> asGiven;
        asGiven.reserve( archBasisPoints.size() );
        for ( int index = 0; index < (int)archBasisPoints.size(); ++index )
            asGiven.emplace_back( float( index ), index );
        return asGiven;
    }

    std::vector<std::pair<float, int>> backToMedialSide;
    std::vector<std::pair<float, int>> medialToBackSide;
    for ( int index = 0; index < (int)archBasisPoints.size(); ++index )
    {
        if ( archBasisPoints[index].x < 0.f )
            backToMedialSide.emplace_back( 0.f, index );
        else
            medialToBackSide.emplace_back( 0.f, index );
    }

    sSortSideByWalkKey( backToMedialSide, archBasisPoints, orderer, true );
    sSortSideByWalkKey( medialToBackSide, archBasisPoints, orderer, false );

    backToMedialSide.insert( backToMedialSide.end(), medialToBackSide.begin(), medialToBackSide.end() );
    return backToMedialSide;
}
