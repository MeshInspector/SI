#include "OcclusalMidPlaneGraphics.h"

#include "CirclePlaneGraphics.h"

namespace
{
const MR::Color& lateralLineColor()
{
    return MLHelpers::getConfig<MR::Color, "technical.Plugins.OcclusalFacialSetup.LateralLineColor">();
}

} // namespace

OcclusalMidPlaneGraphics::OcclusalMidPlaneGraphics( const OcclusalMidPlaneGraphics::Params& params )
  : occlusalPlaneGfx_(
        std::make_shared<CirclePlaneGraphics>( CirclePlaneGraphics::Params{
            params.occlusalPlaneColors, params.highlightBorders, params.radius, params.pointsCount } ) ),
    midPlaneGfx_(
        std::make_shared<CirclePlaneGraphics>( CirclePlaneGraphics::Params{
            params.midPlaneColors, params.highlightBorders, params.radius, params.pointsCount } ) ),
    lateralPlaneGfx_(
        std::make_shared<CirclePlaneGraphics>( CirclePlaneGraphics::Params{
            { MR::Color{ MR::Vector4i{} }, lateralLineColor() },
            params.highlightBorders,
            params.radius,
            params.pointsCount } ) ),
    radius_( params.radius )
{
    this->addChild( occlusalPlaneGfx_ );
    this->addChild( midPlaneGfx_ );
    this->addChild( lateralPlaneGfx_ );
}

OcclusalMidPlaneGraphics::~OcclusalMidPlaneGraphics()
{
    if ( occlusalPlaneGfx_ )
    {
        occlusalPlaneGfx_->detachFromParent();
        occlusalPlaneGfx_.reset();
    }

    if ( midPlaneGfx_ )
    {
        midPlaneGfx_->detachFromParent();
        midPlaneGfx_.reset();
    }
}

void OcclusalMidPlaneGraphics::updatePosition(
    const MR::Vector3f& p, const MR::Vector3f& occlusal, const MR::Vector3f& facial, const MR::Vector3f& side )
{
    occlusal_ = occlusal;
    facial_ = facial;
    lateral_ = side;

    occlusalPlaneGfx_->setPosition( p, occlusal );
    midPlaneGfx_->setPosition( p, MR::cross( facial, occlusal ) );
    lateralPlaneGfx_->setPosition( p, MR::cross( side, occlusal ) );
}

bool OcclusalMidPlaneGraphics::isOcclusalPlaneVisible() const
{
    return occlusalPlaneGfx_->isVisible();
}

void OcclusalMidPlaneGraphics::setOcclusalPlaneVisible( bool v )
{
    occlusalPlaneGfx_->setVisible( v );
}

void OcclusalMidPlaneGraphics::setOcclusalPlaneVisible( bool v, MR::ViewportMask viewportMask )
{
    occlusalPlaneGfx_->setVisible( v, viewportMask );
}

bool OcclusalMidPlaneGraphics::isMidPlaneVisible() const
{
    return midPlaneGfx_->isVisible();
}

void OcclusalMidPlaneGraphics::setMidplanelVisible( bool v )
{
    midPlaneGfx_->setVisible( v );
}

void OcclusalMidPlaneGraphics::setMidplanelVisible( bool v, MR::ViewportMask viewportMask )
{
    midPlaneGfx_->setVisible( v, viewportMask );
}

bool OcclusalMidPlaneGraphics::isLateralPlaneVisible() const
{
    return lateralPlaneGfx_->isVisible();
}

void OcclusalMidPlaneGraphics::setLateralPlanelVisible( bool v )
{
    lateralPlaneGfx_->setVisible( v );
}

void OcclusalMidPlaneGraphics::setLateralPlanelVisible( bool v, MR::ViewportMask viewportMask )
{
    lateralPlaneGfx_->setVisible( v, viewportMask );
}

void OcclusalMidPlaneGraphics::setFacialDirection( MR::Vector3f direction )
{
    facial_ = direction;
}

MR::Vector3f OcclusalMidPlaneGraphics::getOcclusalPlaneDirection() const
{
    return occlusal_;
}

MR::Vector3f OcclusalMidPlaneGraphics::getMidPlaneDirection() const
{
    return facial_;
}
