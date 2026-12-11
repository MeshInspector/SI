#include "ManualAlignViewportsHelper.h"

#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRVisualObject.h"
#include "MRViewer/MRViewer.h"
#include "MRViewer/MRViewport.h"

namespace ManualAlignViewports
{

using namespace MR;

FFPViewportsIds setupFixedFloatingPreviewViewports()
{
    auto* viewer = &getViewerInstance();

    auto bounds = viewer->getViewportsBounds();
    for ( int i = int( viewer->viewport_list.size() ) - 1; i > 0; --i )
        viewer->erase_viewport( i );

    FFPViewportsIds res;
    res.floatingId = viewer->viewport().id;

    auto objs = getAllObjectsInTree<VisualObject>( &SceneRoot::get(), ObjectSelectivityType::Any );
    const auto updateMasks = [&objs, activeViewportId = res.floatingId] ( ViewportId newVpId )
    {
        for ( auto& obj : objs )
        {
            auto masks = obj->getAllVisualizeProperties();
            for ( auto& mask : masks )
                mask.set( newVpId, mask.contains( activeViewportId ) );

            obj->setAllVisualizeProperties( masks );
        }
    };

    ViewportRectangle rect;
    Vector2f center( floor( 0.5f * ( bounds.min.x + bounds.max.x ) ),
                     floor( 0.5f * ( bounds.min.y + bounds.max.y ) ) );
    rect.min.x = bounds.min.x;
    rect.min.y = center.y;
    rect.max.x = center.x;
    rect.max.y = bounds.max.y;
    viewer->viewport( res.floatingId ).setViewportRect( rect );
    viewer->viewport( res.floatingId ).setLabel( "Floating" );

    rect.min.x = bounds.min.x;
    rect.min.y = bounds.min.y;
    rect.max.x = center.x;
    rect.max.y = center.y;
    res.fixedId = viewer->append_viewport( rect );
    viewer->viewport( res.fixedId ).setLabel( "Fixed" );
    updateMasks( res.fixedId );

    rect.min.x = center.x;
    rect.min.y = bounds.min.y;
    rect.max.x = bounds.max.x;
    rect.max.y = bounds.max.y;
    res.previewId = viewer->append_viewport( rect );
    viewer->viewport( res.previewId ).setLabel( "Preview" );
    updateMasks( res.previewId );

    return res;
}

void restoreSingleViewport()
{
    auto* viewer = &getViewerInstance();
    auto bounds = viewer->getViewportsBounds();
    for ( int i = int( viewer->viewport_list.size() ) - 1; i > 0; --i )
        viewer->erase_viewport( i );
    ViewportRectangle rect = bounds;
    viewer->viewport().setViewportRect( rect );
    viewer->viewport().setLabel( {} );
}

VisibilityBackup prepareVisibilityBackup()
{
    VisibilityBackup res;
    auto objects = getAllObjectsInTree<VisualObject>( &SceneRoot::get() );
    for ( auto& obj : objects )
    {
        res.push_back( { obj, obj->visibilityMask() } );
        obj->setVisibilityMask( ViewportMask() );
    }
    return res;
}

void restoreVisibilityBackup( VisibilityBackup&& backup )
{
    for ( auto [obj, mask] : backup )
        obj->setVisibilityMask( mask );
}

}