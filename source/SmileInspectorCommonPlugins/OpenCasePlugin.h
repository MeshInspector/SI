#pragma once
#include "exports.h"

#include "AutosavePlugin.h"

#include "DataModelUtils/CaseManagementOpenRequest.h"
#include "DataModelUtils/PermissionsUtils.h"
#include "DataModelUtils/WebServices/CMSCommunication.h"

#include "MRViewer/MRRibbonMenuItem.h"
#include "MRViewer/MRViewerPlugin.h"

#include <mutex>

class CasePrefetch;

class OpenCasePlugin
  : public MR::ViewerPlugin,
    public MR::MultiListener<
        MR::PreDrawListener, MR::DragDropListener, MR::DragEntranceListener, MR::DragEndListener, MR::DragOverListener>
{
public:
    COREPLUGINS_API OpenCasePlugin();
    COREPLUGINS_API ~OpenCasePlugin() noexcept override;

    // MR::ViewerPlugin overrides
    COREPLUGINS_API void init( MR::Viewer* viewer_ ) override;
    COREPLUGINS_API void shutdown() override;

    void showDialog();

    // Installed by the layer that owns the New Case dialog, which lives above this project. While unset -
    // as in the viewers, which have no New Case - the cases list offers no Refinement button at all.
    using CreateRefinementCallback = std::function<void( const WebServices::CaseDataResult& parentCase )>;
    COREPLUGINS_API void setOnCreateRefinement( CreateRefinementCallback callback );
private:
    // MR::PreDrawListener overrides
    virtual void preDraw_() override;
    // MR::DragDropListener overrides
    virtual bool dragDrop_( const std::vector<std::filesystem::path>& paths ) override;
    virtual void dragEntrance_( bool enter ) override;
    virtual bool onDragEnd_( MR::MouseButton button, int modifiers ) override;
    virtual bool dragOver_( int x, int y ) override;

    // width the Refinement column adds to the cases list, in scaled px; zero while the callback is unset
    float refinementButtonWidthPx_() const;

    void drawDialogHeader_( const std::string& label, const float menuScaling );
    void drawDialogContent_( const ImVec2& windowSizeUnscaled, const float buttonHeight, const float menuScaling );
    void drawSearchInputText_( const char* label, std::string& str, const ImVec2& size, const float menuScaling );
    void drawCasesListTable_( const ImVec2& windowSizeUnscaled, const float buttonHeight, const float menuScaling );
    void drawDropLocalCaseArea_( const float buttonHeight, const float menuScaling );

    void showOpenCaseLocalDialog_( const bool loadFile = true );
    // Both ways of opening a case of the CMS - a case of its own, a NEW one made of its scans - go through
    // openOrOfferBackup_: a case another window or tab has open is not opened twice, and a copy autosave left of it
    // is offered before @p open downloads the cloud one
    void openOrOfferBackup_( const WebServices::CaseDataResult& desc, std::function<void()> open );
    // The choice between @p backup and the cloud case, with when each was written: restore the copy, or delete it and
    // @p open the cloud one. Without @p open there is no cloud case to open, and the copy is restored or discarded.
    // The cloud's time is its case file's, fetched first: the card's moves with every lock
    void offerBackup_(
        const WebServices::CaseDataResult& desc, const AutosavePlugin::BackupData& backup, std::function<void()> open );
    // The dialog of offerBackup_, once the time of the case file in the cloud is here: @p cloudSavedAt is empty when
    // the cloud has no file of the case, nullopt when that is unknown
    void showBackupOffer_(
        const WebServices::CaseDataResult& desc, const AutosavePlugin::BackupData& backup, std::function<void()> open,
        const std::optional<std::string>& cloudSavedAt );
    // A start without a link: the newest copy a crash left, of whichever case, offered the same way. One set aside -
    // its card did not come, its case is locked by another user - joins @p skipped, and the next newest is looked for
    void offerStartupBackup_( std::vector<std::filesystem::path> skipped = {} );
    // How the case of @p desc is opened from the server - created first if it is NEW -, once its copy, if any, is
    // settled; empty in the viewer for a NEW case, which it does not create
    std::function<void()> openerOf_( const WebServices::CaseDataResult& desc );
    // The case of @p caseInfo opened - created first if it is NEW -, or its error kept in error_ and, with
    // @p notifyError, in the notifications
    void openByCard_( const MR::Expected<WebServices::CaseDataResult>& caseInfo, const bool notifyError );
    // Once the cloud case has opened in place of a copy that failed to load: a notification and a dialog say so
    void tellRestoreFailed_();
    // true, with a warning, when a case is open already: nothing is restored or opened over it
    bool refuseOverOpenCase_( const std::string& code );
    // A link to case @p code while another is open in this window: save that one and open the link's, or keep working.
    // @p name: the link's case as the dialog names it - from its card, its code when the card gives none
    void offerToSwitchCase_( const std::string& code, const std::string& name );
    // The open case stays, the link to case @p code is dropped - not another that came meanwhile
    void keepOpenCase_( const std::string& code );
    // The open case saved and closed as the Save of Close Case does, then the link's opened the usual way; a failed
    // save keeps the open case
    void saveAndSwitchCase_();
    // The open case, with nothing to lose, closed, then the link's opened the usual way
    void closeAndSwitchCase_();
    // The link out of the request into switchLink_, or every frame would ask again while the open case is closed for it
    void takeLinkForSwitch_();
    // Once the open case is closed: the link back in the request, which CaseClosed has cleared
    void openSwitchedLink_();
    // The save for the link failed, or could not start (@p why): the open case stays, the link that waited is dropped
    void dropSwitchedLink_( const char* why );
    void downloadCaseFile_( const WebServices::CaseDataResult& desc );
    void openCaseFromServer_( const WebServices::CaseDataResult& desc );
    void createCaseFile_( const WebServices::CaseDataResult& desc );
    void openNewCaseFromServer_( const WebServices::CaseDataResult& desc );
    void getCasesList_( const std::string& searchText = {} );

    void openCaseLocal_( const std::filesystem::path& path );

    // true while the token of the request is being signed in with, and the case has to wait for it; the first call
    // starts the sign-in
    bool waitForSignInWithToken_();
    void finishSignInWithToken_( const MR::Expected<void>& res );
    // The doctor viewer started by a link fetches the files of its case as soon as there is a token for it - on the
    // thread that got the token, not in a frame after the configuration: a task of TaskManager ahead of the files of
    // the configuration, waited for by the opening. Whichever comes last starts it: the token or the code of the case -
    // in wasm the page hands the code over after main. @p tokenReceived: called from AccessTokenReceived, which tells
    // the token is there; otherwise the request changed - its code came, or the token of the link was signed in with
    void prefetchCase_( const bool tokenReceived );
    // What was fetched ahead for the case @p cloudId, handed out once; nullptr when there is none
    std::shared_ptr<CasePrefetch> takeCasePrefetch_( const std::string& cloudId );
    // Main thread, once no link waits and nothing is opening: what was fetched ahead and never taken is let go
    void dropUnclaimedPrefetch_();

    bool signingInWithToken_ = false;
    boost::signals2::scoped_connection dataConnection_;
    boost::signals2::scoped_connection requestConnection_; // CaseManagement::onOpenCaseRequestChanged
    std::mutex casePrefetchMutex_; // AccessTokenReceived may come on a worker
    std::shared_ptr<CasePrefetch> casePrefetch_; // until the opening of its case takes it
    // the link the open case is being saved or closed for; main thread only
    std::optional<CaseManagement::OpenCaseRequest> switchLink_;
    // the plugins are let go and the save or the close for switchLink_ is on; till then a tool may keep itself open,
    // and the switch never goes on. Main thread only
    bool switchUnderWay_ = false;
    bool showDialog_ = false;
    bool showDialogAfterError_ = true;
    bool startupBackupChecked_ = false; // the copy a crash left is offered once, at the start
    std::string restoreFailedCode_; // the case whose copy failed to load, told of once the cloud one opens
    CreateRefinementCallback onCreateRefinement_;
    std::vector<WebServices::CaseDataResult> casesList_;
    std::string searchText_;
    std::string error_;
    std::string tokenError_;
    std::string warning_;
    std::filesystem::path pathToLocalFile_;

    bool dragActive_ = false;
    ImVec2 dragPos_;
};

class RibbonOpenCasePlugin : public MR::RibbonMenuItem, public Permissions::PermissionChecker
{
public:
    RibbonOpenCasePlugin();
    virtual ~RibbonOpenCasePlugin();

    COREPLUGINS_API static RibbonOpenCasePlugin* instance();
    // Why no case is to be opened or created now, translated: a case a link asked for waits to be opened, or an
    // autosave copy is being looked for. Empty when nothing stands in the way
    COREPLUGINS_API static std::string caseOpeningBlockedReason();

    virtual bool action() override;
    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const override;
    virtual bool blocking() const override;
};
