#include "SeedsBrushWidget.h"

#include "SmileInspectorBasicUtils/PlatformUI.h"

#include "MRMesh/MRAABBTreePoints.h"
#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRChangeMeshAction.h"
#include "MRMesh/MRChangeMeshDataAction.h"
#include "MRMesh/MRChangeSelectionAction.h"
#include "MRMesh/MREdgePaths.h"
#include "MRMesh/MREnumNeighbours.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRFillHoleNicely.h"
#include "MRMesh/MRFinally.h"
#include "MRMesh/MRLaplacian.h"
#include "MRMesh/MRMeshFwd.h"
#include "MRMesh/MRMeshRelax.h"
#include "MRMesh/MRObjectMesh.h"
#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRParallelFor.h"
#include "MRMesh/MRPartialChangeMeshAction.h"
#include "MRMesh/MRPointCloudRadius.h"
#include "MRMesh/MRPointsProject.h"
#include "MRMesh/MRPointsToMeshProjector.h"
#include "MRMesh/MRPositionVertsSmoothly.h"
#include "MRMesh/MRProjectionMeshAttribute.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRingIterator.h"
#include "MRMesh/MRSurfaceDistance.h"
#include "MRMesh/MRTimer.h"
#include "MRViewer/MRGladGlfw.h"
#include "MRViewer/MRPalette.h"
#include "MRViewer/MRSceneCache.h"
#include "MRViewer/MRSurfaceManipulationWidget.h"

static void findSpaceDistancesAndVerts(
    const MR::Mesh& mesh, const MR::VertBitSet& start, float range, MR::VertScalars& distances, MR::VertBitSet& verts,
    bool codirected, const MR::VertBitSet* untouchable )
{
    // note! better update bitset for interesting verts than check for all verts from distances
    MR_TIMER;
    auto tree = MR::AABBTreePoints( mesh.points, start );

    MR::EnumNeihbourVertices e;
    e.run(
        mesh.topology, start,
        [&]( MR::VertId v )
        {
            const auto proj = findProjectionOnPoints( mesh.points[v], tree );
            const float dist = std::sqrt( proj.distSq );
            const bool valid =
                ( dist <= range ) && ( !codirected || ( MR::dot( mesh.normal( v ), mesh.normal( proj.vId ) ) >= 0.f ) );
            verts.set( v, valid );
            bool canChange = !untouchable || dist < distances[v] || !untouchable->test( v );
            if ( canChange )
                distances[v] = dist;
            return valid;
        } );
}

SeedsBrushWidget::SeedsBrushWidget()
{}

SeedsBrushWidget::~SeedsBrushWidget()
{
    reset();
}

void SeedsBrushWidget::setCallBackMouseUp( std::function<void( const MR::VertBitSet& region )> callback )
{
    callbackMouseUp_ = std::move( callback );
}

void SeedsBrushWidget::setAreaColor( const MR::Color& color )
{
    settings_.areaColor = color;
    updateTexture();
}

void SeedsBrushWidget::init( const std::shared_ptr<MR::ObjectMesh>& objectMesh )
{
    assert( objectMesh );
    obj_ = objectMesh;

    if ( firstInit_ )
    {
        firstInit_ = false;
    }
    if ( !palette_ )
    {
        palette_ = std::make_shared<MR::Palette>( MR::Palette::DefaultColors );
        palette_->setFilterType( MR::FilterType::Linear );
    }

    size_t numV = obj_->meshPtr()->topology.lastValidVert() + 1;

    const float rangeLength = static_cast<float>( MR::Palette::DefaultColors.size() - 1 );
    palette_->setRangeMinMax( rangeLength * -0.5f, rangeLength * 0.5f );

    valueChanges_.clear();
    obj_->setAncillaryUVCoords( MR::VertUVCoords( numV, { 0.5f, 1.f } ) );

    reallocData_( numV );

    updateTexture();

    initConnections_();

    mousePressed_ = false;
    mousePos_ = { -1, -1 };
}

void SeedsBrushWidget::reset()
{
    obj_->clearAncillaryTexture();
    obj_.reset();

    clearData_();

    resetConnections_();
    mousePressed_ = false;
}

void SeedsBrushWidget::setFixedRegion( const MR::FaceBitSet& region )
{
    unchangeableVerts_ = getIncidentVerts( obj_->meshPtr()->topology, region );
}

void SeedsBrushWidget::setSettings( const Settings& settings )
{
    if ( mousePressed_ )
        return;

    settings_ = settings;
    settings_.radius = std::max( settings_.radius, 1.e-5f );
    updateRegion_( mousePos_ );
}

void SeedsBrushWidget::updateTexture()
{
    MR::MeshTexture texture;
    texture.pixels = { settings_.areaColor, MR::Color( 0, 0, 0, 0 ) };
    texture.resolution = { 1, 2 };

    obj_->setAncillaryTexture( texture );
}

bool SeedsBrushWidget::onMouseDown_( MR::MouseButton button, int modifiers )
{
    std::ignore = modifiers;
    if ( button != MR::MouseButton::Left )
        return false;

    MR::ObjAndPick objAndPick;
    if ( ignoreOcclusion_ )
        objAndPick =
            MR::getViewerInstance().viewport().pickRenderObject( { { static_cast<MR::VisualObject*>( obj_.get() ) } } );
    else
        objAndPick = MR::getViewerInstance().viewport().pick_render_object();
    if ( !objAndPick.first || objAndPick.first != obj_ )
        return false;

    mousePressed_ = true;

    generalEditingRegion_ = visualizationRegion_;

    return true;
}

void SeedsBrushWidget::updateDistancesAndRegion_(
    const MR::Mesh& mesh, const MR::VertBitSet& start, MR::VertScalars& distances, MR::VertBitSet& region,
    const MR::VertBitSet* untouchable )
{
    findSpaceDistancesAndVerts(
        mesh, start, settings_.radius, distances, region, editOnlyCodirectedSurface_, untouchable );
}

bool SeedsBrushWidget::onMouseUp_( MR::Viewer::MouseButton button, int /*modifiers*/ )
{
    if ( button != MR::MouseButton::Left || !mousePressed_ )
        return false;

    SET_BUSY_BLOCK;

    mousePressed_ = false;
    callbackMouseUp_( generalEditingRegion_ );

    reallocData_( obj_->meshPtr()->topology.lastValidVert() + 1 );
    updateUVmap_( false, true );
    updateRegion_( MR::Vector2f( MR::getViewerInstance().mouseController().getMousePos() ) );

    return true;
}

bool SeedsBrushWidget::onMouseMove_( int mouse_x, int mouse_y )
{
    auto mousePos = MR::Vector2f{ float( mouse_x ), float( mouse_y ) };
    updateRegion_( mousePos );

    generalEditingRegion_ |= visualizationRegion_;

    return true;
}

void SeedsBrushWidget::reallocData_( size_t size )
{
    singleEditingRegion_.resize( size, false );
    visualizationRegion_.resize( size, false );
    generalEditingRegion_.resize( size, false );
    activePickedVertices_.resize( size, false );
    editingDistanceMap_.resize( size, 0.f );
    visualizationDistanceMap_.resize( size, FLT_MAX );
    valueChanges_.resize( size, 0.f );
}

void SeedsBrushWidget::clearData_()
{
    singleEditingRegion_.clear();
    visualizationRegion_.clear();
    generalEditingRegion_.clear();
    editingDistanceMap_.clear();
    visualizationDistanceMap_.clear();
    valueChanges_.clear();
    activePickedVertices_.clear();
}

void SeedsBrushWidget::initConnections_()
{
    if ( connectionsInitialized_ )
        return;
    connectionsInitialized_ = true;
    meshChangedConnection_ = obj_->meshChangedSignal.connect(
        [&]( uint32_t )
        {
            abortEdit_();
            reallocData_( obj_->meshPtr()->topology.lastValidVert() + 1 );
            updateUVmap_( false, true );

            updateRegion_( MR::Vector2f( MR::getViewerInstance().mouseController().getMousePos() ) );
        } );
    connect( &MR::getViewerInstance(), 10, boost::signals2::at_front );
}

void SeedsBrushWidget::resetConnections_()
{
    connectionsInitialized_ = false;
    meshChangedConnection_.disconnect();
    disconnect();
}

void SeedsBrushWidget::updateUVmap_( bool set, bool wholeMesh )
{
    MR::VertUVCoords uvs;
    obj_->updateAncillaryUVCoords( uvs );
    uvs.resize( obj_->meshPtr()->points.size(), MR::UVCoord{ 0.5f, 1 } );
    const float normalize = 0.5f / settings_.radius;
    BitSetParallelFor(
        wholeMesh ? obj_->meshPtr()->topology.getValidVerts() : visualizationRegion_,
        [&]( MR::VertId v )
        {
            if ( set )
                uvs[v] = MR::UVCoord(
                    palette_->getUVcoord( valueChanges_[v], true ).x,
                    ( visualizationDistanceMap_[v] * normalize - 0.5f ) * 100 + 0.5f );
            else
                uvs[v] = MR::UVCoord( palette_->getUVcoord( valueChanges_[v], true ).x, 1.f );
        } );
    obj_->setAncillaryUVCoords( std::move( uvs ) );
}

void SeedsBrushWidget::updateRegion_( const MR::Vector2f& mousePos )
{
    MR_TIMER;

    const auto& viewerRef = MR::getViewerInstance();
    const MR::ViewportId viewportId = viewerRef.viewport().id;
    std::vector<MR::Vector2f> viewportPoints;
    if ( !mousePressed_ || ( mousePos - mousePos_ ).lengthSq() < 16.f )
        viewportPoints.push_back( MR::Vector2f( viewerRef.screenToViewport( MR::Vector3f( mousePos ), viewportId ) ) );
    else
    {
        // if the mouse shift is large, then the brush area is defined as the common area of many small shifts (creating
        // many intermediate points of movement)
        const MR::Vector2f newMousePos =
            MR::Vector2f( viewerRef.screenToViewport( MR::Vector3f( mousePos ), viewportId ) );
        const MR::Vector2f oldMousePos =
            MR::Vector2f( viewerRef.screenToViewport( MR::Vector3f( mousePos_ ), viewportId ) );
        const MR::Vector2f vec = newMousePos - oldMousePos;
        const int count = int( std::ceil( vec.length() ) ) + 1;
        const MR::Vector2f step = vec / ( count - 1.f );
        viewportPoints.resize( count );
        for ( int i = 0; i < count; ++i )
            viewportPoints[i] = oldMousePos + step * float( i );
    }
    mousePos_ = mousePos;

    auto objMeshPtr = obj_;
    std::vector<MR::ObjAndPick> movedPosPick;
    if ( ignoreOcclusion_ )
        movedPosPick = MR::getViewerInstance().viewport().multiPickObjects(
            { { static_cast<MR::VisualObject*>( objMeshPtr.get() ) } }, viewportPoints );
    else
    {
        const auto visualObjectsS =
            MR::SceneCache::getAllObjects<MR::VisualObject, MR::ObjectSelectivityType::Selectable>();
        std::vector<MR::VisualObject*> visualObjectsP;
        visualObjectsP.reserve( visualObjectsS.size() );
        for ( int i = 0; i < visualObjectsS.size(); ++i )
        {
            if ( visualObjectsS[i]->globalVisibility( viewportId ) )
                visualObjectsP.push_back( visualObjectsS[i].get() );
        }
        movedPosPick = MR::getViewerInstance().viewport().multiPickObjects( visualObjectsP, viewportPoints );
    }

    const auto& mesh = *objMeshPtr->meshPtr();
    activePickedVertices_.reset();
    for ( const auto& [obj, pick] : movedPosPick )
    {
        if ( !obj || obj != objMeshPtr )
            continue;
        activePickedVertices_.set( mesh.getClosestVertex( pick ) );
    }

    updateVizualizeSelection_();
    if ( !mousePressed_ )
    {
        editingDistanceMap_ = visualizationDistanceMap_;
        singleEditingRegion_ = visualizationRegion_;
    }
    else
    {
        std::vector<MR::MeshTriPoint> triPoints;
        MR::VertBitSet newVerts( singleEditingRegion_.size() );
        triPoints.reserve( movedPosPick.size() );
        for ( int i = 0; i < movedPosPick.size(); ++i )
        {
            if ( movedPosPick[i].first == objMeshPtr )
            {
                const auto& pick = movedPosPick[i].second;
                MR::VertId v[3];
                mesh.topology.getTriVerts( pick.face, v );
                for ( int j = 0; j < 3; ++j )
                    newVerts.set( v[j] );
                triPoints.push_back( mesh.toTriPoint( pick.face, pick.point ) );
            }
        }

        if ( triPoints.size() == 1 )
        {
            // if the mouse shift is small (one point of movement), then the distance map of the points is calculated in
            // 3d space (as visual more circular area)
            bool keepOld = true;
            activePickedVertices_.reset();
            activePickedVertices_.set( mesh.getClosestVertex( triPoints[0] ) );
            updateDistancesAndRegion_(
                mesh, activePickedVertices_, editingDistanceMap_, singleEditingRegion_,
                keepOld ? &generalEditingRegion_ : nullptr );
        }
        else
        {
            // if the mouse shift is large (more then one point of movement), then the distance map is calculated from
            // the surface of the mesh
            // TODO try to rework with SpaceDistance (for multiple point. does not exist, need to create) if it's not
            // slower
            singleEditingRegion_ = newVerts;
            dilateRegion( mesh, singleEditingRegion_, settings_.radius * 1.5f );
            editingDistanceMap_ =
                computeSurfaceDistances( mesh, triPoints, settings_.radius * 1.5f, &singleEditingRegion_ );
        }
    }
    for ( auto v : singleEditingRegion_ )
        singleEditingRegion_.set( v, editingDistanceMap_[v] <= settings_.radius );
    singleEditingRegion_ -= unchangeableVerts_;
}

void SeedsBrushWidget::abortEdit_()
{
    if ( !mousePressed_ )
        return;
    mousePressed_ = false;

    generalEditingRegion_.clear();
}

void SeedsBrushWidget::updateVizualizeSelection_()
{
    bool keepOld = mousePressed_;
    if ( keepOld )
        visualizationRegion_ -= generalEditingRegion_;
    updateUVmap_( false );
    visualizationRegion_.reset();
    auto objMeshPtr = obj_;
    const auto& mesh = *objMeshPtr->meshPtr();

    if ( activePickedVertices_.none() )
        return;

    updateDistancesAndRegion_(
        mesh, activePickedVertices_, visualizationDistanceMap_, visualizationRegion_,
        keepOld ? &generalEditingRegion_ : nullptr );
    expand( mesh.topology, visualizationRegion_ );

    updateUVmap_( true );
}
