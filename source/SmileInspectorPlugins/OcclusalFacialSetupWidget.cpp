#include "OcclusalFacialSetupWidget.h"

#include "PointsWidgetConfiguration.h"

#include "SmileInspectorCommonPlugins/Gui2D.h"
#include "SmileInspectorCommonPlugins/OcclusalMidPlaneGraphics.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"

#include "SmileInspectorBasicUtils/CameraUtils.h"

#include "DataModelUtils/i18n.h"

#include "MRCommonPlugins/ViewerButtons/MRSceneControlMenuItems.h"

#include "MRMesh/MR2to3.h"
#include "MRMesh/MRArrow.h"
#include "MRMesh/MRBestFit.h"
#include "MRMesh/MRMakePlane.h"
#include "MRMesh/MRObjectMesh.h"
#include "MRMesh/MRSphereObject.h"
#include "MRSymbolMesh/MRObjectLabel.h"
#include "MRViewer/MRPickPointManager.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRSurfacePointPicker.h"

struct OcclusalFacialSetupOptions
{
    MR::Color occlusalPlaneColor;
    MR::Color midPlaneColor;
    MR::Color occlusalPlaneBorderColor;
    MR::Color midPlaneBorderColor;
    bool highlightBorders = false;
    int circlePlanePointsCount = 0;
    MR::Color occlusalAxisColor;
    MR::Color facialAxisColor;
    float axesLengthQuotient = 0.f;
    int observedPointIndex = 0;
    MR::Color lateralLineColor;
    float preciseModeLinesMargin = 45.f;
    float preciseModeLinesThickness = 3.f;
    MLHELPERS_REFLECTED ( ("OcclusalPlaneColor", occlusalPlaneColor) ("MidPlaneColor", midPlaneColor) ("OcclusalPlaneBorderColor", occlusalPlaneBorderColor) ("HighlightBorders", highlightBorders) ("MidPlaneBorderColor", midPlaneBorderColor) ("CirclePlanePointsCount", circlePlanePointsCount) ("OcclusalAxisColor", occlusalAxisColor) ("FacialAxisColor", facialAxisColor) ("AxesLengthQuotient", axesLengthQuotient) ("ObservedPointIndex", observedPointIndex)
        ("LateralLineColor", lateralLineColor) ("PreciseModeLinesMargin", preciseModeLinesMargin) ("PreciseModeLinesThickness", preciseModeLinesThickness) )
};

const OcclusalFacialSetupOptions& getOcclusalFacialSetupOptions()
{
    return MLHelpers::getConfig<OcclusalFacialSetupOptions, "technical.Plugins.OcclusalFacialSetup">();
}

std::shared_ptr<MR::ObjectMesh> makeArrow(
    const MR::Color& color, const std::string& name, const MR::Vector3f& direction, const float size )
{
    auto arrow = std::make_shared<MR::ObjectMesh>();
    arrow->setAncillary( true );
    arrow->setFrontColor( color, false );
    arrow->setBackColor( color );
    arrow->setPickable( false );
    arrow->setFlatShading( true );
    arrow->setVisible( true );
    arrow->setName( name );
    arrow->setMesh( std::make_shared<MR::Mesh>( MR::makeArrow( {}, direction * size, 0.5f, 1.0f, 2.0f ) ) );
    return arrow;
}

MR::Mesh makePlaneMesh( const float radius )
{
    auto planeMesh = MR::makePlane();
    const auto facialAxis = OcclusalFacialSetupWidget::getFacialAxisMeshDirection();
    const auto secondAxis = MR::cross( facialAxis, OcclusalFacialSetupWidget::getOcclusialAxisMeshDirection() );
    const std::array<MR::Vector3f, 4> planePoints = {
        ( secondAxis - facialAxis ) * radius, ( secondAxis + facialAxis ) * radius,
        ( -secondAxis + facialAxis ) * radius, ( -secondAxis - facialAxis ) * radius };
    auto it = planePoints.begin();
    for ( auto& p : planeMesh.points )
    {
        p = *it++;
    }
    return planeMesh;
}

enum VerticalViewports
{
    LeftViewport = 1,
    RightViewport = 2,
};

MR::Viewport& getViewport( VerticalViewports id )
{
    return MR::Viewport::get( MR::ViewportId( id ) );
}

static const MR::Viewport::Parameters::RotationCenterMode StaticRotationMode =
    MR::Viewport::Parameters::RotationCenterMode::Static;

void OcclusalFacialSetupWidget::createAndInitPPM_()
{
    pickPointManager_ = std::make_shared<MR::PickPointManager>();
    pickPointManager_->params.onPointAdd = [this]( std::shared_ptr<MR::VisualObject> /* obj*/, int /*index*/ )
    {
        if ( pickPointManager_->getSurfaceContour( object_ ).size() == 3 ) // creation of plane
        {
            createPlane_();
            updateLocalPlaneXf_( true );
            if ( oppositeObject_ )
            {
                oppositeObject_->setVisible( true );
            }
            const std::string viewportMode = !preciseMode_ ? "Single Viewport" : "Vertical Viewports";
            if ( const auto viewportPlugin = std::dynamic_pointer_cast<MR::SetViewportConfigPresetMenuItem>(
                     MR::RibbonSchemaHolder::schema().items[viewportMode].item ) )
            {
                viewportPlugin->action();
                if ( preciseMode_ )
                {
                    viewer_->selected_viewport_index = viewer_->viewport_index( MR::ViewportId( 1 ) );
                }
            }
            signalPlaneDone();
            cameraTracking_ = true;
        };
    };
    pickPointManager_->params.onPointMoveStart = [this]( std::shared_ptr<MR::VisualObject>, int )
    {
        updateLocalPlaneXf_( true );
    };
    pickPointManager_->params.onPointMove = [this]( std::shared_ptr<MR::VisualObject>, int )
    {
        updateLocalPlaneXf_( true );
    };
    pickPointManager_->params.onPointMoveFinish = [this]( std::shared_ptr<MR::VisualObject>, int )
    {
        updateLocalPlaneXf_( true );
    };
    pickPointManager_->params.onPointRemove = [this]( std::shared_ptr<MR::VisualObject>, int )
    {
        if ( isPlaneBuildFromPoints() )
        {
            plane_.reset();
            points_.clear();
        }
        if ( oppositeObject_ )
        {
            oppositeObject_->setVisible( false );
        }
    };
    pickPointManager_->params.pickPredicate = [this]( const MR::VisualObject* obj, MR::ViewportMask ) -> bool
    {
        return obj == dynamic_cast<const MR::VisualObject*>( object_.get() ) &&
            pickPointManager_->getSurfaceContour( object_ ).size() < 3;
    };

    applyContoursWidgetLook( *pickPointManager_ );
    pickPointManager_->params.startDraggingJustAddedPoint = false;
}

OcclusalFacialSetupWidget::OcclusalFacialSetupWidget(
    MR::Viewer* viewer, JawType jawType, const std::shared_ptr<MR::ObjectMesh>& object,
    const std::shared_ptr<MR::ObjectMesh>& oppositeObject )
  : viewer_( viewer ), activeJawType_( jawType ), object_( object ), oppositeObject_( oppositeObject )
{
    createAndInitPPM_();
    connect( viewer );
}

OcclusalFacialSetupWidget::~OcclusalFacialSetupWidget()
{
    if ( preciseMode_ )
    {
        getViewport( LeftViewport ).rotationCenterMode( vp1RotationMode );
        getViewport( RightViewport ).rotationCenterMode( vp2RotationMode );
        getViewport( RightViewport ).resetStaticRotationPivot( std::nullopt );
    }

    pickPointManager_.reset();
    clearPlane_();
    disconnect();
    signalPlaneDone.disconnect_all_slots();
}

void OcclusalFacialSetupWidget::setCameraTracking( const bool tracking )
{
    cameraTracking_ = tracking;
}

bool OcclusalFacialSetupWidget::isCameraTracking() const
{
    return cameraTracking_;
}

void OcclusalFacialSetupWidget::setPreciseMode( const bool mode )
{
    if ( mode == preciseMode_ )
    {
        return;
    }

    preciseMode_ = mode;
    const std::string viewportMode = !preciseMode_ ? "Single Viewport" : "Vertical Viewports";
    const auto viewportPlugin = std::dynamic_pointer_cast<MR::SetViewportConfigPresetMenuItem>(
        MR::RibbonSchemaHolder::schema().items[viewportMode].item );
    if ( !viewportPlugin )
    {
        Logs::error( "No {} plugin to set precise mode", viewportMode );
        return;
    }

    if ( preciseMode_ )
    {
        viewportPlugin->action(); // set Vertical Viewports in Precise Mode
        auto leftViewportId = MR::ViewportId( 1 );
        auto rightViewportId = MR::ViewportId( 2 );

        viewer_->selected_viewport_index = viewer_->viewport_index( leftViewportId );

        points_.clear();
        pickPointManager_.reset();
        occlusalArrow_->setVisible( false );
        facialArrow_->setVisible( false );

        plane_->setOcclusalPlaneVisible( true );
        plane_->setMidplanelVisible( true );
        plane_->setLateralPlanelVisible( true );

        CameraUtils::setVisibility( leftViewportId, true, true );
        CameraUtils::setVisibility( rightViewportId, true, true );

        if ( object_ )
        {
            object_->setVisible( true );
        }
        if ( oppositeObject_ )
        {
            oppositeObject_->setVisible( true );
        }

        planeNormal_ = plane_->xf().A * plane_->getOcclusalPlaneDirection() * getNormalCoefficient_();
        backwardCameraDirection_ = plane_->xf().A * getFacialAxisMeshDirection();
        const MR::Vector3f x = cross( backwardCameraDirection_, planeNormal_ ).normalized();
        backwardCameraDirection_ = cross( planeNormal_, x ).normalized();

        CameraUtils::setCamera(
            leftViewportId, -backwardCameraDirection_, planeNormal_, CameraUtils::defaultCameraFitScale() );
        CameraUtils::setRightView( MR::ViewportId( 2 ) );

        viewer_->viewport( leftViewportId )
            .preciseFitDataToScreenBorder( { CameraUtils::defaultCameraFitScale(), false, MR::FitMode::Visible } );
        viewer_->viewport( rightViewportId )
            .preciseFitDataToScreenBorder( { CameraUtils::defaultCameraFitScale(), false, MR::FitMode::Visible } );

        vp1RotationMode = getViewport( LeftViewport ).getParameters().rotationMode;
        vp2RotationMode = getViewport( RightViewport ).getParameters().rotationMode;
        getViewport( LeftViewport ).rotationCenterMode( StaticRotationMode );
        getViewport( RightViewport ).rotationCenterMode( StaticRotationMode );
        getViewport( RightViewport ).resetStaticRotationPivot( MR::Vector3f{} );

        planeCenter_ = {};
        cameraTranslation_ = {};
        cameraTracking_ = true;

        plane_->setOcclusalPlaneVisible( false );
        plane_->setMidplanelVisible( false );
        plane_->setLateralPlanelVisible( false );
        precisionModeInit_ = true;
    }
    else
    {
        plane_->setLateralPlanelVisible( false );
        occlusalArrow_->setVisible( true );
        facialArrow_->setVisible( true );

        getViewport( LeftViewport ).rotationCenterMode( vp1RotationMode );
        getViewport( RightViewport ).rotationCenterMode( vp2RotationMode );
        getViewport( RightViewport ).resetStaticRotationPivot( std::nullopt );
        viewportPlugin->action(); // set Single Viewport in Standard Mode

        updateLocalPlaneXf_( true );

        MR::Viewer::instance()->viewport().cameraLookAlong( -backwardCameraDirection_, planeNormal_ );
        MR::Viewer::instance()->viewport().preciseFitDataToScreenBorder(
            { CameraUtils::defaultCameraFitScale(), false, MR::FitMode::SelectableObjects } );

        const MR::Vector3f x = cross( -backwardCameraDirection_, planeNormal_ ).normalized();
        plane_->setFacialDirection( cross( planeNormal_, x ).normalized() );

        planeCenter_ = getLocalPlaneXf()->b;
        cameraTracking_ = false;
        createAndInitPPM_();
    }
}

bool OcclusalFacialSetupWidget::getPreciseMode() const
{
    return preciseMode_;
}

MR::Vector3f OcclusalFacialSetupWidget::getFacialAxisMeshDirection()
{
    return MR::Vector3f::plusY();
}

MR::Vector3f OcclusalFacialSetupWidget::getOcclusialAxisMeshDirection()
{
    return MR::Vector3f::plusZ();
}

MR::Vector3f OcclusalFacialSetupWidget::getLateralAxisMeshDirection()
{
    return MR::Vector3f::plusX();
}

std::optional<MR::AffineXf3f> OcclusalFacialSetupWidget::getLocalPlaneXf() const
{
    if ( plane_ )
    {
        return plane_->xf();
    }
    return {};
}

MR::Vector3f OcclusalFacialSetupWidget::getObservedPoint() const
{
    if ( points_.empty() )
        return MR::Vector3f();
    int index = getOcclusalFacialSetupOptions().observedPointIndex % static_cast<int>( points_.size() );
    if ( index < 0 )
    {
        index = static_cast<int>( points_.size() ) + index;
    }
    return points_[index];
}

size_t OcclusalFacialSetupWidget::getPointsCount() const
{
    return pickPointManager_ ? pickPointManager_->getSurfaceContour( object_ ).size() : size_t( 0 );
}

void OcclusalFacialSetupWidget::createPlane(
    const MR::Vector3f& planeCenter, const MR::Vector3f& planeNormal, const MR::Vector3f& forwardDirection )
{
    createPlane_();
    planeCenter_ = planeCenter;
    planeNormal_ = planeNormal;
    backwardCameraDirection_ = forwardDirection;

    const MR::Vector3f x = cross( backwardCameraDirection_, planeNormal_ ).normalized();
    const MR::Vector3f backwardCameraDirectionInPlane = cross( planeNormal_, x ).normalized();
    plane_->setXf( XfUtils::worldToBasis( backwardCameraDirectionInPlane, planeNormal_, planeCenter_ ) );
}

void OcclusalFacialSetupWidget::initCenterPoint_()
{
    auto leftViewportId = MR::ViewportId( 1 );
    auto rightViewportId = MR::ViewportId( 2 );
    const auto& leftViewport = getViewport( LeftViewport );
    const auto& rightViewport = getViewport( RightViewport );

    if ( precisionModeInit_ )
    {
        auto center = plane_->xf().b;

        auto leftCenterPoint = MR::ImGuiMV::Window2ScreenSpaceVector2f(
            MR::to2dim( viewer_->viewportToScreen( leftViewport.projectToViewportSpace( center ), leftViewportId ) ) );
        auto rightCenterPoint = MR::ImGuiMV::Window2ScreenSpaceVector2f(
            MR::to2dim(
                viewer_->viewportToScreen( rightViewport.projectToViewportSpace( center ), rightViewportId ) ) );

        leftVpLinesCenterPoint_ =
            HelpersUI::Gui2D::screenPointToNormalized( leftViewport, { leftCenterPoint.x, leftCenterPoint.y } );
        rightVpLinesCenterPoint_ =
            HelpersUI::Gui2D::screenPointToNormalized( rightViewport, { rightCenterPoint.x, rightCenterPoint.y } );
        precisionModeInit_ = false;
    }
}

void OcclusalFacialSetupWidget::drawPreciseLeftViewport2D_( ImDrawList* drawList )
{
    const auto& options = getOcclusalFacialSetupOptions();
    auto viewportRect = HelpersUI::Gui2D::viewportRectangle( getViewport( LeftViewport ) );
    drawList->PushClipRect( { viewportRect.min.x, viewportRect.min.y }, { viewportRect.max.x, viewportRect.max.y } );

    float startX = viewportRect.min.x;
    float startY = viewportRect.min.y;
    float endX = viewportRect.max.x;
    float endY = viewportRect.max.y;
    float margin = options.preciseModeLinesMargin;
    float thickness = options.preciseModeLinesThickness;

    ImVec2 linePos = HelpersUI::Gui2D::normalizedPointToScreen( getViewport( LeftViewport ), leftVpLinesCenterPoint_ );

    drawList->AddLine(
        { startX + margin, linePos.y }, { endX - margin, linePos.y },
        MR::Color( options.occlusalPlaneBorderColor ).getUInt32(), thickness );
    drawList->AddLine(
        { linePos.x, startY + margin }, { linePos.x, endY - margin },
        MR::Color( options.midPlaneBorderColor ).getUInt32(), thickness );

    {
        const std::string text = s_tr( "Occlusal Plane" );
        ImVec2 textSize = ImGui::CalcTextSize( text.c_str() );
        ImVec2 labelPos = ImVec2( startX + margin + 10, linePos.y - textSize.y - 2.f );
        drawList->AddText( ImVec2( labelPos.x, labelPos.y ), IM_COL32( 0, 0, 0, 255 ), text.c_str() );
    }

    {
        const std::string text = s_tr( "Middle Plane" );
        ImVec2 labelPos = ImVec2( linePos.x + thickness / 2 + 1.f, startY + margin + 10 );
        drawList->AddText( ImVec2( labelPos.x, labelPos.y ), IM_COL32( 0, 0, 0, 255 ), text.c_str() );
    }

    drawList->PopClipRect();
}

void OcclusalFacialSetupWidget::drawPreciseRightViewport2D_( ImDrawList* drawList )
{
    const auto& options = getOcclusalFacialSetupOptions();
    auto viewportRect = HelpersUI::Gui2D::viewportRectangle( getViewport( RightViewport ) );
    drawList->PushClipRect( { viewportRect.min.x, viewportRect.min.y }, { viewportRect.max.x, viewportRect.max.y } );

    float startX = viewportRect.min.x;
    float startY = viewportRect.min.y;
    float endX = viewportRect.max.x;
    float endY = viewportRect.max.y;
    float margin = options.preciseModeLinesMargin;
    float thickness = options.preciseModeLinesThickness;

    ImVec2 linePos =
        HelpersUI::Gui2D::normalizedPointToScreen( getViewport( RightViewport ), rightVpLinesCenterPoint_ );

    drawList->AddLine(
        { startX + margin + 10, linePos.y }, { endX - margin, linePos.y },
        MR::Color( options.occlusalPlaneBorderColor ).getUInt32(), thickness );
    drawList->AddLine(
        { linePos.x, startY + margin + 10 }, { linePos.x, endY - margin },
        MR::Color( options.lateralLineColor ).getUInt32(), thickness );

    {
        const std::string text = s_tr( "Facial Direction" );
        ImVec2 textSize = ImGui::CalcTextSize( text.c_str() );
        ImVec2 labelPos = ImVec2( endX - margin - 10 - textSize.x, linePos.y - textSize.y - 2.f );
        drawList->AddText( ImVec2( labelPos.x, labelPos.y ), IM_COL32( 0, 0, 0, 255 ), text.c_str() );
    }

    {
        const std::string text = s_tr( "Cranium Direction" );
        ImVec2 labelPos = ImVec2( linePos.x + thickness / 2 + 1.f, startY + margin + 10 );
        drawList->AddText( ImVec2( labelPos.x, labelPos.y ), IM_COL32( 0, 0, 0, 255 ), text.c_str() );
    }

    drawList->PopClipRect();
}

void OcclusalFacialSetupWidget::drawPreciseMode2D_()
{
    initCenterPoint_();

    auto drawList = ImGui::GetBackgroundDrawList();
    auto font = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::BigSemiBold );
    if ( font )
        ImGui::PushFont( font, 0.f /*keep current size*/ );

    drawPreciseLeftViewport2D_( drawList );
    drawPreciseRightViewport2D_( drawList );

    if ( font )
        ImGui::PopFont();
}

void OcclusalFacialSetupWidget::preDraw_()
{
    if ( plane_ )
    {
        updateLocalPlaneXf_();

        if ( preciseMode_ )
        {
            drawPreciseMode2D_();
        }
    }
}

void OcclusalFacialSetupWidget::createPlane_()
{
    const auto& options = getOcclusalFacialSetupOptions();
    const float planeRadius = object_->getBoundingBox().diagonal() * 0.5f;
    clearPlane_();

    OcclusalMidPlaneGraphics::Params params;
    params.occlusalPlaneColors.color = MR::Color( options.occlusalPlaneColor );
    params.midPlaneColors.color = MR::Color( options.midPlaneColor );
    params.occlusalPlaneColors.borderColor = MR::Color( options.occlusalPlaneBorderColor );
    params.midPlaneColors.borderColor = MR::Color( options.midPlaneBorderColor );
    params.highlightBorders = options.highlightBorders;
    params.radius = planeRadius;
    params.pointsCount = options.circlePlanePointsCount;
    plane_ = std::make_shared<OcclusalMidPlaneGraphics>( params );
    plane_->updatePosition(
        MR::Vector3f(), getOcclusialAxisMeshDirection(), getFacialAxisMeshDirection(), getLateralAxisMeshDirection() );

    occlusalArrow_ = makeArrow(
        MR::Color( options.occlusalAxisColor ), "OcclusalFacialSetupOcclusalAxis", getOcclusialAxisMeshDirection(),
        planeRadius * options.axesLengthQuotient );
    facialArrow_ = makeArrow(
        MR::Color( options.facialAxisColor ), "OcclusalFacialSetupFacialAxis", getFacialAxisMeshDirection(),
        planeRadius * options.axesLengthQuotient );
    plane_->addChild( occlusalArrow_ );
    plane_->addChild( facialArrow_ );

    {
        for ( const auto& child : object_->children() )
        {
            if ( std::dynamic_pointer_cast<OcclusalMidPlaneGraphics>( child ) )
            {
                object_->removeChild( child );
            }
        }
    }

    plane_->setLateralPlanelVisible( false );

    object_->addChild( plane_ );
}

void OcclusalFacialSetupWidget::clearPlane_()
{
    if ( plane_ )
    {
        plane_->detachFromParent();
        plane_.reset();
    }
}

float OcclusalFacialSetupWidget::getNormalCoefficient_() const
{
    return activeJawType_ == JawType::Upper ? -1.f : 1.f;
}

void OcclusalFacialSetupWidget::preSetupView_()
{
    if ( !preciseMode_ )
        return;

    const auto cameraTranslation = viewer_->viewport().getParameters().cameraTranslation;
    const auto angle = MR::Matrix3f( viewer_->viewport().getParameters().cameraTrackballAngle );
    const auto upDir = angle.y;
    const auto backwardCameraDirection = angle.z;
    const auto angleXf =
        XfUtils::worldToBasis( backwardCameraDirection, upDir * getNormalCoefficient_(), planeCenter_ );
    MR::Vector3f dir = angleXf.A * MR::Vector3f::plusY() *
        ( viewer_->viewport().id.value() == VerticalViewports::LeftViewport ? -1.f : 1.f );
    MR::Vector3f up = angleXf.A * MR::Vector3f::plusZ() * getNormalCoefficient_();
    auto rotation = MR::AffineXf3f::linear( MR::Matrix3f::rotation( up, degToRad( -90.f ) ) );
    dir = rotation( dir );
    VerticalViewports oppositeViewport = (VerticalViewports)( 2 - ( viewer_->viewport().id.value() + 1 ) % 2 );
    viewer_->viewport( MR::ViewportId( oppositeViewport ) ).cameraLookAlong( dir, up );
    viewer_->viewport( MR::ViewportId( oppositeViewport ) ).setCameraTranslation( cameraTranslation );
}

void OcclusalFacialSetupWidget::updateLocalPlaneXf_( const bool pointsMoved )
{
    bool cameraMoved = cameraTracking_;
    bool cameraTranslated = false;

    if ( cameraTracking_ )
    {
        const auto backwardCameraDirection = viewer_->viewport().getBackwardDirection();
        cameraMoved = backwardCameraDirection != backwardCameraDirection_;
        backwardCameraDirection_ = backwardCameraDirection;
        if ( preciseMode_ )
        {
            const auto cameraTranslation = viewer_->viewport().getParameters().cameraTranslation;
            cameraTranslated = cameraTranslation != cameraTranslation_;
            cameraMoved |= cameraTranslated;
            cameraTranslation_ = cameraTranslation;
        }
    }

    MR::PickPointManager::SurfaceContour surfaceContour =
        pickPointManager_ ? pickPointManager_->getSurfaceContour( object_ ) : MR::PickPointManager::SurfaceContour();
    if ( !plane_ || ( !pointsMoved && !cameraMoved ) || ( !preciseMode_ && surfaceContour.size() != 3 ) )
    {
        return;
    }

    if ( pointsMoved )
    {
        points_.clear();
        std::transform(
            surfaceContour.begin(), surfaceContour.end(), std::back_inserter( points_ ),
            []( const std::shared_ptr<MR::SurfacePointWidget>& point ) { return point->getCoords(); } );
        planeCenter_ =
            std::accumulate( points_.begin(), points_.end(), MR::Vector3f() ) / static_cast<float>( points_.size() );
        planeNormal_ = std::accumulate(
                           points_.begin(), points_.end(), MR::PointAccumulator(),
                           []( MR::PointAccumulator&& accumulator, const MR::Vector3f& point )
                           {
                               accumulator.addPoint( point );
                               return std::move( accumulator );
                           } )
                           .getBestPlanef()
                           .n.normalized();
        surfaceMiddleNormal_ =
            std::accumulate(
                surfaceContour.begin(), surfaceContour.end(), MR::Vector4f( 0.0f, 0.0f, 0.0f, -1.0f ),
                [this]( MR::Vector4f&& vector, const std::shared_ptr<MR::SurfacePointWidget>& point )
                {
                    if ( auto mtp = point->getCurrentPositionMeshTriPoint() )
                    {
                        const auto normal = object_->meshPtr()->pseudonormal( mtp );
                        vector.x += normal.x;
                        vector.y += normal.y;
                        vector.z += normal.z;
                        vector.w += vector.w < 0 ? 2.0f : 1.0f;
                    }
                    return std::move( vector );
                } )
                .proj3d();
    }

    if ( preciseMode_ )
    {
        planeNormal_ = viewer_->viewport().getUpDirection();
        backwardCameraDirection_ = viewer_->viewport().getBackwardDirection();
        auto angleXf =
            XfUtils::worldToBasis( backwardCameraDirection_, planeNormal_ * getNormalCoefficient_(), planeCenter_ );

        if ( MR::getViewerInstance().viewport().id.value() == VerticalViewports::RightViewport )
        {
            angleXf = angleXf *
                MR::AffineXf3f::linear(
                          MR::Matrix3f::rotation( MR::Vector3f::plusZ() * getNormalCoefficient_(), MR::PI_F / 2.0f ) );
        }

        angleXf.b -= cameraTranslation_;
        plane_->setXf( angleXf );
        if ( cameraTranslated )
            getViewport( RightViewport ).resetStaticRotationPivot( angleXf( planeCenter_ ) );
    }
    else
    {
        if ( ( surfaceMiddleNormal_.lengthSq() > 0.0f ) ? MR::dot( surfaceMiddleNormal_, planeNormal_ ) < 0.0f
                                                        : MR::dot( backwardCameraDirection_, planeNormal_ ) < 0.0f )
        {
            planeNormal_ = -planeNormal_;
        }

        const MR::Vector3f x = cross( backwardCameraDirection_, planeNormal_ ).normalized();
        const MR::Vector3f backwardCameraDirectionInPlane = cross( planeNormal_, x ).normalized();

        plane_->setXf( XfUtils::worldToBasis( backwardCameraDirectionInPlane, planeNormal_, planeCenter_ ) );
    }
}

void OcclusalFacialSetupWidget::createPlaneFromPoints( std::array<MR::MeshTriPoint, 3> points )
{
    if ( pickPointManager_ )
        pickPointManager_->clear();
    else
        createAndInitPPM_();
    for ( const MR::MeshTriPoint& mtp : points )
        pickPointManager_->appendPoint( object_, mtp );
}
