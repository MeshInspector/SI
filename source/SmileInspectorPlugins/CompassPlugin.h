#pragma once
#include "exports.h"

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "MRViewer/MRObjectTransformWidget.h"

struct CompassPluginStyle;

class CompassPlugin : public SmileListenerPlugin<MR::MouseDownListener, MR::KeyDownListener, MR::KeyUpListener>,
                      public MR::PluginCloseOnSelectedObjectRemove
{
public:
    using CustomStopModifyCallback = std::function<void( std::shared_ptr<MR::VisualObject>& modifiedObject )>;
    using CustomStartModifyCallback = std::function<void(
        std::shared_ptr<MR::VisualObject>&, std::shared_ptr<MR::ObjectTransformWidget::ChangeXfAction>& )>;

    SMILEINSPECTORPLUGINS_API CompassPlugin();
    SMILEINSPECTORPLUGINS_API virtual ~CompassPlugin();

    SMILEINSPECTORPLUGINS_API static CompassPlugin* instance();

    SMILEINSPECTORPLUGINS_API virtual bool blocking() const override { return false; };

    SMILEINSPECTORPLUGINS_API void setControlThresholdDot( float thresholdDot );

    SMILEINSPECTORPLUGINS_API void updateTransformMode( MR::ControlBit mask );

    // setter for  transformation of a compass - controlled object
    SMILEINSPECTORPLUGINS_API void setObjectXf( const MR::AffineXf3f& xf );

    // getter for  transformation of a compass - controlled object
    [[nodiscard]] SMILEINSPECTORPLUGINS_API MR::AffineXf3f getObjectXf() const;

    // returns current controls basis in A matrix (x - mesial, y - buccal, z - occlusal)
    [[nodiscard]] SMILEINSPECTORPLUGINS_API MR::AffineXf3f getCompassBasis() const;

    SMILEINSPECTORPLUGINS_API void setTranslateTooltipCallback( std::function<void( float )> callback );

    SMILEINSPECTORPLUGINS_API void setRotateTooltipCallback( std::function<void( float )> callback );

    SMILEINSPECTORPLUGINS_API void enableDetaching( bool enable ) { detachControls_ = enable; }

    // setup a callback which will be called at the end of any compass motion.
    void setCustomStopModifyCallback( CustomStopModifyCallback callback ) { customStopModifyCallback_ = callback; }
    void setCustomStartModifyCallback( CustomStartModifyCallback callback ) { customStartModifyCallback_ = callback; }

    void setSetupCompassCallback(
        std::function<void( std::shared_ptr<MR::VisualObject>, MR::Box3f&, MR::AffineXf3f& )> callback )
    {
        setupCompassCallback_ = callback;
    }

    void setAvailableCallback( std::function<std::string()> availableCallback )
    {
        availableCallback_ = availableCallback;
    }

    SMILEINSPECTORPLUGINS_API std::function<std::string()> getDefaultAvailableCallback() const;

    SMILEINSPECTORPLUGINS_API void setAvailableCallbackDefault();
    void setPickObjectCallback( std::function<bool( std::shared_ptr<MR::VisualObject>& obj )> pickObjectCallback )
    {
        pickObjectCallback_ = pickObjectCallback;
    }

    SMILEINSPECTORPLUGINS_API void pickObject( std::shared_ptr<MR::VisualObject> obj );

    /// enables or disables adding history to viewer history store by this tool
    void enableHistory( bool history ) { historyEnabled_ = history; }

    /// returns true if appending history to viewer history store is enabled in this tool
    bool isHistoryEnabled() const { return historyEnabled_; }

    std::shared_ptr<MR::VisualObject> getPickedObject() const { return obj_; }
    bool isPicked() const { return obj_ != nullptr; }
    void reset() { reset_(); }
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void drawDialogContent_( ImGuiContext* ) override;
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}
    virtual void createDialogStyle_() override;

    std::shared_ptr<CompassPluginStyle> style() const;

    virtual bool onKeyDown_( int key, int modifier ) override;
    virtual bool onKeyUp_( int key, int modifier ) override;

    virtual bool onMouseDown_( MR::MouseButton btn, int modifiers ) override;

    void focusOnObject_();
    /// Called when `onMouseDown` picks an object
    /// Return true to start transformation, false to skip
    /// `obj` and `point` can be modified if necessary (in `point`, only `point` member is used)
    bool onPick_( std::shared_ptr<MR::VisualObject>& obj, MR::PointOnObject& point, int modifiers );

    bool isSymmetricalMode_ = false;

    void setupCompass_( std::shared_ptr<MR::VisualObject> obj );
    void reset_();
    void connectChangeXfSignal_();
    void disconnectChangeXfSignal_();

    std::shared_ptr<MR::VisualObject> obj_;
    std::vector<std::shared_ptr<MR::VisualObject>> objects_;
    MR::ObjectTransformWidget widget_;

    CustomStopModifyCallback customStopModifyCallback_;
    CustomStartModifyCallback customStartModifyCallback_;

    float threshold_{ 0.f };
    bool detachControls_{ false };

    std::shared_ptr<MR::ObjectTransformWidget::ChangeXfAction> moveWidgetAction_;
    std::shared_ptr<MR::ChangeXfAction> moveObjectAction_;
    std::shared_ptr<MR::ChangeXfAction> anotherObjectAction_;

    bool fitOnMouseUp_{ false };
    boost::signals2::connection historyConnection_;

    std::function<void( std::shared_ptr<MR::VisualObject>, MR::Box3f&, MR::AffineXf3f& )> setupCompassCallback_;
    std::function<std::string()> availableCallback_;
    std::function<bool( std::shared_ptr<MR::VisualObject>& obj )> pickObjectCallback_;
    bool historyEnabled_ = true;

    boost::signals2::scoped_connection xfChangedConnection_;
};
