#include "BrushWidget.h"

#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"

#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRObjectMesh.h"

void IAccumulatingBrush::restoreObjectColoring_()
{
    if ( !backup_ )
    {
        return;
    }

    const std::shared_ptr<MR::ObjectMesh> objMesh = std::dynamic_pointer_cast<MR::ObjectMesh>( activeObject_ );
    assert( objMesh );
    objMesh->setColoringType( backup_->colType );
    objMesh->setFacesColorMap( *backup_->faceColorsOrg );

    backup_ = {};
}

void IAccumulatingBrush::setActive( const bool active )
{
    isActive_ = active;
    if ( active )
    {
        connect( MR::Viewer::instance() );
    }
    else
    {
        restoreObjectColoring_();
        disconnect();
    }
}

bool IAccumulatingBrush::onMouseMove_( int /*x*/, int /*y*/ )
{
    const MR::ViewportId hoveredViewportId = MR::Viewer::instanceRef().getHoveredViewportId();
    assert( hoveredViewportId.valid() );
    const auto& [obj, pick] = MR::Viewer::instanceRef()
                                  .viewport( hoveredViewportId )
                                  .pickRenderObject( collectPickableObjects(
                                      DataModel::MeshProtectedPropertyType::None, hoveredViewportId ) );
    if ( !obj &&
         ( !activeObject_ ||
           !mousePressed_ ) ) // Nothing hovered, no selection is being accumulated -> drop plugin state to default
    {
        restoreObjectColoring_();
        selectedFaces_ = {};
        activeObject_ = {};
        return false;
    }
    if ( mousePressed_ ) // Selection on one object is being accumulated, and other object is hovered -> ignore hover of
                         // other object
    {
        assert( activeObject_ );
        if ( activeObject_ != obj )
        {
            return false;
        }
    }
    else // No selection is being accumulated, and another object became hovered (i.e. hovered not activeObject_, and
         // activeObject_ may be both empty or not empty)
    {
        assert( obj );
        restoreObjectColoring_();
        activeObject_ = obj;
    }

    const std::shared_ptr<MR::ObjectMesh> objMesh = std::dynamic_pointer_cast<MR::ObjectMesh>( activeObject_ );
    assert( objMesh );

    MR::FaceBitSet pickedFaces( objMesh->meshPtr()->topology.faceSize() );
    pickedFaces.set( pick.face );
    MR::expand( objMesh->meshPtr()->topology, pickedFaces, influence_ );
    if ( mousePressed_ )
    {
        assert( !selectedFaces_.empty() );
        selectedFaces_ |= pickedFaces;
    }
    else
    {
        selectedFaces_ = pickedFaces;

        if ( !backup_ )
        {
            backup_ = std::make_shared<ColoringBackup>();
            backup_->colType = objMesh->getColoringType();
            backup_->faceColorsOrg = std::make_shared<MR::FaceColors>( objMesh->getFacesColorMap() );
        }
    }

    // draw spot
    {
        objMesh->setColoringType( MR::ColoringType::FacesColorMap );
        MR::FaceColors colorMap(
            objMesh->meshPtr()->topology.faceSize(), objMesh->getFrontColor( objMesh->isSelected() ) );
        for ( const MR::FaceId f : selectedFaces_ )
        {
            colorMap[f] = selectedColor_;
        }
        objMesh->setFacesColorMap( colorMap );
    }

    return true;
}

bool IAccumulatingBrush::onMouseDown_( MR::MouseButton btn, int /*modifiers*/ )
{
    if ( btn != MR::MouseButton::Left )
    {
        return false;
    }
    if ( selectedFaces_.empty() )
    {
        return false;
    }

    mousePressed_ = true;

    return true;
}
bool IAccumulatingBrush::onMouseUp_( MR::MouseButton btn, int /*modifiers*/ )
{
    if ( btn != MR::MouseButton::Left )
    {
        return false;
    }
    if ( !mousePressed_ )
    {
        return false;
    }

    mousePressed_ = false;

    const bool res = operationOnMouseUp_();
    restoreObjectColoring_();
    selectedFaces_ = {};
    activeObject_ = {};
    return res;
}

void DeleteBrush::drawToolParameters()
{
    SI::UI::slider( "Influence", influence_, 0, 30 );
}

bool DeleteBrush::operationOnMouseUp_()
{
    std::shared_ptr<MR::ObjectMesh> objMesh = std::dynamic_pointer_cast<MR::ObjectMesh>( activeObject_ );
    assert( objMesh.operator bool() );

    objMesh->varMesh()->deleteFaces( selectedFaces_ );
    selectedFaces_ = {};
    objMesh->setDirtyFlags( MR::DIRTY_ALL );

    return true;
}
