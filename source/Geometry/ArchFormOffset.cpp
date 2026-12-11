#include "ArchFormOffset.h"

#include "ArchLengthMap.h"

#include "MRMesh/MRPolyline.h"

ArchFormOffset::ArchFormOffset( const std::shared_ptr<IArchForm>& baseArch, const float offset )
  : baseArch_( baseArch ), offset_( offset )
{
    assert( baseArch_ );
}

std::shared_ptr<IArchForm> ArchFormOffset::clone() const
{
    return std::make_shared<ArchFormOffset>( baseArch_->clone(), offset_ );
}

std::shared_ptr<MR::Polyline3> ArchFormOffset::buildPolyline( const float step )
{
    // shifting the base polyline by finite-difference normals keeps the base sampling and spares a tangent per point
    auto polyline = baseArch_->buildPolyline( step );
    auto& points = polyline->points;
    const int pointCount = int( points.size() );
    if ( pointCount < 2 )
        return polyline;

    const MR::Vector3f planeNormal = baseArch_->getBasePlane().n;
    const int middleIndex = pointCount / 2;
    const MR::Vector3f middleChord =
        points[MR::VertId( std::min( middleIndex + 1, pointCount - 1 ) )] - points[MR::VertId( middleIndex - 1 )];
    // the middle vertex is near t = 0 even when the ends differ, and the sign of the normal does not turn in between
    const bool chordNormalPointsOut =
        MR::dot( MR::cross( middleChord, planeNormal ), baseArch_->outerOrthoNorm( 0.f ) ) >= 0.f;
    const float signedOffset = chordNormalPointsOut ? offset_ : -offset_;

    MR::Vector3f previousBasePoint = points[MR::VertId( 0 )];
    for ( int i = 0; i < pointCount; ++i )
    {
        const MR::VertId v( i );
        const MR::Vector3f basePoint = points[v];
        const MR::Vector3f nextBasePoint = i + 1 < pointCount ? points[MR::VertId( i + 1 )] : basePoint;
        const MR::Vector3f chord = nextBasePoint - previousBasePoint;
        points[v] = basePoint + MR::cross( chord, planeNormal ).normalized() * signedOffset;
        previousBasePoint = basePoint;
    }
    polyline->invalidateCaches();
    return polyline;
}

MR::Vector3f ArchFormOffset::operator()( const float t ) const
{
    return ( *baseArch_ )( t ) + baseArch_->outerOrthoNorm( t ) * offset_;
}

bool ArchFormOffset::operator==( const IArchForm& other ) const
{
    const auto* otherOffsetArch = dynamic_cast<const ArchFormOffset*>( &other );
    if ( !otherOffsetArch || offset_ != otherOffsetArch->offset_ )
        return false;

    // Bound first: typeid of *shared_ptr is a call, and the compiler warns that it evaluates it
    const IArchForm& base = *baseArch_;
    const IArchForm& otherBase = *otherOffsetArch->baseArch_;
    // ArchFormBezier3::operator== casts the other arch without checking its type
    return typeid( base ) == typeid( otherBase ) && base == otherBase;
}

MR::Vector3f ArchFormOffset::tangentNorm( const float t ) const
{
    return baseArch_->tangentNorm( t );
}

MR::Vector3f ArchFormOffset::outerOrthoNorm( const float t ) const
{
    return baseArch_->outerOrthoNorm( t );
}

float ArchFormOffset::getClosestPoint(
    const MR::Vector3f& point, const float* limitAbs, const float coordTolerance ) const
{
    // parallel curves share their normals, so a point nearer than the curvature radius has the same closest coordinate
    return baseArch_->getClosestPoint( point, limitAbs, coordTolerance );
}

MR::Plane3f ArchFormOffset::getBasePlane() const
{
    return baseArch_->getBasePlane();
}

MR::Matrix3f ArchFormOffset::getBasis() const
{
    return baseArch_->getBasis();
}

std::map<float, float> ArchFormOffset::buildLengthMap(
    const float tStep, const bool reversed, const float start, const float stop ) const
{
    return ArchUtils::buildArchLengthMap(
        tStep, reversed, start, stop, [this]( const float t ) { return operator()( t ); } );
}

void ArchFormOffset::modifyArchKeypoint( const KeyPoint point, const MR::Vector3f& shift )
{
    baseArch_->modifyArchKeypoint( point, shift );
}

void ArchFormOffset::modifyArchShape( const float t, const MR::Vector3f& shift )
{
    baseArch_->modifyArchShape( t, shift );
}

void ArchFormOffset::applyTransform( const MR::AffineXf3f& xf )
{
    baseArch_->applyTransform( xf );
}

const std::vector<float> ArchFormOffset::getControlsPoints( const int numberOfControls ) const
{
    return baseArch_->getControlsPoints( numberOfControls );
}

int ArchFormOffset::getOriginIndex( const int numberOfControls ) const
{
    return baseArch_->getOriginIndex( numberOfControls );
}

std::shared_ptr<IArchForm> baseArchOf( const std::shared_ptr<IArchForm>& archForm )
{
    if ( const auto offsetArch = std::dynamic_pointer_cast<ArchFormOffset>( archForm ) )
        return offsetArch->getBaseArch();
    return archForm;
}

std::shared_ptr<IArchForm> replaceBaseArch(
    const std::shared_ptr<IArchForm>& archForm, const std::shared_ptr<IArchForm>& newBaseArch )
{
    if ( const auto offsetArch = std::dynamic_pointer_cast<ArchFormOffset>( archForm ) )
        return std::make_shared<ArchFormOffset>( newBaseArch, offsetArch->getOffset() );
    return newBaseArch;
}
