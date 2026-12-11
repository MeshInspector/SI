#pragma once
#include "exports.h"

#include "ActiveJaw.h"
#include "PluginCloseWithModalDialog.h"

#include "DataModelUtils/CaseValidation.h"
#include "DataModelUtils/PermissionsUtils.h"
#include "DataModelUtils/Workflow/WorkflowState.h"

#include "MRViewer/MRStatePlugin.h"

struct BaseDialogStyle
{
    COREPLUGINS_API BaseDialogStyle();
    COREPLUGINS_API virtual ~BaseDialogStyle() = default;
    COREPLUGINS_API virtual float dialogWidth() const;
    COREPLUGINS_API void setDialogWidth( const float dialogWidth );
    COREPLUGINS_API float windowRoundingRadius() const;
    COREPLUGINS_API bool isResizable() const;
    COREPLUGINS_API void setFullScreen( bool );
    COREPLUGINS_API bool isFullScreen() const;
    COREPLUGINS_API ImVec4 headerBackroundColor() const;
    COREPLUGINS_API float bottomPanelHeight() const;
    // The style of the styles json the dialog is drawn under, DialogBaseStyle unless it says otherwise:
    // its padding, rounding, outline and row spacing. drawDialog holds it over the whole dialog.
    COREPLUGINS_API virtual std::string styleName() const;
    COREPLUGINS_API std::string infoTooltipText() const;
    COREPLUGINS_API bool isNoTitleBar() const;

    // The height of a button of this dialog: the design gives a dialog one, and a dialog that still wants
    // another for a control of its own says so by hiding this with a height of its own.
    COREPLUGINS_API float buttonHeight() const;
protected:
    float dialogWidth_ = 200.f;
    float buttonHeight_ = 32.f;
    float bottomPanelHeight_ = 60.f;

    std::string infoTooltipText_{};

    bool isResizable_ = false;
    bool isFullScreen_ = false;
    bool noTitleBar_ = false;
};

// The window of a plugin dialog as this application draws it: our own title bar, its sizes taken from
// technical.BaseDialogStyle and its colour from the DialogHeaderBaseStyle style. Use instead of
// ImGui::BeginCustomStatePlugin to get that look in a plugin that is not a SmileBasePlugin; close it
// with ImGui::EndCustomStatePlugin as usual.
// headerButtonFn draws a button of the dialog's own in the title bar, left of HELP, in a square as tall as
// HELP, which it is handed in scaled px; the cursor is placed for it and nothing else is reserved when it
// is empty
COREPLUGINS_API bool beginCustomStatePlugin(
    const char* label, bool* open, const ImGui::CustomStatePluginWindowParameters& params,
    const bool noTitleBar = false, const bool ignoreAutomaticWindowPos = false,
    const std::function<void( const float boxSize )>& headerButtonFn = {} );

class SmileBasePlugin : public MR::StateBasePlugin,
                        public Workflow::WorkflowStateWithProgress,
                        public PluginCloseWithModalDialog,
                        public Permissions::PermissionChecker
{
public:
    COREPLUGINS_API SmileBasePlugin(
        const std::string& name, const WorkflowType workFlowType = WorkflowType::None,
        MR::StatePluginTabs tab = MR::StatePluginTabs::Other, const std::string& permissionCode = {} );
    COREPLUGINS_API virtual ~SmileBasePlugin() = default;
    COREPLUGINS_API virtual void drawDialog( ImGuiContext* ) override;

    COREPLUGINS_API std::string disableReason() const;
    COREPLUGINS_API virtual bool isAvailable() const override { return disableReason().empty(); }

    // WorkflowStateWithProgress
    virtual Work hasWork( const std::shared_ptr<DataModel::JawPair>& /*jawPair*/ ) override { return {}; }
    virtual const std::string& stepName() const override { return name(); }
    // A plugin that is only the dialog of a step says no: its step is made and registered on its own
    virtual bool registersAsWorkflowStep() const { return true; }

    // if runDataModelCheckers is true it may be long ( do not runDataModelCheckers when check plugin availability every
    // frame )
    COREPLUGINS_API virtual MR::Expected<void> checkPluginReadyForSave( const bool runDataModelCheckers );

    COREPLUGINS_API void setDialogWindowPos( std::optional<ImVec2> pos )
    {
        if ( pos )
        {
            dialogWindowPos_ = ( *pos - ImGui::GetMainViewport()->Pos ) / MR::UI::scale();
            ignoreSetAuthomaticDialogWindowPos_ = true;
        }
    }
protected:
    COREPLUGINS_API bool ImGuiBeginWindow_( ImGui::CustomStatePluginWindowParameters params ) override;
    COREPLUGINS_API virtual std::string disableReason_() const { return {}; }
    COREPLUGINS_API virtual bool onSmilePluginEnable_() { return true; }
    COREPLUGINS_API virtual bool onSmilePluginDisable_() { return true; }
    COREPLUGINS_API virtual void drawDialogContent_( ImGuiContext* ) {}

    // A dialog that can be drawn in a shorter shape as well as in full says so here, and the title bar
    // then carries the button that switches between the two
    COREPLUGINS_API virtual bool hasSimpleInterface_() const { return false; }
    // Which of the two this dialog is drawn in now: the interface of the application decides, until the
    // button of this dialog says otherwise - and changing the interface puts every dialog back again
    COREPLUGINS_API bool isFullInterface_();

    // Which jaw this dialog works on, the first control of its contents: the switcher to pick it with
    // where the plugins carry one - ActiveJaw::switchersInPlugins() - and the name otherwise. A dialog
    // only says whether to draw it; which of the two it is, is not its business. No divider: it is first
    COREPLUGINS_API void drawActiveJawHeader_( const std::string& switcherTooltip = {} );

    // What this dialog draws in the title bar, left of HELP. That button by default
    // `boxSize` is the box the title bar keeps for it, in scaled px - the size of the close button
    COREPLUGINS_API virtual void drawHeaderButton_( const float boxSize );
    COREPLUGINS_API virtual void visibilityOnEnable_();
    COREPLUGINS_API virtual void visibilityOnDisable_();
    COREPLUGINS_API virtual void viewportOnEnable_();
    COREPLUGINS_API virtual void viewportOnDisable_();
    COREPLUGINS_API virtual void logOnEnable_();
    COREPLUGINS_API virtual void logOnDisable_();
    COREPLUGINS_API virtual void selectionOnEnable_();
    COREPLUGINS_API virtual void selectionOnDisable_();
    COREPLUGINS_API virtual void collectTelemetryOnEnable_() {}
    COREPLUGINS_API virtual void collectTelemetryOnDisable_() {}
    COREPLUGINS_API virtual void clearHistoryOnDisable_();
    COREPLUGINS_API virtual void createDialogStyle_();
    COREPLUGINS_API virtual void saveOnDisable_();
    COREPLUGINS_API virtual void connectListenersOnEnable_() {}
    COREPLUGINS_API virtual void disconnectListenersOnDisable_() {}
    COREPLUGINS_API virtual void connectDataOnEnable_() {}
    COREPLUGINS_API virtual void disconnectDataOnDisable_() {}
    COREPLUGINS_API virtual void switchStageOnEnable_() {}
    COREPLUGINS_API virtual void switchStageOnDisable_() {}
    COREPLUGINS_API virtual void setCameraOnEnable_() {}
    COREPLUGINS_API virtual void setCameraOnDisable_() {}
    COREPLUGINS_API virtual void reloadConfigParams_() {}
    // A dialog that lays itself out says so, and its window is left out of the allocator of rectangles.
    // The suffix that says it is added to the name here rather than in the plugin: the name is translated
    // and changes with the language, and a plugin keeping its own copy would show the old one.
    COREPLUGINS_API virtual bool ignoresRectAllocator_() const { return false; }
    // The title before that suffix: the caption of the ribbon item, translated, unless a plugin with no
    // item of its own names itself
    COREPLUGINS_API virtual std::string uiNameSource_() const;
    COREPLUGINS_API virtual const std::string& uiName() const override;

    // A plugin with a jaw switcher tells whether it takes both jaws; a one-jaw one narrows the choice
    COREPLUGINS_API virtual ActiveJaw::Usage jawUsage_() const { return ActiveJaw::Usage::None; }
    // The jaw such a plugin would rather be given when both are chosen as it opens
    COREPLUGINS_API virtual std::optional<JawType> jawPreferred_() const { return {}; }
    // Asks jawUsage_() again while the plugin is open, for a plugin that takes both jaws in one mode only
    COREPLUGINS_API void updateJawUsage_();

    // Wrapper for content, non-virtual
    // Call inside your implementation drawDialogContent_() to add standard info area;
    // other areas of the dialog are drawn with SI::UI::infoFrame
    COREPLUGINS_API void drawInfoPanel_( ImGuiContext* ) const;
    // Content - implement what is required.
    COREPLUGINS_API virtual void drawInfoPanelContent_( ImGuiContext* ) const {}

    // PluginCloseWithModalDialog
    COREPLUGINS_API virtual bool shouldRunModalDialog_() override;

    COREPLUGINS_API void setupSingleViewport_();
    COREPLUGINS_API void unselectObjects_();
    COREPLUGINS_API void resetVisibility_();
    COREPLUGINS_API void addPluginChecker_( CaseValidation::Checker checker );

    COREPLUGINS_API void saveActivityDurationMetric_();

    std::shared_ptr<BaseDialogStyle> style_;
    ImVec2 dialogChangedSize_ = ImVec2(); // used to control window size when a dialog window is resizable
    // constraints used when style_.isResizable_ == true:
    ImVec2 minimumSize_ = ImVec2( 0.f, 0.f );
    ImVec2 maximumSize_ = ImVec2( FLT_MAX, FLT_MAX );
    // custom dialog position
    std::optional<ImVec2> dialogWindowPos_;
    bool ignoreSetAuthomaticDialogWindowPos_ = false;
    // What this dialog was last told to be, and the interface it was told under: changing the interface
    // of the application drops the choice, so that every dialog goes back to what the new one means
    std::optional<bool> fullInterfaceChoice_;
    std::string lastSeenInterface_;
    std::optional<float> lastScaleForWindowPos_;
    ImVec2 lastWindowPos_;
private:
    COREPLUGINS_API virtual bool onEnable_() override final;
    COREPLUGINS_API virtual bool onDisable_() override final;

    COREPLUGINS_API virtual std::string isAvailable(
        const std::vector<std::shared_ptr<const MR::Object>>& ) const override final;

    // Resets the data of the failed blocking checkers and drops the failed warning ones for the rest of
    // this plugin session. Acts on the checkers that shouldRunModalDialog_() found failing.
    void acceptFailedCheckers_( const std::shared_ptr<DataModel::JawPair>& jawPair );

    std::vector<CaseValidation::Checker> dataModelCheckers_;
    std::vector<CaseValidation::Checker> pluginCheckers_;
    // Indices in the lists above, filled by shouldRunModalDialog_() so that the answer to the dialog does
    // not have to run the checks a second time.
    std::vector<size_t> failedDataModelCheckers_;
    std::vector<size_t> failedPluginCheckers_;

    // What jawUsage_() said as the plugin was enabled or updateJawUsage_ last asked, so that the disable
    // takes the same away: a plugin may answer differently once a setting has changed under it
    ActiveJaw::Usage jawUsageOnEnable_ = ActiveJaw::Usage::None;

    // The title as ImGui is given it, kept only so that uiName can hand out a reference
    mutable std::string uiName_;

    bool runningAutosaveOnDisable_ = false;

    std::chrono::time_point<std::chrono::steady_clock> startActivationTimeePoint_;

    boost::signals2::scoped_connection dataModelConnection_;
};

template <typename... Connectables>
class SmileListenerPlugin : public SmileBasePlugin, public MR::MultiListener<Connectables...>
{
public:
    using SmileBasePlugin::SmileBasePlugin;
    virtual ~SmileListenerPlugin() = default;

    using PluginParent = SmileListenerPlugin<Connectables...>;
    using MultiListenerBase = SmileListenerPlugin<Connectables...>;

    virtual void connectListenersOnEnable_() { MultiListenerBase::connect( viewer, 10, boost::signals2::at_front ); }

    virtual void disconnectListenersOnDisable_() { MultiListenerBase::disconnect(); }
};

template <typename... Connectables>
class SmileListenerNoBlockingPlugin : public SmileListenerPlugin<Connectables...>
{
public:
    using SmileListenerPlugin<Connectables...>::SmileListenerPlugin;
    virtual ~SmileListenerNoBlockingPlugin() = default;

    using PluginParent = SmileListenerNoBlockingPlugin<Connectables...>;
    using MultiListenerBase = SmileListenerNoBlockingPlugin<Connectables...>;

    virtual bool blocking() const override { return false; }
private:
    virtual void visibilityOnEnable_() override {}
    virtual void visibilityOnDisable_() override {}
    virtual void viewportOnEnable_() override {}
    virtual void viewportOnDisable_() override {}
    virtual void clearHistoryOnDisable_() override {}
};

template <typename ToolClass>
    requires std::is_base_of_v<SmileBasePlugin, ToolClass>
class CustomizeSmileToolMixin : public ToolClass
{
public:
    std::function<std::string()> customIsAvailable = [this]()
    {
        return ToolClass::disableReason_();
    };
    std::function<bool()> customOnEnable = [this]()
    {
        return ToolClass::onSmilePluginEnable_();
    };
    std::function<bool()> customOnDisable = [this]()
    {
        return ToolClass::onSmilePluginDisable_();
    };
protected:
    virtual std::string disableReason_() const override
    {
        if ( customIsAvailable )
            return customIsAvailable();
        return ToolClass::disableReason_();
    }
    virtual bool onSmilePluginEnable_() override
    {
        if ( customOnEnable )
            return customOnEnable();
        return ToolClass::onSmilePluginEnable_();
    }
    virtual bool onSmilePluginDisable_() override
    {
        if ( customOnDisable )
            return customOnDisable();
        return ToolClass::onSmilePluginDisable_();
    }
};
