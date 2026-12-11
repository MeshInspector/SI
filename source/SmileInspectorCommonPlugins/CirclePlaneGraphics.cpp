#include "CirclePlaneGraphics.h"

#include "Geometry/MeshGeometryUtils.h"

CirclePlaneGraphics::CirclePlaneGraphics( const CirclePlaneGraphics::Params& params )
{
    this->setAncillary( true ); // this container not to be seen in the scene list

    std::shared_ptr<MR::ObjectMesh> gfx = std::make_shared<MR::ObjectMesh>();
    MR::Mesh mesh =
        GeometryUtils::makeCircle( MR::Vector3f(), MR::Vector3f::plusZ(), params.radius, params.pointsCount );
    gfx->setMesh( std::make_shared<MR::Mesh>( std::move( mesh ) ) );
    gfx->setFrontColor( params.colors.color, false );
    gfx->setBackColor( params.colors.color );
    gfx->setAncillary( true );
    gfx->setName( "PlaneGFX" );
    gfx->setPickable( false );
    gfx->setVisualizeProperty(
        params.highlightBorder, MR::MeshVisualizePropertyType::BordersHighlight, MR::ViewportMask::all() );
    gfx->setBordersColor( params.colors.borderColor );

    this->addChild( gfx );
    circleGfx_ = std::move( gfx );
}

CirclePlaneGraphics::~CirclePlaneGraphics()
{
    circleGfx_->detachFromParent();
    circleGfx_.reset();
}

void CirclePlaneGraphics::setPosition( const MR::Vector3f& p, const MR::Vector3f& dir )
{
    MR::AffineXf3f xf( MR::Matrix3f::rotation( MR::Vector3f::plusZ(), dir ), p );
    circleGfx_->setXf( xf );
}

bool CirclePlaneGraphics::isVisible() const
{
    return circleGfx_->isVisible();
}

void CirclePlaneGraphics::setVisible( bool v )
{
    circleGfx_->setVisible( v );
}

void CirclePlaneGraphics::setVisible( bool v, MR::ViewportMask viewportMask )
{
    circleGfx_->setVisible( v, viewportMask );
}
