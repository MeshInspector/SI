#pragma once
#include "exports.h"

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "MRViewer/MRMoveObjectByMouseImpl.h"

class MoveObjectByCursorPlugin
  : public SmileListenerPlugin<MR::MouseDownListener, MR::MouseMoveListener, MR::MouseUpListener>
{
public:
    SMILEINSPECTORPLUGINS_API MoveObjectByCursorPlugin();
    SMILEINSPECTORPLUGINS_API virtual ~MoveObjectByCursorPlugin();

    SMILEINSPECTORPLUGINS_API static MoveObjectByCursorPlugin* instance();

    virtual bool blocking() const override { return false; };
    void setAvailableCallback( std::function<std::string()> availableCallback )
    {
        availableCallback_ = availableCallback;
    }

    SMILEINSPECTORPLUGINS_API std::function<std::string()> getDefaultAvailableCallback() const;
    SMILEINSPECTORPLUGINS_API void setAvailableCallbackDefault();

    void setPickObjectCallback( std::function<bool( const std::shared_ptr<MR::VisualObject>& obj )> pickObjectCallback )
    {
        moveByMouse_.setPickObjectCallback( pickObjectCallback );
    }
    SMILEINSPECTORPLUGINS_API void setDefaultPickObjectCallback();
    void setCustomOnProgressModifyCallback(
        std::function<void( std::shared_ptr<MR::VisualObject>& obj )> onProgressModifyCallback )
    {
        onProgressModifyCallback_ = onProgressModifyCallback;
    }
    void setCustomStopModifyCallback( std::function<void( std::shared_ptr<MR::VisualObject>& obj )> stopModifyCallback )
    {
        stopModifyCallback_ = stopModifyCallback;
    }
    void setStartModifyCallback( std::function<void( std::shared_ptr<MR::VisualObject>& obj )> onStartModifyCallback )
    {
        onStartModifyCallback_ = onStartModifyCallback;
    }
    void setSetupCallback(
        std::function<bool( const std::shared_ptr<MR::VisualObject>& obj, MR::Vector3f& center )> setupCallback )
    {
        moveByMouse_.setSetupCallback( setupCallback );
    }
    void setGetObjectsCallback(
        std::function<std::vector<std::shared_ptr<MR::Object>>( std::shared_ptr<MR::VisualObject>& obj, int modifiers )>
            getObjectsCallback )
    {
        moveByMouse_.setGetObjectsCallback( getObjectsCallback );
    }
    void enableHistory( bool history ) { moveByMouse_.enableHistory( history ); }
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void drawDialogContent_( ImGuiContext* ) override;

    virtual bool onMouseDown_( MR::MouseButton btn, int modifiers ) override;
    virtual bool onMouseMove_( int x, int y ) override;
    virtual bool onMouseUp_( MR::MouseButton btn, int modifiers ) override;

    void createDialogStyle_() override;
    void visibilityOnEnable_() override {}
    void visibilityOnDisable_() override {}
    void viewportOnEnable_() override {}
    void viewportOnDisable_() override {}
    void selectionOnEnable_() override {}
    void selectionOnDisable_() override {}
    void clearHistoryOnDisable_() override {}

    class MoveObjectByMouseWithSelected : public MR::MoveObjectByMouseImpl
    {
    public:
        void allowZoom( bool on ) { allowZoom_ = on; };
        bool isZoomAllowed() const { return allowZoom_; }
        void setPickObjectCallback(
            std::function<bool( const std::shared_ptr<MR::VisualObject>& obj )> pickObjectCallback )
        {
            pickObjectCallback_ = pickObjectCallback;
        }
        std::shared_ptr<MR::VisualObject> obj_ = nullptr; // object for stop modifying callback
        void setSetupCallback(
            std::function<bool( const std::shared_ptr<MR::VisualObject>& obj, MR::Vector3f& center )> setupCallback )
        {
            setupCallback_ = setupCallback;
        }
        void setGetObjectsCallback(
            std::function<
                std::vector<std::shared_ptr<MR::Object>>( std::shared_ptr<MR::VisualObject>& obj, int modifiers )>
                getObjectsCallback )
        {
            getObjectsCallback_ = getObjectsCallback;
        }

        bool onMouseMove( int x, int y );
        bool onMouseUp( MR::MouseButton btn, int modifiers );

        void copyMovemntToSymmetricalTooth_( std::shared_ptr<MR::VisualObject>& object );
    protected:
        virtual MR::ObjAndPick pickObjects_(
            std::vector<std::shared_ptr<MR::Object>>& objects, int modifiers ) const override;

        /// this function is called from `onMouseDown` to verify if pick should proceed, if None is returned -
        /// `onMouseDown` is canceled
        virtual TransformMode modeFromPick_( MR::MouseButton button, int modifiers ) const override;

        /// `startPoint` - a point under cursor for transform calculation, can be the picked point or else (world
        /// coordinates)
        virtual void setStartPoint_( const MR::ObjAndPick& pick, MR::Vector3f& startPoint ) const override;

        /// `centerPoint` - a point that will be used as center of rotation/scaling in world space
        virtual void setCenterPoint_(
            const std::vector<std::shared_ptr<MR::Object>>& objects, MR::Vector3f& centerPoint ) const override;

        std::vector<std::shared_ptr<MR::Object>> getObjects_(
            std::shared_ptr<MR::VisualObject>& obj, int modifiers ) const;
        void initSymmetricalTooth_( std::shared_ptr<MR::VisualObject>& obj );
        void onPick_(
            TransformMode mode, const std::vector<std::shared_ptr<MR::Object>>& objects,
            const MR::Vector3f& centerPoint, const MR::Vector3f& startPoint ) override;
    private:
        std::function<bool( const std::shared_ptr<MR::VisualObject>& obj )> pickObjectCallback_ = nullptr;
        std::function<bool( const std::shared_ptr<MR::VisualObject>& obj, MR::Vector3f& center )> setupCallback_ =
            nullptr;
        std::function<std::vector<std::shared_ptr<MR::Object>>( std::shared_ptr<MR::VisualObject>& obj, int modifiers )>
            getObjectsCallback_ = nullptr;
        bool allowZoom_ = false;
        bool symectricalMode_ = false;

        struct CopyMovemntToSymmetricalTooth
        {
            MR::AffineXf3f symmetricalToothInitialXf;
            MR::AffineXf3f guideToothPreviousStepXf;
            boost::signals2::connection connection;
            std::shared_ptr<MR::Object> symmetricalTooth;
            bool resetIfInUse();
        } symmetricalToothCache_;

    } moveByMouse_;

    std::function<std::string()> availableCallback_;
    std::function<void( std::shared_ptr<MR::VisualObject>& obj )> stopModifyCallback_ = nullptr;
    std::function<void( std::shared_ptr<MR::VisualObject>& obj )> onStartModifyCallback_ = nullptr;
    std::function<void( std::shared_ptr<MR::VisualObject>& obj )> onProgressModifyCallback_ = nullptr;
public:
    SMILEINSPECTORPLUGINS_API void allowZoom( bool on ) { moveByMouse_.allowZoom( on ); }
    SMILEINSPECTORPLUGINS_API bool isZoomAllowed() const { return moveByMouse_.isZoomAllowed(); }
};
