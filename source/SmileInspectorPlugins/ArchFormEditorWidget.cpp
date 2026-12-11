#include "ArchFormEditorWidget.h"

#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"

#include "Geometry/ArchFormApproximation.h"

#include "MRMesh/MRIntersection.h"
#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRSceneRoot.h"

#include <GLFW/glfw3.h>

const ImGuiKey MOVE_CENTER_MODE_KEY = ImGuiKey::ImGuiMod_Shift;
const ImGuiKey ROTATE_BOUNDS_MODE_KEY = ImGuiKey::ImGuiMod_Ctrl;

struct ArchFormEditorProperties
{
    float controlRadius;
    int controlNumMeshVertices;
    float minArchPlaneAngle;
    MLHELPERS_REFLECTED ( ("ControlRadius", controlRadius) ("ControlNumMeshVertices", controlNumMeshVertices) ("MinArchPlaneAngle", minArchPlaneAngle) )
};

void setModifyArchFormBezier3ShapeLimits()
{
    ArchFormBezier3ShapeLimits limits;
    limits.minKeyPointDistance =
        MLHelpers::getConfig<float, "technical.ArchFormBezier3ShapeLimits.MinKeyPointDistance">();
    limits.x1MaxPos = MLHelpers::getConfig<float, "technical.ArchFormBezier3ShapeLimits.X1MaxPos">();
    limits.x1MinPos = MLHelpers::getConfig<float, "technical.ArchFormBezier3ShapeLimits.X1MinPos">();
    limits.y2MaxPos = MLHelpers::getConfig<float, "technical.ArchFormBezier3ShapeLimits.Y2MaxPos">();
    limits.y2MinPos = MLHelpers::getConfig<float, "technical.ArchFormBezier3ShapeLimits.Y2MinPos">();
    ArchFormBezier3::setGlobalLimits( limits );
}

const ArchFormEditorProperties& getArchFormEditorProperties()
{
    // Re-push limits from config into ArchFormBezier3 global state on every access so the
    // configuration service can update them at runtime; the call is cheap.
    setModifyArchFormBezier3ShapeLimits();
    return MLHelpers::getConfig<ArchFormEditorProperties, "technical.ArchFormEditorProperties">();
}

int findPickedIndex(
    const std::vector<std::shared_ptr<std::shared_ptr<MR::ObjectMesh>>>& controls,
    const std::shared_ptr<MR::VisualObject>& pickedControl )
{
    auto it = std::find_if(
        controls.begin(), controls.end(),
        [&pickedControl]( const std::shared_ptr<std::shared_ptr<MR::ObjectMesh>>& obj )
        { return obj && *obj && std::static_pointer_cast<MR::VisualObject>( *obj ) == pickedControl; } );

    return ( it != controls.end() ) ? int( std::distance( controls.begin(), it ) ) : -1;
}

ArchFormEditorWidget::ArchFormEditorWidget(
    MR::Viewer* viewer, const std::shared_ptr<IArchForm>& archForm, const MR::Color& controlColor,
    const int numberOfShapeControls, const std::shared_ptr<DataModel::Jaw>& jaw )
  : viewer_( viewer ), jaw_( jaw ), defaultArchForm_( archForm->clone() ), startArchForm_( archForm->clone() ),
    actualArchForm_( archForm->clone() ), controlColor_( controlColor ), numberOfShapeControls_( numberOfShapeControls )
{
    createControls_();
    connect( viewer_ );
}

ArchFormEditorWidget::~ArchFormEditorWidget()
{
    disconnect();
}

bool ArchFormEditorWidget::isArchFormChanged() const
{
    return ( *defaultArchForm_ ) != ( *actualArchForm_ );
}

void ArchFormEditorWidget::switchToDefaultArchForm()
{
    switchToArchForm_( defaultArchForm_ );
}

void ArchFormEditorWidget::resetArchForm( const std::shared_ptr<IArchForm>& archForm )
{
    defaultArchForm_ = archForm->clone();
    setArchForm( archForm );
}

void ArchFormEditorWidget::setArchForm( const std::shared_ptr<IArchForm>& archForm )
{
    startArchForm_ = actualArchForm_;
    actualArchForm_ = archForm->clone();
    updateControls_( archForm->getControlsPoints( numberOfShapeControls_ ) );
}

void ArchFormEditorWidget::setNumberOfShapeControls( const int numberOfShapeControls )
{
    if ( numberOfShapeControls_ != numberOfShapeControls )
    {
        numberOfShapeControls_ = numberOfShapeControls;
        createControls_();
    }
}

bool ArchFormEditorWidget::onMouseDown_( MR::MouseButton btn, int )
{
    if ( btn != MR::MouseButton::Left )
    {
        return false;
    }
    std::vector<MR::VisualObject*> controls;

    std::transform(
        controls_.begin(), controls_.end(), std::back_inserter( controls ),
        []( const std::shared_ptr<std::shared_ptr<MR::ObjectMesh>>& control ) -> MR::VisualObject*
        { return ( *control ).get(); } );

    std::tie( pickedControl_, pointOnControl_ ) = viewer_->viewport().pickRenderObject( controls );

    if ( !pickedControl_ )
    {
        return false;
    }

    startMovePosition_ = pickedControl_->worldXf().b;
    startArchForm_ = actualArchForm_->clone();

    if ( onStartModifyCallback )
    {
        onStartModifyCallback( startArchForm_ );
    }

    return true;
}

bool ArchFormEditorWidget::onMouseMove_( int x, int y )
{
    // TODO Pavel Pestov: make special function from that
    if ( !pickedControl_ )
        return false;

    const auto& controlPoints = actualArchForm_->getControlsPoints( numberOfShapeControls_ );

    if ( const auto pickedIndex = findPickedIndex( controls_, pickedControl_ ); pickedIndex >= 0 )
    {
        const auto properties = getArchFormEditorProperties();
        MR::Vector3f viewportPos =
            viewer_->screenToViewport( MR::Vector3f( float( x ), float( y ), 0.f ), viewer_->viewport().id );
        auto mouseLine = viewer_->viewport().unprojectPixelRay( { viewportPos.x, viewportPos.y } );
        mouseLine.p -= pointOnControl_.point;

        const auto jawXf = jaw_->worldXf();

        const MR::Plane3f plane = MR::Plane3f::fromDirAndPt(
            jawXf.linearOnly( actualArchForm_->getBasePlane().n ),
            jawXf( actualArchForm_->getBasePlane().project( { 0.f, 0.f, 0.f } ) ) );
        const MR::Line3f line( startMovePosition_, MR::cross( plane.n, mouseLine.d ).normalized() );

        const auto mouseLinetoPlaneAngle = std::abs( MR::angle( plane.n, mouseLine.d ) - MR::PI2_F );

        const float keyPointPosition = controlPoints[pickedIndex];

        MR::Vector3f newPos;
        if ( ( mouseLinetoPlaneAngle > properties.minArchPlaneAngle ) )
        {
            if ( const auto intersectionOpt = MR::intersection( plane, mouseLine ) )
            {
                newPos = *intersectionOpt;
                if ( mouseLinetoPlaneAngle < ( properties.minArchPlaneAngle + properties.minArchPlaneAngle ) )
                {
                    const MR::Vector3f moveVector = ( newPos - startMovePosition_ );
                    const MR::Vector3f crossLineDir = MR::cross( line.d, plane.n ).normalized();
                    const float lineMove = MR::dot( moveVector, line.d );
                    const float crossLineMove = MR::dot( moveVector, crossLineDir );
                    const float scaleFactor =
                        std::abs( mouseLinetoPlaneAngle - properties.minArchPlaneAngle ) / properties.minArchPlaneAngle;
                    newPos = startMovePosition_ + line.d * lineMove + crossLineDir * crossLineMove * scaleFactor;
                }
            }
            else
            {
                return false;
            }
        }
        else
        {
            newPos = line.project( mouseLine.p );
        }

        const auto oldPos = ( *actualArchForm_ )( keyPointPosition );
        const auto deltaPos = jawXf.inverse()( newPos ) - oldPos;

        if ( ImGui::IsKeyDown( MOVE_CENTER_MODE_KEY ) &&
             pickedIndex == actualArchForm_->getOriginIndex( numberOfShapeControls_ ) )
        {
            MR::Plane3f screenPlane = MR::Plane3f::fromDirAndPt( mouseLine.d, {} );
            const auto oldPosScreen = screenPlane.project( oldPos );
            const auto newPosScreen = screenPlane.project( mouseLine.p );
            actualArchForm_->applyTransform( MR::AffineXf3f::translation( newPosScreen - oldPosScreen ) );
        }
        else if (
            ImGui::IsKeyDown( ROTATE_BOUNDS_MODE_KEY ) &&
            ( pickedIndex == 0 || pickedIndex == controlPoints.size() - 1 ) )
        {
            MR::Plane3f screenPlane = MR::Plane3f::fromDirAndPt( mouseLine.d, {} );
            const auto centerPosScreen = screenPlane.project( ( *controls_[controls_.size() / 2] )->worldXf().b );
            const auto oldPosScreen = screenPlane.project( oldPos );
            const auto newPosScreen = screenPlane.project( mouseLine.p );
            const auto fromVectorScreen = oldPosScreen - centerPosScreen;
            const auto toVectorScreen = newPosScreen - centerPosScreen;
            const float angle = XfUtils::findMinSignedRotationAngle( fromVectorScreen, toVectorScreen, mouseLine.d );
            actualArchForm_->applyTransform( MR::AffineXf3f::linear( MR::Matrix3f::rotation( mouseLine.d, -angle ) ) );
        }
        else if (
            controlPoints.empty() &&
            ( pickedIndex == 0 || pickedIndex == controlPoints.size() - 1 ||
              pickedIndex == actualArchForm_->getOriginIndex( numberOfShapeControls_ ) ) )
        {
            IArchForm::KeyPoint keyPoint = IArchForm::KeyPoint::Center;
            if ( pickedIndex == 0 )
            {
                keyPoint = IArchForm::KeyPoint::Negative;
            }
            else if ( pickedIndex == controlPoints.size() - 1 )
            {
                keyPoint = IArchForm::KeyPoint::Positive;
            }
            actualArchForm_->modifyArchKeypoint( keyPoint, deltaPos );
        }
        else
        {
            actualArchForm_->modifyArchShape( keyPointPosition, deltaPos );
        }

        updateControls_( controlPoints );

        if ( onProgressModifyCallback )
        {
            onProgressModifyCallback( startArchForm_, actualArchForm_ );
        }
        return true;
    }

    return false;
}

bool ArchFormEditorWidget::onMouseUp_( MR::MouseButton btn, int )
{
    if ( btn != MR::MouseButton::Left || !pickedControl_ )
    {
        return false;
    }
    pickedControl_.reset();
    if ( onFinishModifyCallback )
    {
        onFinishModifyCallback( startArchForm_, actualArchForm_ );
    }
    return true;
}

void ArchFormEditorWidget::setControlsDepthTest( bool on )
{
    for ( const auto& control : controls_ )
    {
        if ( control.get() && control.get()->get() )
            control.get()->get()->setVisualizeProperty( on, MR::VisualizeMaskType::DepthTest, MR::ViewportMask::all() );
    }
}

bool ArchFormEditorWidget::onKeyDown_( int key, int )
{
    switch ( key )
    {
    case GLFW_KEY_GRAVE_ACCENT:
        setControlsDepthTest( false );
        break;
    }
    return false;
}

bool ArchFormEditorWidget::onKeyUp_( int key, int )
{
    switch ( key )
    {
    case GLFW_KEY_GRAVE_ACCENT:
        setControlsDepthTest( true );
        break;
    }
    return false;
}

void ArchFormEditorWidget::createControls_()
{
    const auto controlPoints = actualArchForm_->getControlsPoints( numberOfShapeControls_ );

    const ArchFormEditorProperties& properties = getArchFormEditorProperties();
    controls_.clear();
    for ( int i = 0; i < controlPoints.size(); ++i )
    {
        const auto control = makeAutoDetachObjectMesh(
            MR::makeSphere( { properties.controlRadius, properties.controlNumMeshVertices } ) );
        ( *control )->setAncillary( true );
        //( *control )->setVisualizeProperty( false, MR::VisualizeMaskType::DepthTest, MR::ViewportMask::all() );
        //( *control )
        //    ->setVisualizeProperty( false, MR::MeshVisualizePropertyType::EnableShading, MR::ViewportMask::all() );
        ( *control )->setFrontColor( MR::Color( controlColor_ ), false );
        ( *control )->setBackColor( MR::Color( controlColor_ ) );
        jaw_->addChild( *control );
        controls_.push_back( control );
    }
    updateControls_( controlPoints );
}

void ArchFormEditorWidget::updateControls_( const std::vector<float>& controlPoints )
{
    for ( int i = 0; i < controlPoints.size(); ++i )
    {
        const MR::Vector3f globalPos = ( *actualArchForm_ )( controlPoints[i] );
        ( *controls_[i] )->setXf( MR::AffineXf3f::translation( globalPos ) );
    }
}

void ArchFormEditorWidget::switchToArchForm_( const std::shared_ptr<IArchForm>& archForm )
{
    setArchForm( archForm );
    if ( onStartModifyCallback )
    {
        onStartModifyCallback( startArchForm_ );
    }
    if ( onProgressModifyCallback )
    {
        onProgressModifyCallback( startArchForm_, actualArchForm_ );
    }
    if ( onFinishModifyCallback )
    {
        onFinishModifyCallback( startArchForm_, actualArchForm_ );
    }
}
