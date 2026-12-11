#include "CameraUtils.h"

namespace CameraUtils
{

void setVisibility( const MR::ViewportId viewportId, const bool upperVisible, const bool lowerVisible )
{
    for ( const auto& it :
          { std::make_pair( JawType::Upper, upperVisible ), std::make_pair( JawType::Lower, lowerVisible ) } )
    {
        if ( auto jaw = DataModel::getJaw( DataModel::getActiveJawPair(), it.first ) )
        {
            jaw->setVisible( it.second, { viewportId } );
        }
    }
}

CameraDirection CameraDirection::getFrontView()
{
    return { -DataModel::getGlobalFacialDirection(), DataModel::getGlobalOcclusalDirection() };
}

CameraDirection CameraDirection::getTopView()
{
    return { -DataModel::getGlobalOcclusalDirection(), -DataModel::getGlobalFacialDirection() };
}

CameraDirection CameraDirection::getBottomView()
{
    return { DataModel::getGlobalOcclusalDirection(), DataModel::getGlobalFacialDirection() };
}

CameraDirection CameraDirection::getLeftView()
{
    const auto& up = DataModel::getGlobalOcclusalDirection();
    const auto dir = MR::cross( DataModel::getGlobalFacialDirection(), up );
    return { dir, up };
}

CameraDirection CameraDirection::getRightView()
{
    const auto& up = DataModel::getGlobalOcclusalDirection();
    const auto dir = -MR::cross( DataModel::getGlobalFacialDirection(), up );
    return { dir, up };
}

CameraDirection CameraDirection::getChinUpView()
{
    const float angle = MLHelpers::getConfig<float, "technical.GlobalChinUpAngleDegrees">();
    const auto dir = -DataModel::getGlobalFacialDirection();
    const auto& up = DataModel::getGlobalOcclusalDirection();
    const auto rotMat = MR::Matrix3f::rotation( MR::cross( dir, up ), angle * MR::PI2_F / 180.0f );
    return { rotMat * dir, rotMat * up };
}

CameraDirection CameraDirection::getBackView()
{
    return { DataModel::getGlobalFacialDirection(), DataModel::getGlobalOcclusalDirection() };
}

void setCameraDirection( const MR::ViewportId viewportId, const MR::Vector3f& newDir, const MR::Vector3f& up )
{
    // cameraLookAlong asserts strict orthogonality, but callers may combine a dynamic direction
    // (e.g. a tilted cutting plane normal) with a fixed global up, so project the direction out
    const auto dir = newDir.normalized();
    auto orthoUp = up - dir * MR::dot( up, dir );
    if ( orthoUp.lengthSq() < 1e-6f ) // up is (anti)parallel to the direction: any perpendicular fits
        orthoUp = dir.perpendicular().first;
    else
        orthoUp = orthoUp.normalized();

    MR::Viewer::instance()->viewport( viewportId ).cameraLookAlong( newDir, orthoUp );
}

void setCamera(
    const MR::ViewportId viewportId, const MR::Vector3f& newDir, const MR::Vector3f& up, const float fitDataScale )
{
    setCameraDirection( viewportId, newDir, up );
    MR::Viewer::instance()
        ->viewport( viewportId )
        .preciseFitDataToScreenBorder( { fitDataScale, false, MR::FitMode::SelectableObjects } );
}

float defaultCameraFitScale()
{
    return MLHelpers::getConfig<float, "technical.DefaultCameraFitDataScale">();
}

void setFrontView( const MR::ViewportId viewportId )
{
    const auto& camera = CameraDirection::getFrontView();
    setVisibility( viewportId, true, true );
    setCamera( viewportId, camera.dir, camera.up, defaultCameraFitScale() );
}

void setTopView( const MR::ViewportId viewportId )
{
    const auto& camera = CameraDirection::getTopView();
    setVisibility( viewportId, false, true );
    setCamera( viewportId, camera.dir, camera.up, defaultCameraFitScale() );
}

void setBottomView( const MR::ViewportId viewportId )
{
    const auto& camera = CameraDirection::getBottomView();
    setVisibility( viewportId, true, false );
    setCamera( viewportId, camera.dir, camera.up, defaultCameraFitScale() );
}

void setLeftView( const MR::ViewportId viewportId )
{
    const auto& camera = CameraDirection::getLeftView();
    setVisibility( viewportId, true, true );
    setCamera( viewportId, camera.dir, camera.up, defaultCameraFitScale() );
}

void setRightView( const MR::ViewportId viewportId )
{
    const auto& camera = CameraDirection::getRightView();
    setVisibility( viewportId, true, true );
    setCamera( viewportId, camera.dir, camera.up, defaultCameraFitScale() );
}

void setBackView( const MR::ViewportId viewportId )
{
    const auto& camera = CameraDirection::getBackView();
    setVisibility( viewportId, true, true );
    setCamera( viewportId, camera.dir, camera.up, defaultCameraFitScale() );
}

void setChinUpView( const MR::ViewportId viewportId )
{
    const auto& camera = CameraDirection::getChinUpView();
    setVisibility( viewportId, true, true );
    setCamera( viewportId, camera.dir, camera.up, defaultCameraFitScale() );
}

void setJawTopView( const MR::ViewportId viewportId, const JawType jawType )
{
    if ( const auto& jawPair = DataModel::getActiveJawPair() )
    {
        const auto& globalOcclusalDirection = jawPair->getGlobalOcclusalDirection()
            ? *jawPair->getGlobalOcclusalDirection()
            : DataModel::getGlobalOcclusalDirection();
        const auto& globalFacialDirection = jawPair->getGlobalFacialDirection() ? *jawPair->getGlobalFacialDirection()
                                                                                : DataModel::getGlobalFacialDirection();
        setVisibility( viewportId, jawType == JawType::Upper, jawType == JawType::Lower );
        setCamera(
            viewportId, jawType == JawType::Lower ? -globalOcclusalDirection : globalOcclusalDirection,
            globalFacialDirection, defaultCameraFitScale() );
    }
}

void setView( const MR::ViewportId viewportId, const Projection projection )
{
    switch ( projection )
    {
    case Projection::Facial:
        setFrontView( viewportId );
        return;
    case Projection::Back:
        setBackView( viewportId );
        return;
    case Projection::Left:
        setLeftView( viewportId );
        return;
    case Projection::Right:
        setRightView( viewportId );
        return;
    case Projection::Top:
        setTopView( viewportId );
        return;
    case Projection::Bottom:
        setBottomView( viewportId );
        return;
    case Projection::ChinUp:
        setChinUpView( viewportId );
        return;
    case Projection::Upper:
        setJawTopView( viewportId, JawType::Upper );
        return;
    case Projection::Lower:
        setJawTopView( viewportId, JawType::Lower );
        return;
    }
}

} // namespace CameraUtils
