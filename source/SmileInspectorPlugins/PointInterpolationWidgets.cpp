#include "PointInterpolationWidgets.h"

#include "PointsWidgetConfiguration.h"

#include "SmileInspectorCommonPlugins/SharedTextures.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "SmileInspectorBasicUtils/PlatformUI.h"

#include "DataModelUtils/i18n.h"

#include "DentalGeometry/TrimlineDentalUtils.h"

#include "Geometry/MeshGeometryUtils.h"
#include "Geometry/TrimlineUtils.h"

#include "MRMesh/MRMeshSubdivide.h"
#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRObjectPoints.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRSphereObject.h"
#include "MRMesh/MRSurfacePath.h"
#include "MRViewer/MRRibbonMenu.h"

namespace
{
constexpr auto insertPointHotKey = ImGuiKey_A;

void sSetSolidColor( MR::VisualObject& visual, const MR::Color& color )
{
    visual.setFrontColor( color, false );
    visual.setFrontColor( color, true );
    // WebGL leaves gl_FrontFacing undefined for GL_POINTS, so the points shader may take the back color
    visual.setBackColor( color );
}
} // namespace

IPointInterpolationWidget::IPointInterpolationWidget()
{
    visualsConfig_ =
        MLHelpers::getConfig<ContourInterpolationVisualsConfiguration, "technical.ContourInterpolationVisuals">();
}

IPointInterpolationWidget::~IPointInterpolationWidget()
{}

void IPointInterpolationWidget::drawHelper( ImGuiContext* context )
{
    ImGuiWindow* imWin = context->CurrentWindow;
    ImFont* font = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::Default );
    ImVec2 startPos = imWin->Pos;

    // The icon of a hint is one height for the whole application, not a number of a dialog's own
    const float iconHeight = scaleScreenPoint( SI::UI::cHintIconHeightUnscaled );
    const auto mouseTexture = HelpersUI::getLeftMouseButtonTexture( { iconHeight, iconHeight } );
    auto drawLabel = [&]( const std::string& text )
    {
        drawLabelWithMouseButtonIcon( text, mouseTexture, imWin->DrawList, startPos, iconHeight, font->LegacySize );
    };

    drawLabel( s_tr( "Add point: A + " ) );
    const std::string deletePointText = fmt::format( f_tr( "Delete point: {} +" ), PlatformUI::getAltButtonName() );
    drawLabel( deletePointText );
    drawLabel( s_tr( "Close contour: Ctrl +" ) );
}

bool IPointInterpolationWidget::start(
    std::shared_ptr<MR::ObjectMesh> object, const std::vector<MR::MeshTriPoint>* path,
    bool checkGoodForMeshCutWhenClosed, std::function<void( bool )> onContourChangedCustomCallback,
    std::function<bool( const std::shared_ptr<MR::VisualObject>& )> onPointsUpdateCallback )
{
    if ( !object )
    {
        return false;
    }
    skipVisualUpdates_ = false;
    object_ = object;
    object_->setVisible( true );
    if ( start_( path, checkGoodForMeshCutWhenClosed, onContourChangedCustomCallback, onPointsUpdateCallback ) )
    {
        connect( &MR::getViewerInstance(), 10, boost::signals2::at_front );
        historyConnection_ = MR::getViewerInstance().getGlobalHistoryStore()->changedSignal.connect(
            [this]( const MR::HistoryStore&, MR::HistoryStore::ChangeType type, std::shared_ptr<MR::HistoryAction> )
            {
                if ( type == MR::HistoryStore::ChangeType::PreUndo || type == MR::HistoryStore::ChangeType::PreRedo )
                {
                    skipVisualUpdates_ = true;
                }
                if ( type == MR::HistoryStore::ChangeType::PostUndo || type == MR::HistoryStore::ChangeType::PostRedo )
                {
                    skipVisualUpdates_ = false;
                    updateContourVisual_();
                }
            } );
        return true;
    }
    return false;
}

bool IPointInterpolationWidget::start_(
    const std::vector<MR::MeshTriPoint>* path, bool checkGoodForMeshCutWhenClosed,
    std::function<void( bool )> onContourChangedCustomCallback,
    std::function<bool( const std::shared_ptr<MR::VisualObject>& )> onPointsUpdateCallback )
{
    const auto onPointMove = [this, onContourChangedCustomCallback]( std::shared_ptr<MR::VisualObject> obj, int )
    {
        if ( obj->asType<MR::ObjectMesh>() == object_.get() )
        {
            if ( onContourChangedCustomCallback )
                onContourChangedCustomCallback( false );

            // Logs::trace( "Moving point. Updating visual path" );
            if ( needUpdateContourOnPointMove() )
                updateContourVisual_();
        }
    };

    const auto onPointMoveFinish = [this, onContourChangedCustomCallback,
                                    checkGoodForMeshCutWhenClosed]( std::shared_ptr<MR::VisualObject> obj, int )
    {
        if ( obj->asType<MR::ObjectMesh>() == object_.get() )
        {
            // if we was not projected it on `onPointMove` make it here
            if ( !needUpdateContourOnPointMove() )
                updateContourVisual_();

            if ( onContourChangedCustomCallback )
                onContourChangedCustomCallback( true );

            if ( checkGoodForMeshCutWhenClosed && pickPointManager_->isClosedContour( obj ) )
            {
                auto errorString = isGoodForMeshCutWhenClosed();
                if ( !errorString.empty() )
                {
                    MR::pushNotification( { .text = errorString, .type = MR::NotificationType::Warning } );
                }
            }
        }
    };

    const auto onPointAddRemove = [this, onContourChangedCustomCallback]( std::shared_ptr<MR::VisualObject> obj, int )
    {
        if ( obj->asType<MR::ObjectMesh>() == object_.get() )
        {
            if ( onContourChangedCustomCallback )
                onContourChangedCustomCallback( true );

            updateContourVisual_();
        }
    };

    const auto isValid = [this]( const MR::VisualObject* o, MR::ViewportMask ) -> bool
    {
        return !isHidden_() && dynamic_cast<const MR::VisualObject*>( object_.get() ) == o;
    };

    const auto canAddOrMovePoint = [this]( std::shared_ptr<MR::VisualObject> o, int ) -> bool
    {
        return !isHidden_() && o->asType<MR::ObjectMesh>() == object_.get();
    };

    // Removal reports the pick sphere rather than the parent mesh, and this manager only ever holds
    // points of object_, so the hidden state is the only thing left to check here.
    const auto canRemovePoint = [this]( std::shared_ptr<MR::VisualObject>, int ) -> bool
    {
        return !isHidden_();
    };

    const auto onPointsUpdate = [onPointsUpdateCallback]( std::shared_ptr<MR::VisualObject> o ) -> bool
    {
        if ( onPointsUpdateCallback )
            return onPointsUpdateCallback( o );
        return true;
    };

    pickPointManager_ = std::make_shared<MR::PickPointManager>();
    applyContoursWidgetLook( *pickPointManager_ );
    pickPointManager_->params.writeHistory = false;
    pickPointManager_->params.widgetDeletePointMod = GLFW_MOD_ALT;
    if ( path )
        for ( const auto& mtp : *path )
            pickPointManager_->appendPoint( object_, mtp );
    pickPointManager_->params.canAddPoint = canAddOrMovePoint;
    pickPointManager_->params.canMovePoint = canAddOrMovePoint;
    pickPointManager_->params.canRemovePoint = canRemovePoint;
    pickPointManager_->params.onPointMove = onPointMove;
    pickPointManager_->params.onPointAdd = onPointAddRemove;
    pickPointManager_->params.onPointRemove = onPointAddRemove;
    pickPointManager_->params.onUpdatePoints = onPointsUpdate;
    pickPointManager_->params.pickPredicate = isValid;
    pickPointManager_->params.writeHistory = true;
    pickPointManager_->params.historyNameSuffix = _t( "(Trimline plugin)" );
    pickPointManager_->params.onPointMoveFinish = onPointMoveFinish;

    updateContourVisual_();
    if ( checkGoodForMeshCutWhenClosed )
        onPointMoveFinish( object_, 0 );
    return true;
}

std::vector<MR::MeshTriPoint> IPointInterpolationWidget::stop()
{
    skipVisualUpdates_ = false;
    std::vector<MR::MeshTriPoint> trimlineKeyVerts = get_();
    clean_();
    pickPointManager_.reset();
    disconnect();
    historyConnection_.disconnect();
    return trimlineKeyVerts;
}

std::string IPointInterpolationWidget::isGoodForMeshCutWhenClosed() const
{
    if ( !object_ )
    {
        return s_tr( "Contour widget inactive" );
    }
    auto trimline = get_();
    return GeometryUtils::polylineIsGoodForCutMesh( *object_->meshPtr(), trimline );
}

std::vector<MR::MeshTriPoint> IPointInterpolationWidget::get_() const
{
    std::vector<MR::MeshTriPoint> trimlineKeyVerts;
    const auto& surfaceContours = pickPointManager_->getSurfaceContours();
    auto surfaceContourItr = surfaceContours.find( object_ );
    if ( surfaceContourItr != surfaceContours.end() )
        std::ranges::transform(
            surfaceContourItr->second, std::back_inserter( trimlineKeyVerts ),
            []( const auto& ptWidget ) { return *std::get_if<MR::MeshTriPoint>( &ptWidget->getCurrentPosition() ); } );
    return trimlineKeyVerts;
}

void IPointInterpolationWidget::updateContourVisual_()
{
    const std::shared_ptr<MR::Polyline3> interpolation = createInterpolation_();
    visualizeInterpolation_( interpolation );
}

void IPointInterpolationWidget::visualizeInterpolation_( const std::shared_ptr<MR::Polyline3>& interpolation )
{
    visualizeInterpolationImpl_( interpolation );
    applyVisibility_();
}

void IPointInterpolationWidget::clean_()
{
    object_.reset();
    pickPointManager_->clear();
    if ( pathVis_ )
    {
        pathVis_->detachFromParent();
        pathVis_.reset();
    }
}

void IPointInterpolationWidget::clear()
{
    auto temp = pickPointManager_->params.onPointRemove;
    pickPointManager_->params.onPointRemove = nullptr;
    pickPointManager_->clear();
    pickPointManager_->params.onPointRemove = temp;
    updateContourVisual_();
}

void IPointInterpolationWidget::close()
{
    if ( !object_ || !pickPointManager_ )
        return;
    if ( !pickPointManager_->isClosedContour( object_ ) )
    {
        // close without an undo entry, so a single Ctrl+Z right after creation won't re-open the contour
        const bool tempHistory = pickPointManager_->params.writeHistory;
        pickPointManager_->params.writeHistory = false;
        pickPointManager_->closeContour( object_ );
        pickPointManager_->params.writeHistory = tempHistory;
    }
    updateContourVisual_();
}

void IPointInterpolationWidget::update( const std::vector<MR::MeshTriPoint>* path )
{
    if ( !object_ )
        return;

    bool tempHistory = pickPointManager_->params.writeHistory;
    auto tempOnPointAdd = pickPointManager_->params.onPointAdd;
    auto tempOnPointRemove = pickPointManager_->params.onPointRemove;

    pickPointManager_->params.writeHistory = false;
    pickPointManager_->params.onPointAdd = nullptr;
    pickPointManager_->params.onPointRemove = nullptr;
    skipVisualUpdates_ = true;

    pickPointManager_->clear();

    if ( path )
    {
        for ( int index = 0; const auto& mtp : *path )
        {
            pickPointManager_->appendPoint( object_, mtp );
            // hack for connect after surface manipulation widget
            auto pintWidget = pickPointManager_->getPointWidget( object_, index++ );
            pintWidget->disconnect();
            pintWidget->connect( &MR::getViewerInstance(), 10, boost::signals2::at_back );
        }
    }

    pickPointManager_->params.writeHistory = tempHistory;
    pickPointManager_->params.onPointAdd = tempOnPointAdd;
    pickPointManager_->params.onPointRemove = tempOnPointRemove;

    skipVisualUpdates_ = false;

    updateContourVisual_();
}

std::vector<MR::MeshTriPoint> IPointInterpolationWidget::get() const
{
    return get_();
}

void IPointInterpolationWidget::setVisibilityMask( const MR::ViewportMask& m )
{
    visibilityMask_ = m;
    applyVisibility_();
}

void IPointInterpolationWidget::applyVisibility_()
{
    if ( pathVis_ )
        pathVis_->setVisibilityMask( visibilityMask_ );
    if ( !object_ )
        return;
    const size_t n = pickPointManager_->numPickPoints( object_ );
    for ( int idx = 0; idx < (int)n; ++idx )
    {
        if ( const auto w = pickPointManager_->getPointWidget( object_, idx ) )
            w->getPickSphere()->setVisibilityMask( visibilityMask_ );
    }
}

MR::ObjAndPick IPointInterpolationWidget::pick_() const
{
    return MR::getViewerInstance().viewport().pickRenderObject();
}

bool IPointInterpolationWidget::onMouseDown_( MR::MouseButton button, int modifier )
{
    if ( button != MR::Viewer::MouseButton::Left )
        return false;
    if ( isHidden_() )
        return false;
    if ( modifier )
    {
        return false;
    }
    if ( !ImGui::IsKeyDown( insertPointHotKey ) )
    {
        return false;
    }
    if ( !pickPointManager_->isClosedContour( object_ ) )
        return false;

    auto [obj, pick] = pick_();
    if ( obj != object_ )
        return false;
    auto p = pick.point;

    auto redDots = get_();
    size_t length = redDots.size();
    if ( length < 3 )
        return false;

    auto& mesh = *object_->meshPtr();
    auto& topo = mesh.topology;
    size_t insertWhere = INT_MAX;
    float minDistSq = FLT_MAX;
    bool found = false;
    for ( size_t i = 1; i < length; i++ )
    {
        const MR::MeshTriPoint vStart = redDots[i - 1];
        const MR::MeshTriPoint vFinish = redDots[i];
        if ( vStart == vFinish )
        {
            continue;
        }
        if ( auto e = vStart.onEdge( topo ) )
        {
        }
        auto expectedResultWithError = MR::computeSurfacePath( { mesh }, vStart, vFinish );
        if ( !expectedResultWithError.has_value() )
        {
            return false;
        }
        const MR::SurfacePath segment = expectedResultWithError.value();

        auto pStart = mesh.triPoint( vStart );
        auto pFinish = mesh.triPoint( vFinish );

        float distSqLimit = ( pStart - pFinish ).lengthSq();

        for ( auto& mep : segment )
        {
            auto e = mesh.triPoint( MR::MeshTriPoint( mep ) );
            float c_minDistSq = ( e - p ).lengthSq();
            if ( minDistSq > c_minDistSq && c_minDistSq < distSqLimit )
            {
                minDistSq = c_minDistSq;
                found = true;
                insertWhere = i;
            }
        }
    }
    if ( !found )
        return false;
    auto insertWhat = mesh.toTriPoint( pick.face, pick.point );
    pickPointManager_->insertPoint( object_, int( insertWhere ), insertWhat, true );
    return false;
}

std::shared_ptr<MR::Polyline3> ContourWidget::createInterpolation_()
{
    if ( !object_ )
    {
        return {};
    }
    if ( skipVisualUpdates_ )
    {
        return {};
    }

    std::vector<MR::MeshTriPoint> trimlineKeyVerts = get_();
    if ( trimlineKeyVerts.size() <= 1 )
    {
        return {};
    }

    const MR::SurfacePath loop = TrimlineUtils::getShortestPath( *object_->meshPtr(), trimlineKeyVerts, {}, false );
    if ( loop.empty() )
    {
        MR::pushNotification( { .text = s_tr( "Failed to build path" ), .type = MR::NotificationType::Error } );
        return {};
    }
    std::shared_ptr<MR::Polyline3> result = std::make_shared<MR::Polyline3>();
    result->addFromSurfacePath( *object_->meshPtr(), loop );

    return result;
}

void ContourWidget::visualizeInterpolationImpl_( const std::shared_ptr<MR::Polyline3>& interpolation )
{
    if ( !interpolation )
    {
        if ( pathVis_ )
        {
            pathVis_->detachFromParent();
            pathVis_.reset();
        }
        return;
    }

    if ( !pathVis_ )
    {
        pathVis_ = std::make_shared<MR::Object>();
        pathVis_->setAncillary( true );
        const std::shared_ptr<MR::ObjectLines> ol = std::make_shared<MR::ObjectLines>();
        pathVis_->addChild( ol );
        object_->addChild( pathVis_ );
        sSetSolidColor( *ol, visualsConfig_.lineColor );
        ol->setAncillary( true );
        ol->setPickable( false );
    }

    // Set actual polyline to ObjectLines
    for ( const auto& child : pathVis_->children() )
    {
        if ( const auto ol = std::dynamic_pointer_cast<MR::ObjectLines>( child ) )
        {
            ol->setPolyline( interpolation );
        }
    }
}

SplineTrimlineWidget::SplineTrimlineWidget()
{
    lineWidth_ = visualsConfig_.lineWidth;
    pointSize_ = visualsConfig_.pointSize;
    normalWidth_ = visualsConfig_.normalsWidth;
}

std::shared_ptr<MR::Polyline3> SplineTrimlineWidget::createInterpolation_()
{
    if ( !object_ )
    {
        return {};
    }
    if ( skipVisualUpdates_ )
    {
        return {};
    }

    std::vector<MR::MeshTriPoint> trimlineKeyVerts = get_();
    if ( trimlineKeyVerts.size() <= 1 )
    {
        splineContour_ = {};
        interpolation_.reset();
        trimlineWithNormals_ = {};
        return {};
    }

    splineContour_ = TrimlineExportUtils::makeExportedTrimlineBySpline(
        trimlineKeyVerts, *object_->meshPtr(), allowedRegion_, projectInterpolationOntoMesh_ );

    interpolation_ = std::make_shared<MR::Polyline3>();
    interpolation_->addFromPoints( splineContour_.contour.data(), splineContour_.contour.size() );

    updateNormals_();
    return interpolation_;
}

void SplineTrimlineWidget::updateNormals_()
{
    trimlineWithNormals_ = {};

    if ( !object_ || !interpolation_ )
    {
        visualizeInterpolation_( interpolation_ );
        return;
    }

    MR::Expected<MR::PointCloud> maybeTrimlineWithNormals;
    if ( projectInterpolationOntoMesh_ )
    {
        if ( interpolateNormalsFromKeyPoints_ )
        {
            maybeTrimlineWithNormals = TrimlineExportUtils::computeTrimlineNormalsWithInterpolation(
                *object_->meshPtr(), splineContour_, allowedRegion_, normalAveragingHops_ );
        }
        else
        {
            maybeTrimlineWithNormals = TrimlineExportUtils::computeTrimlineNormals(
                *object_->meshPtr(), *interpolation_, allowedRegion_, normalAveragingHops_ );
        }
    }
    else
    {
        maybeTrimlineWithNormals = TrimlineExportUtils::computeTrimlineNormalsWithInterpolation(
            *object_->meshPtr(), splineContour_, allowedRegion_, normalAveragingHops_ );
    }

    if ( maybeTrimlineWithNormals )
    {
        TrimlineExportUtils::smoothContourNormalsMovingAverage(
            maybeTrimlineWithNormals.value(), normalSmoothingWindow_ );

        if ( trimlineNormalLimits_.enabled )
        {
            TrimlineExportUtils::limitTrimlineNormalsByOcclusalDirection(
                maybeTrimlineWithNormals.value(), upDirection_, trimlineNormalLimits_ );
        }

        trimlineWithNormals_ = maybeTrimlineWithNormals.value();
    }
    else
    {
        Logs::warn( "{}", maybeTrimlineWithNormals.error() );
    }

    visualizeInterpolation_( interpolation_ );
}

void SplineTrimlineWidget::visualizeInterpolationImpl_( const std::shared_ptr<MR::Polyline3>& interpolation )
{
    if ( pathVis_ )
    {
        pathVis_->detachFromParent();
        pathVis_.reset();
    }

    if ( !interpolation )
    {
        return;
    }

    if ( !pathVis_ )
    {
        pathVis_ = std::make_shared<MR::Object>();
        pathVis_->setAncillary( true );

        const std::shared_ptr<MR::ObjectLines> ol = std::make_shared<MR::ObjectLines>();
        sSetSolidColor( *ol, visualsConfig_.lineColor );
        ol->setAncillary( true );
        ol->setPickable( false );
        ol->setPolyline( interpolation );
        ol->setLineWidth( lineWidth_ );
        ol->setVisualizeProperty( depthTest_, MR::VisualizeMaskType::DepthTest, MR::ViewportMask::all() );
        pathVis_->addChild( ol );

        const std::shared_ptr<MR::ObjectPoints> op = std::make_shared<MR::ObjectPoints>();
        sSetSolidColor( *op, visualsConfig_.pointColor );
        op->setAncillary( true );
        op->setPickable( false );
        const std::shared_ptr<MR::PointCloud> pc = std::make_shared<MR::PointCloud>();
        for ( const auto& pt : interpolation->points )
        {
            pc->addPoint( pt );
        }
        op->setPointCloud( pc );
        op->setPointSize( pointSize_ );
        op->setVisualizeProperty( depthTest_, MR::VisualizeMaskType::DepthTest, MR::ViewportMask::all() );
        pathVis_->addChild( op );

        if ( normalsShown_ )
        {
            if ( !trimlineWithNormals_.normals.empty() )
            {
                std::shared_ptr<MR::Polyline3> polylineNormals = std::make_shared<MR::Polyline3>();
                auto& pPoints = polylineNormals->points;
                auto& pTopology = polylineNormals->topology;

                const auto& points = trimlineWithNormals_.points;
                const auto& norms = trimlineWithNormals_.normals;
                const auto& validPoints = trimlineWithNormals_.validPoints;

                pPoints.reserve( validPoints.count() * 2 );
                pTopology.vertResize( validPoints.count() * 2 );
                size_t vCounter = 0;
                for ( auto v : validPoints )
                {
                    pPoints.push_back( points[v] );
                    pPoints.push_back( points[v] + norms[v] * normalLength_ );
                    pTopology.makeEdge( MR::VertId( vCounter * 2 ), MR::VertId( vCounter * 2 + 1 ) );
                    ++vCounter;
                }

                const std::shared_ptr<MR::ObjectLines> olNormals = std::make_shared<MR::ObjectLines>();
                sSetSolidColor( *olNormals, visualsConfig_.normalsColor );
                olNormals->setAncillary( true );
                olNormals->setPickable( false );
                olNormals->setPolyline( polylineNormals );
                olNormals->setLineWidth( normalWidth_ );
                olNormals->setVisualizeProperty(
                    depthTest_, MR::VisualizeMaskType::DepthTest, MR::ViewportMask::all() );
                pathVis_->addChild( olNormals );
            }
            else
            {
                Logs::warn( "Trimline normals empty" );
            }
        }

        object_->addChild( pathVis_ );
    }
}
