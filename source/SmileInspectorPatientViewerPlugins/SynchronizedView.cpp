#include "SynchronizedView.h"

namespace
{

void sSynchronize()
{
    if ( MR::Viewer::instance()->viewport_list.size() <= 1 )
        return;

    const auto activeViewportIndex = MR::Viewer::instanceRef().selected_viewport_index;
    const auto& activeViewport = MR::Viewer::instance()->viewport_list[activeViewportIndex];
    const auto& paramsActiveViewport = activeViewport.getParameters();

    bool needResetupScene = false;
    for ( int index = 0; index < MR::Viewer::instance()->viewport_list.size(); ++index )
    {
        if ( index == activeViewportIndex )
            continue;

        auto& viewport = MR::Viewer::instance()->viewport_list[index];
        viewport.resetRedrawFlag();
        viewport.setCameraTrackballAngle( paramsActiveViewport.cameraTrackballAngle );
        viewport.setCameraTranslation( paramsActiveViewport.cameraTranslation );
        viewport.setCameraViewAngle( paramsActiveViewport.cameraViewAngle );
        viewport.setCameraZoom( paramsActiveViewport.cameraZoom );
        if ( !needResetupScene )
            needResetupScene = viewport.getRedrawFlag();
    }
    if ( needResetupScene )
        MR::Viewer::instance()->setupScene();
}

} // namespace

void SynchronizedView::init( MR::Viewer* viewer_ )
{
    MR::ViewerPlugin::init( viewer_ );
    MR::MultiListener<MR::PreDrawListener>::connect( viewer_ );
}

void SynchronizedView::shutdown()
{
    MR::MultiListener<MR::PreDrawListener>::disconnect();
    MR::ViewerPlugin::shutdown();
}

void SynchronizedView::preDraw_()
{
    sSynchronize();
}

MRVIEWER_PLUGIN_REGISTRATION( SynchronizedView );
