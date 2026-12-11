#include "ArchFormBSpline.h"

#include "ArchLengthMap.h"

#include "Utils/Logs.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRPolyline.h"

std::shared_ptr<IArchForm> createBSplineArch( const DualArchInputParams& params )
{
    auto arch = std::make_shared<ArchFormBSpline>( params );
    // An unusable arch is worse than none: its every query reads past its own guide points.
    if ( !arch->isUsable() )
        return {};
    return arch;
}

bool ArchFormBSpline::isUsable() const
{
    return guidePoints_.size() > size_t( rank_ ) && nodes_.size() == guidePoints_.size() + size_t( rank_ ) + 1;
}

ArchFormBSpline::ArchFormBSpline( const DualArchInputParams& params, const int rank ) : rank_( rank )
{
    const std::size_t totalSize = params.pointsA.size() + params.pointsB.size();
    if ( totalSize == 0 )
    {
        Logs::error( "ArchFormBSpline::ArchFormBSpline empty points" );
        return;
    }

    if ( totalSize < static_cast<std::size_t>( rank_ + 1 ) )
    {
        Logs::error( "ArchFormBSpline::ArchFormBSpline not enough points {} (required {})", totalSize, rank_ + 1 );
        return;
    }

    // Plane fit, 2D basis, basisOrigin and per-side classification all live in the shared
    // buildArchBasis2D helper -- BSpline and Bezier3 use identical preprocessing.
    auto basis = buildArchBasis2D( params );
    xDir_ = basis.xDir;
    yDir_ = basis.yDir;
    zDir_ = basis.plane.n.normalized();
    basisOrigin_ = basis.basisOrigin;

    // Merge the two sides into a single guide-point sequence for the spline. sideA2D holds
    // the back-to-medial walk on the left half; sideB2D holds medial-to-back on the right.
    // The apex stitch (last of sideA2D, first of sideB2D) is the most-medial tooth on each
    // side by construction.
    guidePoints_ = std::move( basis.sideA2D );
    guidePoints_.insert( guidePoints_.end(), basis.sideB2D.begin(), basis.sideB2D.end() );

    brokenLineLength_ = 0.f;

    for ( auto it = guidePoints_.begin(); it != guidePoints_.end() - 1; ++it )
        brokenLineLength_ += ( *( it + 1 ) - *it ).length();

    uniqueNodes_.insert( 0.f );
    nodes_ = std::vector<float>( rank_ + 1, 0.f );

    const auto nodesCount = guidePoints_.size() + rank_ + 1;
    const auto intervalsCount = nodesCount - 2 * ( rank_ + 1 ) + 1;
    if ( intervalsCount > 1 )
    {
        const float step = 1.f / intervalsCount;
        for ( int i = 0; i < intervalsCount - 1; ++i )
        {
            const auto node = step * ( i + 1 );
            uniqueNodes_.insert( node );
            nodes_.push_back( node );
        }
    }

    uniqueNodes_.insert( 1.f );
    nodes_.insert( nodes_.end(), rank_ + 1, 1.f );

    assert( nodes_.size() == nodesCount );

    initControls_();

    logConstructorDiagnostics_();
}

void ArchFormBSpline::initControls_()
{
    originCoord_ = getClosestPoint_( basisOrigin_ );
    const int segmentIndex = getSegmentIndex_( originCoord_ );
    float originNode = 0.f;
    if ( originCoord_ - nodes_[segmentIndex] > nodes_[segmentIndex + 1] - originCoord_ )
        originNode = nodes_[segmentIndex + 1];
    else
        originNode = nodes_[segmentIndex];

    if ( fabs( originCoord_ - originNode ) < 0.001f )
        originCoord_ = originNode;
    else
    {
        Logs::trace( "ArchFormBSpline::initControls_: node {}, origin {}", originNode, originCoord_ );
    }

    controlsPoints_.clear();
    float prevNode = -1.f;
    for ( auto node : uniqueNodes_ )
    {
        if ( node == originNode )
        {
            node = originCoord_;
            originIndex_ = (int)controlsPoints_.size();
        }

        if ( prevNode == 0.f || node == 1.f )
            controlsPoints_.push_back( ( prevNode + node ) * 0.5f );
        controlsPoints_.push_back( node );
        prevNode = node;
    }
}

float ArchFormBSpline::getClosestPoint_(
    const MR::Vector3f& point, const float* limitAbs, const float coordTolerance ) const
{
    if ( !isUsable() )
        return 0.f;

    float errorSq = FLT_MAX;
    const float minLimit = limitAbs ? -( *limitAbs - 1.f ) : -0.15f;
    const float maxLimit = limitAbs ? *limitAbs : 1.15f;
    float minCoord = minLimit;
    float maxCoord = maxLimit;
    float bestCoord = 0.f;
    for ( const float step : { 0.1f, 0.01f, 0.001f, 0.0001f } )
    {
        for ( float t = minCoord; t < maxCoord; t += step )
        {
            const float err = ( point - pointOnArch_( t ) ).lengthSq();
            if ( err < errorSq )
            {
                errorSq = err;
                bestCoord = t;
            }
        }

        minCoord = bestCoord - step;
        maxCoord = bestCoord + step;
        // Each pass costs about twenty spline evaluations, so stopping one pass early is a
        // fifth off the whole call.
        if ( step <= coordTolerance )
            break;
    }

    if ( bestCoord <= minLimit || bestCoord >= maxLimit )
    {
        bestCoord = bestCoord < 0 ? 0.f : 1.f;
        // Coincident guide points give a zero-length polygon to extrapolate along, i.e. a NaN.
        if ( brokenLineLength_ > 0.f )
        {
            bestCoord += dot( MR::Vector2f{ dot( point - basisOrigin_, xDir_ ), dot( point - basisOrigin_, yDir_ ) } -
                                  ( bestCoord == 0.f ? guidePoints_[0] : guidePoints_[guidePoints_.size() - 1] ),
                              getFirstDerivative_( bestCoord ).normalized() ) /
                brokenLineLength_;
        }
    }

    return bestCoord;
}

int ArchFormBSpline::getSegmentIndex_( const float t ) const
{
    assert( t >= 0.f && t <= 1.f );

    if ( t == 1.f )
        return rank_ + (int)uniqueNodes_.size() - 2;

    const auto iter = uniqueNodes_.upper_bound( t );
    return rank_ + (int)std::distance( uniqueNodes_.begin(), iter ) - 1;
}

MR::Vector2f ArchFormBSpline::getFirstDerivative_( const float t ) const
{
    if ( !isUsable() )
        return {};

    const float coord = t < 0.f ? 0.f : t > 1.f ? 1.f : t;
    const int index = getSegmentIndex_( coord );

    MR::Vector2f res;
    for ( int i = 0; i <= rank_; ++i )
    {
        res += guidePoints_[index - i] * getSplineFirstDerivative_( rank_, index - i, coord );
    }
    return res;
}

float ArchFormBSpline::getSplineFirstDerivative_( const int rank, const int index, const float t ) const
{
    const float minT = nodes_[index];
    const float maxT = nodes_[index + rank + 1];
    if ( t >= minT && ( t == 1.f ? t <= maxT : t < maxT ) )
    {
        if ( rank == 0 )
            return 0.f;

        float left = 0.f;
        float right = 0.f;
        if ( const auto det = nodes_[index + rank] - minT )
        {
            left =
                ( getSpline_( rank - 1, index, t ) + ( t - minT ) * getSplineFirstDerivative_( rank - 1, index, t ) ) /
                det;
        }
        if ( const auto det = maxT - nodes_[index + 1] )
        {
            right = ( -getSpline_( rank - 1, index + 1, t ) +
                      ( maxT - t ) * getSplineFirstDerivative_( rank - 1, index + 1, t ) ) /
                det;
        }
        return left + right;
    }
    return 0.f;
}

float ArchFormBSpline::getSpline_( const int rank, const int index, const float t ) const
{
    const float minT = nodes_[index];
    const float maxT = nodes_[index + rank + 1];
    if ( t >= minT && ( t == 1.f ? t <= maxT : t < maxT ) )
    {
        if ( rank == 0 )
            return 1.f;

        float left = 0.f;
        float right = 0.f;
        if ( const auto det = nodes_[index + rank] - minT )
        {
            left = ( ( t - minT ) / det ) * getSpline_( rank - 1, index, t );
        }
        if ( const auto det = maxT - nodes_[index + 1] )
        {
            right = ( ( maxT - t ) / det ) * getSpline_( rank - 1, index + 1, t );
        }
        return left + right;
    }
    return 0.f;
}

MR::Vector3f ArchFormBSpline::pointOnArch_( const float t ) const
{
    const auto res = point2D_( t );
    return basisOrigin_ + res.x * xDir_ + res.y * yDir_;
}

std::shared_ptr<IArchForm> ArchFormBSpline::clone() const
{
    return std::make_shared<ArchFormBSpline>( *this );
}

std::shared_ptr<MR::Polyline3> ArchFormBSpline::buildPolyline( float step )
{
    auto polyline = std::make_shared<MR::Polyline3>();
    std::vector<MR::Vector3f> points;
    for ( float t = 0.f; t <= 1.f; t += step )
    {
        points.push_back( pointOnArch_( t ) );
    }

    polyline->addFromPoints( points.data(), points.size(), false );
    return polyline;
}

MR::Vector3f ArchFormBSpline::operator()( const float t ) const
{
    return pointOnArch_( internalT_( t ) );
}

bool ArchFormBSpline::operator==( const IArchForm& other ) const
{
    const ArchFormBSpline* otherTyped = dynamic_cast<const ArchFormBSpline*>( &other );
    if ( !otherTyped )
    {
        return false;
    }
    return guidePoints_ == otherTyped->guidePoints_ && brokenLineLength_ == otherTyped->brokenLineLength_ &&
        xDir_ == otherTyped->xDir_ && yDir_ == otherTyped->yDir_ && basisOrigin_ == otherTyped->basisOrigin_ &&
        uniqueNodes_ == otherTyped->uniqueNodes_ && nodes_ == otherTyped->nodes_ &&
        controlsPoints_ == otherTyped->controlsPoints_;
}

MR::Vector3f ArchFormBSpline::tangentNorm( const float t ) const
{
    const float intT = internalT_( t );
    const auto der = getFirstDerivative_( intT );
    const MR::Vector3f result = MR::Vector3f{ der.x * xDir_ + der.y * yDir_ }.normalized();
    logTangent_( t, intT, der, result );
    return result;
}

MR::Vector3f ArchFormBSpline::outerOrthoNorm( const float t ) const
{
    const MR::Vector3f zDir = MR::cross( xDir_, yDir_ );
    const MR::Vector3f tangent = tangentNorm( t );
    const MR::Vector3f result = MR::cross( tangent, zDir ).normalized();
    logOuter_( t, zDir, tangent, result );
    return result;
}

float ArchFormBSpline::getClosestPoint(
    const MR::Vector3f& point, const float* limitAbs, const float coordTolerance ) const
{
    return externalT_( getClosestPoint_( point, limitAbs, coordTolerance ) );
}

std::map<float, float> ArchFormBSpline::buildLengthMap(
    const float tStep, const bool reversed, const float start, const float stop ) const
{
    return ArchUtils::buildArchLengthMap(
        tStep, reversed, start, stop, [this]( const float t ) { return point2DEx_( t ); } );
}

float ArchFormBSpline::internalT_( const float t ) const
{
    return ( t + 1.f ) / 2.f;
}

float ArchFormBSpline::externalT_( const float t ) const
{
    return t * 2.f - 1.f;
}

MR::Vector2f ArchFormBSpline::point2DEx_( const float t ) const
{
    return point2D_( internalT_( t ) );
}

MR::Vector2f ArchFormBSpline::point2D_( const float t ) const
{
    if ( !isUsable() )
        return {};

    const float coord = t < 0.f ? 0.f : t > 1.f ? 1.f : t;

    MR::Vector2f res;
    if ( coord == 0.f )
        res = guidePoints_[0];
    else if ( coord == 1.f )
        res = guidePoints_[guidePoints_.size() - 1];
    else
    {
        const int index = getSegmentIndex_( coord );
        for ( int i = 0; i <= rank_; ++i )
        {
            res += guidePoints_[index - i] * getSpline_( rank_, index - i, coord );
        }
    }
    if ( t < coord || t > coord )
    {
        res += getFirstDerivative_( coord ).normalized() * ( t - coord ) * brokenLineLength_;
    }
    return res;
}

void ArchFormBSpline::modifyArchKeypoint( const KeyPoint point, const MR::Vector3f& shift )
{
    switch ( point )
    {
    case IArchForm::KeyPoint::Center:
        modifyArchShape( externalT_( controlsPoints_[originIndex_] ), shift );
        break;
    case IArchForm::KeyPoint::Negative:
        modifyArchShape( externalT_( controlsPoints_[0] ), shift );
        break;
    case IArchForm::KeyPoint::Positive:
        modifyArchShape( externalT_( controlsPoints_[controlsPoints_.size() - 1] ), shift );
        break;
    default:
        Logs::error( "ArchFormBSpline::modifyArchKeypoint: Unknown point type." );
    }
}

void ArchFormBSpline::modifyArchShape( const float t, const MR::Vector3f& shift )
{
    const auto oldPos = ( *this )( t );
    const auto newPos = oldPos + shift;

    const auto tPos = internalT_( t );

    if ( rank_ != 2 )
    {
        Logs::error( "ArchFormBSpline::modifyArchShape: current version is implemented only for rank = 2" );
        return;
    }

    const int index = getSegmentIndex_( tPos );
    const MR::Vector2f coord = { dot( newPos - basisOrigin_, xDir_ ), dot( newPos - basisOrigin_, yDir_ ) };

    if ( tPos == 0.f )
    {
        guidePoints_[0] = coord;
        return;
    }
    else if ( tPos == 1.f )
    {
        guidePoints_[guidePoints_.size() - 1] = coord;
        return;
    }

    static const auto solveLinearEquations =
        []( const std::pair<float, float>& a, const std::pair<float, float>& b,
            const std::pair<MR::Vector2f, MR::Vector2f>& c ) -> std::optional<std::pair<MR::Vector2f, MR::Vector2f>>
    {
        const auto det = a.first * b.second - b.first * a.second;
        if ( fabs( det ) < 0.001f )
            return {};

        MR::Vector2f r1 = {
            ( c.first.x * b.second - b.first * c.second.x ) / det,
            ( c.first.y * b.second - b.first * c.second.y ) / det };
        MR::Vector2f r2 = {
            ( a.first * c.second.x - c.first.x * a.second ) / det,
            ( a.first * c.second.y - c.first.y * a.second ) / det };
        return std::make_pair( r1, r2 );
    };

    const auto der = getFirstDerivative_( tPos );
    const float der1 = getSplineFirstDerivative_( rank_, index - 2, tPos );
    const float der2 = getSplineFirstDerivative_( rank_, index - 1, tPos );
    const float der3 = getSplineFirstDerivative_( rank_, index, tPos );

    const float sp1 = getSpline_( rank_, index - 2, tPos );
    const float sp2 = getSpline_( rank_, index - 1, tPos );
    const float sp3 = getSpline_( rank_, index, tPos );

    const auto det1 = der2 * sp3 - der3 * sp2;
    const auto det2 = der1 * sp2 - der2 * sp1;
    // choose method and find new position for two neighbouring points
    bool method1 = ( index == guidePoints_.size() - 1 && tPos > nodes_[index] );
    bool method2 = index - 2 == 0;
    if ( !method1 && !method2 )
        method1 = fabs( det1 ) > fabs( det2 );
    if ( method1 )
    {
        const auto fixPoint = guidePoints_[index - 2];
        const auto c1 = der - der1 * fixPoint;
        const auto c2 = coord - sp1 * fixPoint;

        if ( const auto res = solveLinearEquations( { der2, sp2 }, { der3, sp3 }, { c1, c2 } ) )
        {
            guidePoints_[index - 1] = res.value().first;
            guidePoints_[index] = res.value().second;
            return;
        }
    }
    else
    {
        const auto fixPoint = guidePoints_[index];
        const auto c1 = der - der3 * fixPoint;
        const auto c2 = coord - sp3 * fixPoint;

        if ( const auto res = solveLinearEquations( { der1, sp1 }, { der2, sp2 }, { c1, c2 } ) )
        {
            guidePoints_[index - 2] = res.value().first;
            guidePoints_[index - 1] = res.value().second;
            return;
        }
    }
    Logs::error( "ArchFormBSpline::modifyArchShape: undable to solve points positions" );
    return;
}

void ArchFormBSpline::applyTransform( const MR::AffineXf3f& xf )
{
    basisOrigin_ += xf.b;
    xDir_ = xf.linearOnly( xDir_ ).normalized();
    yDir_ = xf.linearOnly( yDir_ ).normalized();
    zDir_ = xf.linearOnly( zDir_ ).normalized();
}

const std::vector<float> ArchFormBSpline::getControlsPoints( int ) const
{
    std::vector<float> points;
    points.reserve( controlsPoints_.size() );

    for ( const auto& point : controlsPoints_ )
    {
        points.push_back( externalT_( point ) );
    }

    return points;
}

void ArchFormBSpline::logConstructorDiagnostics_() const
{
    if ( !Logs::isLevelEnabled( spdlog::level::trace ) )
        return;

    Logs::trace(
        "[ArchBSpline] basis: xDir=({},{},{}) yDir=({},{},{}) zDir=({},{},{}) "
        "basisOrigin=({},{},{}) brokenLen={} rank={} N_guidePoints={} N_nodes={} "
        "originCoord={} originIndex={}",
        xDir_.x, xDir_.y, xDir_.z, yDir_.x, yDir_.y, yDir_.z, zDir_.x, zDir_.y, zDir_.z, basisOrigin_.x, basisOrigin_.y,
        basisOrigin_.z, brokenLineLength_, rank_, (int)guidePoints_.size(), (int)nodes_.size(), originCoord_,
        originIndex_ );
    for ( int i = 0; i < (int)guidePoints_.size(); ++i )
    {
        Logs::trace( "[ArchBSpline] guidePoints[{}]=({},{})", i, guidePoints_[i].x, guidePoints_[i].y );
    }
    for ( int i = 0; i < (int)nodes_.size(); ++i )
    {
        Logs::trace( "[ArchBSpline] nodes[{}]={}", i, nodes_[i] );
    }
}

void ArchFormBSpline::logTangent_(
    const float tExternal, const float tInternal, const MR::Vector2f& der, const MR::Vector3f& result ) const
{
    if ( !Logs::isLevelEnabled( spdlog::level::trace ) )
        return;

    const float intTClamped = tInternal < 0.f ? 0.f : tInternal > 1.f ? 1.f : tInternal;
    const int segIdx = getSegmentIndex_( intTClamped );
    Logs::trace(
        "[ArchBSpline] tangentNorm(t={}, intT={}) segIdx={} der=(x={},y={}) result3d=({},{},{})", tExternal, tInternal,
        segIdx, der.x, der.y, result.x, result.y, result.z );
}

void ArchFormBSpline::logOuter_(
    const float tExternal, const MR::Vector3f& zDirLocal, const MR::Vector3f& tangent,
    const MR::Vector3f& result ) const
{
    if ( !Logs::isLevelEnabled( spdlog::level::trace ) )
        return;

    Logs::trace(
        "[ArchBSpline] outerOrthoNorm(t={}) zDirLocal=({},{},{}) tangent=({},{},{}) "
        "result=({},{},{})",
        tExternal, zDirLocal.x, zDirLocal.y, zDirLocal.z, tangent.x, tangent.y, tangent.z, result.x, result.y,
        result.z );
}
