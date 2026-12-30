#pragma once

// #include "MRViewer/MRMoveObjectByMouseImpl.h"
#include "../exports.h"

#include "SmileInspectorCommonPlugins/ExperimentalMRS/SMObjectTransformWidget.h"
#include "SmileInspectorCommonPlugins/ShortcutManager.h"
#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "MRViewer/MRUIStyle.h"

struct CompassPluginStyle;
class CompassEvent;

class ExperimentalCompassPlugin
  : // public MR::MoveObjectByMouseImpl,
    public SmileListenerPlugin<
        MR::MouseDownListener, MR::KeyDownListener, MR::KeyUpListener, MR::DragStartListener, MR::DragListener,
        MR::DragEndListener, MR::PostDrawListener>,
    public MR::PluginCloseOnSelectedObjectRemove
{
public:
    enum class ScreenMovementType
    {
        None,
        Translation,
        Rotation,
        Scale
    };

    using SetupCompassCallback = std::function<void( std::shared_ptr<MR::Object>, MR::Box3f&, MR::AffineXf3f& )>;
    using SetupCompassScalingAllowedCallback = std::function<bool( const std::shared_ptr<MR::Object>& )>;
    using KeepControlsOrientationCallback = std::function<bool( const std::shared_ptr<MR::Object>& )>;
    using GetObjectCallback =
        std::function<std::shared_ptr<MR::Object>( const std::shared_ptr<MR::VisualObject>& obj )>;
    using PickObjectCallback = std::function<bool( const std::shared_ptr<MR::Object>& obj )>;
    using AvailableCompassCallback = std::function<std::string()>;

    enum class Speed; // fwd decl
    using GetHotKeyStepCallback = std::function<float(
        const bool plus, const std::shared_ptr<MR::Object>& obj, const SM::ControlBit typeCompass,
        const ScreenMovementType typeScreenMovement, const Speed speed )>;
    // EK: it's uncomfortable to deal with the "addXf" in the MoveObjectWidget, since it starts working intermittently

    struct Pick
    {
        std::shared_ptr<MR::Object> obj;
        int key = -1;
        void reset()
        {
            obj.reset();
            key = -1;
        }
        operator bool() const { return obj.operator bool(); }
        bool operator==( const Pick& b ) const { return obj == b.obj && key == b.key; }
        bool operator!=( const Pick& b ) const { return !operator==( b ); }
    };

    struct SetupObject
    {
        // set pickable objects
        PickObjectCallback pick;
        // may be return Object different from picked visual Object ( for examle not visual object Jaw when pick visual
        // JawScan )
        AvailableCompassCallback availableCompassCallback;
        GetObjectCallback getRealPickedObject;
        SetupCompassCallback setupCompassCallback;
        SetupCompassScalingAllowedCallback setupCompassScalingAllowedCallback;
        // true: controls follow object as it moves, but never turn with it
        KeepControlsOrientationCallback keepControlsOrientationCallback;
        bool historyEnabled = true;
        SM::ControlBit defaultAvailableControls = SM::ControlBit::FullMask;
    };

    boost::signals2::signal<void( const CompassEvent& )> signal;

    ExperimentalCompassPlugin();
    virtual ~ExperimentalCompassPlugin();

    COREPLUGINS_API static ExperimentalCompassPlugin* instance();
    COREPLUGINS_API static std::string defaultDisableReason();
    // How to pick, move and rotate jaw with mouse, as rows of keys; caller puts them in its info frame
    COREPLUGINS_API static void drawJawHints();

    COREPLUGINS_API virtual bool blocking() const override { return false; };
    // No window of its own: the settings open from the arrow beside its button on the quick access bar
    COREPLUGINS_API virtual void drawDialog( ImGuiContext* ) override {}
    // What that arrow opens: the hotkeys and the settings; only while the plugin is on
    COREPLUGINS_API void drawSettings();

    // register callbacks in map
    COREPLUGINS_API int registerObject( SetupObject callbacks );
    // remove callbacks from map
    COREPLUGINS_API void unregisterObject( const int key );

    COREPLUGINS_API void setControlThresholdDot( float thresholdDot );

    COREPLUGINS_API void updateTransformMode( SM::ControlBit mask );

    // setter for  transformation of a compass - controlled object
    COREPLUGINS_API void setControlsXf( const MR::AffineXf3f& xf );

    // getter for  transformation of a compass - controlled object
    [[nodiscard]] COREPLUGINS_API MR::AffineXf3f getControlsXf() const;

    // returns current controls basis in A matrix (x - mesial, y - buccal, z - occlusal)
    [[nodiscard]] COREPLUGINS_API MR::AffineXf3f getCompassBasis() const;

    COREPLUGINS_API void setTranslateTooltipCallback( std::function<void( float )> callback );
    COREPLUGINS_API void setRotateTooltipCallback( std::function<void( float )> callback );

    // Controls stay detached through every pick and rebuild, until this is called with false or the compass turns off
    COREPLUGINS_API void keepControlsDetached( bool keep );

    COREPLUGINS_API void setAvailableCallback( AvailableCompassCallback availableCallback );
    COREPLUGINS_API AvailableCompassCallback getDefaultAvailableCallback() const;
    COREPLUGINS_API void setAvailableCallbackDefault();

    COREPLUGINS_API void setCustomGetHotKeyStepCallback( GetHotKeyStepCallback callbak );

    COREPLUGINS_API void pickObject( std::shared_ptr<MR::VisualObject> obj );

    COREPLUGINS_API std::shared_ptr<MR::Object> getPickedObject() const { return picked_.obj; }
    COREPLUGINS_API const Pick& getPicked() const { return picked_; }
    COREPLUGINS_API bool isPicked() const { return picked_; }
    // True while the mouse is over one of the compass handles
    COREPLUGINS_API bool isControlHovered() const;

    COREPLUGINS_API void reset() { reset_(); }
    COREPLUGINS_API void setupCompass();

    enum class HotkeyActions
    {
        movePlusX,
        moveMinusX,
        movePlusY,
        moveMinusY,
        movePlusZ,
        moveMinusZ,

        rotPlusX,
        rotMinusX,

        rotPlusY,
        rotMinusY,

        rotPlusZ,
        rotMinusZ,

        moveLeftOnScreen,
        moveRightOnScreen,
        moveUpOnScreen,
        moveDownOnScreen
    };

    enum class Speed
    {
        slow,
        regular,
        fast
    };

    COREPLUGINS_API bool hotkeyAction( HotkeyActions action, Speed speed );
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    virtual bool onKeyDown_( int key, int modifier ) override;
    virtual bool onKeyUp_( int key, int modifier ) override;

    virtual bool onMouseDown_( MR::MouseButton btn, int modifiers ) override;

    int collectModifiersStatus_() const;
    void applyHeldKeysModes_();

    void startMovement_();
    // objectMoveByMouse true if object moves by mouse (not compass or hot keys !!!)
    void processMovement_( const MR::AffineXf3f& addXf, const bool objectMoveByMouse );
    void endMovement_( const bool objectMoved );
    bool isHistoryEnabled_( const Pick& picked ) const;
    bool isScalingAllowed_( const Pick& picked ) const;
    // the hotkeys block of the settings: a row per action, with the key held for it
    void drawHotkeys_() const;
    // the end of the Advanced section, in developer mode only
    void drawDeveloperSettings_();
    void drawScaleSlider_(
        const char* label, float& axisScale, const char* axisName, int axis, float minScale, float maxScale );
    static float objectScaleAlongAxis_( const MR::Object& obj, int axis );

    void movePlusX_( Speed speed );
    void moveMinusX_( Speed speed );
    void movePlusY_( Speed speed );
    void moveMinusY_( Speed speed );
    void movePlusZ_( Speed speed );
    void moveMinusZ_( Speed speed );

    void rotPlusX_( Speed speed );
    void rotMinusX_( Speed speed );

    void rotPlusY_( Speed speed );
    void rotMinusY_( Speed speed );

    void rotPlusZ_( Speed speed );
    void rotMinusZ_( Speed speed );

    void moveLeftOnScreen_( Speed speed );
    void moveRightOnScreen_( Speed speed );
    void moveUpOnScreen_( Speed speed );
    void moveDownOnScreen_( Speed speed );

    void focusOnObject_();
    /// Called when `onMouseDown` picks an object
    /// Return true to start transformation, false to skip
    /// `obj` and `point` can be modified if necessary (in `point`, only `point` member is used)
    Pick onPick_( const std::shared_ptr<MR::VisualObject>& obj );

    // todo: remove modes and implement group movement via callback
    enum class ObjectMode
    {
        Default,
        SymmetricalTooth,
    } objectMode_ = ObjectMode::Default;

    void setupCompass_( Pick obj );
    void reset_();
    // Drops the widget and the xf subscription, keeping the picked object
    void resetControls_();
    void connectChangeXfSignal_();
    // whether picked object asks its controls to keep their axes while it moves
    bool keepsControlsOrientation_() const;
    // controls after object moved by addXf: moved and turned with it, or only moved
    MR::AffineXf3f turnedControlsXf_( const MR::AffineXf3f& addXf, const MR::AffineXf3f& controlsXf ) const;
    void disconnectChangeXfSignal_();

    Pick picked_;
    SM::ObjectTransformWidget widget_;

    GetHotKeyStepCallback customGetHotKeyStepCallback_;

    float threshold_{ 0.f };
    bool detachControls_{ false };
    bool keepControlsDetached_{ false };

    float scaleObjectX_ = 1.f;
    float scaleObjectY_ = 1.f;
    float scaleObjectZ_ = 1.f;

    // less than 1 is definitely bad for attachments
    float compassSizeQuotientForTeeth_ = 0.8f;
    float compassControlsWidthQuotientForTeeth_ = 0.8f;
    float compassRotationControlsRadiusQuotientForTeeth_ = 1.5f;

    float compassControlsArrowRadiusQuotient_ = 2.f;
    float compassControlsArrowSizeQuotient_ = 3.f;
    float compassControlsSphereRadiusQuotient_ = 4.f;

    bool pressingModifierPicksObjectFlag_ = false;

    struct ColorsConfig
    {
        MR::Color axisXColor;
        MR::Color axisYColor;
        MR::Color axisZColor;
    } colorsConfig_;

    std::shared_ptr<SM::ObjectTransformWidget::ChangeXfAction> moveWidgetAction_;
    std::shared_ptr<MR::ChangeXfAction> moveObjectAction_;
    std::shared_ptr<MR::ChangeXfAction> anotherObjectAction_;

    bool fitOnMouseUp_{ false };
    boost::signals2::connection historyConnection_;

    AvailableCompassCallback availableCallback_;
    std::shared_ptr<CompassPluginStyle> style_;
    boost::signals2::scoped_connection xfChangedConnection_;
    bool resetting_ = false;

    // Transformation target: pick an object or move selected object(s)
    enum class XfTarget
    {
        Picked,
        Selected
    };

    //!!!!!!!!!!!!! Move by mouse part
    //$$$$$$$$$$$$$ MoveByMouseImpl part

    // TODO: currently names are copied as is and do not follow code style
    // All are private now!

    /// Minimum drag distance in screen pixels
    /// If cursor moved less than this value, no transform is done
    /// Default value 0 (set transformation even if mouse did not move)
    int minDistance() const { return minDistance_; }
    void setMinDistance( int minDistance ) { minDistance_ = minDistance; }

    /// Drawing callback to draw lines and tooltips
    /// Should be called from `drawDialog`
    void onDrawDialog();

    /// These functions should be called from corresponding mouse handlers
    /// Or mouse drag handlers, making it work together with mouseClick signal
    /// Return true if handled (picked/moved/released)
    /// It is recommended to call `viewer->select_hovered_viewport()` before `onMouseDown`
    /// The object is transformed temporarily in `onMouseMove`
    /// `onMouseUp` finalizes the transformation and writes to undo/redo history (unless cancelled)
    bool onMouseDown( MR::MouseButton button, int modifiers );
    bool onMouseMove( int x, int y );
    bool onMouseUp( MR::MouseButton button, int modifiers );

    /// Returns true if currently moving object(s)
    /// Return false if not active, or object picked but `minDistance` has not yet reached
    bool isMoving() const;

    /// Stop moving the object(s). Does nothing if not moving anything
    /// Calling `onMouseUp` is not necessary after this
    /// Should be called when closing plugin etc.
    void cancel();

    /// Transformation mode
    enum class TransformMode
    {
        None,
        Translation,
        Rotation,
        UniformScale,
        NonUniformScale,
    };

    /// if this value is > 0.0f, then Rotation and Scale will be blocked in this zone around xf center
    /// (this value IS automatically modified by menuScaling)
    float deadZonePixelRadius_{ 20.0f };

    /// Helper function to determine TransformMode based on modifiers
    TransformMode modeFromPickModifiers_( int modifiers ) const;

    /// this function is called from `onMouseDown` to verify if pick should proceed, if None is returned - `onMouseDown`
    /// is canceled
    TransformMode modeFromPick_( MR::MouseButton button, int modifiers ) const;

    /// `startPoint` - a point under cursor for transform calculation, can be the picked point or else (world
    /// coordinates)
    void setStartPoint_( MR::Vector3f& startPoint ) const;

    MR::AffineXf3f currentXf_; // Transform currently applied to objects

    int minDistance_ = 0;

    /// Called from `onMouseDown`
    /// Returns chosen `TransformMode` to start transformation, `None` to skip; fills the output parameters:
    /// `centerPoint` - center point for rotation (world coordinates)
    /// `startPoint` - a point under cursor for transform calculation, can be the picked point or else (world
    /// coordinates) Default implementation can be used as a reference for custom implementations
    TransformMode pick_( MR::MouseButton button, int modifiers );

    void clear_();

    void setVisualizeVectors_( std::vector<MR::Vector3f> worldPoints );

    MR::AffineXf3f initialXf_;
    MR::AffineXf3f initialWidgetXf_;

    TransformMode transformMode_ = TransformMode::None;
    MR::Vector2i screenStartPoint_; // onMouseDown() writes here the position of mouse when mouse dragging was started
    bool xfChanged_ = false; // it becomes true when onMouseMove changes transform of objects for the first time and
                             // optionally appends history actions
    MR::MouseButton currentButton_ = MR::MouseButton::NoButton;

    // Data used to calculate transform
    MR::Vector3f worldStartPoint_; // World point corresponding to cursor, for transform calculation
    MR::Vector3f centerPoint_; // point of center of rotation without xf
    MR::Vector3f xfCenterPoint_; // point of center of rotation with world xf
    float viewportStartPointZ_;
    MR::Plane3f referencePlane_;
    float angle_ = 0.f;
    float shift_ = 0.f;
    float scale_ = 1.f;
    MR::ViewportId initViewportId_; // viewport over which mouse button was pressed

    std::vector<ImVec2> visualizeVectors_;

    // monitors external transform change of objects during mouse moving
    std::vector<boost::signals2::scoped_connection> connections_;
    bool changingXfFromMouseMove_{ false }; // true only during setXf called from onMouseMove_
    //$$$$$$$$$$$$$$$End MoveByMouseImpl

    virtual bool onDragStart_( MR::MouseButton btn, int modifiers ) override;
    virtual bool onDrag_( int x, int y ) override;
    virtual bool onDragEnd_( MR::MouseButton btn, int modifiers ) override;
    virtual void postDraw_() override;
    void finishObjectDrag_();

    bool draggingObject_ = false;
    std::optional<Shortcuts::ShortcutManager::Suspension> shortcutSuspension_;
    bool objectMoved_ = false;
    void pickObjectUnderCurrentMousePosition_();

    float smallMoveStep_ = 0.001f; // mm
    float regularMoveStep_ = 0.01f; // mm
    float largeMoveStep_ = 0.1f; // mm

    // TODO: split for move and rotation?
    // Returns mm for translations and radians for rotation.
    const float getXfStep_(
        const bool plus, const SM::ControlBit typeCompass, const ScreenMovementType typeScreenMovement,
        const Speed speed ) const;
    void moveFor_( const MR::Vector3f& move );

    float smallRotStep_ = 0.01f; // degrees
    float regularRotStep_ = 0.1f; // degrees
    float largeRotStep_ = 1.f; // degrees
    void rotFor_( const MR::AffineXf3f& rotXf );

    int rotationModifierMask_; // no default value. It will be assign onEnable
    //  load rotation modifier from config ("Ctrl" or "Shift"; default Ctrl)
    void readRotationModifyer();

    // This is specific for attachment objects
    bool downShiftMode_ = false;

    std::map<int, SetupObject> registeredObjects_;
};

class CompassEvent
{
public:
    // events for signal
    enum class Type
    {
        Undefined, // Unknown event. Can be used to iterate by events.
        ChangeActiveObject,
        StartModify,
        ProcessModify,
        EndModify,
        ResetActiveObject,
        Count // Last event. Must not be induced ever. Can be used only to iterate by events
    };
    COREPLUGINS_API CompassEvent( const Type type = Type::Undefined, void* data = nullptr )
      : type_( type ), data_( data )
    {}
    COREPLUGINS_API Type type() const { return type_; }
    COREPLUGINS_API void* data() const { return data_; }
private:
    const Type type_;
    void* data_;
};

struct CompassEventData
{
    ExperimentalCompassPlugin::Pick picked;
};

struct CompassEventStartModifyData : public CompassEventData
{
    std::shared_ptr<SM::ObjectTransformWidget::ChangeXfAction> changeXfAction;
};

struct CompassEventProcessModifyData : public CompassEventData
{
    std::vector<std::shared_ptr<MR::Object>> alsoModifiedObjects;
    MR::AffineXf3f addXf;
};

struct CompassEventEndModifyData : public CompassEventData
{
    std::vector<std::shared_ptr<MR::Object>> alsoModifiedObjects;
};
