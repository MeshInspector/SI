#include "CloseCasePlugin.h"

#include "SaveCasePlugin.h"

#include "SmileInspectorCommonPlugins/CaseManagementWithProgress.h"
#include "SmileInspectorCommonPlugins/LastActivityTime.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/UIShowModal.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/MainThread.h"

#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRViewerSignals.h"

#include "GLFW/glfw3.h"

namespace
{

RibbonCloseCasePlugin* sInstance{ nullptr };

struct ForceCloseParams
{
    bool forceCloseAfterInactivity = true;
    int forceCloseAfterInactivityMin = 15;
    bool forceCloseIfSavingWasFailed = false;
    MLHELPERS_REFLECTED((forceCloseAfterInactivity)(forceCloseAfterInactivityMin)(forceCloseIfSavingWasFailed))
};

bool isCaseHasUnsavedChanges()
{
    return CaseManagement::isCaseHasUnsavedChanges();
}

const ForceCloseParams& sGetForceCloseParams()
{
    return MLHelpers::getConfig<ForceCloseParams, "technical.Plugins.CloseCasePlugin.ForceClose">();
}

int sGetInactivityLimitTimeInMinutes()
{
    return sGetForceCloseParams().forceCloseAfterInactivityMin;
}

int sGetInactivityLimitTimeInSeconds()
{
    return sGetInactivityLimitTimeInMinutes() * 60;
}

} // namespace

void CloseCasePlugin::init( MR::Viewer* viewer_ )
{
    MR::ViewerPlugin::init( viewer_ );
    connect( viewer_ );

    // before events are heard: their handler, on any thread, copies it into commands
    alive_ = std::make_shared<bool>( true );
    // a save that faulted inside protectedRun never reaches its callbacks, leaving the flags raised
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::CaseOpened || event.type() == Event::Type::CaseClosed )
                forceCloseInProcessing_ = false;
            // config of account comes after init, and may turn force close on or off
            if ( event.type() == Event::Type::ConfigParamsChanged )
                postInactivityUpdate_( {} );
            // told by events, not asked of model: at CaseClosed case still counts as open there
            if ( event.type() == Event::Type::CaseOpened )
                postInactivityUpdate_( true );
            if ( event.type() == Event::Type::CaseClosed )
                postInactivityUpdate_( false );
            // a close that never reached CasePostClosed leaves nothing to the next case
            if ( event.type() == Event::Type::CaseOpened )
            {
                closeUnderWay_ = false;
                closeAppAfterClose_ = false;
            }
            // the case is closed and the server told: the X pressed while it went now closes the window
            if ( event.type() == Event::Type::CasePostClosed )
            {
                closeUnderWay_ = false;
                if ( std::exchange( closeAppAfterClose_, false ) )
                    closeApp_();
            }
        } );

    caseOpen_ = DataModel::isCaseOpened();
    updateInactivityLoop_();
}

void CloseCasePlugin::shutdown()
{
    dataConnection_.disconnect();
    // commands already posted find it false and start nothing
    if ( alive_ )
        *alive_ = false;
    disconnect();
    MR::ViewerPlugin::shutdown();
    inactivityLoop_.stop();
}

void CloseCasePlugin::preDraw_()
{
    // a close ended without CasePostClosed (a save that threw, a case closed meanwhile): its marks go with it, so an
    // X kept during another progress does not close the window at some later close. Set and ordered in one call,
    // they never meet a frame without the progress
    if ( closeUnderWay_ && !MR::ProgressBar::isOrdered() )
    {
        closeUnderWay_ = false;
        closeAppAfterClose_ = false;
    }

    if ( !warning_.empty() )
    {
        if ( !HelpersUI::ImGuiDrawModalDialog(
                 { .dialogType = HelpersUI::ModalDialogType::Warning,
                   .name = s_tr( "Close Case Warning!" ),
                   .texts = { warning_ } } ) )
        {
            warning_.clear();
        }
        return;
    }
    drawSaveNotificationPopup_();
}

bool CloseCasePlugin::interruptClose_()
{
    if ( !DataModel::isCaseOpened() )
        return false;

    if ( appClosed_ )
        return false;

    // a close already under way - its progress up, the server not answered yet: the window goes once it is done,
    // instead of the X being lost. With no progress up the close ended without CasePostClosed (a save that threw)
    // and the marks are stale
    if ( closeUnderWay_ && MR::ProgressBar::isOrdered() )
    {
        closeAppAfterClose_ = true;
        return true;
    }
    closeUnderWay_ = false;
    closeAppAfterClose_ = false;
    closeCase( [this]() { closeApp_(); } );

    return true;
}

void CloseCasePlugin::closeApp_()
{
    if ( MR::Viewer::instance()->window )
    {
        glfwSetWindowShouldClose( MR::Viewer::instance()->window, GLFW_TRUE );
        appClosed_ = true;
    }
}

void CloseCasePlugin::closeCase( std::function<void()> callbackAfterClose )
{
    if ( MR::ProgressBar::isOrdered() )
    {
        Logs::debug( "CloseCasePlugin: closeCase() skipped because progress bar is active" );
        return;
    }
    if ( isCaseHasUnsavedChanges() )
        closeWithSavePromt_( callbackAfterClose );
    else
        close_( callbackAfterClose );
}

void CloseCasePlugin::close_( std::function<void()> callbackAfterClose )
{
    CaseManagement::disablePluginsAndCloseCaseWithProgress( callbackAfterClose, [this]() { closeUnderWay_ = true; } );
}

void CloseCasePlugin::closeWithSavePromt_( std::function<void()> callbackAfterClose )
{
    saveNotificationPopupShown_ = true;

    dialogSettings_ = {};
    dialogSettings_.header = s_tr( "Close Case" );
    dialogSettings_.saveTooltip = s_tr( "Save current case" );
    dialogSettings_.dontSaveTooltip = s_tr( "Don't save current scene" );
    dialogSettings_.cancelTooltip = s_tr( "Cancel" );

    dialogSettings_.onOk = [this, callbackAfterClose]()
    {
        close_( callbackAfterClose );
    };
    // Save: the case is saved and closed behind one progress dialog, and what follows the close waits for both
    saveAndClose_ = [this, callbackAfterClose]()
    {
        CaseManagement::disablePluginsSaveAndCloseCaseWithProgress(
            callbackAfterClose,
            [this]( const std::string& )
            {
                // nothing closed: the window stays, the X pressed meanwhile with it
                closeUnderWay_ = false;
                closeAppAfterClose_ = false;
            },
            [this]()
            {
                closeUnderWay_ = true;
                return true;
            } );
    };
}

// Near to full copy of the UI::saveChangesPopup with custom handler of the "Save" event: @p onSave
void siSaveChangesPopup(
    const char* str_id, const MR::UI::SaveChangesPopupSettings& settings, const std::function<void()>& onSave )
{
    const float menuScaling = MR::UI::scale();

    const ImVec2 windowSize{ MR::cModalWindowWidth * menuScaling, -1 };
    ImGui::SetNextWindowSize( windowSize, ImGuiCond_Always );

    ImGui::PushStyleVar(
        ImGuiStyleVar_ItemSpacing,
        { 2.0f * MR::cDefaultItemSpacing * menuScaling, 3.0f * MR::cDefaultItemSpacing * menuScaling } );
    ImGui::PushStyleVar(
        ImGuiStyleVar_WindowPadding,
        { MR::cModalWindowPaddingX * menuScaling, MR::cModalWindowPaddingY * menuScaling } );
    if ( ImGui::BeginModalNoAnimation( str_id, nullptr, ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar ) )
    {
        auto headerFont = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::Headline );
        if ( headerFont )
            ImGui::PushFont( headerFont, 0.f /*keep current size*/ );

        const auto headerWidth = ImGui::CalcTextSize( settings.header.c_str() ).x;
        ImGui::SetCursorPosX( ( windowSize.x - headerWidth ) * 0.5f );
        ImGui::Text( "%s", settings.header.c_str() );

        if ( headerFont )
            ImGui::PopFont();

        const auto text = s_tr( "Save changes?" );
        ImGui::SetCursorPosX( ( windowSize.x - ImGui::CalcTextSize( text.c_str() ).x ) * 0.5f );
        ImGui::Text( "%s", text.c_str() );

        const auto& style = ImGui::GetStyle();
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { style.FramePadding.x, MR::cButtonPadding * menuScaling } );

        const float p = ImGui::GetStyle().ItemSpacing.x;
        const MR::Vector2f btnSize{ ( ImGui::GetContentRegionAvail().x - p * 2 ) / 3.f, 0 };

        std::string disableReason;
        bool disabled = false;

        bool saveAsButton = false;
#ifdef EMSCRIPTEN
        if ( !DataModel::isCaseOpenedFromCMS() )
            saveAsButton = true;
#endif
        if ( saveAsButton )
        {
            if ( const auto pluginSaveCase = SaveAsMenuItem::instance() )
                disableReason = pluginSaveCase->disableReason();

            disabled = !disableReason.empty();
            if ( disabled )
                ImGui::BeginDisabled();

            if ( MR::UI::button( _tr( "Save As" ), btnSize, ImGuiKey_Enter ) )
            {
                ImGui::CloseCurrentPopup();
                if ( const auto savePlugin = MR::Viewer::instanceRef().getPluginInstance<SaveCasePlugin>() )
                {
                    PluginsManager::disableAllPlugins(
                        [savePlugin, settings]()
                        {
                            savePlugin->openSaveAsDialog(
                                [settings]()
                                {
                                    if ( settings.onOk )
                                        settings.onOk();
                                } );
                        },
                        PluginsManager::getPluginsNotDisabledWhenClosingCase() );
                }
            }
        }
        else
        {
            if ( const auto pluginSaveCase = SaveMenuItem::instance() )
                disableReason = pluginSaveCase->disableReason();

            disabled = !disableReason.empty();
            if ( disabled )
                ImGui::BeginDisabled();

            if ( MR::UI::button( _tr( "Save" ), btnSize, ImGuiKey_Enter ) )
            {
                ImGui::CloseCurrentPopup();
                if ( onSave )
                    onSave();
            }
        }

        if ( disabled )
        {
            ImGui::EndDisabled();
            MR::UI::setTooltipIfHovered( disableReason.c_str() );
        }
        else if ( !settings.saveTooltip.empty() )
            MR::UI::setTooltipIfHovered( settings.saveTooltip.c_str() );
        ImGui::SameLine();

        if ( MR::UI::buttonCommonSize( _tr( "Don't save" ), btnSize, ImGuiKey_N ) )
        {
            ImGui::CloseCurrentPopup();
            if ( settings.onOk )
                settings.onOk();
        }
        if ( !settings.dontSaveTooltip.empty() )
            MR::UI::setTooltipIfHovered( settings.dontSaveTooltip.c_str() );

        ImGui::SameLine();
        if ( MR::UI::buttonCommonSize( _tr( "Cancel" ), btnSize, ImGuiKey_Escape ) )
            ImGui::CloseCurrentPopup();
        if ( !settings.cancelTooltip.empty() )
            MR::UI::setTooltipIfHovered( settings.cancelTooltip.c_str() );

        if ( ImGui::IsMouseClicked( 0 ) &&
             !( ImGui::IsAnyItemHovered() || ImGui::IsWindowHovered( ImGuiHoveredFlags_AnyWindow ) ) )
            ImGui::CloseCurrentPopup();
        ImGui::PopStyleVar();
        ImGui::EndPopup();
    }
    ImGui::PopStyleVar( 2 );
}

void CloseCasePlugin::drawSaveNotificationPopup_()
{
    const float menuScaling = MR::UI::scale();

    const auto& globalHistory = MR::getViewerInstance().getGlobalHistoryStore();
    if ( !globalHistory )
        return;

    if ( saveNotificationPopupShown_ )
    {
        ImGuiViewport* vp = ImGui::GetMainViewport();
        ImVec2 center( vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f );

        Logs::trace(
            "[CloseCase] Requesting popup open, viewport pos=({}, {}), size=({}, {}), center=({}, {})", vp->Pos.x,
            vp->Pos.y, vp->Size.x, vp->Size.y, center.x, center.y );

        // Position for the first open frame
        ImGui::SetNextWindowPos( center, ImGuiCond_Always, ImVec2( 0.5f, 0.5f ) );
        ImGui::OpenPopup( "UnSavedChanges##Save Notification" );
        saveNotificationPopupShown_ = false;
    }

    if ( ImGui::IsPopupOpen( "UnSavedChanges##Save Notification" ) )
    {
        ImGuiViewport* vp = ImGui::GetMainViewport();
        ImVec2 center( vp->Pos.x + vp->Size.x * 0.5f, vp->Pos.y + vp->Size.y * 0.5f );

        Logs::trace(
            "[CloseCase] Popup is open, enforcing center at ({}, {}), viewport pos=({}, {}), size=({}, {})", center.x,
            center.y, vp->Pos.x, vp->Pos.y, vp->Size.x, vp->Size.y );

        // Enforce center every frame while popup is open
        ImGui::SetNextWindowPos( center, ImGuiCond_Always, ImVec2( 0.5f, 0.5f ) );

        const ImVec2 windowSize{ 300.f * menuScaling, -1.0f };
        ImGui::SetNextWindowSize( windowSize, ImGuiCond_Always );

        siSaveChangesPopup( "UnSavedChanges##Save Notification", dialogSettings_, saveAndClose_ );
    }
}

void CloseCasePlugin::tryForceCloseCase_()
{
    // asked for before config turned force close off
    if ( !sGetForceCloseParams().forceCloseAfterInactivity )
        return;
    // ProgressBar::order* on a busy bar move-assigns a running std::thread -> std::terminate
    if ( MR::ProgressBar::isOrdered() )
    {
        Logs::debug( "CloseCasePlugin: force close postponed because progress bar is active" );
        repeatForceCloseRequest_ = true;
        return;
    }
    forceCloseCase_();
}

void CloseCasePlugin::forceCloseCase_()
{
    if ( !DataModel::isCaseOpenedFromCMS() )
        return;

    forceCloseInProcessing_ = true;

    const std::string caseId = DataModel::Case::instance().getCloudCMSId();
    const int minutes = sGetInactivityLimitTimeInMinutes();

    Logs::warn( "Force closing case {} after {} minutes of inactivity", caseId, minutes );

    static const auto closeCase = []( const std::string& caseId, const int minutes )
    {
        Logs::warn( "Force case {} closure after {} minutes of inactivity", caseId, minutes );

        PluginsManager::disableAllPlugins( nullptr, {}, true );
        const bool unlockAfterClose = !Application::isDoctorViewer();
        CaseManagement::closeCaseWithProgress( unlockAfterClose, {}, {} );
    };

    const auto callbackSuccess = [this, caseId, minutes]()
    {
        warning_ = fmt::format(
            f_tr( "Case {} was saved successfully and was closed after {} minutes of inactivity." ), caseId, minutes );
        MR::pushNotification( { .text = warning_, .type = MR::NotificationType::Warning } );

        forceCloseInProcessing_ = false;
    };
    const auto callbackError = [this, caseId, minutes]( const std::string& error )
    {
        if ( sGetForceCloseParams().forceCloseIfSavingWasFailed )
        {
            closeCase( caseId, minutes );

            warning_ = fmt::format(
                f_tr( "Case was not saved, error: {}. Case {} was closed after {} minutes of inactivity." ), error,
                caseId, minutes );
            MR::pushNotification( { .text = warning_, .type = MR::NotificationType::Error } );
        }
        else
        {
            Logs::error( "Force case closure failed: case {} was not saved, error: {}.", caseId, error );
        }

        forceCloseInProcessing_ = false;
    };

    constexpr bool runDataModelCheckers = true;
    if ( const auto check = PluginsManager::checkSaveAvailable( runDataModelCheckers ); !check )
    {
        callbackError( check.error() );
        return;
    }
    // saved and closed behind one progress dialog, in the order it always had: the save with the plugins as they are,
    // then the plugins let go - forced, without their dialogs, whatever they answer -, then the close
    CaseManagement::saveAndCloseCaseWithProgress(
        { .saveViewerPreviewFile = CaseManagement::isSaveViewerPreviewFileEveryCaseSaving(),
          .previews = CaseManagement::Previews::OnSave },
        !Application::isDoctorViewer(), {}, callbackSuccess, callbackError,
        [caseId, minutes]()
        {
            Logs::warn( "Force case {} closure after {} minutes of inactivity", caseId, minutes );
            PluginsManager::disableAllPlugins( nullptr, {}, true );
        } );
}

void CloseCasePlugin::postInactivityUpdate_( const std::optional<bool> caseOpen )
{
    // by command: event may come off main thread, where wasm starts no loop, and commands keep order of events
    auto command = [this, caseOpen, alive = alive_]()
    {
        // command may outlive plugin: token, not this, tells whether it is still there
        if ( !alive || !*alive )
            return;
        if ( caseOpen )
            caseOpen_ = *caseOpen;
        updateInactivityLoop_();
    };
    // config comes in background: frame drawn for its command is no activity. Case is opened and closed by user
    const auto mainThread = Threading::MainThread::viewer();
    if ( caseOpen )
        mainThread.post( std::move( command ) );
    else
        mainThread.postOwn( std::move( command ) );
}

void CloseCasePlugin::updateInactivityLoop_()
{
    // loop runs off main thread on desktop and must not read config, which main thread may be reloading
    inactivityLimitSeconds_ = sGetInactivityLimitTimeInSeconds();
    const bool wanted = caseOpen_ && sGetForceCloseParams().forceCloseAfterInactivity;
    if ( wanted == inactivityLoop_.isStarted() )
        return;

    if ( !wanted )
    {
        inactivityLoop_.stop();
        Logs::info( "CloseCasePlugin: inactivity of case is not watched any more" );
        return;
    }
    constexpr int cCheckPeriodMs = 1000;
    inactivityLoop_.start( [this]() { return checkInactivity_(); }, cCheckPeriodMs );
    Logs::info(
        "CloseCasePlugin: inactivity of case is watched, force close after {} s", inactivityLimitSeconds_.load() );
}

bool CloseCasePlugin::checkInactivity_()
{
    // at exit loop may tick after LastActivityTime is gone
    const auto* const lastActivity = LastActivityTime::instance();
    if ( !lastActivity )
        return true;
    const auto caseLastActivityTime = lastActivity->getCaseLastActivityTime();
    const auto now = std::chrono::system_clock::now();

    if ( caseLastActivityTime && !forceCloseInProcessing_ )
    {
        const auto durationInSeconds =
            std::chrono::duration_cast<std::chrono::seconds>( now - caseLastActivityTime.value() ).count();
        const bool repeatPostponedRequest = repeatForceCloseRequest_.exchange( false );
        if ( durationInSeconds >= inactivityLimitSeconds_ &&
             ( repeatPostponedRequest || forceCloseRequestedForActivityTime_ != caseLastActivityTime ) )
        {
            forceCloseRequestedForActivityTime_ = caseLastActivityTime;
            MR::CommandLoop::appendCommand(
                [this, alive = alive_]()
                {
                    if ( alive && *alive )
                        tryForceCloseCase_();
                } );
        }
    }
    return true;
}

RibbonCloseCasePlugin::RibbonCloseCasePlugin() : RibbonMenuItem( "Close Case" )
{
    sInstance = this;
}

RibbonCloseCasePlugin::~RibbonCloseCasePlugin()
{
    sInstance = nullptr;
}

RibbonCloseCasePlugin* RibbonCloseCasePlugin::instance()
{
    return sInstance;
}

bool RibbonCloseCasePlugin::action()
{
    if ( const auto plugin = MR::Viewer::instanceRef().getPluginInstance<CloseCasePlugin>() )
    {
        plugin->closeCase();
    }
    return false;
}

std::string RibbonCloseCasePlugin::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();

    return "";
}

bool RibbonCloseCasePlugin::blocking() const
{
    return false;
}

MRVIEWER_PLUGIN_REGISTRATION( CloseCasePlugin )
MR_REGISTER_RIBBON_ITEM( RibbonCloseCasePlugin )
