#pragma once
#include "exports.h"

#include "AppStatePlugin.h"
#include "SmileBasePlugin.h"

#include "DataModel/JawPair.h"
#include "DataModel/TeethTransforms.h"
#include "DataModel/XfExtractor.h"

struct TeethTransformCache;
struct TeethTransformViewModel;

class TeethMovementTableWidget
  : public SmileListenerPlugin<
        MR::PreDrawListener, MR::MouseMoveListener, MR::MouseDownListener, MR::MouseUpListener, MR::MouseScrollListener>
{
public:
    TeethMovementTableWidget();
    virtual ~TeethMovementTableWidget();

    COREPLUGINS_API static TeethMovementTableWidget* instance();

    bool blocking() const override { return false; }

    COREPLUGINS_API void initialize();
    COREPLUGINS_API float desiredHeight() const;
    COREPLUGINS_API void setViewport( const MR::Box2f& viewport );

    // Re-reads what the table shows when neither the case nor the mode has changed - the axes the
    // translation is written in, flipped in developer mode
    COREPLUGINS_API void refresh();

    COREPLUGINS_API void setMode( const TeethTransforms::ToothTransformDeltaMode mode );
    COREPLUGINS_API TeethTransforms::ToothTransformDeltaMode getMode() const;

    // Axes the table reads and writes movement in: those of the compass (ToothAxes), as chosen in the settings,
    // or the dental axes of a tooth from its centre - the ones clinical limits, auto attachments and export
    // count in whatever the compass stands along. For the session, compass axes at start; the compass stays.
    // Tells nothing apart while the compass stands on the clinical axes themselves
    bool clinicalAxes() const { return clinicalAxes_; }
    COREPLUGINS_API void setClinicalAxes( const bool clinicalAxes );
    // Whether there is anything to switch: the table is shown and the compass axes read movement otherwise
    // than the clinical ones - by their origin, by Absolute, by the translation along the axes of the moved
    // tooth, and Initial by a tooth that stood elsewhere at the initial stage. Otherwise a switch would change
    // nothing on screen and show up later, unasked
    COREPLUGINS_API bool canSwitchAxes() const;

    // What the panel says about the case beside that button, asked for every frame since what it counts
    // changes while the tool works
    struct RestrictionsNote
    {
        std::string iconFile; // the mark of the plate
        std::optional<MR::Color> iconColor; // without one it keeps the colours of its own file
        std::string prefix; // what the note is about, before the count
        std::string count; // the part of the line the design writes in bold
        std::string text; // and the rest of it
        std::string buttonDisableReason; // the button is off while this is not empty
    };

    // A button of a tool beside the restriction presets, left of them, and the note left of that button:
    // the tool that is open puts its own there and takes it away when it closes, by setting an action
    // that does nothing
    COREPLUGINS_API void setRestrictionsAction(
        const std::string& caption, const std::string& tooltip, std::function<void()> action,
        std::function<RestrictionsNote()> note = {} );

    COREPLUGINS_API void updateToothColors(
        const std::unordered_map<ToothID, MR::Color>& toothGuideColorsMap,
        const bool doColorizeColumnsAccordingToToothGuides );
private:
    virtual std::string disableReason_() const override;
    virtual bool onSmilePluginEnable_() override;
    virtual bool onSmilePluginDisable_() override;
    virtual void connectDataOnEnable_() override;
    virtual void disconnectDataOnDisable_() override;
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void selectionOnEnable_() override {}
    virtual void selectionOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}

    // listener overrides
    virtual void preDraw_() override;
    virtual bool onMouseDown_( MR::MouseButton button, int modifier ) override;
    virtual bool onMouseUp_( MR::MouseButton button, int modifier ) override;
    virtual bool onMouseMove_( int mouseX, int mouseY ) override;
    virtual bool onMouseScroll_( float delta ) override;

    // disable showing dialog from base class
    virtual void drawDialog( ImGuiContext* ) override {}
    void drawRestrictionsPresetSelection_( const float finPoX );
    // Real / Current: which axes the values are read in, beside the buttons of the mode, and the warning of
    // Current right of it. Drawn only while the compass axes differ from the clinical ones
    void drawAxesSwitcher_( const float heightScaled );
    void writeStageRestrictionsToJawPair_( const std::string& presetName ) const;
    void writeTreatmentRestrictionsToJawPair_( const std::string& presetName ) const;

    // internal data
    MR::Vector2f mouse_;
    bool isMouseInsideViewport_() const;
    std::shared_ptr<TeethTransformCache> cache_;
    std::shared_ptr<TeethTransformViewModel> model_;
    boost::signals2::scoped_connection dataConnection_;

    void syncCache_();
    bool isEditable_() const;

    TeethTransforms::ToothTransformDeltaMode mode_;
    bool clinicalAxes_ = false;
    MR::Box2f viewport_;

    std::function<std::optional<std::string>()> checkWriteAccess_ = nullptr;
    int stageRestrictionsPresetNumber_ = -1;
    int treatmentRestrictionsPresetNumber_ = -1;

    std::string restrictionsActionCaption_;
    std::string restrictionsActionTooltip_;
    std::function<void()> restrictionsAction_;
    std::function<RestrictionsNote()> restrictionsNote_;
};
