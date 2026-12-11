#include "ScreenSpaceSelector.h"

#include "SelectPrimitivesPlugin.h"

#include "MRMesh/MRChangeSelectionAction.h"
#include "MRMesh/MRObjectMesh.h"
#include "MRMesh/MRObjectPoints.h"
#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRPointCloud.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRSelectScreenLasso.h"

ScreenSpaceSelector::ScreenSpaceSelector()
{
    // edit: getObjects
    meshObjs_ = SelectPrimitivesPlugin::instance()->getVisibleObjects();
    cloudObjs_ =
        MR::getAllObjectsInTree<MR::ObjectPoints>( &MR::SceneRoot::get(), MR::ObjectSelectivityType::Selectable );
    // edit

    faceSelections_.resize( meshObjs_.size() );
    pointSelections_.resize( cloudObjs_.size() );
}

void ScreenSpaceSelector::findUnderPixelMask(
    const MR::BitSet& selectedPixels, bool selectVisibleOnly, bool selectBackFaces )
{
    const auto& viewport = MR::Viewport::get();

    std::vector<MR::ObjectMesh*> occludingMeshes;
    for ( auto& objMesh : meshObjs_ )
        occludingMeshes.emplace_back( objMesh.get() );

    for ( auto i = 0; i < meshObjs_.size(); ++i )
        faceSelections_[i] = findIncidentFaces(
            viewport, selectedPixels, *meshObjs_[i], selectVisibleOnly, selectBackFaces, &occludingMeshes );
    appendGPUVisibleFaces( viewport, selectedPixels, meshObjs_, faceSelections_, selectBackFaces );

    for ( auto i = 0; i < cloudObjs_.size(); ++i )
        pointSelections_[i] =
            findVertsInViewportArea( viewport, selectedPixels, *cloudObjs_[i], selectBackFaces, selectVisibleOnly );
}

void ScreenSpaceSelector::findUnderCursor()
{
    const auto [obj, point] = MR::Viewport::get().pick_render_object();
    // edit: condition should not require object selected
    if ( obj )
    {
        if ( auto objMesh = std::dynamic_pointer_cast<MR::ObjectMesh>( obj ) )
        {
            for ( auto i = 0; i < meshObjs_.size(); ++i )
                if ( objMesh == meshObjs_[i] )
                    faceSelections_[i].autoResizeSet( point.face );
        }
        else if ( auto objPoints = std::dynamic_pointer_cast<MR::ObjectPoints>( obj ) )
        {
            for ( auto i = 0; i < cloudObjs_.size(); ++i )
                if ( objPoints == cloudObjs_[i] )
                    pointSelections_[i].autoResizeSet( point.vert );
        }
    }
}

void ScreenSpaceSelector::findAll()
{
    for ( auto i = 0; i < meshObjs_.size(); ++i )
        faceSelections_[i] = meshObjs_[i]->meshPtr()->topology.getValidFaces();

    for ( auto i = 0; i < cloudObjs_.size(); ++i )
        pointSelections_[i] = cloudObjs_[i]->pointCloudPtr()->validPoints;
}

void ScreenSpaceSelector::selectPrimitivesWithUndo( const std::string& undoName, int modifiers )
{
    SCOPED_HISTORY( undoName );

    for ( auto i = 0; i < meshObjs_.size(); ++i )
    {
        auto& objMesh = meshObjs_[i];
        auto& sel = faceSelections_[i];

        AppendHistory<MR::ChangeMeshFaceSelectionAction>( "faces", objMesh );
        objMesh->selectFaces( apply_( objMesh->getSelectedFaces(), std::move( sel ), modifiers ) );
    }

    for ( auto i = 0; i < cloudObjs_.size(); ++i )
    {
        auto& objPoints = cloudObjs_[i];
        auto& sel = pointSelections_[i];

        AppendHistory<MR::ChangePointPointSelectionAction>( "points", objPoints );
        objPoints->selectPoints( apply_( objPoints->getSelectedPoints(), std::move( sel ), modifiers ) );
    }
}

template <typename T>
MR::TaggedBitSet<T> ScreenSpaceSelector::apply_(
    const MR::TaggedBitSet<T>& currSel, MR::TaggedBitSet<T> update, int modifiers ) const
{
    modifiers &= GLFW_MOD_SHIFT | GLFW_MOD_CONTROL;
    switch ( modifiers )
    {
    case 0:
        return update;

    case GLFW_MOD_SHIFT:
        update = currSel - update;
        return update;

    case GLFW_MOD_CONTROL:
        update |= currSel;
        return update;

    case GLFW_MOD_SHIFT | GLFW_MOD_CONTROL:
        update ^= currSel;
        return update;
    }
    MR_UNREACHABLE
}
