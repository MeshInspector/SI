#include "RevisionStatus.h"

#include "EmbeddedViewerBridge.h"

#include "SmileInspectorCommonPlugins/CaseManagementWithProgress.h"
#include "SmileInspectorCommonPlugins/CommentsPlugin.h"
#include "SmileInspectorCommonPlugins/CommentsWidget.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/SmileInspectorPluginsUtils.h"
#include "SmileInspectorCommonPlugins/UIShowModal.h"
#include "SmileInspectorCommonPlugins/UIStyleGuards.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "DataModelUtils/i18n.h"
#include "DataModelUtils/RevisionsUtils.h"
#include "DataModelUtils/WebServices/CommentsApi.h"

#include "MRViewer/MRRibbonMenu.h"

#include <GLFW/glfw3.h>

namespace
{

constexpr const char* ADD_COMMENT_DIALOG_HEADER = _t( "Add Comment" );
constexpr char COMMENT_WINDOW_NAME[] = " ##popup_status_comments";

bool sIsRejectAllOthersWhenApprovingRevision()
{
    return MLHelpers::getConfig<bool, "clinical.Revisions.rejectAllOthersWhenApprovingRevision">();
}

bool sIsSendCommentBeforeReject()
{
    return MLHelpers::getConfig<bool, "clinical.Revisions.sendCommentBeforeReject">();
}

// Approving changes both the statuses and the main setup, so they are backed up and rolled back together.
struct RevisionsBackup
{
    std::vector<DataModel::RevisionStatus> statuses;
    std::string mainJawPairUid;
};

RevisionsBackup sBackupRevisions( const bool approve )
{
    RevisionsBackup backup;
    backup.mainJawPairUid = DataModel::Case::instance().getMainJawPairUid();
    for ( int index = 0; index < DataModel::getJawPairCount(); ++index )
    {
        const auto jawPairBackup = DataModel::getJawPair( index );
        const auto status = jawPairBackup->getRevisionStatus();
        backup.statuses.push_back( status );
        if ( approve )
        {
            if ( sIsRejectAllOthersWhenApprovingRevision() || status == DataModel::RevisionStatus::Approved )
            {
                jawPairBackup->setRevisionStatus( DataModel::RevisionStatus::Rejected );
            }
        }
    }
    return backup;
}

void sRestoreBackupRevisions( const RevisionsBackup& backup )
{
    for ( int index = 0; index < DataModel::getJawPairCount(); ++index )
    {
        const auto jawPairBackup = DataModel::getJawPair( index );
        jawPairBackup->setRevisionStatus( backup.statuses[index] );
    }
    DataModel::Case::instance().setMainJawPairUid( backup.mainJawPairUid );
}

ImVec2 sGetDialogWindowSize()
{
    if ( ImGuiHelpers::isCompactMode() )
    {
        const auto mainWindowSize = ImGui::GetMainViewport()->Size;
        const float menuScaling = MR::UI::scale();
        return mainWindowSize / menuScaling;
    }
    else
        return {
            MLHelpers::getConfig<float, "technical.Plugins.StatusCommentsPlugin.DialogStyle.dialogWidth">(),
            MLHelpers::getConfig<float, "technical.Plugins.StatusCommentsPlugin.DialogStyle.dialogHeight">() };
}

std::string sGetDialogHeaderTooltip()
{
    return s_tr(
        "<b>What:</b><br><tab>Add comments.<br>"
        "You are able to see and leave own comments about this case.<br>"
        "<b>How:</b><br>"
        "<tab>Just enter the message and press <b>Ctrl+Enter</b>" );
}

void sDrawDialogHeader( const std::string& label )
{
    ImGuiStyle& style = ImGui::GetStyle();
    //    const float menuScaling = MR::UI::scale();

    const auto window = ImGui::GetCurrentWindow();
    // The font comes from the header style the caller holds, see SI::UI::cDialogHeaderStyle
    const auto backupPos = ImGui::GetCursorPos();

    ImGui::PushClipRect(
        { window->Pos.x, window->Pos.y }, { window->Pos.x + window->Size.x, window->Pos.y + window->Size.y }, false );

    ImGui::SetCursorPos( { style.WindowPadding.x, style.FramePadding.y } );
    ImGui::TextUnformatted( label.c_str(), strstr( label.c_str(), "##" ) );

    const auto tooltip = sGetDialogHeaderTooltip();
    if ( !tooltip.empty() )
    {
        ImGui::SameLine();
        ImGui::SetCursorPosY( style.FramePadding.y );
        SI::UI::infoImageWithTooltip( tooltip.c_str() );
    }

    ImGui::SetCursorPos( backupPos );
    ImGui::PopClipRect();
}

class StatusCommentsPlugin : public MR::ViewerPlugin, public MR::MultiListener<MR::PreDrawListener>
{
public:
    virtual ~StatusCommentsPlugin() = default;

    // MR::ViewerPlugin overrides
    void init( MR::Viewer* viewer_ ) override;
    void shutdown() override;

    void showDialog( const bool show );
    void setCallbacksAfterSendComment(
        std::function<void( const std::string& commentId, const std::string& commentText )> callbackSuccess,
        std::function<void( const std::string& error )> callbackError );
private:
    // MR::PreDrawListener overrides
    virtual void preDraw_() override;

    bool showDialog_ = false;
    std::unique_ptr<CommentsWidget> widget_;
};

void StatusCommentsPlugin::init( MR::Viewer* viewer_ )
{
    MR::ViewerPlugin::init( viewer_ );
    connect( viewer_ );
    widget_ = std::make_unique<CommentsWidget>();
}

void StatusCommentsPlugin::shutdown()
{
    disconnect();
    MR::ViewerPlugin::shutdown();
}

void StatusCommentsPlugin::setCallbacksAfterSendComment(
    std::function<void( const std::string& commentId, const std::string& commentText )> callbackSuccess,
    std::function<void( const std::string& error )> callbackError )
{
    if ( widget_ )
        widget_->setCallbacksAfterSendComment( callbackSuccess, callbackError );
}

void StatusCommentsPlugin::preDraw_()
{
    if ( !showDialog_ )
    {
        ImGuiHelpers::closePopup( COMMENT_WINDOW_NAME );
        return;
    }

    if ( showDialog_ && !ImGui::IsPopupOpen( COMMENT_WINDOW_NAME ) )
    {
        ImGui::OpenPopup( COMMENT_WINDOW_NAME );
    }

    if ( ImGui::IsPopupOpen( COMMENT_WINDOW_NAME ) )
    {
        const ImVec2 windowSize = sGetDialogWindowSize();

        const auto menuScaling = MR::UI::scale();
        ImVec2 windowSizeScaled{ windowSize.x * menuScaling, windowSize.y * menuScaling };
#ifdef VIEWER_ONLY
        // Cap the popup height by the drawable area on small viewports so
        // the modal doesn't extend past the visible area (viewer/mobile).
        const auto availRect = getMenuProperties().availableRect;
        const float safeHeight = availRect.max.y - availRect.min.y;
        if ( safeHeight > 0.f && windowSizeScaled.y > safeHeight )
            windowSizeScaled.y = safeHeight;
#endif
        ImGui::SetNextWindowSize( windowSizeScaled, ImGuiCond_Always );
        ImGui::SetNextWindowSizeConstraints( windowSizeScaled, { FLT_MAX, FLT_MAX } );

        ImVec2 mainWinSize = ImGui::GetMainViewport()->Size;
        ImGui::SetNextWindowPos(
            addVec(
                { ( mainWinSize.x - windowSizeScaled.x ) / 2, ( mainWinSize.y - windowSizeScaled.y ) / 2 },
                MR::ImGuiMV::GetMainViewportShift() ),
            ImGuiCond_Always );

        HelpersUI::WithStyle headerStyle( SI::UI::cDialogHeaderStyle );
        HelpersUI::WithStyle styleGuard( "StatusCommentsDialog" );

        ImGui::GetCurrentContext()->DimBgRatio = 1.0f;
        // no way out while message is on its way: its answer rejects setup, or says why not
        const bool sending = widget_->isSending();
        if ( ImGui::BeginPopupModal( COMMENT_WINDOW_NAME, sending ? nullptr : &showDialog_ ) )
        {
            sDrawDialogHeader( _tr( ADD_COMMENT_DIALOG_HEADER ) );
            widget_->draw( ImGui::GetContentRegionAvail() );

            if ( !sending && ImGui::IsKeyPressed( ImGuiKey::ImGuiKey_Escape ) )
            {
                showDialog_ = false;
                ImGui::CloseCurrentPopup();
            }

            ImGui::EndPopup();
        }
    }

    if ( ImGui::IsKeyChordPressed( ImGuiKey_Enter | ImGuiMod_Ctrl ) )
        widget_->trySend();
}

void StatusCommentsPlugin::showDialog( const bool show )
{
    showDialog_ = show;
    if ( showDialog_ )
        widget_->refresh();
}

MRVIEWER_PLUGIN_REGISTRATION( StatusCommentsPlugin );

} // namespace

namespace RevisionStatus
{

void approve( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !jawPair )
        return;

    if ( jawPair->getRevisionStatus() == DataModel::RevisionStatus::Approved )
        return;

    const auto backup = sBackupRevisions( true );

    // the summary holds the status by now; the approval status of the case and the event of the setup the operation
    // sent after it, and a failure of those is in the log
    const auto callbackSuccess = [jawPair, backup]()
    {
        EmbeddedViewerBridge::notifySetupStatusChanged(
            jawPair, backup.statuses[DataModel::getJawPairIndex( jawPair )] );
    };
    const auto callbackError = [jawPair, backup]( const std::string& error )
    {
        sRestoreBackupRevisions( backup );
        MR::pushNotification( { .text = error, .type = MR::NotificationType::Error } );
        HelpersUI::ImGuiShowModalDialog(
            { .dialogType = HelpersUI::ModalDialogType::Ok,
              .name = s_tr( "Approve Setup Error!" ),
              .texts = { { fmt::format( f_tr( "Approve setup error: {}" ), error ) } } } );
    };
    jawPair->setRevisionStatus( DataModel::RevisionStatus::Approved );
    // make approved revision as main
    DataModel::Case::instance().setMainJawPairUid( jawPair->getUid() );
    CaseManagement::approveRevisionWithProgress(
        jawPair->getRevisionName(), jawPair->getUid(), callbackSuccess, callbackError );
}

void reject( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( !jawPair )
        return;

    if ( jawPair->getRevisionStatus() == DataModel::RevisionStatus::Rejected )
        return;
    const auto backup = sBackupRevisions( false );

    const auto pluginStatusComments = MR::Viewer::instance()->getPluginInstance<StatusCommentsPlugin>();
    const bool sendCommentBeforeReject = pluginStatusComments && sIsSendCommentBeforeReject();

    const auto prevStatus = jawPair->getRevisionStatus();
    // the summary holds the status by now; the event of the setup and the reset of the approval of the case the
    // operation sent after it, and a failure of those is in the log
    const auto callbackSuccess = [jawPair, sendCommentBeforeReject, prevStatus]( const std::string& revisionComment )
    {
        if ( !sendCommentBeforeReject )
        {
            if ( const auto plugin = CommentsPlugin::instance() )
                PluginsManager::activatePlugin( plugin );
        }
        EmbeddedViewerBridge::notifySetupStatusChanged( jawPair, prevStatus, revisionComment );
    };
    const auto callbackError = [jawPair, backup]( const std::string& error )
    {
        sRestoreBackupRevisions( backup );
        MR::pushNotification( { .text = error, .type = MR::NotificationType::Error } );
        HelpersUI::ImGuiShowModalDialog( {
            .dialogType = HelpersUI::ModalDialogType::Ok,
            .name = s_tr( "Reject Setup Error!" ),
            .texts = { { fmt::format( f_tr( "Reject setup error: {}" ), error ) } },
        } );
    };

    const auto changeStatus =
        [jawPair, prevStatus, callbackSuccess, callbackError]( const std::string& revisionComment )
    {
        jawPair->setRevisionStatus( DataModel::RevisionStatus::Rejected );
        CaseManagement::rejectRevisionWithProgress(
            jawPair->getRevisionName(), jawPair->getUid(), prevStatus == DataModel::RevisionStatus::Approved,
            revisionComment, [callbackSuccess, revisionComment]() { callbackSuccess( revisionComment ); },
            callbackError );
    };

    if ( sendCommentBeforeReject )
    {
        // Setup is looked for among those of the case when answer comes: case may be closed, or another opened,
        // meanwhile. By object, not by uid: setup of old case may have none
        const auto isSetupStillOpen = [jawPair]()
        {
            return DataModel::getJawPairIndex( jawPair ) >= 0;
        };
        const auto callbackAfterSendSuccess = [pluginStatusComments, changeStatus, isSetupStillOpen,
                                               jawPair]( const std::string& commentId, const std::string& commentText )
        {
            pluginStatusComments->showDialog( false );
            if ( !isSetupStillOpen() )
            {
                Logs::warn( "Reject comment {} is sent, but its setup is not open any more", commentId );
                return;
            }
            // Tag naming rejected setup goes on its own, a tag not set is logged. Status does not wait for it:
            // dialog is closed by now, and setup left as it was could be approved or rejected again meanwhile
            WebServices::postTagAsync(
                DataModel::Case::instance().getCloudCMSId(), commentId, WebServices::CommonTags::rejectByNameTag,
                jawPair->getRevisionName(), true,
                [commentId]( const MR::Expected<void>& tagged )
                {
                    if ( !tagged )
                        Logs::error( "Could not set the reject tag for comment {}: {}", commentId, tagged.error() );
                } );
            changeStatus( commentText );
        };
        const auto callbackAfterSendError =
            [pluginStatusComments, callbackError, isSetupStillOpen]( const std::string& error )
        {
            pluginStatusComments->showDialog( false );
            // backup of statuses is of case the dialog was opened in: not restored over another
            if ( !isSetupStillOpen() )
            {
                Logs::warn( "Reject comment is not sent, and its setup is not open any more" );
                return;
            }
            callbackError( error );
        };
        pluginStatusComments->setCallbacksAfterSendComment( callbackAfterSendSuccess, callbackAfterSendError );
        pluginStatusComments->showDialog( true );
    }
    else
    {
        changeStatus( {} );
    }
}

} // namespace RevisionStatus
