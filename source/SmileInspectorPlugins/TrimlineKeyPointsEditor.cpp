#include "TrimlineKeyPointsEditor.h"

#include "PointsWidgetConfiguration.h"

#include "DataModelUtils/i18n.h"

#include "Geometry/MeshGeometryUtils.h"
#include "Geometry/TrimlineUtils.h"

#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRObjectMesh.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRViewer/MRPickPointManager.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRSurfacePointPicker.h"
#include "MRViewer/MRViewer.h"
#include "MRViewer/MRViewport.h"

namespace
{

void warnLineDoesNotClose()
{
    MR::pushNotification(
        { .text = s_tr( "Cannot build the cutting line through this point" ), .type = MR::NotificationType::Warning } );
}

} // namespace

TrimlineKeyPointsEditor::~TrimlineKeyPointsEditor()
{
    stop();
}

void TrimlineKeyPointsEditor::start(
    const std::shared_ptr<MR::ObjectMesh>& gingivaScan, std::vector<MR::VertId> keyVerts, Params params )
{
    stop();
    if ( !gingivaScan || !gingivaScan->meshPtr() )
        return;
    gingivaScan_ = gingivaScan;
    keyVerts_ = std::move( keyVerts );
    params_ = std::move( params );
    const MR::MeshTopology& topology = gingivaScan_->meshPtr()->topology;
    allowedFaces_ = topology.getValidFaces() - MR::getIncidentFaces( topology, params_.forbiddenVerts );

    pickPointManager_ = std::make_shared<MR::PickPointManager>();
    applyContoursWidgetLook( *pickPointManager_ );
    MR::PickPointManager::Params& widgetParams = pickPointManager_->params;
    widgetParams.onPointMoveStart = [this]( std::shared_ptr<MR::VisualObject>, int )
    {
        if ( params_.onPointGrabbed )
            params_.onPointGrabbed();
    };
    // the widget clears its dragged point before onPointMoveFinish, so the index is all there is to go by
    widgetParams.onPointMoveFinish = [this]( std::shared_ptr<MR::VisualObject>, int widgetIndex )
    {
        onPointPlaced_( widgetIndex, true );
    };
    // the widget goes on using an added point after this callback, so it is never taken back out here
    widgetParams.onPointAdd = [this]( std::shared_ptr<MR::VisualObject>, int widgetIndex )
    {
        onPointPlaced_( widgetIndex, false );
    };
    widgetParams.onPointRemove = [this]( std::shared_ptr<MR::VisualObject>, int )
    {
        onPointRemoved_();
    };
    widgetParams.canRemovePoint = [this]( std::shared_ptr<MR::VisualObject>, int widgetIndex )
    {
        return canRemovePoint_( widgetIndex );
    };
    widgetParams.pickPredicate = [scan = gingivaScan.get()]( const MR::VisualObject* object, MR::ViewportMask )
    {
        return object == scan;
    };
    widgetParams.surfacePointParams.positionType = MR::SurfacePointWidget::PositionType::Verts;
    widgetParams.widgetDeletePointMod = GLFW_MOD_ALT;
    widgetParams.writeHistory = false;

    // each appendPoint fires onPointAdd, which would rebuild the line point by point
    changingWidget_ = true;
    for ( const MR::VertId v : keyVerts_ )
        pickPointManager_->appendPoint( gingivaScan_, MR::PickedPoint( MR::MeshTriPoint( topology, v ) ) );
    if ( keyVerts_.size() >= 3 )
        pickPointManager_->closeContour( gingivaScan_ );
    changingWidget_ = false;

    lineVisual_ = std::make_shared<MR::ObjectLines>();
    lineVisual_->setLineWidth( params_.lineWidth );
    lineVisual_->setFrontColor( params_.lineColor, false );
    lineVisual_->setVisualizeProperty( true, MR::VisualizeMaskType::DepthTest, MR::ViewportMask::all() );
    lineVisual_->setAncillary( true );
    // a click with A on the line adds a point to the scan under it
    lineVisual_->setPickable( false );
    gingivaScan_->addChild( lineVisual_ );

    MR::SurfacePath path = computePath_( keyVerts_, params_.forbiddenFaces );
    if ( path.empty() && keyVerts_.size() >= 3 )
    {
        // a line only shown, not yet edited, is better shown grazing the forbidden faces than not shown at all
        Logs::warn( "Trimline key points: the line does not close clear of the forbidden faces" );
        path = computePath_( keyVerts_, {} );
    }
    showPath_( path );
    connect( &MR::getViewerInstance(), 10, boost::signals2::at_front );
}

void TrimlineKeyPointsEditor::stop()
{
    disconnect();
    clearWidget_();
    pickPointManager_.reset();
    if ( lineVisual_ )
        lineVisual_->detachFromParent();
    lineVisual_.reset();
    gingivaScan_.reset();
    keyVerts_.clear();
    params_ = {};
    allowedFaces_.clear();
    forgetRemovalCheck_();
}

bool TrimlineKeyPointsEditor::onMouseDown_( const MR::MouseButton button, const int modifiers )
{
    if ( button != MR::MouseButton::Left || modifiers != 0 || !isAddPointKeyHeld() || !isWidgetClosed_() )
        return false;
    const auto [pickedObject, pick] = MR::getViewerInstance().viewport().pickRenderObject();
    if ( !pickedObject || pickedObject.get() != gingivaScan_.get() || !pick.face )
        return false;

    const MR::Mesh& scanMesh = *gingivaScan_->meshPtr();
    const MR::VertId insertedVert =
        moveOffForbiddenVerts_( scanMesh.getClosestVertex( scanMesh.toTriPoint( pick.face, pick.point ) ) );
    const size_t insertIndex = insertIndexFor_( scanMesh.points[insertedVert] );
    std::vector<MR::VertId> keyVertsWithInserted = keyVerts_;
    keyVertsWithInserted.insert( keyVertsWithInserted.begin() + insertIndex, insertedVert );
    if ( computePath_( keyVertsWithInserted, params_.forbiddenFaces ).empty() )
    {
        warnLineDoesNotClose();
        return true;
    }
    // not dragged at once: the move that follows would be a second step of the history
    pickPointManager_->insertPoint(
        gingivaScan_, int( insertIndex ), MR::PickedPoint( MR::MeshTriPoint( scanMesh.topology, insertedVert ) ),
        false );
    return true;
}

size_t TrimlineKeyPointsEditor::insertIndexFor_( const MR::Vector3f& point ) const
{
    const MR::Mesh& scanMesh = *gingivaScan_->meshPtr();
    size_t insertIndex = keyVerts_.size();
    float leastDetour = FLT_MAX;
    for ( size_t i = 0; i < keyVerts_.size(); ++i )
    {
        const MR::Vector3f& stretchStart = scanMesh.points[keyVerts_[i]];
        const MR::Vector3f& stretchEnd = scanMesh.points[keyVerts_[( i + 1 ) % keyVerts_.size()]];
        const float detour = ( point - stretchStart ).length() + ( stretchEnd - point ).length() -
            ( stretchEnd - stretchStart ).length();
        if ( detour < leastDetour )
        {
            leastDetour = detour;
            insertIndex = i + 1;
        }
    }
    return insertIndex;
}

void TrimlineKeyPointsEditor::onPointPlaced_( const int widgetIndex, const bool undoIfLineBreaks )
{
    if ( changingWidget_ || !gingivaScan_ )
        return;

    const size_t keyIndex = keyIndexOfWidget_( widgetIndex );
    std::optional<std::vector<MR::VertId>> placedVerts = readWidgetVerts_();
    if ( placedVerts && keyIndex < placedVerts->size() )
    {
        MR::VertId& placedVert = ( *placedVerts )[keyIndex];
        placedVert = moveOffForbiddenVerts_( placedVert );
        placeWidgetPoint_( widgetIndex, placedVert );
    }
    const MR::SurfacePath path = placedVerts ? computePath_( *placedVerts, params_.forbiddenFaces ) : MR::SurfacePath{};
    const bool lineCloses = !path.empty() || ( placedVerts && placedVerts->size() < 3 );

    if ( placedVerts && ( lineCloses || !undoIfLineBreaks ) )
    {
        keyVerts_ = std::move( *placedVerts );
        showPath_( path );
        notifyKeyVertsChanged_();
    }
    else if ( undoIfLineBreaks && keyIndex < keyVerts_.size() )
    {
        placeWidgetPoint_( widgetIndex, keyVerts_[keyIndex] );
    }
    if ( !lineCloses )
        warnLineDoesNotClose();
}

void TrimlineKeyPointsEditor::onPointRemoved_()
{
    if ( changingWidget_ || !gingivaScan_ )
        return;
    if ( std::optional<std::vector<MR::VertId>> widgetVerts = readWidgetVerts_() )
        keyVerts_ = std::move( *widgetVerts );
    const bool wasChecked = !checkedRemainingVerts_.empty() && checkedRemainingVerts_ == keyVerts_;
    showPath_( wasChecked ? checkedRemainingPath_ : computePath_( keyVerts_, params_.forbiddenFaces ) );
    forgetRemovalCheck_();
    notifyKeyVertsChanged_();
}

bool TrimlineKeyPointsEditor::canRemovePoint_( const int widgetIndex )
{
    const size_t keyIndex = keyIndexOfWidget_( widgetIndex );
    // fewer than three points make no line to keep closed, and an open contour is still being drawn
    if ( !isWidgetClosed_() || keyVerts_.size() <= 3 || keyIndex >= keyVerts_.size() )
        return true;

    checkedRemainingVerts_ = keyVerts_;
    checkedRemainingVerts_.erase( checkedRemainingVerts_.begin() + keyIndex );
    checkedRemainingPath_ = computePath_( checkedRemainingVerts_, params_.forbiddenFaces );
    const bool lineCloses = !checkedRemainingPath_.empty();
    if ( !lineCloses )
    {
        forgetRemovalCheck_();
        warnLineDoesNotClose();
    }
    return lineCloses;
}

std::optional<std::vector<MR::VertId>> TrimlineKeyPointsEditor::readWidgetVerts_()
{
    const MR::Mesh& scanMesh = *gingivaScan_->meshPtr();
    const auto& pointWidgets = pickPointManager_->getSurfaceContour( gingivaScan_ );
    const size_t pointCount = isWidgetClosed_() ? pointWidgets.size() - 1 : pointWidgets.size();

    std::vector<MR::VertId> widgetVerts;
    widgetVerts.reserve( pointCount );
    for ( size_t widgetIndex = 0; widgetIndex < pointCount; ++widgetIndex )
    {
        const MR::VertId v = pointWidgets[widgetIndex]
            ? GeometryUtils::pickedPointToVert( pointWidgets[widgetIndex]->getCurrentPosition(), scanMesh )
            : MR::VertId{};
        if ( !v )
        {
            Logs::warn(
                "Trimline key points: point {} is not on a vertex of the scan, the edit is dropped", widgetIndex );
            return std::nullopt;
        }
        widgetVerts.push_back( v );
    }
    return widgetVerts;
}

bool TrimlineKeyPointsEditor::isWidgetClosed_() const
{
    return pickPointManager_ && pickPointManager_->isClosedContour( gingivaScan_ );
}

size_t TrimlineKeyPointsEditor::keyIndexOfWidget_( const int widgetIndex )
{
    const size_t widgetCount = pickPointManager_->getSurfaceContour( gingivaScan_ ).size();
    const bool isClosingRepeat = isWidgetClosed_() && size_t( widgetIndex ) + 1 == widgetCount;
    return isClosingRepeat ? 0 : size_t( widgetIndex );
}

void TrimlineKeyPointsEditor::placeWidgetPoint_( const int widgetIndex, const MR::VertId v )
{
    const auto& pointWidgets = pickPointManager_->getSurfaceContour( gingivaScan_ );
    const MR::MeshTriPoint position( gingivaScan_->meshPtr()->topology, v );
    const bool isFirstOfClosed = isWidgetClosed_() && keyIndexOfWidget_( widgetIndex ) == 0;
    if ( isFirstOfClosed )
    {
        pointWidgets.front()->setCurrentPosition( position );
        pointWidgets.back()->setCurrentPosition( position );
    }
    else
    {
        pointWidgets[widgetIndex]->setCurrentPosition( position );
    }
}

MR::VertId TrimlineKeyPointsEditor::moveOffForbiddenVerts_( const MR::VertId v ) const
{
    if ( !params_.forbiddenVerts.test( v ) )
        return v;
    // by projection rather than along the edges, since an island has no edge path off it
    const MR::Mesh& scanMesh = *gingivaScan_->meshPtr();
    const MR::VertId allowedVert = GeometryUtils::findClosestVertOnFaces( scanMesh, scanMesh.points[v], allowedFaces_ );
    return allowedVert ? allowedVert : v;
}

MR::SurfacePath TrimlineKeyPointsEditor::computePath_(
    const std::vector<MR::VertId>& keyVerts, const MR::FaceBitSet& keptOffFaces ) const
{
    if ( keyVerts.size() < 3 )
        return {};
    const MR::Mesh& scanMesh = *gingivaScan_->meshPtr();
    std::vector<MR::MeshTriPoint> keyPoints;
    keyPoints.reserve( keyVerts.size() );
    for ( const MR::VertId v : keyVerts )
        keyPoints.emplace_back( scanMesh.topology, v );
    return TrimlineUtils::getShortestPath( scanMesh, keyPoints, keptOffFaces );
}

void TrimlineKeyPointsEditor::showPath_( const MR::SurfacePath& path )
{
    if ( !lineVisual_ )
        return;
    if ( path.empty() )
    {
        lineVisual_->setPolyline( {} );
        return;
    }
    auto polyline = std::make_shared<MR::Polyline3>();
    polyline->addFromSurfacePath( *gingivaScan_->meshPtr(), path );
    lineVisual_->setPolyline( polyline );
}

void TrimlineKeyPointsEditor::forgetRemovalCheck_()
{
    checkedRemainingVerts_.clear();
    checkedRemainingPath_.clear();
}

void TrimlineKeyPointsEditor::notifyKeyVertsChanged_()
{
    if ( params_.onKeyVertsChanged )
        params_.onKeyVertsChanged( keyVerts_ );
}

void TrimlineKeyPointsEditor::clearWidget_()
{
    if ( !pickPointManager_ )
        return;
    // clear() fires onPointRemove for every point, and each would rebuild the line
    changingWidget_ = true;
    pickPointManager_->clear();
    changingWidget_ = false;
}
