#include "WrapperSurfaceManipulationWidget.h"

#include "MatchTeethPlugin.h"

#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRViewer/MRCommandLoop.h"

#include <GLFW/glfw3.h>

namespace
{

bool isPluginShortcutKey( int key )
{
    switch ( key )
    {
    case GLFW_KEY_F:
    case GLFW_KEY_S:
    case GLFW_KEY_A:
    case GLFW_KEY_R:
    case GLFW_KEY_P:
        return true;
    default:
        return key >= GLFW_KEY_1 && key <= GLFW_KEY_5;
    }
}

std::shared_ptr<MR::VisualObject> pickSculptableObject()
{
    const MR::ViewportId hoveredViewportId = MR::Viewer::instanceRef().getHoveredViewportId();
    assert( hoveredViewportId.valid() );
    const auto& [obj, pick] =
        MR::Viewer::instanceRef()
            .viewport( hoveredViewportId )
            .pickRenderObject( collectPickableObjects(
                { DataModel::MeshProtectedPropertyType::None, DataModel::MeshProtectedPropertyType::Topology,
                  DataModel::MeshProtectedPropertyType::Region },
                hoveredViewportId ) );
    return obj;
}

std::shared_ptr<MR::ObjectMesh> pickModifiableObjectMesh( const auto& pickObjectCallback )
{
    auto obj = pickSculptableObject();
    bool nonModifyableObject = bool( obj ) && bool( pickObjectCallback ) && !( pickObjectCallback( obj ) );
    if ( !obj || nonModifyableObject )
    {
        return {};
    }
    return std::dynamic_pointer_cast<MR::ObjectMesh>( obj );
}

void selectProtectedArea()
{
    auto dentalMeshObjs = MR::getAllObjectsInTree<DataModel::DentalMeshObject>(
        &MR::SceneRoot::get(), MR::ObjectSelectivityType::Selectable );
    for ( const auto& obj : dentalMeshObjs )
    {
        obj->selectFaces( obj->getProtectedRegion() );
    }
}

void deselectProtectedArea()
{
    auto dentalMeshObjs = MR::getAllObjectsInTree<DataModel::DentalMeshObject>(
        &MR::SceneRoot::get(), MR::ObjectSelectivityType::Selectable );
    for ( const auto& obj : dentalMeshObjs )
    {
        obj->selectFaces( {} );
    }
}

} // namespace

WrapperSurfaceManipulationWidget::WrapperSurfaceManipulationWidget(
    const MR::SurfaceManipulationWidget::WorkMode mode, const std::string& name )
  : toolName_( name ), settings_( MR::SurfaceManipulationWidget::Settings() )
{
    settings_.workMode = mode;

    settings_.radius = 2.f;
    settings_.relaxForce = 1.f;
    settings_.editForce = 0.2f;

    selectProtectedArea();

    if ( auto matchTeethPlugin = MatchTeethPlugin::instance() )
    {
        showAllTeethConnection_ =
            matchTeethPlugin->signalShowAllTeeth.connect( [this]() { showHiddenTeethAndCrowns_(); } );
    }

    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( ( event.type() == Event::Type::DentalProtectedAreaChanged ||
                   event.type() == Event::Type::DentalGeometryChanged ) &&
                 protectRegion_ )
            {
                if ( const auto eventData = reinterpret_cast<EventDataDentalProtectedAreaChanged*>( event.data() ) )
                {
                    auto dentalMeshObject = eventData->dentalMeshObject;
                    dentalMeshObject->selectFaces( dentalMeshObject->getProtectedRegion() );
                }
            }
        } );
}

WrapperSurfaceManipulationWidget::~WrapperSurfaceManipulationWidget()
{
    auto dentalMeshObjs = MR::getAllObjectsInTree<DataModel::DentalMeshObject>(
        &MR::SceneRoot::get(), MR::ObjectSelectivityType::Selectable );
    for ( const auto& obj : dentalMeshObjs )
    {
        obj->selectFaces( {} );
    }
    showHiddenTeethAndCrowns_();
    if ( currentObj_ )
    {
        surfaceManipulationWidget_->reset();
    }
    showAllTeethConnection_.disconnect();
    dataConnection_.disconnect();
}

void WrapperSurfaceManipulationWidget::drawToolParameters()
{
    bool paramChanged = false;

    if ( SI::UI::slider(
             "Radius##WrapperSurfaceManipulationWidget", settings_.radius, 0.0f, 10.f, "%.3f",
             ImGuiSliderFlags_AlwaysClamp ) )
    {
        paramChanged = true;
    }
    ImGuiHelpers::setEnabledTooltipIfHovered( "Adjust the diameter of the sculpting brush." );

    if ( settings_.workMode == MR::SurfaceManipulationWidget::WorkMode::Relax )
    {
        if ( SI::UI::slider(
                 "Force##WrapperSurfaceManipulationWidget", settings_.relaxForce, 0.0f, 1.f, "%.3f",
                 ImGuiSliderFlags_AlwaysClamp ) )
        {
            paramChanged = true;
        }
        ImGuiHelpers::setEnabledTooltipIfHovered( "Adjust brush strength (how strongly it deforms the surface)." );
    }
    else
    {
        const bool enabledForceSlider =
            ( settings_.workMode == MR::SurfaceManipulationWidget::WorkMode::Add ||
              settings_.workMode == MR::SurfaceManipulationWidget::WorkMode::Remove );
        if ( !enabledForceSlider )
        {
            ImGui::BeginDisabled();
        }

        if ( SI::UI::slider(
                 "Force##WrapperSurfaceManipulationWidget", settings_.editForce, 0.0f, 1.f, "%.3f",
                 ImGuiSliderFlags_AlwaysClamp ) )
        {
            paramChanged = true;
        }
        ImGuiHelpers::setEnabledTooltipIfHovered( "Adjust brush strength (how strongly it deforms the surface)." );

        if ( !enabledForceSlider )
        {
            ImGui::EndDisabled();
        }
    }

    if ( paramChanged && currentObj_ )
    {
        surfaceManipulationWidget_->setSettings( settings_ );
    }
}

void WrapperSurfaceManipulationWidget::setActive(
    const bool active, const MR::SurfaceManipulationWidget::WorkMode mode )
{
    if ( isActive_ == active && settings_.workMode == mode )
        return;

    settings_.workMode = mode;
    isActive_ = active;
    if ( active )
    {
        if ( currentObj_ )
            surfaceManipulationWidget_->reset();
        surfaceManipulationWidget_ = std::make_shared<SurfaceManipulationWidget>();
        if ( settings_.workMode == MR::SurfaceManipulationWidget::WorkMode::Relax ||
             settings_.workMode == MR::SurfaceManipulationWidget::WorkMode::Laplacian ||
             settings_.workMode == MR::SurfaceManipulationWidget::WorkMode::Patch )
        {
            // any of no Add and Remove makes plain circle
            surfaceManipulationWidget_->setEditOnlyCodirectedSurface( false );
        }
        connect( MR::Viewer::instance() );
        if ( !lockCurrentTooth_ )
            currentObj_ = pickModifiableObjectMesh( pickObjectCallback_ );
        if ( currentObj_ )
        {
            initSurfaceManipulationWidget_();
            // fake mouse move to update surfaceManipulationWidget_ position
            surfaceManipulationWidget_->onMouseMove( (int)ImGui::GetMousePos().x, (int)ImGui::GetMousePos().y );
        }
    }
    else
    {
        if ( currentObj_ )
            surfaceManipulationWidget_->reset();
        currentObj_ = {};
        surfaceManipulationWidget_ = {};
        disconnect();
    }
}

bool WrapperSurfaceManipulationWidget::onMouseMove_( int /*x*/, int /*y*/ )
{
    if ( mousePressed_ || lockCurrentTooth_ )
    {
        return false;
    }

    const auto objMesh = pickModifiableObjectMesh( pickObjectCallback_ );
    if ( !objMesh )
    {
        if ( currentObj_ )
        {
            surfaceManipulationWidget_->reset();
            currentObj_.reset();
        }
        return false;
    }

    if ( objMesh != currentObj_ )
    {
        if ( currentObj_ )
        {
            surfaceManipulationWidget_->reset();
        }
        currentObj_ = objMesh;
        initSurfaceManipulationWidget_();
    }

    return false; // SP:: Yes, return false always, to allow surfaceManipulationWidget_ properly process this event also
}

bool WrapperSurfaceManipulationWidget::onMouseDown_( MR::MouseButton, int )
{
    mousePressed_ = true;

    if ( lockCurrentTooth_ )
    {
        if ( auto obj = pickSculptableObject(); obj && obj != currentObj_ )
        {
            showHiddenTeethAndCrowns_();
        }
    }

    return false;
}

bool WrapperSurfaceManipulationWidget::onMouseUp_( MR::MouseButton, int )
{
    mousePressed_ = false;
    return false;
}

bool WrapperSurfaceManipulationWidget::onKeyDown_( int key, int modifier )
{
    if ( modifier != 0 )
    {
        return false;
    }

    if ( lockCurrentTooth_ && !isPluginShortcutKey( key ) )
    {
        // we can change tool or radius while tooth is locked, other keys show its neighbors back
        showHiddenTeethAndCrowns_();
        return false;
    }

    if ( key == GLFW_KEY_H )
    {
        const auto* tooth = dynamic_cast<const DataModel::Tooth*>( currentObj_.get() );
        const auto* crown = dynamic_cast<const DataModel::Crown*>( currentObj_.get() );
        auto toothID = tooth ? tooth->getToothID() : crown ? crown->getToothID() : ToothID{};

        if ( toothID.isValid() )
        {
            hideNeighborTeethAndCrowns_( toothID );
        }
    }

    return false;
}

bool WrapperSurfaceManipulationWidget::onKeyUp_( int /*key*/, int /*modifier*/ )
{
    return false;
}

void WrapperSurfaceManipulationWidget::initSurfaceManipulationWidget_()
{
    surfaceManipulationWidget_->init( currentObj_ );
    surfaceManipulationWidget_->setIgnoreOcclusion( true );
    surfaceManipulationWidget_->enableDeviationVisualization( enableDeviationTexture_ );
    surfaceManipulationWidget_->setSettings( settings_ );

    if ( protectRegion_ )
    {
        if ( auto dentalMeshObj = currentObj_->asType<DataModel::DentalMeshObject>() )
        {
            surfaceManipulationWidget_->setFixedRegion( dentalMeshObj->getProtectedRegion() );
        }
    }
    else
    {
        surfaceManipulationWidget_->setFixedRegion( {} );
    }
}

void WrapperSurfaceManipulationWidget::showHiddenTeethAndCrowns_()
{
    if ( hiddenNeighborTeeth_.left.tooth )
    {
        hiddenNeighborTeeth_.left.tooth->setVisible( true );
        hiddenNeighborTeeth_.left.tooth.reset();
    }
    if ( hiddenNeighborTeeth_.left.crown )
    {
        hiddenNeighborTeeth_.left.crown->setVisible( true );
        hiddenNeighborTeeth_.left.crown.reset();
    }
    if ( hiddenNeighborTeeth_.right.tooth )
    {
        hiddenNeighborTeeth_.right.tooth->setVisible( true );
        hiddenNeighborTeeth_.right.tooth.reset();
    }
    if ( hiddenNeighborTeeth_.right.crown )
    {
        hiddenNeighborTeeth_.right.crown->setVisible( true );
        hiddenNeighborTeeth_.right.crown.reset();
    }
    if ( currentHiddenCrown_ )
    {
        currentHiddenCrown_->setVisible( true );
        currentHiddenCrown_.reset();
    }
    lockCurrentTooth_ = false;
}

void WrapperSurfaceManipulationWidget::hideNeighborTeethAndCrowns_( const ToothID toothID )
{
    hiddenNeighborTeeth_ = {};
    currentHiddenCrown_ = {};
    const auto& jawPair = DataModel::getActiveJawPair();
    const auto viewportID = MR::getViewerInstance().getHoveredViewportId();
    JawType jawType = DataModel::getTeeth( jawPair ).index()[toothID] ? toothID.jawType() : JawType::Unknown;
    auto teeth = DataModel::getTeeth( jawPair, jawType );

    bool hideNext = false;
    for ( const auto& toothIt : teeth )
    {
        ToothID tID = ( *toothIt )->getToothID();
        if ( hideNext )
        {
            if ( Visibility::isToothVisible( jawPair, tID, viewportID ) )
            {
                hiddenNeighborTeeth_.right.tooth = *toothIt;
                Visibility::setToothVisible( false, jawPair, tID, viewportID );
            }
            if ( auto rightCrown = DataModel::getCrown( jawPair, tID );
                 rightCrown && Visibility::isCrownVisible( jawPair, tID, viewportID ) )
            {
                hiddenNeighborTeeth_.right.crown = rightCrown;
                Visibility::setCrownVisible( false, jawPair, tID, viewportID );
            }
            break;
        }

        if ( tID == toothID )
        {
            if ( hiddenNeighborTeeth_.left.tooth )
            {
                Visibility::setToothVisible(
                    false, jawPair, hiddenNeighborTeeth_.left.tooth->getToothID(), viewportID );
            }
            if ( hiddenNeighborTeeth_.left.crown )
            {
                Visibility::setCrownVisible(
                    false, jawPair, hiddenNeighborTeeth_.left.crown->getToothID(), viewportID );
            }
            if ( auto currentCrown = DataModel::getCrown( jawPair, tID );
                 currentCrown && Visibility::isCrownVisible( jawPair, tID, viewportID ) )
            {
                currentHiddenCrown_ = currentCrown;
                Visibility::setCrownVisible( false, jawPair, tID, viewportID );
            }
            if ( currentObj_ != *toothIt )
            {
                if ( currentObj_ )
                {
                    surfaceManipulationWidget_->reset();
                }
                currentObj_ = *toothIt;
                initSurfaceManipulationWidget_();
            }
            hideNext = true;
            continue;
        }

        if ( Visibility::isToothVisible( jawPair, tID, viewportID ) )
        {
            hiddenNeighborTeeth_.left.tooth = *toothIt;
        }
        if ( auto leftCrown = DataModel::getCrown( jawPair, tID );
             leftCrown && Visibility::isCrownVisible( jawPair, tID, viewportID ) )
        {
            hiddenNeighborTeeth_.left.crown = leftCrown;
        }
    }
    if ( hideNext )
    {
        lockCurrentTooth_ = true;
    }
}

void WrapperSurfaceManipulationWidget::setPickObjectCallback(
    std::function<bool( const std::shared_ptr<MR::VisualObject>& obj )> pickObjectCallback )
{
    pickObjectCallback_ = pickObjectCallback;
}

void WrapperSurfaceManipulationWidget::setDefaultPickObjectCallback()
{
    pickObjectCallback_ = nullptr;
}

const MR::SurfaceManipulationWidget::Settings& WrapperSurfaceManipulationWidget::getSettings() const
{
    return settings_;
}

void WrapperSurfaceManipulationWidget::setSettings( MR::SurfaceManipulationWidget::Settings s )
{
    settings_ = s;
    if ( currentObj_ )
    {
        surfaceManipulationWidget_->setSettings( settings_ );
    }
}

void WrapperSurfaceManipulationWidget::enableDeviationVisualization( bool enable )
{
    if ( enableDeviationTexture_ == enable )
        return;
    enableDeviationTexture_ = enable;
    if ( isActive_ && currentObj_ && surfaceManipulationWidget_ )
        surfaceManipulationWidget_->enableDeviationVisualization( enableDeviationTexture_ );
}

void WrapperSurfaceManipulationWidget::setProtectRegion( bool protect )
{
    protectRegion_ = protect;

    if ( !protectRegion_ )
    {
        if ( currentObj_ )
        {
            surfaceManipulationWidget_->setFixedRegion( {} );
        }

        deselectProtectedArea();
    }
    else
    {
        selectProtectedArea();
    }
}
