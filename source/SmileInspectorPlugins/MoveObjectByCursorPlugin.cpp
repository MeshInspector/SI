#include "MoveObjectByCursorPlugin.h"

#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"

#include "SmileInspectorBasicUtils/PlatformUI.h"

#include "DataModelUtils/CopyMotionToAnotherTooth.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "MRMesh/MRChangeXfAction.h"
#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRRibbonSchema.h"

#include <GLFW/glfw3.h>

namespace
{

MoveObjectByCursorPlugin* sInstance{ nullptr };

} // namespace

struct MoveObjectByCursorStyle : public BaseDialogStyle
{
    MoveObjectByCursorStyle()
    {
        dialogWidth_ = MLHelpers::getConfig<float, "technical.MoveObjectByCursorPlugin.DialogStyle.dialogWidth">();
    }
};

MoveObjectByCursorPlugin::MoveObjectByCursorPlugin() : PluginParent( "Transform Object" )
{
    sInstance = this;
    setDefaultPickObjectCallback();
    setAvailableCallbackDefault();
}

void MoveObjectByCursorPlugin::setDefaultPickObjectCallback()
{
    setPickObjectCallback(
        []( const std::shared_ptr<MR::VisualObject>& obj )
        {
            if ( const auto tooth = std::dynamic_pointer_cast<DataModel::Tooth>( obj ) )
            {
                if ( tooth == DataModel::getTooth( DataModel::getActiveJawPair(), tooth->getToothID() ) )
                    return true;
            }
            return false;
        } );
}

MoveObjectByCursorPlugin::~MoveObjectByCursorPlugin()
{
    sInstance = nullptr;
}

MoveObjectByCursorPlugin* MoveObjectByCursorPlugin::instance()
{
    return sInstance;
}

std::string MoveObjectByCursorPlugin::disableReason_() const
{
    std::string disableReason;
    if ( availableCallback_ )
        disableReason = availableCallback_();

    return disableReason;
}

bool MoveObjectByCursorPlugin::onSmilePluginEnable_()
{
    return true;
}

bool MoveObjectByCursorPlugin::onSmilePluginDisable_()
{
    moveByMouse_.cancel();
    return true;
}

void MoveObjectByCursorPlugin::drawDialogContent_( ImGuiContext* )
{
    ImGui::Text( "%s", _tr( "Click and hold LMB on object to move" ) );
    ImGui::Text( "%s", _tr( "Click Ctrl + LMB and hold LMB on object to rotate" ) );
    if ( moveByMouse_.isZoomAllowed() )
    {
        const std::string scaleText =
            fmt::format( f_tr( "Click {} + LMB and hold LMB on object to scale" ), PlatformUI::getAltButtonName() );
        ImGui::Text( "%s", scaleText.c_str() );
    }

    ImGui::Text( "%s", _tr( "Press Shift to move selected objects together" ) );
    ImGui::Text( "%s", _tr( "Press Space for copy movements to symmetrical tooth" ) );

    moveByMouse_.onDrawDialog();
}

void MoveObjectByCursorPlugin::createDialogStyle_()
{
    style_ = std::make_unique<MoveObjectByCursorStyle>();
}

bool MoveObjectByCursorPlugin::onMouseDown_( MR::MouseButton btn, int modifiers )
{
    auto result = moveByMouse_.onMouseDown( btn, modifiers );
    if ( result && onStartModifyCallback_ && moveByMouse_.obj_ )
    {
        onStartModifyCallback_( moveByMouse_.obj_ );
    }
    return result;
}

bool MoveObjectByCursorPlugin::onMouseMove_( int x, int y )
{
    bool res = moveByMouse_.onMouseMove( x, y );
    if ( res && moveByMouse_.obj_ && onProgressModifyCallback_ )
    {
        onProgressModifyCallback_( moveByMouse_.obj_ );
    }
    return res;
}

bool MoveObjectByCursorPlugin::onMouseUp_( MR::MouseButton btn, int modifiers )
{
    bool res = moveByMouse_.onMouseUp( btn, modifiers );
    if ( res && moveByMouse_.obj_ && stopModifyCallback_ )
    {
        stopModifyCallback_( moveByMouse_.obj_ );
    }
    moveByMouse_.obj_ = nullptr;
    return res;
}

std::function<std::string()> MoveObjectByCursorPlugin::getDefaultAvailableCallback() const
{
    return []()
    {
        if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
            return checkCaseOpened.error();
        if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
            return checkCaseEditable.error();
        if ( const auto checkTeethExists = DataModel::checkTeethExists( DataModel::getActiveJawPair() );
             !checkTeethExists )
            return checkTeethExists.error();

        if ( DataModel::StageController::instance().isInitialActive() )
            return std::string{ _tr( "Editing tooth transform in Initial stage is not allowed." ) };

        if ( const auto checkRevisionEditable = DataModel::checkRevisionEditable( DataModel::getActiveJawPair() );
             !checkRevisionEditable )
            return checkRevisionEditable.error();

        return std::string{};
    };
}

void MoveObjectByCursorPlugin::setAvailableCallbackDefault()
{
    setAvailableCallback( getDefaultAvailableCallback() );
}

namespace
{
std::shared_ptr<DataModel::Tooth> getSymmetricalTooth( const std::shared_ptr<MR::VisualObject>& obj )
{
    const auto tooth = std::dynamic_pointer_cast<DataModel::Tooth>( obj );
    if ( !tooth )
        return nullptr;

    return DataModel::getSymmetricalTooth( tooth );
}
} // namespace

std::vector<std::shared_ptr<MR::Object>> MoveObjectByCursorPlugin::MoveObjectByMouseWithSelected::getObjects_(
    std::shared_ptr<MR::VisualObject>& obj, int modifiers ) const
{
    if ( ( modifiers & GLFW_MOD_SHIFT ) == GLFW_MOD_SHIFT )
    {
        // Move selected objects regardless of pick
        auto objects = MR::getAllObjectsInTree<MR::Object>( MR::SceneRoot::get(), MR::ObjectSelectivityType::Selected );
        if ( pickObjectCallback_ )
            for ( auto& o : objects )
            {
                if ( auto vo = std::dynamic_pointer_cast<MR::VisualObject>( o ) )
                    if ( !pickObjectCallback_( vo ) )
                    {
                        obj = nullptr;
                        return {};
                    }
            }
        if ( std::find( objects.begin(), objects.end(), obj ) == objects.end() )
            obj = nullptr; // Use picked object only if it is selected

        return objects;
    }
    else
    {
        if ( obj )
        {
            return { obj };
        }
        else
            return {};
    }
}

bool MoveObjectByCursorPlugin::MoveObjectByMouseWithSelected::onMouseMove( int x, int y )
{
    auto result = MR::MoveObjectByMouseImpl::onMouseMove( x, y );
    if ( result && symectricalMode_ )
        copyMovemntToSymmetricalTooth_( obj_ );
    return result;
}

bool MoveObjectByCursorPlugin::MoveObjectByMouseWithSelected::onMouseUp( MR::MouseButton btn, int modifiers )
{
    std::unique_ptr<MR::ScopeHistory> scope;

    if ( symmetricalToothCache_.connection.connected() )
    {
        scope = std::make_unique<MR::ScopeHistory>( _t( "Move Object with symmetrical tooth" ) );

        // See comment for mouseUp/mouseMove in original MeshLib plugin for understand logic of history undo/redo
        // actions. Here we just follow approach which is used in original plugin.
        auto symmetricalToothFinalXf = symmetricalToothCache_.symmetricalTooth->worldXf();
        symmetricalToothCache_.symmetricalTooth->setWorldXf( symmetricalToothCache_.symmetricalToothInitialXf );
        MR::AppendHistory<MR::ChangeXfAction>( "symmetrical tooth xf", symmetricalToothCache_.symmetricalTooth );
        symmetricalToothCache_.symmetricalTooth->setWorldXf( symmetricalToothFinalXf );
    }

    auto result = MR::MoveObjectByMouseImpl::onMouseUp( btn, modifiers );

    symmetricalToothCache_.resetIfInUse();

    return result;
}

void MoveObjectByCursorPlugin::MoveObjectByMouseWithSelected::copyMovemntToSymmetricalTooth_(
    std::shared_ptr<MR::VisualObject>& object )
{
    if ( object )
    {
        if ( auto symmetricalTooth = getSymmetricalTooth( obj_ ) )
        {
            DataModelUtils::copyMotionToAnotherObject(
                object, symmetricalTooth, currentXf_ * symmetricalToothCache_.guideToothPreviousStepXf.inverse() );
            symmetricalToothCache_.guideToothPreviousStepXf = currentXf_;
        }
    }
}

void MoveObjectByCursorPlugin::MoveObjectByMouseWithSelected::onPick_(
    MR::MoveObjectByMouseImpl::TransformMode, const std::vector<std::shared_ptr<MR::Object>>& objects,
    const MR::Vector3f&, const MR::Vector3f& )
{
    MR::Viewer& viewerInstance = MR::getViewerInstance();
    MR::Viewport& viewport = viewerInstance.viewport();

    // Pick non-ancillary object
    auto [obj, pick] = viewport.pickRenderObject();
    obj_ = obj;
    if ( obj_ && obj_->isAncillary() )
    {
        obj_ = nullptr;
        return;
    }
    if ( obj_ && pickObjectCallback_ && !pickObjectCallback_( obj_ ) )
    {
        obj_ = nullptr;
        return;
    }
    if ( objects.empty() )
    {
        return;
    }
    symectricalMode_ = false;
    if ( objects.size() == 1 )
    {
        auto object = std::dynamic_pointer_cast<MR::VisualObject>( objects.front() );
        if ( obj_ == object )
        {
            initSymmetricalTooth_( obj_ );
        }
    }
}

void MoveObjectByCursorPlugin::MoveObjectByMouseWithSelected::initSymmetricalTooth_(
    std::shared_ptr<MR::VisualObject>& obj )
{
    if ( ImGui::IsKeyDown( ImGuiKey_Space ) )
    {
        // Copy movement to symmetrical tooth works correct for single object movements only.
        // It support both translation and rotation, but only for single object for now.
        // Thats why we need to skip GLFW_MOD_SHIFT which is mean group movements.
        if ( auto symmetricalTooth = getSymmetricalTooth( obj ) )
        {
            if ( pickObjectCallback_ &&
                 !pickObjectCallback_( std::dynamic_pointer_cast<MR::VisualObject>( symmetricalTooth ) ) )
                return;
            symmetricalToothCache_.resetIfInUse();

            symmetricalToothCache_.symmetricalTooth = symmetricalTooth;
            symmetricalToothCache_.symmetricalToothInitialXf = symmetricalTooth->worldXf();
            symmetricalToothCache_.guideToothPreviousStepXf = MR::AffineXf3f{};
            symectricalMode_ = true;
        }
    }
}

MR::ObjAndPick MoveObjectByCursorPlugin::MoveObjectByMouseWithSelected::pickObjects_(
    std::vector<std::shared_ptr<MR::Object>>& objects, int modifiers ) const
{
    MR::Viewer& viewerInstance = MR::getViewerInstance();
    MR::Viewport& viewport = viewerInstance.viewport();

    // Pick non-ancillary object
    MR::ObjAndPick res = viewport.pickRenderObject();
    auto& [obj, pick] = res;
    if ( obj && obj->isAncillary() )
        obj = nullptr;

    if ( obj && pickObjectCallback_ && !pickObjectCallback_( obj ) )
        obj = nullptr;

    objects = getObjectsCallback_ ? getObjectsCallback_( obj, modifiers ) : getObjects_( obj, modifiers );
    return res;
}

MR::MoveObjectByMouseImpl::TransformMode MoveObjectByCursorPlugin::MoveObjectByMouseWithSelected::modeFromPick_(
    MR::MouseButton button, int modifiers ) const
{
    if ( ( modifiers & ~( GLFW_MOD_SHIFT | GLFW_MOD_CONTROL | GLFW_MOD_ALT ) ) != 0 ||
         ( modifiers & ( GLFW_MOD_CONTROL | GLFW_MOD_ALT ) ) == ( GLFW_MOD_CONTROL | GLFW_MOD_ALT ) )
        return TransformMode::None;

    if ( !isZoomAllowed() && ( modifiers & GLFW_MOD_ALT ) == GLFW_MOD_ALT )
    {
        return TransformMode::None;
    }
    TransformMode mode = TransformMode::None;
    if ( ( modifiers & GLFW_MOD_ALT ) == GLFW_MOD_ALT )
    {
        if ( button == MR::MouseButton::Right )
            return TransformMode::NonUniformScale;
        else if ( button == MR::MouseButton::Left )
            return TransformMode::UniformScale;
        else
            return TransformMode::None;
    }
    else if ( ( modifiers & GLFW_MOD_CONTROL ) == GLFW_MOD_CONTROL )
        mode = TransformMode::Rotation;
    else
        mode = TransformMode::Translation;

    if ( button == MR::MouseButton::Left )
        return mode;
    else
        return TransformMode::None;
}

void MoveObjectByCursorPlugin::MoveObjectByMouseWithSelected::setStartPoint_(
    const MR::ObjAndPick& pick, MR::Vector3f& startPoint ) const
{
    MR::Viewer& viewerInstance = MR::getViewerInstance();
    MR::Viewport& viewport = viewerInstance.viewport();

    auto& obj = pick.first;
    if ( obj )
    {
        startPoint = obj->worldXf()( pick.second.point );
    }
    else
    {
        MR::Vector2i mousePos = viewerInstance.mouseController().getMousePos();
        MR::Vector3f viewportPos = viewerInstance.screenToViewport(
            MR::Vector3f( float( mousePos.x ), float( mousePos.y ), 0.f ), viewport.id );
        startPoint = viewport.unprojectPixelRay( MR::Vector2f( viewportPos.x, viewportPos.y ) ).project( startPoint );
    }
}
void MoveObjectByCursorPlugin::MoveObjectByMouseWithSelected::setCenterPoint_(
    const std::vector<std::shared_ptr<MR::Object>>& objects, MR::Vector3f& centerPoint ) const
{
    MR::Box3f box = getBbox_( objects );
    centerPoint = box.valid() ? box.center() : MR::Vector3f{};
    if ( objects.size() == 1 )
    {
        if ( const auto obj = std::dynamic_pointer_cast<MR::VisualObject>( objects.front() ) )
            if ( obj && setupCallback_ )
            {
                MR::Vector3f center;
                if ( setupCallback_( obj, center ) )
                {
                    centerPoint = center;
                }
            }
    }
}

bool MoveObjectByCursorPlugin::MoveObjectByMouseWithSelected::CopyMovemntToSymmetricalTooth::resetIfInUse()
{
    if ( connection.connected() )
    {
        connection.disconnect();
        symmetricalTooth = nullptr;
        return true;
    }
    return false;
}

MR_REGISTER_RIBBON_ITEM( MoveObjectByCursorPlugin )
