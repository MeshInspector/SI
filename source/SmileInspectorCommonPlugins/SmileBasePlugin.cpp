#include "SmileBasePlugin.h"

#include "PluginsManager.h"
#include "RibbonExpander.h"
#include "RibbonUtils.h"
#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIStyle.h"
#include "UIStyleGuards.h"
#include "UIUtils.h" // ImGuiHelpers::isMobileBrowser
#include "UpdateRibbonMenu.h" // HelpersUI::isLiteInterface

#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/Workflow/WorkflowAvailability.h"

#include "DataModel/Arch.h"

#include "MRCommonPlugins/ViewerButtons/MRSceneControlMenuItems.h"

#include "MRMesh/MRConfig.h"
#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRSystem.h"
#include "MRViewer/ImGuiMenu.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonSchema.h"
#include "MRViewer/MRUIRectAllocator.h"

#include <GLFW/glfw3.h>
#include <magic_enum/magic_enum.hpp>

namespace
{

std::vector<size_t> sFindFailedCheckers(
    const std::vector<CaseValidation::Checker>& checkers, const std::shared_ptr<DataModel::JawPair>& jawPair,
    std::vector<std::string>& errors )
{
    std::vector<size_t> failed;
    for ( size_t index = 0; index < checkers.size(); ++index )
    {
        if ( !checkers[index].check )
            continue;

        if ( const auto checkError = checkers[index].check( jawPair ); !checkError )
        {
            failed.push_back( index );
            errors.push_back( checkError.error() );
        }
    }
    return failed;
}

bool sAnyBlocking( const std::vector<CaseValidation::Checker>& checkers, const std::vector<size_t>& failed )
{
    return std::any_of(
        failed.begin(), failed.end(), [&checkers]( const size_t index )
        { return checkers[index].severity == CaseValidation::Checker::Severity::Blocking; } );
}

void sAcceptFailedCheckers(
    std::vector<CaseValidation::Checker>& checkers, const std::vector<size_t>& failed,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::string& pluginName )
{
    // Backwards, so that erasing does not shift the indices still to be visited.
    for ( auto index = failed.rbegin(); index != failed.rend(); ++index )
    {
        const CaseValidation::Checker& checker = checkers[*index];
        if ( checker.severity == CaseValidation::Checker::Severity::Warning )
        {
            Logs::warn( "{}: the user accepted a check warning and left the plugin", pluginName );
            checkers.erase( checkers.begin() + *index );
        }
        else if ( checker.reset )
        {
            checker.reset( jawPair );
        }
        else
        {
            Logs::error(
                "{}: a blocking check failed but has nothing to reset, the invalid data is left in the case",
                pluginName );
        }
    }
}

} // namespace

BaseDialogStyle::BaseDialogStyle()
{
    dialogWidth_ = MLHelpers::getConfig<float, "technical.BaseDialogStyle.dialogWidth">();
    buttonHeight_ = MLHelpers::getConfig<float, "technical.BaseDialogStyle.buttonHeight">();
    bottomPanelHeight_ = MLHelpers::getConfig<float, "technical.BaseDialogStyle.bottomPanelHeight">();
}

float BaseDialogStyle::dialogWidth() const
{
    return scaleScreenPoint( dialogWidth_ );
}

void BaseDialogStyle::setDialogWidth( const float dialogWidth )
{
    dialogWidth_ = dialogWidth;
}

float BaseDialogStyle::windowRoundingRadius() const
{
    // The rounding of the dialog itself, for whoever rounds something of their own to match it - from the
    // style the dialog is drawn under, which is the base one unless a plugin names another
    return SI::UI::styleFloat( styleName(), "WindowRounding" );
}

bool BaseDialogStyle::isResizable() const
{
    return isResizable_;
}

void BaseDialogStyle::setFullScreen( bool fs )
{
    isFullScreen_ = fs;
}

bool BaseDialogStyle::isFullScreen() const
{
    return isFullScreen_;
}

ImVec4 BaseDialogStyle::headerBackroundColor() const
{
    return SI::UI::dialogHeaderColor();
}

float BaseDialogStyle::bottomPanelHeight() const
{
    return bottomPanelHeight_;
}

float BaseDialogStyle::buttonHeight() const
{
    return scaleScreenPoint( buttonHeight_ );
}

std::string BaseDialogStyle::styleName() const
{
    return SI::UI::cDialogBaseStyle;
}

std::string BaseDialogStyle::infoTooltipText() const
{
    return infoTooltipText_;
}

bool BaseDialogStyle::isNoTitleBar() const
{
    return noTitleBar_;
}

SmileBasePlugin::SmileBasePlugin(
    const std::string& name, const WorkflowType workflowType, MR::StatePluginTabs tab,
    const std::string& permissionCode )
  : MR::StateBasePlugin( name, tab ), WorkflowStateWithProgress( workflowType ), PluginCloseWithModalDialog( this ),
    Permissions::PermissionChecker( permissionCode )
{
    PluginsManager::registerPlugin( this );
    dataModelConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::ConfigParamsChanged )
            {
                reloadConfigParams_();
            }
        } );
}

std::string SmileBasePlugin::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    if ( const auto reason = disableReason(); !reason.empty() )
        return reason;
    return {};
}

std::string SmileBasePlugin::disableReason() const
{
    if ( !Application::isInitialized() )
        return s_tr( APPLICATION_IS_NOT_INITIALIZED );

    if ( const auto checkPermissions = checkPermission(); !checkPermissions )
        return checkPermissions.error();

    if ( getWorkflowType() != WorkflowType::None )
    {
        if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
            return checkCaseOpened.error();

        if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
            return checkCaseEditable.error();

        const auto& jawPair = DataModel::getActiveJawPair();
        if ( const auto checkWorkflowTypeAvailable =
                 Workflow::checkWorkflowTypeAvailable( jawPair->getCaseType(), getWorkflowType(), jawPair );
             !checkWorkflowTypeAvailable )
            return checkWorkflowTypeAvailable.error();
    }
    if ( const auto reason = disableReason_(); !reason.empty() )
    {
        return reason;
    }
    if ( !blocking() )
    {
        return PluginsManager::isNonBlockingPluginAvailable( this );
    }
    return {};
}

void SmileBasePlugin::drawDialog( ImGuiContext* ctx )
{
    const float menuScaling = MR::UI::scale();

    float oldDisplayHeight = ImGui::GetIO().DisplaySize.y;
    float oldScrollbarSize = ImGui::GetStyle().ScrollbarSize;
    // Widen the scrollbar for touch targets when running on a mobile browser.
    if ( ImGuiHelpers::isMobileBrowser() )
    {
        ImGui::GetStyle().ScrollbarSize =
            MLHelpers::getConfig<float, "technical.BaseDialogStyle.scrollbarSizeMobile">() * menuScaling;
    }
#ifdef VIEWER_ONLY
    // In the viewer variant the bottom panel is StagePlayerPlugin whose height
    // is dynamic and unknown to per-plugin BaseDialogStyle. Use the runtime
    // value from BottomPanelController (already scaled screen pixels) so ImGui
    // sees a DisplaySize.y that matches the actual drawable area — auto-
    // positioning then keeps dialogs above StagePlayer, not on top of it.
    ImGui::GetIO().DisplaySize.y -= getMenuProperties().bottomPanelHeight;
#else
    ImGui::GetIO().DisplaySize.y -= style_->bottomPanelHeight() * menuScaling;
#endif

    auto menuWidth = style_->dialogWidth();
    ImGuiWindow* window = ImGui::FindWindowByName( uiName().c_str() );
    std::optional<ImVec2> startPosition;
    if ( window )
    {
        if ( dialogWindowPos_ ) // if window position was set manually
        {
            if ( style_->isFullScreen() )
                dialogWindowPos_ = ImVec2( 0.f, 0.f );

            // first call
            if ( !lastScaleForWindowPos_ )
                lastScaleForWindowPos_ = menuScaling;
            window->Pos = ImGui::GetMainViewport()->Pos + *dialogWindowPos_ * menuScaling;
            dialogWindowPos_.reset();
            startPosition = window->Pos;
        }
        // take into account changing of scaling
        if ( lastScaleForWindowPos_ && *lastScaleForWindowPos_ != menuScaling )
        {
            // if scaling was changed change windows pos
            window->Pos = ImGui::GetMainViewport()->Pos + lastWindowPos_ * menuScaling;
            if ( window->Pos.x < 0.f )
                window->Pos.x = 0.f;
            if ( window->Pos.y < 0.f )
                window->Pos.y = 0.f;

            // and its size with it: a window of ours fits itself to the content it measured the frame
            // before, which was measured at the old scale. Without this it stands a frame too tall or too
            // short, which a move from one monitor to another shows as a jump
            const float scaleChange = menuScaling / *lastScaleForWindowPos_;
            const auto scaled = [scaleChange]( const ImVec2& size )
            {
                return ImVec2{ size.x * scaleChange, size.y * scaleChange };
            };
            window->ContentSize = scaled( window->ContentSize );
            window->ContentSizeIdeal = scaled( window->ContentSizeIdeal );
            window->SizeFull = scaled( window->SizeFull );
            window->Size = window->SizeFull;
            // The size a resizable dialog was left at is kept in pixels and handed back to ImGui every
            // frame, so it has to follow the scale too
            if ( dialogChangedSize_.x > 0.f || dialogChangedSize_.y > 0.f )
                dialogChangedSize_ = scaled( dialogChangedSize_ );

            lastScaleForWindowPos_ = menuScaling;
        }
        else
            lastWindowPos_ = ( window->Pos - ImGui::GetMainViewport()->Pos ) / menuScaling;
    }

    ImGui::CustomStatePluginWindowParameters pluginParams = {
        .width = menuWidth, .position = startPosition ? &startPosition.value() : nullptr, .closeWithEscape = false };
    if ( style_->isFullScreen() )
    {
        const auto mainWindowSize = ImGui::GetMainViewport()->Size;
        pluginParams.width = mainWindowSize.x;
        pluginParams.height = mainWindowSize.y;
        dialogChangedSize_ = minimumSize_;
        pluginParams.changedSize = nullptr;
        pluginParams.flags = ImGuiWindowFlags_None;
        ImGui::SetNextWindowSizeConstraints( ImVec2( pluginParams.width, 0 ), ImVec2( pluginParams.width, FLT_MAX ) );
    }
    else if ( style_->isResizable() )
    {
        pluginParams.changedSize = &dialogChangedSize_;
        pluginParams.flags = ImGuiWindowFlags_None;
#ifdef VIEWER_ONLY
        // On the viewer variant, clamp the dialog so its bottom edge never
        // crosses into the fixed bottom panels (StagePlayer, and the
        // TeethMovement/OffsetTable when open). Height alone isn't enough:
        // if the window is positioned low (past drags, or auto-positioned
        // below the top panel), a bounded height still overflows. So we
        // compute how much vertical room is left BETWEEN the dialog's
        // current top and availRect.max.y and cap maxSize.y by that.
        const auto availRect = getMenuProperties().availableRect;
        float dialogTopY = availRect.min.y; // fallback for first-open (no window yet)
        if ( ImGuiWindow* w = ImGui::FindWindowByName( uiName().c_str() ) )
            dialogTopY = w->Pos.y - ImGui::GetMainViewport()->Pos.y;
        const float effectiveTop = std::max( dialogTopY, availRect.min.y );
        const float safeHeight = std::max( 0.f, availRect.max.y - effectiveTop );
        ImVec2 minSize = minimumSize_;
        ImVec2 maxSize = maximumSize_;
        if ( safeHeight > 0.f )
        {
            if ( minSize.y > safeHeight )
                minSize.y = safeHeight;
            if ( maxSize.y > safeHeight )
                maxSize.y = safeHeight;
        }
        ImGui::SetNextWindowSizeConstraints( minSize, maxSize );
#else
        ImGui::SetNextWindowSizeConstraints( minimumSize_, maximumSize_ );
#endif
    }

    pluginParams.customHeaderFn = [this]()
    {
        // the text comes from the config, so translate it here at the display site
        if ( const auto infoText = style_->infoTooltipText(); !infoText.empty() )
            SI::UI::infoImageWithTooltip( s_tr( infoText ).c_str() );
    };

    if ( !ImGuiBeginWindow_( pluginParams ) )
    {
        ImGui::GetIO().DisplaySize.y = oldDisplayHeight;
        ImGui::GetStyle().ScrollbarSize = oldScrollbarSize;

        return;
    }

    drawDialogContent_( ctx );

    ImGui::EndCustomStatePlugin();
    ImGui::GetIO().DisplaySize.y = oldDisplayHeight;
    ImGui::GetStyle().ScrollbarSize = oldScrollbarSize;
}

bool SmileBasePlugin::onEnable_()
{
    if ( const auto reason = disableReason(); !reason.empty() )
    {
        Logs::warn( "{} plugin is not enabled, reason: {}", name(), reason );
        return false;
    }
    if ( const auto disabled = PluginsManager::disableEnemyPlugins( this ); !disabled.has_value() )
    {
        Logs::warn( "{} plugin is not enabled, reason: {}", name(), disabled.error() );
        return false;
    }

    logOnEnable_();
    createDialogStyle_();

    const auto& jawPair = DataModel::getActiveJawPair();
    if ( jawPair )
        dataModelCheckers_ = CaseValidation::getDataModelCheckers( jawPair->getCaseType(), getWorkflowType() );

    // Before the plugin sets itself up, so that it already reads the narrowed choice
    jawUsageOnEnable_ = jawUsage_();
    ActiveJaw::pluginEnabled( jawUsageOnEnable_, jawPreferred_() );
    if ( onSmilePluginEnable_() )
    {
        collectTelemetryOnEnable_();
        visibilityOnEnable_();
        viewportOnEnable_();
        selectionOnEnable_();
        setCameraOnEnable_();
        connectListenersOnEnable_();
        connectDataOnEnable_();
        switchStageOnEnable_();
        enableProgress_();
        startActivationTimeePoint_ = std::chrono::steady_clock::now();
        // Whatever enabled it - the ribbon, the workflow, a shortcut, or a callback after a case was saved -
        // the user sees in the ribbon which one is on. Here, because that last one comes long after action()
        HelpersUI::revealRibbonItem( name() );
        return true;
    }

    dataModelCheckers_.clear();
    ActiveJaw::pluginDisabled( jawUsageOnEnable_ );

    Logs::info( "{} plugin is not enabled", name() );
    return false;
}

void SmileBasePlugin::visibilityOnEnable_()
{
    resetVisibility_();
}

void SmileBasePlugin::visibilityOnDisable_()
{
    resetVisibility_();
}

bool SmileBasePlugin::onDisable_()
{
    if ( runModalDialog() )
    {
        // close modal dialog will be running
        return false;
    }

    if ( onSmilePluginDisable_() )
    {
        collectTelemetryOnDisable_();
        visibilityOnDisable_();
        viewportOnDisable_();
        selectionOnDisable_();
        clearHistoryOnDisable_();
        saveOnDisable_();
        disconnectListenersOnDisable_();
        disconnectDataOnDisable_();
        switchStageOnDisable_();
        setCameraOnDisable_();
        dataModelCheckers_.clear();
        pluginCheckers_.clear();
        failedDataModelCheckers_.clear();
        failedPluginCheckers_.clear();
        lastScaleForWindowPos_.reset();
        ActiveJaw::pluginDisabled( jawUsageOnEnable_ );
        logOnDisable_();
        if ( workflowType_ != WorkflowType::None ) // if plugin from Workflow
        {
            saveActivityDurationMetric_();
        }
        return true;
    }
    return false;
}

void SmileBasePlugin::saveActivityDurationMetric_()
{
    const auto duration = std::chrono::steady_clock::now() - startActivationTimeePoint_;
    const auto sec = std::chrono::duration_cast<std::chrono::seconds>( duration );
    const auto minDuration = MLHelpers::getConfig<int, "technical.Metric.minPluginActivityTime">();
    const auto minSec = std::chrono::seconds( minDuration );
    if ( sec > minSec )
    {
        Logs::metric( std::format( "plugin_active_duration_{}", name() ), (float)sec.count() );
    }
}

void SmileBasePlugin::logOnEnable_()
{
    Logs::info( "{} plugin enable", name() );
}

void SmileBasePlugin::logOnDisable_()
{
    Logs::info( "{} plugin disable", name() );
}

void SmileBasePlugin::viewportOnEnable_()
{
    setupSingleViewport_();
}

void SmileBasePlugin::viewportOnDisable_()
{
    setupSingleViewport_();
}

void SmileBasePlugin::selectionOnEnable_()
{
    unselectObjects_();
}

void SmileBasePlugin::selectionOnDisable_()
{
    unselectObjects_();
}

void SmileBasePlugin::setupSingleViewport_()
{
    const auto pluginSingleViewport = std::dynamic_pointer_cast<MR::SetViewportConfigPresetMenuItem>(
        MR::RibbonSchemaHolder::schema().items["Single Viewport"].item );
    pluginSingleViewport->action();
}

void SmileBasePlugin::unselectObjects_()
{
    auto selectedObjects =
        MR::getAllObjectsInTree<MR::Object>( &MR::SceneRoot::get(), MR::ObjectSelectivityType::Selected );
    for ( const auto& object : selectedObjects )
        object->select( false );
}

void SmileBasePlugin::clearHistoryOnDisable_()
{
    MR::HistoryStore::getViewerInstance()->clear();
}

std::string SmileBasePlugin::uiNameSource_() const
{
    return StateBasePlugin::uiName();
}

const std::string& SmileBasePlugin::uiName() const
{
    // Worked out at every draw and not once: updateCaptions gives a new title when the language changes,
    // and a copy made the first time the dialog was drawn would keep it in the old one.
    std::string name = uiNameSource_();
    if ( ignoresRectAllocator_() )
        name += "[rect_allocator_ignore]";
    if ( uiName_ != name )
        uiName_ = std::move( name );
    return uiName_;
}

void SmileBasePlugin::createDialogStyle_()
{
    style_ = std::make_unique<BaseDialogStyle>();
}

MR::Expected<void> SmileBasePlugin::checkPluginReadyForSave( const bool runDataModelCheckers )
{
    if ( !isActive() )
        return {};

    // check if current plugin supports autosave on disable and autosave is running
    if ( runningAutosaveOnDisable_ )
        return {};

    // if plugin from forkflow check that it ready for save
    if ( runDataModelCheckers )
    {
        if ( const std::shared_ptr<DataModel::JawPair>& jawPair = DataModel::getActiveJawPair() )
        {
            for ( const auto& checker : dataModelCheckers_ )
            {
                if ( !checker.check || checker.severity == CaseValidation::Checker::Severity::Warning )
                    continue;

                if ( const auto checkError = checker.check( jawPair ); !checkError )
                {
                    return MR::unexpected(
                        fmt::format(
                            f_tr( "Plugin {} is not ready for saving, reason: {}" ),
                            HelpersUI::getPluginRibbonName( this ), checkError.error() ) );
                }
            }
        }
    }

    // TODO: allow save when this workflow plugins will support saving to data model when them are active
    if ( getWorkflowType() == WorkflowType::Segmentation || getWorkflowType() == WorkflowType::MatchTeeth )
    {
        const std::string pluginName = HelpersUI::getPluginRibbonName( this );
        return MR::unexpected( fmt::format( f_tr( "Saving is not available while {} is active." ), pluginName ) );
    }
    return {};
}

void SmileBasePlugin::saveOnDisable_()
{
    if ( PluginsManager::checkPluginSupportAutoSaveByDisable( this ) )
    {
        runningAutosaveOnDisable_ = true;
        PluginsManager::autoSave();
        runningAutosaveOnDisable_ = false;
    }
}

void SmileBasePlugin::resetVisibility_()
{
    bool teethExist = false;
    bool crownsExist = false;
    for ( const auto& jaw : DataModel::getActiveJaws() )
    {
        if ( jaw )
        {
            jaw->setVisible( true );

            if ( DataModel::getTeethTree( DataModel::getActiveJawPair(), jaw->getJawType() ) )
            {
                teethExist = true;
            }
            else if ( DataModel::getCrownsTree( DataModel::getActiveJawPair(), jaw->getJawType() ) )
            {
                crownsExist = true;
            }
        }
    }

    if ( teethExist )
    {
        Visibility::setTeethTreesVisible( true, DataModel::getActiveJawPair() );
        Visibility::setGingivasVisible( true, DataModel::getActiveJawPair() );
        Visibility::setCrownsTreesVisible( false, DataModel::getActiveJawPair() );
        Visibility::setJawScansVisible( false, DataModel::getActiveJawPair() );
        Visibility::setPonticsTreesVisible( true, DataModel::getActiveJawPair() );
    }
    else if ( crownsExist )
    {
        Visibility::setCrownsTreesVisible( true, DataModel::getActiveJawPair() );
        Visibility::setJawScansVisible( false, DataModel::getActiveJawPair() );
    }
    else
    {
        Visibility::setJawScansVisible( true, DataModel::getActiveJawPair() );
    }

    Visibility::setArchesVisible( false, DataModel::getActiveJawPair() );
    Visibility::setCBCTVisible( false, DataModel::getActiveJawPair() );
    Visibility::setCTTeethTreesVisible( false, DataModel::getActiveJawPair() );
    Visibility::setSkullBonesVisible( false, DataModel::getActiveJawPair() );
    Visibility::setGingivaScansVisible( false, DataModel::getActiveJawPair() );
}

void SmileBasePlugin::addPluginChecker_( CaseValidation::Checker checker )
{
    pluginCheckers_.push_back( std::move( checker ) );
}

void SmileBasePlugin::drawInfoPanel_( ImGuiContext* ctx ) const
{
    SI::UI::infoFrame( [this, ctx] { drawInfoPanelContent_( ctx ); } );
}

void SmileBasePlugin::drawActiveJawHeader_( const std::string& switcherTooltip )
{
    // Nothing at all where the plugins carry no switcher: the design names the jaw over the scene and
    // not in the head of every dialog, so a dialog without the switcher starts with its own first block
    if ( !ActiveJaw::switchersInPlugins() )
        return;

    // A tool that picked the jaw itself leaves the switcher on screen, its choice live and the other segments
    // disabled in the words the button of the ribbon is disabled with - the switcher sees to that itself
    // Short form of dialog is the doctor's: only segments that work, and no switcher when one is left
    auto choice = ActiveJaw::get();
    if ( SI::UI::jawChoiceSwitcher(
             choice, SI::UI::getSegmentedSwitcherHeightUnscaled(), switcherTooltip, !isFullInterface_() ) )
    {
        Logs::info( "Jaw choice switched to {}. Plugin: {}", magic_enum::enum_name( choice ), name() );
        ActiveJaw::set( choice );
    }
}

void SmileBasePlugin::updateJawUsage_()
{
    const ActiveJaw::Usage usage = jawUsage_();
    if ( usage == jawUsageOnEnable_ )
        return;
    ActiveJaw::pluginDisabled( jawUsageOnEnable_ );
    jawUsageOnEnable_ = usage;
    // a one-jaw usage narrows a choice of both jaws here, and the plugin hears of it at once
    ActiveJaw::pluginEnabled( jawUsageOnEnable_, jawPreferred_() );
}

bool SmileBasePlugin::isFullInterface_()
{
    if ( !hasSimpleInterface_() )
        return true;

    // Dropped on a change rather than kept per interface: coming back to one is not a reason to bring
    // back what was chosen there before, the interface is
    if ( const auto preset = HelpersUI::currentRibbonPreset(); lastSeenInterface_ != preset )
    {
        lastSeenInterface_ = preset;
        fullInterfaceChoice_.reset();
    }

    if ( fullInterfaceChoice_ )
        return *fullInterfaceChoice_;

    return !HelpersUI::isLiteInterface();
}

void SmileBasePlugin::drawHeaderButton_( const float boxSize )
{
    if ( !hasSimpleInterface_() )
        return;

    const bool full = isFullInterface_();
    // The button fills the box the title bar keeps for it, as tall as HELP and so maybe less than an icon of
    // a button; the icon is scaled px - buttonIconicSvg rasterizes at the size it is handed
    const float iconSide = std::min( SI::UI::buttonIconSize().x, boxSize );
    const MR::Vector2f iconSize{ iconSide, iconSide };
    // s_tr and not _tr: the latter is a pointer into a temporary, and this one outlives its expression
    const std::string tooltip =
        full ? s_tr( "Show the short form of this dialog" ) : s_tr( "Show this dialog in full" );
    // Unstyled: the title bar has pushed its own style, and a button type would draw a frame over it. The
    // full form stands pressed - the short one is off: a plate of its own under a white icon
    std::optional<HelpersUI::WithStyle> toggleOnStyle;
    std::optional<MR::Color> iconColor;
    if ( full )
    {
        toggleOnStyle.emplace( SI::UI::cDialogHeaderToggleOnStyle );
        iconColor = SI::UI::styleColor( SI::UI::cDialogHeaderToggleOnStyle, "IconColor" );
    }
    if ( ImGuiHelpers::buttonIconicSvg(
             "hand_eye.svg", iconSize, "##InterfaceToggle", { boxSize, boxSize }, tooltip.c_str(), nullptr, {},
             ImGuiHelpers::IconVAlign::Center, ImGuiKey_None, false, iconColor ) )
    {
        fullInterfaceChoice_ = !full;
        Logs::info( "Dialog interface -- {}. Plugin: {}", !full ? "full" : "simple", name() );
    }
}

bool SmileBasePlugin::ImGuiBeginWindow_( ImGui::CustomStatePluginWindowParameters params )
{
    if ( !params.collapsed )
        params.collapsed = &dialogIsCollapsed_;

    if ( !params.helpBtnFn )
    {
        auto it = MR::RibbonSchemaHolder::schema().items.find( name() );
        if ( it != MR::RibbonSchemaHolder::schema().items.end() && !it->second.helpLink.empty() )
        {
            const std::string link = it->second.helpLink;
            params.helpBtnFn = [link, pluginName = name()]()
            {
                MR::OpenLink( link );
                Logs::info( "HELP dialog link pressed. Plugin: {} Link address: {}", pluginName, link );
            };
        }
    }

    // Everything the dialog stands on - its padding, rounding, outline and row spacing - comes from here,
    // the one place every dialog goes through, the ones that draw their own window among them. Begin keeps
    // what it needs on the window, and the spacing pushed inside outlives the guard, as EndCustomStatePlugin
    // is what pops it.
    HelpersUI::WithStyle dialogStyle( style_->styleName() );
    return beginCustomStatePlugin(
        uiName().c_str(), &dialogIsOpen_, params, style_->isNoTitleBar(),
        style_->isFullScreen() || ignoreSetAuthomaticDialogWindowPos_,
        [this]( const float boxSize ) { drawHeaderButton_( boxSize ); } );
}

bool SmileBasePlugin::shouldRunModalDialog_()
{
    const std::shared_ptr<DataModel::JawPair>& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return false;

    std::vector<std::string> texts;
    failedPluginCheckers_ = sFindFailedCheckers( pluginCheckers_, jawPair, texts );
    failedDataModelCheckers_ = sFindFailedCheckers( dataModelCheckers_, jawPair, texts );
    if ( texts.empty() )
        return false;

    const bool anyBlocking = sAnyBlocking( pluginCheckers_, failedPluginCheckers_ ) ||
        sAnyBlocking( dataModelCheckers_, failedDataModelCheckers_ );

    texts.push_back(
        anyBlocking ? s_tr( "Would you like to exit and lose the incorrect data, or stay and correct it?" )
                    : s_tr( "Leave anyway and keep the data as it is, or stay and fix it?" ) );

    const std::string pluginName = HelpersUI::getPluginRibbonName( this );
    modalDialogData_ = {
        .dialogType = HelpersUI::ModalDialogType::YesNo,
        .name = pluginName + s_tr( " Warning!" ),
        .texts = texts,
        .okYesCallback = [this, jawPair]() { acceptFailedCheckers_( jawPair ); },
        .yesButtonName = anyBlocking ? s_tr( "Exit" ) : s_tr( "Leave anyway" ),
        .noButtonName = s_tr( "Stay" ),
    };
    return true;
}

void SmileBasePlugin::acceptFailedCheckers_( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    sAcceptFailedCheckers( pluginCheckers_, failedPluginCheckers_, jawPair, name() );
    sAcceptFailedCheckers( dataModelCheckers_, failedDataModelCheckers_, jawPair, name() );
    failedPluginCheckers_.clear();
    failedDataModelCheckers_.clear();
}

bool beginCustomStatePlugin(
    const char* label, bool* open, const ImGui::CustomStatePluginWindowParameters& params, const bool noTitleBar,
    const bool ignoreAutomaticWindowPos, const std::function<void( const float boxSize )>& headerButtonFn )
{
    const auto& style = ImGui::GetStyle();
    const float menuScaling = MR::UI::scale();

    // Already scaled: the style of the dialog put it there, and a size of a style is scaled as it is applied
    const float borderSize = style.WindowBorderSize;
    // Runtime device check — desktop WASM and native desktop use the
    // standard title bar (32); a mobile browser gets a finger-friendly
    // taller value. Close button size is derived from titleBarHeight
    // below, so it grows in lockstep.
    const float titleBarHeightUnscaled = ImGuiHelpers::isMobileBrowser()
        ? MLHelpers::getConfig<float, "technical.BaseDialogStyle.titleBarHeightMobile">()
        : MLHelpers::getConfig<float, "technical.BaseDialogStyle.titleBarHeight">();
    float titleBarHeight = titleBarHeightUnscaled * menuScaling;
    if ( noTitleBar )
        titleBarHeight = 0;
    auto height = params.height;
    if ( params.collapsed && *params.collapsed )
        height = titleBarHeight;

    // The spacing is the dialog style's, pushed so that the PopStyleVar of EndCustomStatePlugin has its pair
    ImGui::PushStyleVar( ImGuiStyleVar_ItemSpacing, ImGui::GetStyle().ItemSpacing );

    ImGuiWindow* window = ImGui::FindWindowByName( label );
    auto menu = MR::ImGuiMenu::instance();

    if ( !ignoreAutomaticWindowPos )
    {
        auto [initialWindowPos, haveSavedWindowPos] = ImGui::LoadSavedWindowPos( label, params.width, params.position );

        const auto cond = haveSavedWindowPos ? ImGuiCond_FirstUseEver : ImGuiCond_Appearing;
        const auto pivot = haveSavedWindowPos ? ImVec2( 0, 0 ) : params.pivot;

        MR::UI::getDefaultWindowRectAllocator().setFreeNextWindowPos( label, initialWindowPos, cond, pivot );
    }

    if ( params.changedSize )
    {
        if ( params.collapsed && *params.collapsed )
            ImGui::SetNextWindowSize( { params.changedSize->x, height }, ImGuiCond_Always );
        else
            ImGui::SetNextWindowSize( *params.changedSize, ImGuiCond_Always );
    }
    else
    {
        ImGui::SetNextWindowSize( ImVec2( params.width, height ), ImGuiCond_Always );

        // sKrav: TODO: There is a workaround here: we set a constraint on a dialog width
        // because without it on some systems plugin dialog width grows uncontrollably
        // with every draw
        ImGui::SetNextWindowSizeConstraints( ImVec2( params.width, 0 ), ImVec2( params.width, FLT_MAX ) );
    }

    auto context = ImGui::GetCurrentContext();
    auto flags = params.flags;
    if ( params.collapsed && *params.collapsed )
    {
        ImGui::PushStyleVar( ImGuiStyleVar_WindowMinSize, { 0, 0 } );
        ImGui::SetNextWindowSizeConstraints(
            { context->NextWindowData.SizeVal.x, titleBarHeight },
            { context->NextWindowData.SizeVal.x, titleBarHeight } );
        flags |= ImGuiWindowFlags_NoResize;
    }

    // needed for manual scrollbar
    bool hasPrevData = false;
    float prevCursorMaxPos = FLT_MAX;
    if ( window )
    {
        hasPrevData = true;
        prevCursorMaxPos = window->DC.CursorMaxPos.y;
    }

    const bool begun = ImGui::Begin(
        label, open,
        flags | ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse );

    if ( !begun )
    {
        *open = false;
        ImGui::PopStyleVar( 2 );
        if ( params.collapsed && *params.collapsed )
            ImGui::PopStyleVar();
        return false;
    }

    window = context->CurrentWindow;

    { // Create a group for the UI testing engine, before the header: its buttons belong to the dialog.
        std::string_view strippedLabel = label;
        auto sep = strippedLabel.find( "##" );
        if ( sep != std::string_view::npos )
            strippedLabel = strippedLabel.substr( 0, sep );

        MR::UI::TestEngine::pushTree( strippedLabel );
    }

    // Manually draw Y scroll bar if window cannot be big enough
    if ( params.allowScrollbar &&
         std::ceil( window->SizeFull.y ) + 1 < std::floor( window->ContentSizeIdeal.y + 2 * style.WindowPadding.y ) &&
         !params.changedSize )
    {
        // Set scrollbar size
        window->ScrollbarSizes[ImGuiAxis_Y ^ 1] = style.ScrollbarSize;
        // Prevent "tremor" on holding scrollbar near bottom
        // (if skip this code window->ContentSize change beacuse of outside scrollbar)
        auto backUpContSizeY = window->ContentSize.y;
        if ( hasPrevData )
        {
            window->ContentSize.y = ( ( window->ContentSize.y - window->ContentSizeIdeal.y ) + prevCursorMaxPos -
                                      window->DC.CursorStartPos.y ) -
                ( titleBarHeight );
        }
        // Determine scrollbar position
        window->InnerRect.Min.y += ( titleBarHeight - borderSize );
        window->InnerRect.Max.y -= borderSize;
        window->InnerRect.Max.x -= ( window->ScrollbarSizes.x + borderSize );
        window->Size.x -= borderSize;
        // Needed for ImGui::GetAvailableContent functions
        window->WorkRect.Min.y += ( titleBarHeight - borderSize );
        window->WorkRect.Max.x -= window->ScrollbarSizes.x;
        window->ContentRegionRect.Min.y += ( titleBarHeight + borderSize );
        window->ContentRegionRect.Max.x -= window->ScrollbarSizes.x;
        // Enable scroll by mouse if manual scrollbar
        window->Flags &= ~ImGuiWindowFlags_NoScrollWithMouse;
        // Draw scrollbar
        window->DrawList->PushClipRect( window->Rect().Min, window->Rect().Max );
        ImGui::Scrollbar( ImGuiAxis_Y );
        window->DrawList->PopClipRect();
        // Reset old values
        window->ContentSize.y = backUpContSizeY;
    }

    if ( params.changedSize && params.collapsed && !*params.collapsed )
    {
        params.changedSize->x = window->Rect().GetWidth();
        params.changedSize->y = window->Rect().GetHeight();
    }

    if ( params.collapsed && *params.collapsed )
        ImGui::PopStyleVar();

    if ( !noTitleBar )
    {
        // The plate of the title bar and the font of its caption, both from the style: a caller has
        // nothing to push around this call any more. The window carries ImGuiWindowFlags_NoTitleBar and
        // the plate is drawn below by hand, but its colour is the one a title bar is painted with.
        // Held in an optional so that every early return below can let it go before ImGui::End():
        // the destructor would run after it, and ImGui checks the style stack as the window ends.
        // There are three of them - the collapse button, the close button and the collapsed dialog.
        std::optional<HelpersUI::WithStyle> headerStyle( std::in_place, SI::UI::cDialogHeaderStyle );
        const auto bgColor = ImGui::ColorConvertFloat4ToU32( ImGui::GetStyleColorVec4( ImGuiCol_TitleBg ) );
        ImGui::PushStyleColor( ImGuiCol_Button, bgColor );
        ImGui::PushStyleColor( ImGuiCol_Border, bgColor );
        ImGui::PushStyleVar( ImGuiStyleVar_FrameBorderSize, 0.0f );
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { 0.0f, 0.0f } );
        ImGui::PushStyleVar( ImGuiStyleVar_FrameRounding, 2 * menuScaling );

        const float buttonSize = titleBarHeight - 2 * MR::cRibbonItemInterval * menuScaling - 2 * borderSize;
        const auto buttonOffset = ( titleBarHeight - buttonSize ) * 0.5f;
        ImGui::SetCursorScreenPos( { window->Rect().Min.x + buttonOffset, window->Rect().Min.y + buttonOffset } );

        ImFont* iconsFont = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::Icons );

        if ( iconsFont )
        {
            ImGui::PushFont( iconsFont, MR::cDefaultFontSize );
        }

        const ImRect boundingBox(
            { window->Rect().Min.x + borderSize, window->Rect().Min.y + borderSize },
            { window->Rect().Max.x - borderSize, window->Rect().Min.y + titleBarHeight - borderSize } );

        window->DrawList->PushClipRect( window->Rect().Min, window->Rect().Max );
        window->DrawList->AddRectFilled(
            boundingBox.Min, boundingBox.Max, bgColor, style.WindowRounding, ImDrawFlags_RoundCornersTop );

        if ( params.collapsed )
        {
            auto cursorScreenPos = ImGui::GetCursorScreenPos();
            cursorScreenPos.x += MR::cRibbonItemInterval; // design
            if ( ImGuiHelpers::plainButton(
                     *params.collapsed ? "\xef\x84\x85" : "\xef\x84\x87", { buttonSize, buttonSize },
                     "Collapse dialog" ) ) // minimize/maximize button
            {
                *params.collapsed = !*params.collapsed;
                ImGui::PopStyleVar( 4 );
                ImGui::PopStyleColor( 2 );
                headerStyle.reset();

                if ( iconsFont )
                    ImGui::PopFont();

                window->DrawList->PopClipRect();
                MR::UI::TestEngine::popTree();
                ImGui::End();
                return false;
            }
            ImGui::SameLine();
        }

        if ( iconsFont )
            ImGui::PopFont();

        auto cursorScreenPos = ImGui::GetCursorScreenPos();

        ImGui::SetCursorScreenPos(
            { cursorScreenPos.x -
                  ( params.collapsed ? MR::cRibbonItemInterval : 0.f ), // to remove less offset for collapsed button
              window->Rect().Min.y + 0.5f * ( titleBarHeight - ImGui::GetFontSize() ) } );

        const ImVec2 labelStartPos = ImGui::GetCursorScreenPos();
        const ImVec2 labelTextSize = ImGui::CalcTextSize( label, nullptr, true );
        ImGui::RenderText( ImGui::GetCursorScreenPos(), label );

        ImGui::SameLine();

        if ( params.customHeaderFn )
        {
            const float labelOffsetX = labelTextSize.x + style.ItemInnerSpacing.x * menuScaling;
            const float labelOffsetY = 0.5f * ( titleBarHeight - 2.f * borderSize - labelTextSize.y );

            const ImVec2 customHeaderCursorPos{ labelStartPos.x + labelOffsetX, window->Rect().Min.y + labelOffsetY };
            ImGui::SetCursorScreenPos( customHeaderCursorPos );

            params.customHeaderFn();
            ImGui::SameLine();
        }

        // The right end of the header, walked leftwards from the close button: HELP first, then whatever
        // the dialog carries there of its own
        float headerItemsRightX = window->Rect().Max.x - ( buttonSize + MR::cRibbonItemInterval );

        // HELP sets the height of the header's own buttons too, so the two stand alike side by side
        auto font = ImGui::GetFont();
        ImGui::PushFont( font, font->LegacySize * 0.9f );
        const auto btnHelpTextSize = ImGui::CalcTextSize( "HELP" );
        ImGui::PopFont();
        const float btnHelpHeight = btnHelpTextSize.y + 2.0f * menuScaling;
        const float btnHelpOffset = ( titleBarHeight - 2.f * borderSize - btnHelpHeight ) / 2.f;

        if ( params.helpBtnFn )
        {
            ImGui::PushFont( font, font->LegacySize * 0.9f );

            const float btnHelpWidth = btnHelpTextSize.x + 6.0f * menuScaling;
            headerItemsRightX -= btnHelpWidth + 3 * MR::cRibbonItemInterval;
            ImGui::SetCursorScreenPos( { headerItemsRightX, window->Rect().Min.y + btnHelpOffset } );
            {
                HelpersUI::WithStyle helpStyle( "DialogHelpButton" );
                if ( ImGuiHelpers::plainButton( "HELP", { btnHelpWidth, btnHelpHeight }, "Dialog help" ) )
                    params.helpBtnFn();
            }

            ImGui::PopFont();

            ImGui::SameLine();
        }

        if ( headerButtonFn )
        {
            // A square as tall as HELP, left of it; what goes in it is the dialog's own
            ImGui::SetCursorScreenPos(
                { headerItemsRightX - ( btnHelpHeight + MR::cRibbonItemInterval ),
                  window->Rect().Min.y + btnHelpOffset } );
            headerButtonFn( btnHelpHeight );
            ImGui::SameLine();
        }

        if ( iconsFont )
            ImGui::PushFont( iconsFont, 0.f /*keep current size*/ );

        ImGui::SetCursorScreenPos(
            { window->Rect().Max.x - ( buttonSize + buttonOffset + MR::cRibbonItemInterval ),
              window->Rect().Min.y + buttonOffset } );
        bool escapeClose = params.closeWithEscape && ImGui::IsKeyPressed( ImGuiKey_Escape ) &&
            !ImGui::IsPopupOpen( "", ImGuiPopupFlags_AnyPopup );
        if ( escapeClose && menu )
            escapeClose = window == menu->getLastFocusedPlugin();
        if ( ImGuiHelpers::plainButton( "\xef\x80\x8d", { buttonSize, buttonSize }, "Close dialog" ) ||
             escapeClose ) // close button
        {
            *open = false;

            if ( iconsFont )
                ImGui::PopFont();

            ImGui::PopStyleColor( 2 );
            ImGui::PopStyleVar( 4 );
            headerStyle.reset();
            window->DrawList->PopClipRect();
            MR::UI::TestEngine::popTree();
            ImGui::End();
            return false;
        }

        if ( iconsFont )
        {
            ImGui::PopFont();
        }

        ImGui::PopStyleVar( 3 );

        if ( params.collapsed && *params.collapsed )
        {
            ImGui::PopStyleVar();
            ImGui::PopStyleColor( 2 );
            const auto borderColor = ImGui::ColorConvertFloat4ToU32( ImGui::GetStyleColorVec4( ImGuiCol_Border ) );

            // ImGui doesn't draw bottom border if window is collapsed, so add it manually
            window->DrawList->AddLine(
                { window->Rect().Min.x, window->Rect().Max.y - borderSize },
                { window->Rect().Max.x, window->Rect().Max.y - borderSize }, borderColor, borderSize );
            headerStyle.reset();
            window->DrawList->PopClipRect();
            MR::UI::TestEngine::popTree();
            ImGui::End();
            return false;
        }

        ImGui::PopStyleColor( 2 );
        window->DrawList->PopClipRect();
    }

    const ImGuiTableFlags tableFlags = ImGuiTableFlags_SizingStretchProp;

    // This is popped in `EndCustomStatePlugin()`.
    ImGui::PushClipRect( window->InnerRect.Min, window->InnerRect.Max, false );

    ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, { 0, 0 } );
    ImGui::SetCursorPosY( titleBarHeight + style.WindowPadding.y - borderSize );
    if ( !ImGui::BeginTable( "ContentTable", 1, tableFlags, { -1, -1 } ) )
    {
        ImGui::PopStyleVar( 2 );
        // EndCustomStatePlugin() is not reached on this path, so the clip rect is ours to drop
        ImGui::PopClipRect();
        MR::UI::TestEngine::popTree();
        ImGui::End();
        return false;
    }
    ImGui::PopStyleVar();

    ImGui::TableNextColumn();

    // This is ALSO popped in `EndCustomStatePlugin()`.
    // For some reason we need both clip rects. In some cases removing former results in an incorrect clipping (widgets
    // appearing on top of the window titles). And some plugins like to draw very close to window borders, so we need
    // this here to extend the rect sideways to allow that.
    ImGui::PushClipRect( window->InnerRect.Min, window->InnerRect.Max, false );

    if ( window )
    {
        auto& config = MR::Config::instance();
        auto dpJson = config.getJsonValue( "DialogPositions" );
        MR::serializeToJson( MR::Vector2i{ int( window->Pos.x ), int( window->Pos.y ) }, dpJson[label] );
        config.setJsonValue( "DialogPositions", dpJson );
    }

    return true;
}
