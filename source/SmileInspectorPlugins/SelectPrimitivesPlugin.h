#pragma once
#include "exports.h"

#include "SmileInspectorCommonPlugins/SmileBasePlugin.h"

#include "MRMesh/MRObjectPoints.h"
#include "MRViewer/MRGladGlfw.h"

#include <unordered_map>

template <typename Condition, typename ValueType = float>
class BoolConditionalValue
{
public:
    explicit BoolConditionalValue(
        Condition condition, ValueType primaryFalseValue = {}, ValueType alternateTrueValue = {} )
      : condition_( std::move( condition ) ), primaryFalseValue_( primaryFalseValue ),
        alternateTrueValue_( alternateTrueValue )
    {}

    const ValueType& getValue() const { return condition_() ? alternateTrueValue_ : primaryFalseValue_; }
    ValueType& refValue() { return condition_() ? alternateTrueValue_ : primaryFalseValue_; }
    void setValue( const ValueType& value ) { condition_() ? alternateTrueValue_ = value : primaryFalseValue_ = value; }
private:
    Condition condition_;
    ValueType primaryFalseValue_;
    ValueType alternateTrueValue_;
};

// keeps point clouds rendered in full while their points are selected, restores their sampling after
class RenderSamplingHolder
{
public:
    /// renders these clouds in full, restores those no longer in list
    void update( const std::vector<std::shared_ptr<MR::ObjectPoints>>& objs );
    /// restores all
    void clear();
private:
    std::unordered_map<std::shared_ptr<MR::ObjectPoints>, int> renderMaxPointsValues_;
};

class SelectPrimitivesWidget : public MR::MultiListener<
                                   MR::MouseDownListener, MR::MouseMoveListener, MR::MouseUpListener,
                                   MR::MouseScrollListener, MR::KeyDownListener, MR::PostDrawListener>,
                               public MR::ISceneSelectionChange
{
private:
    enum class Mode
    {
        Lasso,
        Rect,
        Polygon,
        CleanupBrush,
        Brush,
        Pick,
        Count
    };
    static std::array<const char*, int( Mode::Count )> modeNames_;
public:
    /// This callback is invoked before selecting primitives
    /// Use it if you need to add a selection history to a custom history scope
    using BeforeSelectChangedCallback = std::function<void()>;

    /// access the "Select Visible Only" parameter
    [[nodiscard]] bool getSelectVisibleOnly() const { return selectVisibleOnly_; }
    void setSelectVisibleOnly( bool selectVisibleOnly ) { selectVisibleOnly_ = selectVisibleOnly; }

    /// set whether to draw settings' controls
    void setDrawSettingsControls( bool drawSettingsControls ) { drawSettingsControls_ = drawSettingsControls; }

    // use the same base-dialog-style as the corresponding plugin
    void setDialogStyle( std::shared_ptr<BaseDialogStyle> pluginDialogStyle );

    /// draw the widget controls
    /// should be called from the `drawDialog` method of the parent plugin
    void drawWidget( ImGuiContext* );

    /// acquire or release the required resources
    /// should be called from the `onEnable_` and `onDisable_` methods of the parent plugin
    bool toggle( bool enable );
    bool enable();
    bool disable();

    /// This callback is invoked before selecting primitives
    /// Use it if you need to add a selection history to a custom history scope
    void setBeforeSelectChangedCallback( const BeforeSelectChangedCallback& beforeSelectChangedCallback );

    std::vector<std::shared_ptr<MR::ObjectMesh>> getObjectsByVisibility( bool visible = true ) const;
public:
    // ISceneSelectionChange
    void updateSelection( const std::vector<std::shared_ptr<const MR::Object>>& objs ) override;
private:
    virtual void postDraw_() override;

    virtual bool onMouseDown_( MR::MouseButton button, int modifiers ) override;
    virtual bool onMouseMove_( int x, int y ) override;
    virtual bool onMouseUp_( MR::MouseButton button, int modifiers ) override;
    virtual bool onMouseScroll_( float delta ) override;

    bool onKeyDown_( int key, int modifier ) override;

    void drawTwoCheckboxes_();

    void drawLassoWidget_();
    void drawRectWidget_();
    void drawPolygonWidget_();
    void drawBrushWidget_();
    void drawPickWidget_();

    void drawLassoScene_() const;
    void drawRectScene_() const;
    void drawBrushScene_() const;
    void drawPickScene_() const;

    void drawModeButtons_();
    void drawModifyButtons_() const;

    void addLassoPointNoDup_( const MR::Vector2f& p );
private:
    Mode mode_{ Mode::Lasso };

    bool mousePressed_{ false };

    enum class Modifier
    {
        None = 0,
        Shift = GLFW_MOD_SHIFT,
        Control = GLFW_MOD_CONTROL,
        ControlShift = GLFW_MOD_SHIFT | GLFW_MOD_CONTROL,
    };
    Modifier modifiers_{ Modifier::None };

    MR::Contour2f screenLasso_;
    RenderSamplingHolder renderSamplingHolder_;

    bool drawSettingsControls_{ true };

    bool selectVisibleOnly_{ false };
    bool selectBackFaces_{ true };
    // Brush
    BoolConditionalValue<std::function<bool()>> brushRadius_{
        [this]() { return mode_ == Mode::CleanupBrush; }, 8.f, 15.f };

    BeforeSelectChangedCallback beforeSelectChangedCallback_;

    std::shared_ptr<BaseDialogStyle> style_; // same as in the plugin
};

class SelectPrimitivesPlugin : public SmileBasePlugin
// TODO: if need this checkers
//    uncomment it and override isAvailable()
//    , public MR::AccessCheckMixin<MR::SceneStateOrCheck<
//        MR::SceneStateAtLeastCheck<1, MR::ObjectMesh>, MR::SceneStateAtLeastCheck<1, MR::ObjectPoints>>>
{
public:
    SelectPrimitivesPlugin();
    virtual ~SelectPrimitivesPlugin() override;
    SMILEINSPECTORPLUGINS_API static SelectPrimitivesPlugin* instance();

    // Visible objects that selection can be made on, Selectable
    SMILEINSPECTORPLUGINS_API std::vector<std::shared_ptr<MR::ObjectMesh>> getVisibleObjects() const;

    // StateBasePlugin
    bool blocking() const override { return true; }

    // ISceneSelectionChange
    void updateSelection( const std::vector<std::shared_ptr<const MR::Object>>& objs ) override;
private:
    // StateBasePlugin
    virtual std::string disableReason_() const override;
    bool onSmilePluginEnable_() override;
    bool onSmilePluginDisable_() override;
    void visibilityOnEnable_() override {}
    void visibilityOnDisable_() override {}
    void viewportOnEnable_() override {}
    void viewportOnDisable_() override {}
    void selectionOnEnable_() override {}
    void selectionOnDisable_() override {}
    void clearHistoryOnDisable_() override {}

    void drawDialogContent_( ImGuiContext* ) override;
    void createDialogStyle_() override;
private:
    SelectPrimitivesWidget widget_;
};
