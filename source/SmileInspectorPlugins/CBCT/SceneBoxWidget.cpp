#include "SceneBoxWidget.h"

#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRSceneColors.h"
#include "MRMesh/MRSphereObject.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRMouse.h"
#include "MRViewer/MRViewer.h"
#include "MRViewer/MRViewerInstance.h"
#include "MRViewer/MRViewport.h"

namespace CbctTools
{

using namespace MR;


SceneBoxWidget::SceneBoxWidget( Object& parent, const Params& params ):
    maxBox_( params.maxBox ),
    voxelSize_( params.voxelSize )
{
    for ( int i = 0; i < 8; ++i )
    {
        auto cs = std::make_shared<SphereObject>();
        cs->setName( std::to_string( i ) + "ControlSphere" );
        cs->setAncillary( true );
        cs->setFrontColor( Color::gray(), false );
        cs->setGlobalAlpha( 255 );
        cs->setMainFeatureAlpha( 1.f );
        cs->setVisualizeProperty( false, DimensionsVisualizePropertyType::diameter, ViewportMask::all() );
        cs->setDecorationsColor( Color::transparent(), false );
        cs->setRadius( params.sphereRadius );
        cs->setVisible( params.drawControls );
        parent.addChild( cs );
        controlSpheres_[i] = cs;
    }

    std::shared_ptr<Polyline3> polyline = std::make_shared<Polyline3>();
    auto& points = polyline->points;
    points.resize( 16 );
    points[0_v] = Vector3f( 0.f, 0.f, 0.f );
    points[1_v] = Vector3f( 1.f, 0.f, 0.f );
    points[2_v] = Vector3f( 1.f, 1.f, 0.f );
    points[3_v] = Vector3f( 0.f, 1.f, 0.f );

    for ( int i = 0; i < 4; ++i )
    {
        points[VertId( i + 4 )] = points[VertId( i )];
        points[VertId( i + 4 )].z = 1.f;
        points[VertId( i + 8 )] = points[VertId( i )];
        points[VertId( i + 12 )] = points[VertId( i + 4 )];
    }

    auto& topology = polyline->topology;
    topology.vertResize( 16 );
    for ( int i = 0; i < 4; ++i )
    {
        topology.makeEdge( VertId( i ), VertId( ( i + 1 ) % 4 ) );
        topology.makeEdge( VertId( i + 4 ), VertId( ( i + 1 ) % 4 + 4 ) );
        topology.makeEdge( VertId( i + 8), VertId( i + 12 ) );
    }

    boxObj_ = std::make_shared<ObjectLines>();
    boxObj_->setPolyline( polyline );
    boxObj_->setAncillary( true );
    boxObj_->setName( "Scene Box" );
    boxObj_->setFrontColor( SceneColors::get( SceneColors::Type::Labels ), false );
    boxObj_->setVisible( true );
    parent.addChild( boxObj_ );
}

SceneBoxWidget::~SceneBoxWidget()
{
    FilterHistoryByCondition( [&] ( const std::shared_ptr<HistoryAction>& action ) { return bool( std::dynamic_pointer_cast< ChangeBoxUIAction >( action ) ); }, true );
    boxObj_->detachFromParent();
    for ( const auto& cs : controlSpheres_ )
        cs->detachFromParent();
}

const Box3i& SceneBoxWidget::getBox() const
{
    return storedBox_;
}

void SceneBoxWidget::setBox( const Box3i& box )
{
    if ( storedBox_ == box )
        return;
    storedBox_ = box;
    for ( int i = 0; i < 3; ++i )
    {
        storedBox_.min[i] = std::clamp( box.min[i], maxBox_.min[i], maxBox_.max[i] - 1 );
        storedBox_.max[i] = std::clamp( box.max[i], maxBox_.min[i] + 1, maxBox_.max[i] );
    }

    boxObj_->setXf( AffineXf3f::translation( mult( Vector3f( box.min ), voxelSize_ ) ) * AffineXf3f::linear( Matrix3f::scale( mult( Vector3f( box.size() ), voxelSize_ ) ) ) );
    for ( int i = 0; i < 8; ++i )
    {
        Vector3f center;
        center.x = ( ( i & 0b001 ) == 0 ? storedBox_.min.x : storedBox_.max.x ) * voxelSize_.x;
        center.y = ( ( i & 0b010 ) == 0 ? storedBox_.min.y : storedBox_.max.y ) * voxelSize_.y;
        center.z = ( ( i & 0b100 ) == 0 ? storedBox_.min.z : storedBox_.max.z ) * voxelSize_.z;
        controlSpheres_[i]->setCenter( center );
    }
}

void SceneBoxWidget::setVisible( bool visible )
{
    boxObj_->setVisible( visible );
    for ( const auto& cs : controlSpheres_ )
        cs->setVisible( visible );
}

void SceneBoxWidget::setVoxelSize( const Vector3f& newVoxelSize )
{
    voxelSize_ = newVoxelSize;
}

void SceneBoxWidget::setMaxBox( const MR::Box3i& maxBox )
{
    maxBox_ = maxBox;
}

void SceneBoxWidget::setSphereRadius( float r )
{
    for ( auto& cs : controlSpheres_ )
        cs->setRadius( r );
}

bool SceneBoxWidget::onMouseDown_( MouseButton btn, int modifiers )
{
    if ( btn != MouseButton::Left || modifiers != 0 )
        return false;
    if ( hoveredSphere_ == -1 )
        return false;
    moveSphereMode_ = true;
    deferredHistory_ = std::make_shared<ChangeBoxUIAction>( *this );
    return true;
}

bool SceneBoxWidget::onMouseMove_( int x, int y )
{
    if ( !moveSphereMode_ )
    {
        auto [obj, pick] = getViewerInstance().viewport().pickRenderObject();
        int i = 0;
        hoveredSphere_ = -1;
        for ( auto& cs : controlSpheres_ )
        {
            if ( cs != obj )
                cs->setFrontColor( Color::gray(), false );
            else
            {
                cs->setFrontColor( Color::red(), false );
                hoveredSphere_ = i;
                startMoveBox_ = getBox();
                startMoveWorldControlPos_ = cs->worldXf()( pick.point );
            }
            ++i;
        }
        return hoveredSphere_ != -1;
    }

    // moveSphereMode_
    if ( hoveredSphere_ == -1 )
    {
        assert( false );
        return false;
    }
    auto& viewerRef = getViewerInstance();
    auto& vp = viewerRef.viewport();

    auto vpZ = vp.projectToViewportSpace( startMoveWorldControlPos_ ).z;

    AffineXf3f xf;
    if ( auto parent = controlSpheres_[hoveredSphere_]->parent() )
        xf = parent->worldXf().inverse();
    auto newPos = xf( vp.unprojectFromViewportSpace( viewerRef.screenToViewport( Vector3f{ float( x ),float( y ),vpZ }, vp.id ) ) );

    Vector3i newMinCorner = startMoveBox_.min;
    Vector3i newMaxCorner = startMoveBox_.max;

    // for each dimension (x, y, z)
    for ( int i = 0; i < 3; ++i )
    {
        // if hovered sphere is minimum by this dimension, it defines new minimum corner
        if ( ( hoveredSphere_ & ( 1 << i ) ) == 0 )
        {
            newMinCorner[i] = std::clamp( int( std::round( newPos[i] / voxelSize_[i] ) ), maxBox_.min[i], maxBox_.max[i] );
            newMaxCorner[i] = std::max( newMaxCorner[i], newMinCorner[i] + 1 );
        }
        // otherwise, it defines new maximum corner
        else
        {
            newMaxCorner[i] = std::clamp( int( std::round( newPos[i] / voxelSize_[i] ) ), maxBox_.min[i], maxBox_.max[i] );
            newMinCorner[i] = std::min( newMinCorner[i], newMaxCorner[i] - 1 );
        }
    }

    setBox( Box3i{ newMinCorner, newMaxCorner } );
    return true;
}

bool SceneBoxWidget::onMouseUp_( MouseButton btn, int )
{
    if ( !moveSphereMode_ )
        return false;
    if ( btn != MouseButton::Left )
        return false;
    moveSphereMode_ = false;
    if ( deferredHistory_ )
    {
        AppendHistory( deferredHistory_ );
        deferredHistory_.reset();
    }
    return true;
}



}
