#include "OpenCasePlugin.h"

#include "AutosavePlugin.h"
#include "CaseManagementWithProgress.h"
#include "DeveloperModePlugin.h"
#include "PluginsManager.h"
#include "SIUIElements.h"
#include "SmileInspectorPluginsUtils.h"
#include "UIShowModal.h"
#include "UIStyleGuards.h"
#include "UIUtils.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/CasePrefetch.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/Threading.h"
#include "DataModelUtils/WebServices/ProcessDeepLinkWin.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"
#include "DataModelUtils/WebServices/WebSettings.h"

#include "Utils/LastFolderHelper.h"
#include "Utils/StringUtils.h"

#include "MRMesh/MRObjectLoad.h"
#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRSystem.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRFileDialog.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonConstants.h"
#include "MRViewer/MRRibbonFontManager.h"
#include "MRViewer/MRRibbonMenu.h"

namespace
{

constexpr char OPENCASE_PLUGIN_NAME[] = "Open Case";
constexpr const char* OPENCASE_DIALOG_HEADER = _t( "Open Case" );
constexpr const char* OPENCASE_TEXT_FROM_CLOUD = _t( "From the cloud" );
constexpr const char* OPENCASE_TEXT_FROM_DESKTOP = _t( "From desktop" );
constexpr const char* OPENCASE_TEXT_SEARCH = _t( "Search Text" );
constexpr char OPENCASE_POPUPID[] = "##OpenCase#popup";

// the choice between a copy autosave left and the case in the cloud
constexpr const char* SETUP_NOT_AVAILABLE =
    _t( "The requested setup is not available for viewing. Please contact your administrator." );

constexpr const char* BACKUP_CHOICE_HEADER = _t( "Unsaved Changes" );
constexpr const char* BACKUP_CHOICE_COPY_FROM_FMT = _t( "Case {} has unsaved changes in a local copy from {}." );
constexpr const char* BACKUP_CHOICE_COPY_FMT = _t( "Case {} has unsaved changes in a local copy." );
constexpr const char* BACKUP_CHOICE_SERVER_NEWER_FMT =
    _t( "The case in the cloud was saved {}, after the local copy." );
constexpr const char* BACKUP_CHOICE_SERVER_OLDER_FMT =
    _t( "The case in the cloud was saved {}, before the local copy." );
constexpr const char* BACKUP_CHOICE_NOT_IN_CLOUD =
    _t( "The case has not been saved in the cloud yet: opening it from the cloud starts the work anew." );
constexpr const char* BACKUP_CHOICE_QUESTION =
    _t( "Opening the case from the cloud deletes the local copy. Which one do you want to open?" );
// told beside "locked by another user": the copy is kept, and it is all there is of the work it holds
constexpr const char* BACKUP_KEPT_WHILE_LOCKED = _t(
    "This computer holds a local copy of the case with unsaved changes: it will be offered once the case is free." );
constexpr const char* BACKUP_CHOICE_RESTORE = _t( "Restore Local Copy" );
constexpr const char* BACKUP_CHOICE_CLOUD = _t( "Open from Cloud" );
// a copy with no cloud case to open instead: a local case's, or one whose case the cloud did not answer for
constexpr const char* BACKUP_CHOICE_DISCARD_QUESTION =
    _t( "Discarding the local copy deletes it. Do you want to restore it?" );
constexpr const char* BACKUP_CHOICE_DISCARD = _t( "Discard Local Copy" );
// what came of the choice
constexpr const char* BACKUP_RESTORE_HEADER = _t( "Restore Case" );
constexpr const char* BACKUP_RESTORED_FMT = _t( "Case {} is restored from the local copy." );
constexpr const char* BACKUP_RESTORE_FAILED_FMT =
    _t( "The local copy of case {} could not be restored. The case is opened from the cloud." );

// a link to another case while one is open in this window (linkToAnotherOpenCase "ThisWindow")
constexpr const char* ANOTHER_CASE_OPEN_HEADER = _t( "Another case is still open" );
constexpr const char* ANOTHER_CASE_OPEN_FMT =
    _t( "\"{0}\" has unsaved changes. Save it to open \"{1}\", or keep working on \"{0}\"." );
constexpr const char* SAVE_AND_OPEN_FMT = _t( "Save and open \"{}\"" );
constexpr const char* KEEP_WORKING_FMT = _t( "Keep working on \"{}\"" );
constexpr const char* CASE_KEPT_BY_TOOL = _t( "The case is not closed: a tool stays open." );

// the search field: a white field on the plate of the dialog, pushed by hand around the input
constexpr char cSearchInputStyle[] = "OpenCaseSearchInput";

int sCaseInfoQueries = 0; // cards of cases asked for and not come yet; main thread only
int sOffersOnScreen = 0; // offers of a copy waiting for the user's choice; main thread only

RibbonOpenCasePlugin* sInstance{ nullptr };

// Counts an offer while the callbacks of its dialog hold it: answered, or dropped by the queue of dialogs unseen, the
// dialog goes and the count with it - a count kept by hand would stay up for good if no callback ever ran. One that
// goes unanswered runs @p onUnanswered: the queue drops a dialog without calling any of its callbacks
struct OfferOnScreen
{
    explicit OfferOnScreen( std::function<void()> onUnanswered ) : onUnanswered_( std::move( onUnanswered ) )
    {
        ++sOffersOnScreen;
    }
    ~OfferOnScreen()
    {
        --sOffersOnScreen;
        if ( !answered && onUnanswered_ )
            onUnanswered_();
    }
    OfferOnScreen( const OfferOnScreen& ) = delete;
    OfferOnScreen& operator=( const OfferOnScreen& ) = delete;

    bool answered = false; // set by the callback of a button
private:
    std::function<void()> onUnanswered_;
};

// A link to another case handed into this running instance, with linkToAnotherOpenCase "NewWindow": the case opens in
// a window of its own, as a browser opens a tab, and the one open here stays. false - the link goes the usual way
bool sOpenLinkInNewWindow()
{
    // both keys are read on every platform, or the other's would count as an unused field of the config
    const auto linkToAnotherOpenCase =
        MLHelpers::getConfig<std::string, "technical.Plugins.OpenCasePlugin.linkToAnotherOpenCase">();
    const auto linkToAnotherOpenCaseMac =
        MLHelpers::getConfig<std::string, "technical.Plugins.OpenCasePlugin.linkToAnotherOpenCaseMac">();
    const auto link = CaseManagement::getOpenCaseRequest().deepLink;
    if ( link.empty() )
        return false;
#if defined( _WIN32 ) && !defined( VIEWER_ONLY )
    (void)linkToAnotherOpenCaseMac;
    if ( linkToAnotherOpenCase != "NewWindow" || !WebServices::openLinkInNewWindow( link ) )
        return false;
    CaseManagement::clearOpenCaseRequest();
    return true;
#elif defined( __APPLE__ ) && !defined( VIEWER_ONLY )
    (void)linkToAnotherOpenCase;
    // macOS hands a link to the one running application, and a window of its own for it is not done yet: the link goes
    // the way of ThisWindow
    if ( linkToAnotherOpenCaseMac == "NewWindow" )
        Logs::warn(
            "Deep link: linkToAnotherOpenCaseMac 'NewWindow' is not supported yet, the link goes as ThisWindow" );
    return false;
#else
    (void)linkToAnotherOpenCase;
    (void)linkToAnotherOpenCaseMac;
    return false;
#endif
}

// Why no case is to be opened now, apart from a link waiting: a card or a copy on its way, an offer waiting for its
// choice, an opening under way - one opening at a time. Empty when none is
std::string sOpeningUnderWayReason()
{
    const auto autosave = AutosavePlugin::instance();
    if ( autosave && autosave->isBackupQueryRunning() )
        return s_tr( AUTOSAVE_COPY_IS_LOOKED_FOR );
    if ( sCaseInfoQueries > 0 )
        return s_tr( CASE_IS_LOOKED_UP_IN_CLOUD );
    if ( sOffersOnScreen > 0 || ( autosave && autosave->isOpeningUnderWay() ) )
        return s_tr( CASE_IS_OPENING );
    return {};
}

// The open case by its code, by its file when it is local
std::string sOpenCaseId()
{
    const auto& openCase = DataModel::Case::instance();
    return openCase.getCloudCMSId().empty() ? PathUtils::pathToString( openCase.getCaseFileName().filename() )
                                            : openCase.getCloudCMSId();
}

// The name the user knows the open case by: its name, sOpenCaseId when it has none
std::string sOpenCaseName()
{
    const auto& name = DataModel::Case::instance().getCaseMetadata().caseName;
    return name.empty() ? sOpenCaseId() : name;
}

std::string getTimeText( const std::string& timestamp )
{
    int y, m, d;
    int H, M, S;
    int r = sscanf( timestamp.c_str(), "%d-%d-%dT%d:%d:%d", &y, &m, &d, &H, &M, &S );
    if ( r != 6 )
    {
        return timestamp;
    }
    return fmt::format( "{}-{:02}-{:02} {:02}:{:02}:{:02}", y, m, d, H, M, S );
}

const std::string& getTimeTextSample()
{
    static std::string text = " 2025-09-30 00-00-00 ";
    return text;
};

const std::string& getStatusTextSample()
{
    static std::string text = CaseManagement::getCaseStatusAsString( CaseManagement::CaseStatus::IN_PROGRESS );
    return text;
};

const std::string& getCaseTypeTextSample()
{
    static std::string text = Utils::getStringByCaseTypeUpper( Utils::CaseType::Orthodontical );
    return text;
};

bool isUseCaseStandaloneLocal()
{
    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
        return true;

    return CaseManagement::isUseCaseStandaloneLocal();
}

struct OpenCaseDialogStyle
{
    std::pair<float, float> maximumWindowSize;
    std::pair<float, float> remoteWindowSize;
    std::pair<float, float> localWindowSize;
    std::pair<float, float> windowPadding;
    std::pair<float, float> framePadding;
    float buttonHeight = 24.f;
    float dialogCornerRadius = 12.f;

    ImVec2 dialogWindowSize() const
    {
        if ( isUseCaseStandaloneLocal() &&
             CaseManagement::isUseCaseManagementServiceCloud() ) // both remote and local parts
            return { maximumWindowSize.first, maximumWindowSize.second };

        if ( CaseManagement::isUseCaseManagementServiceCloud() )
            return { remoteWindowSize.first, remoteWindowSize.second };

        return { localWindowSize.first, localWindowSize.second };
    }
    ImVec2 dialogWindowLocalSize() const { return { localWindowSize.first, localWindowSize.second }; }
    // from base plugin
    static MR::Color getDialogHeaderColor() { return SI::UI::dialogHeaderColor(); }
    // the same as new case
    static MR::Color getSelectedDropAreaColor()
    {
        return SI::UI::styleColor( SI::UI::cDropAreaStyle, ImGuiCol_FrameBgActive );
    }
    // the same as new case
    static MR::Color getBackgroundDropAreaColor()
    {
        return SI::UI::styleColor( SI::UI::cDropAreaStyle, ImGuiCol_FrameBg );
    }
    static MR::Color getBorderColor() { return SI::UI::styleColor( SI::UI::cDialogBaseStyle, ImGuiCol_Border ); }

    float getDialogCornerRadius() const { return dialogCornerRadius; }
    ImVec2 getWindowsPadding() const { return { windowPadding.first, windowPadding.second }; }
    ImVec2 getFramePadding() const { return { framePadding.first, framePadding.second }; }
    static ImVec2 getAttachmentButtonSize()
    {
        const float width = MLHelpers::getConfig<float, "technical.NewCaseDialogStyle.attachButtonWidth">();
        const float height = MLHelpers::getConfig<float, "technical.NewCaseDialogStyle.attachButtonHeight">();
        return { width, height };
    }
    MR::Color getTableBackground() const { return SI::UI::styleColor( SI::UI::cDialogTableStyle, ImGuiCol_FrameBg ); }
    // a row of the table is a white cell standing on that plate
    static MR::Color getTableRowColor() { return SI::UI::styleColor( SI::UI::cDialogTableStyle, ImGuiCol_TableRowBg ); }

    MLHELPERS_REFLECTED( (maximumWindowSize)(remoteWindowSize)(localWindowSize)(windowPadding)(framePadding)(buttonHeight)(dialogCornerRadius) )
};

const OpenCaseDialogStyle& getDialogStyle()
{
    return MLHelpers::getConfig<OpenCaseDialogStyle, "technical.OpenCaseDialogStyle">();
}

bool sIsCaseLockedByAnotherUser( const WebServices::CaseDataResult& caseInfo )
{
    const auto& currentUsertUid = WebServices::WebAuthorization::instance().getCredentials().permissions.userUid;
    if ( caseInfo.isLocked && currentUsertUid != caseInfo.lockedByUid )
        return true;

    // synchronizing from LCS
    if ( caseInfo.isSyncing && currentUsertUid != caseInfo.syncStartedByUid )
        return true;

    return false;
}

// Whether another user's lock keeps this application off the case: the viewer opens a case read-only, and is not kept
bool sIsLockedByAnotherForUs( const WebServices::CaseDataResult& caseInfo )
{
    return !Application::isDoctorViewer() && sIsCaseLockedByAnotherUser( caseInfo );
}

bool sIsCaseLockedByCurrentUser( const WebServices::CaseDataResult& caseInfo )
{
    if ( sIsCaseLockedByAnotherUser( caseInfo ) )
        return false;

    const auto& currentUsertUid = WebServices::WebAuthorization::instance().getCredentials().permissions.userUid;
    if ( caseInfo.isLocked && currentUsertUid == caseInfo.lockedByUid )
        return true;

    return false;
}

// An answer that came between frames - in wasm from a promise - is drawn at once. An empty event alone wakes the loop
// but draws no frame there: what it changed stayed unseen, the buttons blocked, till the mouse moved. As
// emsPostEmptyEvent does it
void sDrawAnswer()
{
    auto& viewer = MR::getViewerInstance();
    viewer.incrementForceRedrawFrames( 2, true );
    viewer.postEmptyEvent();
}

using CaseInfoDone = std::function<void( const MR::Expected<WebServices::CaseDataResult>& caseInfo )>;

// Wraps @p done of a request without waiting so that it never runs inside the call that sends it. Answer known at
// once - empty code, token that cannot be had - comes with next command of main thread, as answer of worker did:
// callers are in the middle of drawing dialog. @p insideCall is set to false by caller once call has returned
template <typename Answer, typename Done>
auto sAnswerOutsideCall( Done done, std::shared_ptr<bool> insideCall )
{
    return [done = std::move( done ), insideCall = std::move( insideCall )]( const MR::Expected<Answer>& answer )
    {
        if ( *insideCall )
            Threading::MainThread::viewer().post( [done, answer]() { done( answer ); } );
        else
            done( answer );
    };
}

// The card of the case without waiting on the main thread, by getCaseInfoAsync in every build: wasm sends the request
// asynchronously, on the desktop a worker waits for it. @p onDone on the main thread; till then no case is opened or
// created
void sGetCaseInfoInBackground( const std::string& cloudId, CaseInfoDone onDone )
{
    ++sCaseInfoQueries;
    auto done = [onDone = std::move( onDone )]( const MR::Expected<WebServices::CaseDataResult>& caseInfo )
    {
        --sCaseInfoQueries;
        // in wasm the answer comes between frames: a frame is asked for, what follows is drawn
        sDrawAnswer();
        onDone( caseInfo );
    };
    // without waiting in every build: where it is sent from, and its token renewed, is its own business
    const auto insideCall = std::make_shared<bool>( true );
    WebServices::getCaseInfoAsync(
        cloudId, sAnswerOutsideCall<WebServices::CaseDataResult>( std::move( done ), insideCall ) );
    *insideCall = false;
}

// When the case file of @p cloudId was last written on the server - the time of its last save there, ISO-8601 in UTC;
// empty when there is no such file, nullopt when the listing failed. Not the card's own time, which moves with every
// lock and status. Fetched as the card is, and counted with it: @p onDone on the main thread
void sGetCaseFileTimeInBackground(
    const std::string& cloudId, std::function<void( const std::optional<std::string>& savedAt )> onDone )
{
    const auto fileName = PathUtils::pathToString(
        DataModel::composeCaseFileNameForCMSWithExtension( cloudId, DataModel::CaseFileType::Default ) );
    // one page searched by the file's name, not CaseManagement::findCaseFilesOnServer: that one ends a failed listing
    // with the files found so far, and a cloud out of reach would read as a case never saved there
    static constexpr int cPageSize = 50;
    ++sCaseInfoQueries;
    auto done =
        [cloudId, fileName, onDone = std::move( onDone )]( const MR::Expected<WebServices::CMSFilesInfoResult>& page )
    {
        --sCaseInfoQueries;
        // in wasm the answer comes between frames: a frame is asked for, what follows is drawn
        sDrawAnswer();
        if ( !page )
        {
            Logs::warn( "Case file of {} is not listed: {}", cloudId, page.error() );
            onDone( std::nullopt );
            return;
        }
        const auto file = std::find_if(
            page->data.begin(), page->data.end(),
            [&fileName]( const WebServices::CMSFileInfo& info ) { return info.key.ends_with( fileName ); } );
        // no file: the case has never been saved in the cloud - a NEW one opened and left before its first save
        onDone( file == page->data.end() ? std::string{} : file->updatedAt );
    };
    const auto insideCall = std::make_shared<bool>( true );
    WebServices::getCaseFilesListAsync(
        cloudId, fileName, { .page = 0, .pageSize = cPageSize },
        sAnswerOutsideCall<WebServices::CMSFilesInfoResult>( std::move( done ), insideCall ) );
    *insideCall = false;
}

// The card, refused when another user has the case locked - the viewer opens it read-only and is not
void sGetCaseInfoCheckLocked( const std::string& cloudId, CaseInfoDone onDone )
{
    sGetCaseInfoInBackground(
        cloudId,
        [cloudId, onDone = std::move( onDone )]( const MR::Expected<WebServices::CaseDataResult>& caseInfo )
        {
            if ( !caseInfo || !sIsLockedByAnotherForUs( *caseInfo ) )
            {
                onDone( caseInfo );
                return;
            }
            // someone else works on the case now. A copy autosave left of it stays: it may hold work that never
            // reached the cloud, and the user is told it waits for the case to be free. Counted as the card is
            ++sCaseInfoQueries;
            AutosavePlugin::hasBackupOf(
                cloudId,
                [cloudId, onDone]( const bool has )
                {
                    --sCaseInfoQueries;
                    sDrawAnswer();
                    auto error = fmt::format( f_tr( CASE_ALREADY_LOCKED_BY_ANOTHER_USER_FMT ), cloudId );
                    if ( has )
                    {
                        Logs::warn( "Case {} is locked by another user: its autosave backup is kept", cloudId );
                        error += " " + s_tr( BACKUP_KEPT_WHILE_LOCKED );
                    }
                    onDone( MR::unexpected( std::move( error ) ) );
                } );
        } );
}

// "YYYY-MM-DDTHH:MM:SS" of an ISO-8601 time in UTC - the copy's and the server's are written so: compared as strings
// they compare as the times do, to the second, whatever their fractions. Empty when the time is shorter
constexpr size_t cIsoSecondsLength = 19;
std::string_view sIsoSeconds( const std::string& iso )
{
    return iso.size() < cIsoSecondsLength ? std::string_view{} : std::string_view( iso ).substr( 0, cIsoSecondsLength );
}

bool sIsNewCase( const std::optional<std::string>& status )
{
    if ( !status || CaseManagement::getCaseStatusByString( *status ) == CaseManagement::CaseStatus::NEW )
        return true;
    return false;
}

struct TargetSetup
{
    std::shared_ptr<DataModel::JawPair> jawPair; // null => leave the active setup as-is
    bool requestedForbidden = false; // -revisionUid pointed to a setup outside the whitelist
};

// Pick which setup to open: prefer revisionUid when allowed, then the first whitelisted one, then the main setup.
TargetSetup sResolveTargetSetup()
{
    const auto request = CaseManagement::getOpenCaseRequest();
    const auto& revisionUid = request.revisionUid;
    TargetSetup result;
    if ( !revisionUid.empty() )
    {
        result.jawPair = DataModel::getJawPairByUid( revisionUid );
        if ( !result.jawPair )
            result.jawPair = DataModel::getJawPairByRevisionName( revisionUid );
        if ( result.jawPair && !CaseManagement::isRevisionAllowed( result.jawPair->getUid() ) )
        {
            result.requestedForbidden = true;
            result.jawPair.reset();
        }
    }
    if ( !result.jawPair && !request.allowedRevisionUids.empty() )
    {
        const auto activeJawPair = DataModel::getActiveJawPair();
        if ( !activeJawPair || !CaseManagement::isRevisionAllowed( activeJawPair->getUid() ) )
        {
            for ( const auto& jawPair : DataModel::Case::instance().getJawPairs() )
            {
                if ( jawPair && CaseManagement::isRevisionAllowed( jawPair->getUid() ) )
                {
                    result.jawPair = jawPair;
                    break;
                }
            }
        }
    }
    // Case::load pins the active setup to the main one, but the revisions summary is imported afterwards and can move
    // main to another setup (e.g. the doctor has just approved it) - follow it whenever nothing else was resolved.
    if ( !result.jawPair )
    {
        const auto mainJawPair = DataModel::getJawPairByUid( DataModel::Case::instance().getMainJawPairUid() );
        if ( mainJawPair && CaseManagement::isRevisionAllowed( mainJawPair->getUid() ) )
            result.jawPair = mainJawPair;
    }
    return result;
}

// Once a case of the CMS is open - from the cloud or from its copy: the setup the request picks is opened. True when
// the setup asked for is one the request does not let be seen
bool sOpenTargetSetup()
{
    const auto target = sResolveTargetSetup();
    if ( target.jawPair && target.jawPair != DataModel::getActiveJawPair() )
        PluginsManager::openSetup( DataModel::getJawPairIndex( target.jawPair ) );
    return target.requestedForbidden;
}

// true when a link came while a case was opening: the request is the link's now, and the opening leaves it whole
bool sLinkWaits()
{
    return !CaseManagement::getOpenCaseRequest().caseCode.empty();
}

// The copy of a setup the request asks for, taken out of it - asked for once: one that failed is not retried on the
// next case opened. Made down where the revisions of other people are merged in; showing it is ours
CaseManagement::CloneAfterOpen sTakeCloneAfterOpen()
{
    CaseManagement::CloneAfterOpen cloneAfterOpen;
    CaseManagement::updateOpenCaseRequest(
        [&cloneAfterOpen]( CaseManagement::OpenCaseRequest& request )
        {
            cloneAfterOpen.parentUid = std::exchange( request.createRevisionFromUid, {} );
            cloneAfterOpen.newName = std::exchange( request.newRevisionName, {} );
        } );
    cloneAfterOpen.onCloned = []( const std::shared_ptr<DataModel::JawPair>& cloned )
    {
        CaseManagement::updateOpenCaseRequest(
            [&cloned]( CaseManagement::OpenCaseRequest& request )
            {
                // whoever asked for the copy may see it: its uid is in no whitelist the portal could have sent
                if ( !request.allowedRevisionUids.empty() )
                    request.allowedRevisionUids.push_back( cloned->getUid() );

                // revision named by uid wins; otherwise copy becomes target, which sOpenTargetSetup opens
                // (switching here would be undone by its fallback to main setup)
                if ( request.revisionUid.empty() )
                    request.revisionUid = cloned->getUid();
            } );
    };
    cloneAfterOpen.onFailed = []( const std::string& error )
    {
        // as other opening errors of this plugin: notification stays in history after modal is closed
        MR::pushNotification( { .text = error, .type = MR::NotificationType::Error } );
        HelpersUI::ImGuiShowModalDialog(
            { .dialogType = HelpersUI::ModalDialogType::Error, .name = s_tr( "Clone Setup" ), .texts = { error } } );
    };
    return cloneAfterOpen;
}

// A clone taken out of the request goes back into it: the cloud case opens instead of the copy, and makes it
void sReturnCloneAfterOpen( const CaseManagement::CloneAfterOpen& cloneAfterOpen )
{
    CaseManagement::updateOpenCaseRequest(
        [&cloneAfterOpen]( CaseManagement::OpenCaseRequest& request )
        {
            request.createRevisionFromUid = cloneAfterOpen.parentUid;
            request.newRevisionName = cloneAfterOpen.newName;
        } );
}

} // namespace

OpenCasePlugin::OpenCasePlugin()
{
    // here, not in init: the plugin is made before the sign-in starts, and init comes after the window - on the desktop
    // long after the token
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            // a token renewed on a worker as the application ends finds the plugin going
            if ( event.type() == Event::Type::AccessTokenReceived && !Threading::stopRequested() )
                prefetchCase_( /*tokenReceived=*/true );
        } );
    // whichever comes last starts the prefetch: in wasm the page hands the code over after main has started the sign-in
    requestConnection_ = CaseManagement::onOpenCaseRequestChanged(
        [this]()
        {
            if ( !Threading::stopRequested() )
                prefetchCase_( /*tokenReceived=*/false );
        } );
}

OpenCasePlugin::~OpenCasePlugin() noexcept = default;

void OpenCasePlugin::init( MR::Viewer* viewer_ )
{
    MR::ViewerPlugin::init( viewer_ );
    connect( viewer_ );
}

void OpenCasePlugin::setOnCreateRefinement( CreateRefinementCallback callback )
{
    onCreateRefinement_ = std::move( callback );
}

float OpenCasePlugin::refinementButtonWidthPx_() const
{
    if ( !onCreateRefinement_ )
        return 0.f;

    return ImGui::CalcTextSize( _tr( "Refinement" ) ).x + 2.f * ImGui::GetStyle().FramePadding.x;
}

void OpenCasePlugin::shutdown()
{
    dataConnection_.disconnect();
    requestConnection_.disconnect();
    disconnect();
    MR::ViewerPlugin::shutdown();
}

void OpenCasePlugin::showDialog()
{
    if ( CaseManagement::isUseCaseManagementServiceCloud() )
    {
        getCasesList_();
        showDialog_ = true;
    }
    else if ( isUseCaseStandaloneLocal() )
    {
        // todo: show new open case dialog for standalone case
        // showDialog_ = true;
        showOpenCaseLocalDialog_();
    }
}

bool OpenCasePlugin::waitForSignInWithToken_()
{
    if ( signingInWithToken_ )
        return true;
    if ( !WebServices::isWebAuthorizationEnabled() )
        return false;

    const auto token = Utils::Strings::trimAscii( CaseManagement::getOpenCaseRequest().publicToken );
    if ( token.empty() )
        return false;

    signingInWithToken_ = true;
    // without waiting in every build: a worker waits for the rights, the single threaded build asks asynchronously
    WebServices::WebAuthorization::instance().authorizeWithPublicTokenAsync(
        token, [this]( const MR::Expected<void>& signedIn ) { finishSignInWithToken_( signedIn ); } );
    return true;
}

void OpenCasePlugin::finishSignInWithToken_( const MR::Expected<void>& res )
{
    signingInWithToken_ = false;
    if ( res )
    {
        // the change of the request then fetches the case ahead: the token came while the sign-in was still under way
        CaseManagement::updateOpenCaseRequest( []( CaseManagement::OpenCaseRequest& request )
                                               { request.publicToken.clear(); } );
        return;
    }
    Logs::error( "Case is not opened: signing in with the token of the link failed: {}", res.error() );
    CaseManagement::clearOpenCaseRequest();
    tokenError_ = s_tr( "The link has expired or is not valid. Ask for a new link to the case." );
}

void OpenCasePlugin::prefetchCase_( const bool tokenReceived )
{
    if ( !Application::isDoctorViewer() )
        return;
    const auto request = CaseManagement::getOpenCaseRequest();
    // the token of the link is signed in with first: the one there may be of another account
    if ( request.caseCode.empty() || !Utils::Strings::trimAscii( request.publicToken ).empty() )
        return;
    // AccessTokenReceived may come with the lock of WebAuthorization held: it is not asked then. Otherwise the token is
    // enough - the rights come after it. Not the configuration: argv sets the request before it is read, and with no
    // token there is nothing to fetch with anyway
    if ( !tokenReceived && !WebServices::WebAuthorization::instance().checkTokenValid() )
        return;

    std::scoped_lock lock( casePrefetchMutex_ );
    // one for the case of the link; another link replaces it, and what the first brings is dropped
    if ( casePrefetch_ && casePrefetch_->cloudId() == request.caseCode )
        return;
    Logs::info( "Case {}: its files are fetched ahead of the configuration", request.caseCode );
    // the configuration of the account is not here yet to say whether revisions are merged: they are fetched, and the
    // opening decides
    casePrefetch_ =
        CasePrefetch::start( request.caseCode, /*previewFile=*/true, /*ignoreLock=*/true, /*withRevisions=*/true );
}

std::shared_ptr<CasePrefetch> OpenCasePlugin::takeCasePrefetch_( const std::string& cloudId )
{
    std::scoped_lock lock( casePrefetchMutex_ );
    if ( !casePrefetch_ || casePrefetch_->cloudId() != cloudId )
        return {};
    return std::exchange( casePrefetch_, {} );
}

void OpenCasePlugin::dropUnclaimedPrefetch_()
{
    std::scoped_lock lock( casePrefetchMutex_ );
    if ( !casePrefetch_ )
        return;
    Logs::info( "Case {}: what was fetched ahead is not opened, it is dropped", casePrefetch_->cloudId() );
    casePrefetch_->stop();
    casePrefetch_.reset();
}

void OpenCasePlugin::preDraw_()
{
    // before the application is initialized: the preload it waits for starts only once a token is received
    if ( !tokenError_.empty() )
    {
        if ( !HelpersUI::ImGuiDrawModalDialog(
                 { .dialogType = HelpersUI::ModalDialogType::Error,
                   .name = s_tr( "Unable to Open Case" ),
                   .texts = { tokenError_ } } ) )
            tokenError_.clear();
        return;
    }
    if ( CaseManagement::hasCaseToOpen() && waitForSignInWithToken_() )
        return;

    if ( !Application::isInitialized() )
    {
        return;
    }

    if ( !error_.empty() )
    {
        if ( !HelpersUI::ImGuiDrawModalDialog(
                 { .dialogType = HelpersUI::ModalDialogType::Error,
                   .name = s_tr( "Unable to Open Case" ),
                   .texts = { error_ } } ) )
        {
            error_.clear();
            if ( CaseManagement::isUseCaseManagementServiceCloud() )
            {
                showDialog_ = showDialogAfterError_;
            }
        }
        return;
    }
    if ( !warning_.empty() )
    {
        if ( !HelpersUI::ImGuiDrawModalDialog(
                 { .dialogType = HelpersUI::ModalDialogType::Warning,
                   .name = s_tr( "Open Case Warning!" ),
                   .texts = { warning_ } } ) )
        {
            warning_.clear();
        }
        return;
    }

    // a switch whose plugins never let go: no tool asks any more and nothing is saved or closed - one stayed open, by
    // the user's answer or its own refusal. Its link is dropped, and the user told why nothing happened
    if ( switchLink_ && !switchUnderWay_ && !PluginsManager::isPluginCloseDialogShown() )
    {
        MR::pushNotification( { .text = s_tr( CASE_KEPT_BY_TOOL ), .type = MR::NotificationType::Warning } );
        dropSwitchedLink_( "is kept: a tool stays open" );
    }

    if ( CaseManagement::hasCaseToOpen() ) // asked for by argv, the page query or a deep link
    {
        if ( WebServices::isWebAuthorizationEnabled() && !WebServices::WebAuthorization::instance().isAuthorized() )
            return;

        // a start by a link offers no other copy: the case's own is offered when it opens
        startupBackupChecked_ = true;

        // an opening under way - the start's offer, a card or a copy on its way, a case opening till its callback has
        // run: the link waits for it rather than being refused by isAvailable and lost, or undone by that callback
        if ( !sOpeningUnderWayReason().empty() )
            return;

        // the very case is open already: as the ticket asks, the window has come forward with the link, and nothing
        // else happens - no reload, no message, and the work in hand is left as it is: no setup switched, none cloned.
        // A link into a running application is the desktop's: the browser opens a tab of its own for each, and that tab
        // finds the case held by the other one
        if ( const auto requested = CaseManagement::getOpenCaseRequest().caseCode;
             DataModel::isCaseOpened() && DataModel::Case::instance().getCloudCMSId() == requested )
        {
            Logs::info(
                "Case {} from the link is open already: nothing is reloaded, no setup is switched or cloned",
                requested );
            CaseManagement::clearOpenCaseRequest();
            return;
        }

        // any other open case: by the configuration a window of its own for the link, or the user closes the open one
        // first, with or without saving; nothing is opened or cloned here
        if ( DataModel::isCaseOpened() && sOpenLinkInNewWindow() )
            return;
        if ( DataModel::isCaseOpened() )
        {
            const auto code = CaseManagement::getOpenCaseRequest().caseCode;
            // a link that came while the open case is closed for an earlier one - a tool still asks, or the save or
            // the close is on - takes that one's place: the case it opens once the open one is closed
            if ( switchLink_ )
            {
                Logs::info(
                    "Case {} from the link takes the place of case {}, opened once the open case is closed", code,
                    switchLink_->caseCode );
                takeLinkForSwitch_();
                return;
            }
            // another operation on the open case - a save, an algorithm: the link waits for it, as for an opening
            if ( MR::ProgressBar::isOrdered() )
                return;
            // the viewer saves no case of its own: it refuses, as before
            if ( Application::isDoctorViewer() )
            {
                refuseOverOpenCase_( code );
                return;
            }
            // nothing is closed for a case that cannot be opened - gone, out of reach, locked by another user: its card
            // is asked first, as the opening asks it; the link waits for it as for any card. What the user would lose
            // is asked about then, as on close, the case of the link by the name on its card
            sGetCaseInfoCheckLocked(
                code,
                [this, code, ask = CaseManagement::isCaseHasUnsavedChanges()](
                    const MR::Expected<WebServices::CaseDataResult>& caseInfo )
                {
                    // closed meanwhile: preDraw_ opens the case of the link the usual way; another link came, or the
                    // request was dropped: preDraw_ takes up what is there now
                    if ( !DataModel::isCaseOpened() || CaseManagement::getOpenCaseRequest().caseCode != code )
                        return;
                    if ( !caseInfo )
                    {
                        Logs::warn(
                            "Case {} from the link cannot be opened, case {} stays open", code, sOpenCaseName() );
                        showDialogAfterError_ = false;
                        error_ = caseInfo.error();
                        MR::pushNotification( { .text = error_, .type = MR::NotificationType::Error } );
                        keepOpenCase_( code );
                        return;
                    }
                    if ( !ask )
                    {
                        closeAndSwitchCase_();
                        return;
                    }
                    const bool named = caseInfo->caseName && !caseInfo->caseName->empty();
                    offerToSwitchCase_( code, named ? *caseInfo->caseName : code );
                } );
            return;
        }

        showDialog_ = false;
        ImGuiHelpers::closePopup( OPENCASE_POPUPID );

        // taken once; the rest of the request serves the case being opened
        std::string cloudId;
        CaseManagement::updateOpenCaseRequest( [&cloudId]( CaseManagement::OpenCaseRequest& request )
                                               { cloudId = std::exchange( request.caseCode, {} ); } );
        Logs::info( "Opening case from server with id {}", cloudId );
        if ( const auto plugin = RibbonOpenCasePlugin::instance() )
        {
            error_ = plugin->isAvailable( {} );
            if ( !error_.empty() )
            {
                // what the link asked for besides the case is not left for the next case opened
                CaseManagement::clearOpenCaseRequest();
                return;
            }
        }
        showDialogAfterError_ = false;
        sGetCaseInfoCheckLocked(
            cloudId, [this]( const MR::Expected<WebServices::CaseDataResult>& caseInfo )
            { openByCard_( caseInfo, /*notifyError=*/true ); } );
        return;
    }

    // the link is taken and nothing of it is opening any more: what was fetched for it and not claimed - the case went
    // another way, its card failed, or the token came as the link was taken - would hold a whole case file
    if ( sOpeningUnderWayReason().empty() )
        dropUnclaimedPrefetch_();

    // started without a link: the newest copy a crash left is offered once, signed in, before anything is opened
    if ( !startupBackupChecked_ &&
         ( !WebServices::isWebAuthorizationEnabled() || WebServices::WebAuthorization::instance().isAuthorized() ) )
    {
        startupBackupChecked_ = true;
        if ( !DataModel::isCaseOpened() )
            offerStartupBackup_();
    }

    if ( !showDialog_ )
    {
        ImGuiHelpers::closePopup( OPENCASE_POPUPID );
        return;
    }

    if ( showDialog_ && !ImGui::IsPopupOpen( OPENCASE_POPUPID ) )
    {
        ImGui::OpenPopup( OPENCASE_POPUPID );
        showDialogAfterError_ = true;
    }

    if ( ImGui::IsPopupOpen( OPENCASE_POPUPID ) )
    {
        const auto menuScaling = MR::UI::scale();

        // the extra button needs its own column, so give the dialog that much more room
        ImVec2 windowSize = getDialogStyle().dialogWindowSize();
        windowSize.x += refinementButtonWidthPx_() / menuScaling;

        const ImVec2 windowSizeScaled{ windowSize.x * menuScaling, windowSize.y * menuScaling };
        ImGui::SetNextWindowSize( windowSizeScaled, ImGuiCond_Always );
        ImVec2 mainWinSize = ImGui::GetMainViewport()->Size;
        ImGui::SetNextWindowPos(
            addVec(
                { ( mainWinSize.x - windowSizeScaled.x ) / 2, ( mainWinSize.y - windowSizeScaled.y ) / 2 },
                MR::ImGuiMV::GetMainViewportShift() ),
            ImGuiCond_Always );

        ImGui::PushStyleVar(
            ImGuiStyleVar_ItemSpacing,
            { MR::cDefaultItemSpacing * menuScaling, MR::cDefaultItemSpacing * menuScaling } );
        ImGui::PushStyleVar(
            ImGuiStyleVar_WindowPadding,
            { getDialogStyle().getWindowsPadding().x * menuScaling,
              getDialogStyle().getWindowsPadding().y * menuScaling } );
        ImGui::PushStyleVar( ImGuiStyleVar_WindowRounding, getDialogStyle().getDialogCornerRadius() * menuScaling );
        ImGui::PushStyleVar(
            ImGuiStyleVar_FramePadding,
            { getDialogStyle().getFramePadding().x * menuScaling,
              getDialogStyle().getFramePadding().y * menuScaling } );

        // First, so that the border pushed over it is the first to be popped below
        HelpersUI::WithStyle headerStyle( SI::UI::cDialogHeaderStyle );
        ImGui::PushStyleColor( ImGuiCol_Border, getDialogStyle().getBorderColor().getUInt32() );

        ImGui::GetCurrentContext()->DimBgRatio = 1.0f;
        if ( ImGui::BeginPopupModal( OPENCASE_POPUPID, &showDialog_, ImGuiWindowFlags_NoResize ) )
        {
            MR::UI::TestEngine::pushTree( OPENCASE_POPUPID );

            drawDialogHeader_( _tr( OPENCASE_DIALOG_HEADER ), menuScaling );
            drawDialogContent_( windowSize, getDialogStyle().buttonHeight, menuScaling );

            if ( ImGui::IsKeyPressed( ImGuiKey::ImGuiKey_Escape ) )
            {
                showDialog_ = false;
                ImGui::CloseCurrentPopup();
            }
            MR::UI::TestEngine::popTree();
            ImGui::EndPopup();
        }

        ImGui::PopStyleColor();
        ImGui::PopStyleVar( 4 );
    }
}

void OpenCasePlugin::drawDialogHeader_( const std::string& label, const float /*menuScaling*/ )
{
    ImGuiStyle& style = ImGui::GetStyle();

    const auto window = ImGui::GetCurrentWindow();
    // The font comes from the header style the caller holds, see SI::UI::cDialogHeaderStyle
    const auto backupPos = ImGui::GetCursorPos();

    ImGui::PushClipRect(
        { window->Pos.x, window->Pos.y }, { window->Pos.x + window->Size.x, window->Pos.y + window->Size.y }, false );

    ImGui::SetCursorPos( { style.WindowPadding.x, style.FramePadding.y } );
    ImGui::TextUnformatted( label.c_str(), strstr( label.c_str(), "##" ) );

    ImGui::SetCursorPos( backupPos );
    ImGui::PopClipRect();
}

void OpenCasePlugin::drawDialogContent_(
    const ImVec2& windowSizeUnscaled, const float buttonHeight, const float menuScaling )
{
    const ImVec2 windowSize = { windowSizeUnscaled.x * menuScaling, windowSizeUnscaled.y * menuScaling };

    ImGuiStyle& style = ImGui::GetStyle();

    auto defaultFont = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::Default );
    if ( defaultFont )
        ImGui::PushFont( defaultFont, 0.f /*keep current size*/ );

    if ( CaseManagement::isUseCaseManagementServiceCloud() )
    {
        auto headerFont = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::BigSemiBold );
        if ( headerFont )
            ImGui::PushFont( headerFont, 0.f /*keep current size*/ );

        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + style.FramePadding.y );
        ImGui::Text( "%s", _tr( OPENCASE_TEXT_FROM_CLOUD ) );

        if ( headerFont )
            ImGui::PopFont();

        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + style.FramePadding.y );
        ImGui::Text( "%s", _tr( OPENCASE_TEXT_SEARCH ) );

        float framePaddingY = ( buttonHeight * menuScaling - ImGui::GetTextLineHeight() ) / 2.f;
        ImGui::PushStyleVar( ImGuiStyleVar_FramePadding, { style.FramePadding.x, framePaddingY } );

        // measured in the font and padding of a Main button, not in those of the window
        const float labelSizeSearch =
            SI::UI::buttonWidth( SI::UI::ButtonType::Main, _tr( OPENCASE_DIALOG_BTN_SEARCH ) );
        const float labelSizeOpenByCloudId =
            SI::UI::buttonWidth( SI::UI::ButtonType::Main, _tr( OPENCASE_DIALOG_BTN_OPEN_BY_CLOUD_ID ) );
        const float inputHeight = buttonHeight * menuScaling;

        drawSearchInputText_( "##search_cases", searchText_, { 300.f, buttonHeight }, menuScaling );

        const std::string bthSearchName =
            fmt::format( "{}{}", _tr( OPENCASE_DIALOG_BTN_SEARCH ), "[permission_cms_cases_read]" );
        if ( SI::UI::button(
                 SI::UI::ButtonType::Main, bthSearchName.c_str(), { labelSizeSearch, inputHeight },
                 _tr( OPENCASE_DIALOG_TOOLTIP_CASES_FULL_TEXT_SEARCH ) ) )
        {
            getCasesList_( searchText_ );
        }

        ImGui::SameLine();

        const std::string bthOpenName =
            fmt::format( "{}{}", _tr( OPENCASE_DIALOG_BTN_OPEN_BY_CLOUD_ID ), "[permission_cms_cases_read]" );
        // one opening at a time: while a card or a copy is on its way the dialog stays, its buttons say why they wait
        const auto blocked = RibbonOpenCasePlugin::caseOpeningBlockedReason();
        if ( SI::UI::button(
                 SI::UI::ButtonType::Main, bthOpenName.c_str(), { labelSizeOpenByCloudId, inputHeight },
                 _tr( OPENCASE_DIALOG_TOOLTIP_OPEN_CASE_BY_CLOUD_ID_DIRECTLY ), blocked.c_str() ) )
        {
            sGetCaseInfoCheckLocked(
                searchText_, [this]( const MR::Expected<WebServices::CaseDataResult>& caseInfo )
                { openByCard_( caseInfo, /*notifyError=*/false ); } );
        }
        ImGui::PopStyleVar( 1 );

        drawCasesListTable_(
            { windowSizeUnscaled.x,
              isUseCaseStandaloneLocal()
                  ? ImGui::GetContentRegionAvail().y / menuScaling - getDialogStyle().dialogWindowLocalSize().y
                  : ImGui::GetContentRegionAvail().y / menuScaling },
            buttonHeight, menuScaling );
    }

    if ( isUseCaseStandaloneLocal() )
    {
        // separator
        if ( CaseManagement::isUseCaseManagementServiceCloud() )
        {
            ImGui::SetCursorPosY( ImGui::GetCursorPosY() + style.FramePadding.y );

            ImGui::PushStyleColor( ImGuiCol_Separator, ImGui::GetStyle().Colors[ImGuiCol_Border] );
            const auto currentTextAlign = ImGui::GetStyle().SeparatorTextAlign;
            const auto currentTextBorderSize = ImGui::GetStyle().SeparatorTextBorderSize;
            ImGui::GetStyle().SeparatorTextAlign = { 0.5f, 0.5f };
            ImGui::GetStyle().SeparatorTextBorderSize = 1;
            ImGui::SeparatorText( _tr( "OR" ) );
            ImGui::GetStyle().SeparatorTextAlign = currentTextAlign;
            ImGui::GetStyle().SeparatorTextBorderSize = currentTextBorderSize;
            ImGui::PopStyleColor( 1 );
        }

        drawDropLocalCaseArea_( buttonHeight, menuScaling );
    }
    if ( defaultFont )
        ImGui::PopFont();
}

void OpenCasePlugin::drawSearchInputText_(
    const char* label, std::string& str, const ImVec2& size, const float menuScaling )
{
    ImGui::PushID( "searchInputText" );

    const ImVec2 cursorPos = ImGui::GetCursorPos();
    const ImVec2 drawAreaPos = ImGui::GetWindowPos() + cursorPos; // in absolute coordinates

    const auto& style = ImGui::GetStyle();

    ImGui::PushStyleColor( ImGuiCol_FrameBg, SI::UI::styleColor( cSearchInputStyle, ImGuiCol_FrameBg ).getUInt32() );

    // keep the string, not a pointer: _tr hands out c_str() of a temporary that dies with the statement
    const std::string placeholder = s_tr( PLACEHOLDER_OPENCASE_SEARCH );
    const float iconWidth = ImGui::CalcTextSize( "\xef\x80\x82" ).x;

    const float inputHeight = size.y * menuScaling;
    // size.x is a minimum: grow to fit the placeholder, which a translation can make longer
    const float neededWidth =
        ImGui::CalcTextSize( placeholder.c_str() ).x + 3.f * style.FramePadding.x + style.ItemSpacing.x + iconWidth;
    const float width = std::max( size.x, neededWidth / menuScaling );
    ImRect bbox = { drawAreaPos, addVec( drawAreaPos, { width * menuScaling, inputHeight } ) };

    const auto drawList = ImGui::GetWindowDrawList();
    drawList->AddRectFilled( bbox.Min, bbox.Max, ImGui::GetColorU32( ImGuiCol_FrameBg ), style.FrameRounding );
    drawList->AddRect( bbox.Min, bbox.Max, ImGui::GetColorU32( ImGuiCol_Border ), style.FrameRounding );

    const float inputWidth = width * menuScaling - style.FramePadding.x - style.ItemSpacing.x - iconWidth;

    ImGui::SetCursorPos( cursorPos );
    ImGui::SetNextItemWidth( inputWidth );
    ImGui::PushStyleColor( ImGuiCol_FrameBg, MR::Color::transparent().getUInt32() );
    ImGui::PushStyleColor( ImGuiCol_Border, MR::Color::transparent().getUInt32() );
    SI::UI::inputWithMobileKeyboard(
        label, placeholder.c_str(), str, { inputWidth, inputHeight }, 0, s_tr( "Search" ) );

    std::optional<std::string> valueOverride = MR::UI::TestEngine::createValue( label, str );
    if ( valueOverride )
    {
        str = valueOverride.value();
        MR::UI::detail::markItemEdited( ImGui::GetID( label ) );
    }

    std::string disableReason;
    if ( const auto checkReadFromCMSPermission = Permissions::checkPermission( "cms_cases_read" );
         !checkReadFromCMSPermission )
        disableReason = checkReadFromCMSPermission.error();

    ImFont* font = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::Icons );
    if ( font )
        ImGui::PushFont( font, font->LegacySize * 0.7f );

    ImGui::SetCursorPos( ImVec2( cursorPos.x + inputWidth + style.ItemSpacing.x, cursorPos.y + style.FramePadding.y ) );
    if ( disableReason.empty() )
        ImGui::Text( "%s", "\xef\x80\x82" );
    else
        ImGui::TextColored( MR::Color::gray(), "%s", "\xef\x80\x82" );

    if ( font )
    {
        ImGui::PopFont();
    }

    if ( !disableReason.empty() )
        ImGui::BeginDisabled();

    if ( ImGui::IsItemClicked( ImGuiMouseButton_Left ) )
    {
        getCasesList_( searchText_ );
    }

    if ( !disableReason.empty() )
    {
        ImGui::EndDisabled(); // end before the tooltip !!
        ImGuiHelpers::setDisabledTooltipIfHovered( disableReason.c_str() );
    }
    else
    {
        ImGuiHelpers::setEnabledTooltipIfHovered( _tr( OPENCASE_DIALOG_TOOLTIP_CASES_FULL_TEXT_SEARCH ) );
    }

    ImGui::PopStyleColor( 3 );

    ImGui::PopID();

    ImGui::SetCursorPos( { cursorPos.x + width * menuScaling + style.ItemSpacing.x, cursorPos.y } );
}

void OpenCasePlugin::drawCasesListTable_(
    const ImVec2& windowSizeUnscaled, const float buttonHeight, const float menuScaling )
{
    ImGuiStyle& style = ImGui::GetStyle();
    ImVec2 windowSize = {
        windowSizeUnscaled.x * menuScaling - 2.f * style.FramePadding.x, windowSizeUnscaled.y * menuScaling };

    ImGui::PushStyleColor( ImGuiCol_FrameBg, getDialogStyle().getTableBackground().getUInt32() );
    ImGui::PushStyleColor( ImGuiCol_TableBorderStrong, getDialogStyle().getBorderColor().getUInt32() );
    ImGui::PushStyleColor( ImGuiCol_TableBorderLight, getDialogStyle().getBorderColor().getUInt32() );

    ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, { 4 * menuScaling, 1.5f * menuScaling } );

    const float desiredRawHeightWithCellPaddings = buttonHeight * menuScaling + 2.f * style.CellPadding.y;
    const float desiredRawHeightWithoutCellPaddings = buttonHeight * menuScaling;
    // the same for every row: an opening under way that Pull and Refinement wait for
    const auto openingBlocked = RibbonOpenCasePlugin::caseOpeningBlockedReason();

    const auto drawList = ImGui::GetWindowDrawList();
    const ImVec2 cursorPos = ImGui::GetCursorPos();
    {
        const ImVec2 drawAreaPos = ImGui::GetWindowPos() + cursorPos; // in absolute coordinates
        ImRect bbox = { drawAreaPos, addVec( drawAreaPos, { windowSize.x, windowSize.y } ) };
        drawList->AddRectFilled( bbox.Min, bbox.Max, ImGui::GetColorU32( ImGuiCol_FrameBg ), style.FrameRounding );
    }
    ImGui::SetCursorPos( { cursorPos.x + style.FramePadding.x, cursorPos.y + style.FramePadding.y } );

    ImGui::BeginChild(
        "##child_group_cases_list",
        { windowSize.x - 2.f * style.FramePadding.x, windowSize.y - 2.f * style.FramePadding.y },
        ImGuiChildFlags_NavFlattened, ImGuiWindowFlags_NoScrollbar );

    static auto composeName =
        []( const std::optional<std::string>& firstName, const std::optional<std::string>& lastName )
    {
        std::string fullName = firstName ? firstName.value() : "";
        if ( lastName )
            fullName = fullName.empty() ? lastName.value() : fullName + " " + lastName.value();
        return fullName;
    };

    static const auto drawCheckBox = []( float rowHeight, float checkBoxSize, float menuScaling, int num, bool& locked )
    {
        ImGui::BeginDisabled();
        ImGui::TableNextColumn();

        ImGui::SetCursorPosY(
            ImGui::GetCursorPosY() + ( rowHeight - checkBoxSize * menuScaling ) * .5f ); // Adjust for text height
        ImGui::SetCursorPosX(
            ImGui::GetCursorPosX() +
            ( ImGui::GetContentRegionAvail().x - checkBoxSize * menuScaling ) * .5f ); // Adjust for text height

        // The lock of a case that cannot be opened. Its own style holds the one thing that differs from
        // every other checkbox: no padding, since the rows of this table are exactly as tall as their
        // text - see the cell padding worked out above - and a box of the usual size would part them.
        const auto label = fmt::format( "##checkbox{}", num );
        SI::UI::checkbox( label.c_str(), &locked, "OpenCaseLockedCheckbox" );

        ImGui::EndDisabled();
    };

    static const auto drawTextInCell = []( const std::string& text, const bool centerByX = false )
    {
        ImGui::TableNextColumn();
        if ( text.empty() )
            return;

        if ( centerByX )
        {
            const auto width = ImGui::CalcTextSize( text.c_str() ).x;
            ImGui::SetCursorPosX(
                ImGui::GetCursorPosX() + ( ImGui::GetContentRegionAvail().x - width ) * .5f ); // Adjust for text width
        }

        ImGui::Text( "%s", text.c_str() );
    };

    static auto getAvailWidth = []( const float availWidth, const float cellPadding,
                                    const std::vector<float>& fixedWidths, const int countColumns )
    {
        float availRegionX = availWidth;
        for ( size_t index = 0; index < fixedWidths.size(); ++index )
            availRegionX -= fixedWidths[index];
        availRegionX -= countColumns * 2.f * cellPadding;
        return availRegionX;
    };

    const bool showRefinement = bool( onCreateRefinement_ );

    constexpr int countColumns = 10;
    constexpr int countColumnsHeaderTable = countColumns + 3; // all plus Pull, Preview and Refinement
    static const std::array<std::string, countColumnsHeaderTable> headers = {
        s_tr( "Cloud ID" ),
        s_tr( "External ID" ),
        s_tr( "Case Name" ),
        s_tr( "Case Type" ),
        s_tr( "Doctor" ),
        s_tr( "Patient" ),
        s_tr( "Status" ),
        s_tr( "Locked" ),
        s_tr( "Created" ),
        s_tr( "Updated" ),
        " ",
        " ",
        " " };

    const auto widthCaseType = ImGui::CalcTextSize( getCaseTypeTextSample().c_str() ).x;
    const auto widthStatus = ImGui::CalcTextSize( getStatusTextSample().c_str() ).x;
    const float widthCheckBoxLocked = 36.f * menuScaling - 2.f * style.CellPadding.x;
    const auto widthTime = ImGui::CalcTextSize( getTimeTextSample().c_str() ).x;
    const auto widthPull = ImGui::CalcTextSize( _tr( OPENCASE_DIALOG_BTN_PULL ) ).x + 2.f * style.FramePadding.x;
    const auto widthPreview = ImGui::CalcTextSize( _tr( OPENCASE_DIALOG_BTN_PREVIEW ) ).x + 2.f * style.FramePadding.x;
    const auto widthRefinement = refinementButtonWidthPx_();
    const int headerColumns = showRefinement ? countColumnsHeaderTable : countColumnsHeaderTable - 1;
    if ( ImGui::BeginTable( "#cases_list_table_header", headerColumns, ImGuiTableFlags_NoSavedSettings ) )
    {
        std::vector<float> fixedColumns = { widthCaseType, widthStatus, widthCheckBoxLocked, widthTime,
                                            widthTime,     widthPull,   widthPreview };
        if ( showRefinement )
            fixedColumns.push_back( widthRefinement );
        const auto availRegionX = getAvailWidth(
            ImGui::GetContentRegionAvail().x - style.CellPadding.x, style.CellPadding.x, fixedColumns, headerColumns );

        const auto font = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::SemiBold );
        if ( font )
            ImGui::PushFont( font, 0.f /*keep current size*/ );

        const auto widthLocked = ImGui::CalcTextSize( _tr( "Locked" ) ).x;
        const auto spaceForLocked = ( widthLocked - widthCheckBoxLocked ) * .5f;

        // Widths are specified _without_ CellPadding. If you specify a width of 100.0f, the column will be cover
        // (100.0f + Padding * 2.0f)

        const auto widthRegular = availRegionX / ( headerColumns - fixedColumns.size() );
        ImGui::TableSetupColumn( nullptr, ImGuiTableColumnFlags_WidthFixed, widthRegular ); // Cloud id
        ImGui::TableSetupColumn( nullptr, ImGuiTableColumnFlags_WidthFixed, widthRegular ); // ext id
        ImGui::TableSetupColumn( nullptr, ImGuiTableColumnFlags_WidthFixed, widthRegular ); // Case name
        ImGui::TableSetupColumn( nullptr, ImGuiTableColumnFlags_WidthFixed, widthCaseType ); // Case type
        ImGui::TableSetupColumn( nullptr, ImGuiTableColumnFlags_WidthFixed, widthRegular ); // Doctor
        ImGui::TableSetupColumn( nullptr, ImGuiTableColumnFlags_WidthFixed, widthRegular ); // Patient
        ImGui::TableSetupColumn( nullptr, ImGuiTableColumnFlags_WidthFixed, widthStatus - spaceForLocked ); // status
        ImGui::TableSetupColumn( nullptr, ImGuiTableColumnFlags_WidthFixed, widthLocked ); // lock
        ImGui::TableSetupColumn( nullptr, ImGuiTableColumnFlags_WidthFixed, widthTime - spaceForLocked );
        ImGui::TableSetupColumn( nullptr, ImGuiTableColumnFlags_WidthFixed, widthTime );
        ImGui::TableSetupColumn( nullptr, ImGuiTableColumnFlags_WidthFixed, widthPull );
        ImGui::TableSetupColumn( nullptr, ImGuiTableColumnFlags_WidthFixed, widthPreview );
        if ( showRefinement )
            ImGui::TableSetupColumn( nullptr, ImGuiTableColumnFlags_WidthFixed, widthRefinement );

        ImGui::TableNextRow();

        for ( int index = 0; index < headerColumns; ++index )
            drawTextInCell( headers[index], true );

        if ( font )
            ImGui::PopFont();

        ImGui::EndTable();
    }

    if ( ImGui::BeginTable(
             "#cases_list_table_container", 2, ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_ScrollY ) )
    {
        {
            const auto widthButtons = widthPull + widthPreview + widthRefinement;
            const auto countButtons = showRefinement ? 3 : 2;
            const auto availRegionX =
                ImGui::GetContentRegionAvail().x - widthButtons - 2.f * ( countButtons + 1 ) * style.CellPadding.x;

            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, availRegionX );
            ImGui::TableSetupColumn(
                "", ImGuiTableColumnFlags_WidthFixed, widthButtons + countButtons * style.CellPadding.x );
        }

        ImGui::TableNextColumn();

        // calculate cell padding that text align by center of y
        const auto fontSize = ImGui::GetCurrentContext()->FontSize;
        const auto cellPaddingY = ( desiredRawHeightWithCellPaddings - fontSize ) * 0.5f;
        ImGui::PushStyleVar( ImGuiStyleVar_CellPadding, { style.CellPadding.x, cellPaddingY } );

        if ( ImGui::BeginTable(
                 "#cases_list_table", countColumns,
                 ImGuiTableFlags_NoSavedSettings | ImGuiTableFlags_Borders | ImGuiTableFlags_Resizable ) )
        {
            const std::vector<float> fixedColumns = { { widthStatus, widthCheckBoxLocked, widthTime, widthTime } };
            const auto availRegionX =
                getAvailWidth( ImGui::GetContentRegionAvail().x, style.CellPadding.x, fixedColumns, countColumns );

            const auto widthRegular = availRegionX / ( countColumns - fixedColumns.size() );
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthStretch, widthRegular ); // Cloud id
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthStretch, widthRegular ); // Ext id
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthStretch, widthRegular ); // Case name
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthStretch, widthCaseType ); // Case type
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthStretch, widthRegular ); // Doctor
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthStretch, widthRegular ); // Patient
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthStretch, widthStatus ); // status
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, widthCheckBoxLocked ); // lock
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthStretch, widthTime );
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthStretch, widthTime );

            int num = 0;
            for ( const auto& desc : casesList_ )
            {
                ++num;

                ImGui::TableNextRow();
                // a row is a cell standing on the plate of the table, outlined by the table itself
                ImGui::TableSetBgColor(
                    ImGuiTableBgTarget_RowBg0, OpenCaseDialogStyle::getTableRowColor().getUInt32() );

                drawTextInCell( desc.code, true );
                drawTextInCell( desc.externalId.value_or( "" ) );
                drawTextInCell( desc.caseName.value_or( "" ) );

                std::string caseType = desc.caseType.value_or( "" );
                if ( !caseType.empty() )
                {
                    const auto builtInType = Utils::getCaseTypeByString( caseType );
                    if ( builtInType )
                        caseType = Utils::getStringByCaseTypeUpper( builtInType.value() );
                }

                drawTextInCell( caseType );

                const std::string doctorName = composeName( desc.doctorFirstName, desc.doctorLastName );
                drawTextInCell( doctorName );

                const std::string patientName = composeName( desc.patientFirstName, desc.patientLastName );
                drawTextInCell( patientName );

                drawTextInCell(
                    sIsNewCase( desc.status ) ? CaseManagement::getCaseStatusAsString( CaseManagement::CaseStatus::NEW )
                                              : desc.status.value_or( "" ) );
                bool isLocked = sIsCaseLockedByAnotherUser( desc ) || sIsCaseLockedByCurrentUser( desc );
                drawCheckBox( fontSize, 12.f, menuScaling, num, isLocked );
                drawTextInCell( getTimeText( desc.createdAt.value_or( "" ) ), true );
                drawTextInCell( getTimeText( desc.updatedAt.value_or( "" ) ), true );
            }
            ImGui::EndTable();
        }

        ImGui::PopStyleVar( 1 );

        ImGui::TableNextColumn();
        if ( ImGui::BeginTable( "#cases_list_table_buttons", showRefinement ? 3 : 2, ImGuiTableFlags_NoSavedSettings ) )
        {
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, widthPull );
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, widthPreview );
            if ( showRefinement )
                ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, widthRefinement );

            int num = 0;
            for ( const auto& desc : casesList_ )
            {
                ++num;

                ImGui::TableNextRow();

                // button open
                {
                    ImGui::TableNextColumn();

                    std::string disableReason;
                    std::string tooltip;

                    if ( sIsCaseLockedByAnotherUser( desc ) )
                    {
                        if ( Application::isDoctorViewer() ) // we allow open case in read-only mode in viewer
                            tooltip = s_tr( CASE_ALREADY_LOCKED_BY_ANOTHER_USER );
                        else
                            disableReason = s_tr( CASE_ALREADY_LOCKED_BY_ANOTHER_USER );
                    }
                    else if ( sIsCaseLockedByCurrentUser( desc ) )
                        tooltip = s_tr( CASE_ALREADY_LOCKED_BY_CURRENT_USER );
                    // an opening under way - a card or a copy on its way - waits for its answer
                    if ( disableReason.empty() )
                        disableReason = openingBlocked;

                    const std::string bthOpenName =
                        fmt::format( "{}##{}{}", _tr( OPENCASE_DIALOG_BTN_PULL ), num, "[permission_cms_cases_read]" );
                    if ( SI::UI::button(
                             SI::UI::ButtonType::Main, bthOpenName.c_str(),
                             { widthPull, desiredRawHeightWithoutCellPaddings }, tooltip.c_str(),
                             disableReason.c_str() ) )
                    {
                        if ( sIsNewCase( desc.status ) )
                            createCaseFile_( desc );
                        else
                            downloadCaseFile_( desc );
                    }
                }

                // button preview
                {
                    ImGui::TableNextColumn();

                    const std::string btnNamePreview = fmt::format( "{}##{}", _tr( OPENCASE_DIALOG_BTN_PREVIEW ), num );
                    if ( SI::UI::button(
                             SI::UI::ButtonType::Standard, btnNamePreview.c_str(),
                             { widthPreview, desiredRawHeightWithoutCellPaddings },
                             _tr( TOOLTIP_OPEN_CASE_ON_CMS_PORTAL ) ) )
                    {
                        MR::OpenLink( CaseManagement::casePortalUrl( desc.code ).c_str() );
                    }
                }

                // button refinement
                if ( showRefinement )
                {
                    ImGui::TableNextColumn();

                    const auto supported = CaseManagement::checkCaseSupportRefinement( desc, Application::type() );
                    // a refinement opens a case too: it waits for an opening under way, as Pull does
                    const std::string disableReason = supported ? openingBlocked : supported.error();
                    const std::string btnNameRefinement = fmt::format( "{}##{}", _tr( "Refinement" ), num );
                    if ( SI::UI::button(
                             SI::UI::ButtonType::Standard, btnNameRefinement.c_str(),
                             { widthRefinement, desiredRawHeightWithoutCellPaddings }, _tr( "Create Refinement" ),
                             disableReason.c_str() ) )
                    {
                        // close this modal first and open the next one a frame later: a modal opened while
                        // this popup is still on the stack does not show up
                        showDialog_ = false;
                        ImGui::CloseCurrentPopup();
                        MR::CommandLoop::appendCommand( [this, desc]() { onCreateRefinement_( desc ); } );
                    }
                }
            }
            ImGui::EndTable();
        }
        ImGui::EndTable();
    }
    ImGui::EndChild();

    ImGui::PopStyleVar( 1 );
    ImGui::PopStyleColor( 3 );
}

void OpenCasePlugin::drawDropLocalCaseArea_( const float buttonHeight, const float menuScaling )
{
    ImGuiStyle& style = ImGui::GetStyle();

    const auto cursorPos = ImGui::GetCursorPos();
    const auto dropAreaStart = ImGui::GetWindowPos() + cursorPos;
    const ImRect bb( dropAreaStart, addVec( dropAreaStart, ImGui::GetContentRegionAvail() ) );

    const bool selected = !pathToLocalFile_.empty();

    bool hoveredByDrag = false;
    const auto dragPos = dragPos_ + MR::ImGuiMV::GetMainViewportShift();
    if ( dragActive_ && bb.Contains( dragPos ) )
        hoveredByDrag = true;

    // The zone is drawn as the one of the new case screen: the ground it stands on says whether a file
    // is in it, and the dashed outline stays through every state.
    const auto borderColor = MR::Color( style.Colors[ImGuiCol_Border] ).getUInt32();
    const unsigned int areaBackgroundColor = hoveredByDrag ? borderColor
        : selected                                         ? getDialogStyle().getSelectedDropAreaColor().getUInt32()
                                                           : getDialogStyle().getBackgroundDropAreaColor().getUInt32();

    ImGuiWindow* window = ImGui::GetCurrentWindow();
    const auto drawList = window->DrawList;
    const float rounding = getDialogStyle().getDialogCornerRadius();
    drawList->AddRectFilled( bb.Min, bb.Max, areaBackgroundColor, rounding, ImDrawFlags_RoundCornersAll );

    const float scale = MR::UI::scale();
    SI::UI::drawDashedRoundedRect(
        drawList, { bb.Min.x + 1.f, bb.Min.y + 1.f }, { bb.Max.x - 1.f, bb.Max.y - 1.f }, borderColor, rounding,
        1.2f * scale, 5.f * scale, 4.f * scale );

    // draw close button
    if ( selected )
    {
        float textRowOffset = scaleScreenPoint( 10.f );
        ImVec2 closeButtonPos = {
            dropAreaStart.x + bb.GetWidth() - textRowOffset * 2.5f, dropAreaStart.y + textRowOffset };
        ImVec2 closeButtonArea = { ImGui::GetFontSize(), ImGui::GetFontSize() }; // no sense to have exact size

        ImGui::SetNextWindowSize( closeButtonArea );
        ImGui::SetNextWindowSizeConstraints( closeButtonArea, ImVec2( -1, -1 ) );
        ImGui::SetNextWindowBgAlpha( 0.f );
        ImGui::SetNextWindowPos( closeButtonPos, ImGuiCond_Always );

        std::string closeButtonAreaWindowsID = "OpenCasePlugin##DropAreaCloseChild";

        ImGui::BeginChild( "OpenCasePlugin##DropAreaCloseChild", closeButtonArea, false, ImGuiWindowFlags_NoScrollbar );
        const ImGuiID id = window->GetID( "##openCaseCloseButton" );
        if ( ImGui::CloseButton( id, addVec( closeButtonPos, { 0, 0 } ) ) )
        {
            pathToLocalFile_.clear();
        }
        ImGui::EndChild();
    }
    // set cursor pos from backup
    ImGui::SetCursorPos( cursorPos );
    {
        auto headerFont = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::BigSemiBold );
        if ( headerFont )
            ImGui::PushFont( headerFont, 0.f /*keep current size*/ );

        const auto sizeText = ImGui::CalcTextSize( _tr( OPENCASE_TEXT_FROM_DESKTOP ) );

        ImGui::SetCursorPosX( ImGui::GetCursorPosX() + ( ImGui::GetContentRegionAvail().x - sizeText.x ) * 0.5f );
        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + style.FramePadding.y );
        ImGui::Text( "%s", _tr( OPENCASE_TEXT_FROM_DESKTOP ) );

        if ( headerFont )
            ImGui::PopFont();
    }
    {
        auto headerFont = MR::RibbonFontManager::getFontByTypeStatic( MR::RibbonFontManager::FontType::Big );
        if ( headerFont )
            ImGui::PushFont( headerFont, 0.f /*keep current size*/ );

        const auto text = pathToLocalFile_.empty() ? s_tr( OPENCASE_DIALOG_DROP_AREA_DROP_FILES_TO_OPEN_IT )
                                                   : MR::utf8string( pathToLocalFile_.filename() );
        const auto sizeText = ImGui::CalcTextSize( text.c_str() );

        ImGui::SetCursorPosX( ImGui::GetCursorPosX() + ( ImGui::GetContentRegionAvail().x - sizeText.x ) * 0.5f );
        ImGui::SetCursorPosY( ImGui::GetCursorPosY() + style.FramePadding.y );
        ImGui::Text( "%s", text.c_str() );

        if ( headerFont )
            ImGui::PopFont();
    }

    auto withStyle = HelpersUI::WithStyle( "NewCaseCustomAreasStyle" );

    const ImVec2 buttonAttachSize = {
        getDialogStyle().getAttachmentButtonSize().x * menuScaling,
        getDialogStyle().getAttachmentButtonSize().y * menuScaling };
    ImGui::SetCursorPosX( ImGui::GetCursorPosX() + ( ImGui::GetContentRegionAvail().x - buttonAttachSize.x ) * 0.5f );

    const float attachIconSide = std::round( 16.f * menuScaling );
    if ( ImGuiHelpers::buttonIconicSvg(
             SI::UI::cAttachIcon, { attachIconSide, attachIconSide }, _tr( "Choose file" ),
             { buttonAttachSize.x, buttonAttachSize.y } ) )
    {
        showOpenCaseLocalDialog_( false );
    }

    const ImVec2 btnOpenLocalSize = { 48.f * menuScaling, buttonHeight * menuScaling };
    ImGui::SetCursorPosX( ImGui::GetCursorPosX() + ( ImGui::GetContentRegionAvail().x - btnOpenLocalSize.x ) * 0.5f );

    std::string disableReason = pathToLocalFile_.empty() ? s_tr( "No file selected" ) : "";
    if ( disableReason.empty() )
        disableReason = RibbonOpenCasePlugin::caseOpeningBlockedReason();
    if ( SI::UI::button(
             SI::UI::ButtonType::Main, _tr( OPENCASE_DIALOG_BTN_OPEN_LOCAL ), btnOpenLocalSize, nullptr,
             disableReason.c_str() ) )
    {
        showDialog_ = false;
        openCaseLocal_( pathToLocalFile_ );
    }
}

void OpenCasePlugin::openCaseLocal_( const std::filesystem::path& path )
{
    const auto callbackSuccess = [path]()
    {
        LastFolderHelper::setLastFolder( KEY_LAST_CASE_ZIP, path.parent_path() );
    };
    const auto callbackError = [this]( const std::string& error )
    {
        MR::pushNotification( { .text = error, .type = MR::NotificationType::Error } );
        error_ = error;
    };
    CaseManagement::openCaseLocalWithProgress( path, callbackSuccess, callbackError );
}

void OpenCasePlugin::showOpenCaseLocalDialog_( const bool loadFile )
{
    const auto open = [this, loadFile]( const std::filesystem::path& path )
    {
        if ( path.empty() )
            return;

        pathToLocalFile_ = path;
        if ( loadFile )
        {
            showDialog_ = false;
            openCaseLocal_( path );
        }
    };

    MR::FileParameters params;
    params.filters.push_back( { s_tr( "ZIP File" ), "*.zip" } );
    params.baseFolder = LastFolderHelper::getLastFolder( KEY_LAST_CASE_ZIP );
    MR::openFileDialogAsync( open, params );
}

void OpenCasePlugin::getCasesList_( const std::string& searchText )
{
    if ( const auto checkReadFromCMSPermission = Permissions::checkPermission( "cms_cases_read" );
         !checkReadFromCMSPermission )
    {
        error_ = checkReadFromCMSPermission.error();
    }
    else
    {
        // return cases only for current account
        const auto& accountUid = WebServices::WebAuthorization::instance().getCredentials().permissions.accountUid;
        auto resSearch = WebServices::getCasesList( searchText, accountUid, 15 );
        if ( !resSearch )
        {
            error_ = resSearch.error();
        }
        else if ( resSearch.value().empty() )
        {
            error_ = s_tr( "No cases found" );
        }
        else
        {
            casesList_ = std::move( resSearch.value() );
        }
    }
    if ( !error_.empty() )
        Logs::error( "{}", error_ );
}

void OpenCasePlugin::openOrOfferBackup_( const WebServices::CaseDataResult& desc, std::function<void()> open )
{
    // the dialog stays till the answer, which in wasm comes later, with its buttons waiting for it: the click is seen
    // to have done something, and a second one cannot open a case once more
    AutosavePlugin::getBackupData(
        desc.code, {},
        [this, desc, open = std::move( open )]( const AutosavePlugin::BackupData& backup )
        {
            // in wasm the answer comes from a promise between frames: a frame is asked for, what follows is drawn
            sDrawAnswer();
            showDialog_ = false;
            // not opened twice: two windows would write one copy of the case and save over each other's work
            if ( backup.openElsewhere )
            {
                error_ = fmt::format( f_tr( CASE_IS_OPEN_ELSEWHERE_FMT ), desc.code );
                Logs::warn(
                    "Case {} is not opened. {}", desc.code, fmt::format( CASE_IS_OPEN_ELSEWHERE_FMT, desc.code ) );
                // what the link asked for besides the case - a setup, a copy of one - is not left for the next case;
                // a link that came while the copy was looked for is its own, and keeps its turn
                if ( !sLinkWaits() )
                    CaseManagement::clearOpenCaseRequest();
                return;
            }
            // an offer of this copy already on screen - the start's, for the case a link now asks for - decides it:
            // a second one would be dropped by the queue of dialogs, and the rest of the request waits for that choice
            if ( backup.alreadyInHand )
            {
                Logs::info( "Case {}: its autosave backup is offered already", desc.code );
                return;
            }
            if ( backup.newerFormat )
                Logs::warn(
                    "Autosave backup of case {} is of a newer build and is not offered: the case opens from the cloud",
                    desc.code );
            if ( backup.folder.empty() || backup.newerFormat )
            {
                // the opening is marked under way at once, with the lock taken for it, so nothing starts another
                // meanwhile; the case opens in a frame of the main loop, not inside the promise that answered
                AutosavePlugin::holdForOpening( backup.lock, backup.folder );
                MR::CommandLoop::appendCommand( open );
                return;
            }
            offerBackup_( desc, backup, std::move( open ) );
        } );
}

void OpenCasePlugin::offerBackup_(
    const WebServices::CaseDataResult& desc, const AutosavePlugin::BackupData& backup, std::function<void()> open )
{
    // a local case has no file in the cloud to set beside the copy
    if ( backup.local )
    {
        showBackupOffer_( desc, backup, std::move( open ), std::nullopt );
        return;
    }
    // the time the case was saved in the cloud is its file's: the card's moves with every lock
    sGetCaseFileTimeInBackground(
        desc.code, [this, desc, backup, open = std::move( open )]( const std::optional<std::string>& cloudSavedAt )
        { showBackupOffer_( desc, backup, open, cloudSavedAt ); } );
}

void OpenCasePlugin::showBackupOffer_(
    const WebServices::CaseDataResult& desc, const AutosavePlugin::BackupData& backup, std::function<void()> open,
    const std::optional<std::string>& cloudSavedAt )
{
    // the code says which case, the name of the copy what the user knows it by; a local case's name is its key
    const auto caseLabel = backup.caseName.empty() || backup.caseName == desc.code
        ? desc.code
        : fmt::format( "{} ({})", desc.code, backup.caseName );
    std::vector<std::string> texts;
    const auto copySaved = sIsoSeconds( backup.savedAt );
    if ( copySaved.empty() )
        texts.push_back( fmt::format( f_tr( BACKUP_CHOICE_COPY_FMT ), caseLabel ) );
    else
        texts.push_back(
            fmt::format(
                f_tr( BACKUP_CHOICE_COPY_FROM_FMT ), caseLabel,
                Utils::Strings::iso8601UtcToLocalTime( backup.savedAt ) ) );
    // named: sIsoSeconds gives a view into it, which a temporary would leave dangling
    const auto cloudTime = cloudSavedAt.value_or( std::string{} );
    // no file at all: a NEW case left before its first save, and the cloud has nothing of the work
    if ( cloudSavedAt && cloudSavedAt->empty() )
        texts.push_back( s_tr( BACKUP_CHOICE_NOT_IN_CLOUD ) );
    else if ( const auto serverSaved = sIsoSeconds( cloudTime ); !serverSaved.empty() && !copySaved.empty() )
        texts.push_back(
            fmt::format(
                f_tr( serverSaved > copySaved ? BACKUP_CHOICE_SERVER_NEWER_FMT : BACKUP_CHOICE_SERVER_OLDER_FMT ),
                Utils::Strings::iso8601UtcToLocalTime( *cloudSavedAt ) ) );
    texts.push_back( s_tr( open ? BACKUP_CHOICE_QUESTION : BACKUP_CHOICE_DISCARD_QUESTION ) );
    Logs::info(
        "Case {} has an autosave copy written {}; its file in the cloud {}", desc.code, backup.savedAt,
        !cloudSavedAt               ? "unknown"
            : cloudSavedAt->empty() ? "is missing"
                                    : *cloudSavedAt );

    // the offer counts as an opening under way till its dialog goes: nothing else opens a case meanwhile. One never
    // answered - its dialog dropped by the queue unseen: the copy waits for another time, and nothing the link asked
    // for is left for the next case
    const auto offer = std::make_shared<OfferOnScreen>(
        [folder = backup.folder, code = desc.code]()
        {
            Logs::warn( "Case {}: the offer of its autosave backup is not answered", code );
            AutosavePlugin::setBackupAside( folder );
            // a link that came while the offer waited is its own, and keeps its turn
            if ( !sLinkWaits() )
                CaseManagement::clearOpenCaseRequest();
        } );
    HelpersUI::ImGuiShowModalDialog(
        { .dialogType = HelpersUI::ModalDialogType::YesNo,
          .name = s_tr( BACKUP_CHOICE_HEADER ),
          .texts = std::move( texts ),
          .okYesCallback =
              [this, offer, folder = backup.folder, code = desc.code,
               card = backup.local ? std::optional<WebServices::CaseDataResult>{} : std::optional( desc ),
               lock = backup.lock, open]()
          {
              offer->answered = true;
              if ( refuseOverOpenCase_( code ) )
              {
                  AutosavePlugin::setBackupAside( folder );
                  return;
              }
              AutosavePlugin::holdForOpening( lock, folder );
              // the copy of a setup the link asks for is made in the restored case, as in an opened one
              const auto cloneAfterOpen = card ? sTakeCloneAfterOpen() : CaseManagement::CloneAfterOpen{};
              AutosavePlugin::restoreBackup(
                  folder, card, cloneAfterOpen,
                  [this, code, cloneAfterOpen,
                   open]( const MR::Expected<std::string, CaseManagement::RestoreFromBackupError>& restored )
                  {
                      if ( restored )
                      {
                          // the warnings of the restore - locked by this user already, revisions or statuses that did
                          // not come - are told as an opened case tells them: a notification and the warning dialog
                          if ( !restored->empty() )
                              MR::pushNotification( { .text = *restored, .type = MR::NotificationType::Warning } );
                          // the setup the link asks for, as an opened case shows it; then the request is done with.
                          // A link that came meanwhile is its own: its turn shows its setup, or refuses over this case
                          warning_ = *restored;
                          if ( !sLinkWaits() )
                          {
                              if ( sOpenTargetSetup() )
                                  warning_ = s_tr( SETUP_NOT_AVAILABLE );
                              CaseManagement::clearOpenCaseRequest();
                          }
                          // the opening is over only now: a link waits till the setup is shown
                          AutosavePlugin::releaseChosenBackup();
                          // one text for both: the notification stays in the history, the dialog says it at once
                          Logs::info( "{}", fmt::format( BACKUP_RESTORED_FMT, code ) );
                          const auto text = fmt::format( f_tr( BACKUP_RESTORED_FMT ), code );
                          MR::pushNotification( { .text = text, .type = MR::NotificationType::Info } );
                          HelpersUI::ImGuiShowModalDialog(
                              { .dialogType = HelpersUI::ModalDialogType::Ok,
                                .name = s_tr( BACKUP_RESTORE_HEADER ),
                                .texts = { text } } );
                          return;
                      }
                      if ( !restored.error().copyUnreadable )
                      {
                          // the case was not locked - another user has it, or the cloud is out of reach: the copy
                          // stays, and nothing is opened
                          error_ = restored.error().error;
                          MR::pushNotification( { .text = error_, .type = MR::NotificationType::Error } );
                          AutosavePlugin::releaseChosenBackup();
                          // what the link asked for besides the case is not left for the next case opened; a link
                          // that came during the restore is its own, and keeps its turn
                          if ( !sLinkWaits() )
                              CaseManagement::clearOpenCaseRequest();
                          return;
                      }
                      // the copy could not be read and is gone: the case is still wanted, so the cloud one opens, and
                      // says so once it is open; with no cloud case the error is all there is to tell
                      if ( !open )
                      {
                          MR::pushNotification(
                              { .text = restored.error().error, .type = MR::NotificationType::Error } );
                          AutosavePlugin::releaseChosenBackup();
                          return;
                      }
                      restoreFailedCode_ = code;
                      // the copy of a setup the link asks for was not made: the cloud case makes it
                      sReturnCloneAfterOpen( cloneAfterOpen );
                      open();
                  } );
          },
          .noCallback =
              [this, offer, folder = backup.folder, code = desc.code, lock = backup.lock, open]()
          {
              offer->answered = true;
              if ( open && refuseOverOpenCase_( code ) )
              {
                  AutosavePlugin::setBackupAside( folder );
                  return;
              }
              AutosavePlugin::deleteBackup( folder );
              if ( !open )
                  return;
              // the cloud case writes its copy where the deleted one was
              AutosavePlugin::holdForOpening( lock, folder );
              open();
          },
          .yesButtonName = s_tr( BACKUP_CHOICE_RESTORE ),
          .noButtonName = s_tr( open ? BACKUP_CHOICE_CLOUD : BACKUP_CHOICE_DISCARD ),
          .closeByEsc = false } );
}

void OpenCasePlugin::offerToSwitchCase_( const std::string& code, const std::string& name )
{
    const auto openName = sOpenCaseName();
    Logs::info( "Case {} \"{}\" from the link: case \"{}\" is open, the user is asked", code, name, openName );
    // the link waits for the choice, as for the offer of a copy. A dialog the queue drops keeps the open case - but as
    // the application ends, when the plugin is going and nothing is to be done
    const auto offer = std::make_shared<OfferOnScreen>(
        [this, code]()
        {
            if ( !Threading::stopRequested() )
                keepOpenCase_( code );
        } );
    const auto keep = [this, offer, code]()
    {
        offer->answered = true;
        keepOpenCase_( code );
    };
    // keeping is yes, drawn first as in the design: Enter, like Esc, loses nothing
    HelpersUI::ImGuiShowModalDialog(
        { .dialogType = HelpersUI::ModalDialogType::YesNo,
          .name = s_tr( ANOTHER_CASE_OPEN_HEADER ),
          .texts = { fmt::format( f_tr( ANOTHER_CASE_OPEN_FMT ), openName, name ) },
          .okYesCallback = keep,
          .noCallback =
              [this, offer]()
          {
              offer->answered = true;
              saveAndSwitchCase_();
          },
          .cancelCallback = keep,
          .yesButtonName = fmt::format( f_tr( KEEP_WORKING_FMT ), openName ),
          .noButtonName = fmt::format( f_tr( SAVE_AND_OPEN_FMT ), name ),
          .yesButtonType = SI::UI::ButtonType::Destructive } );
}

void OpenCasePlugin::keepOpenCase_( const std::string& code )
{
    Logs::info( "Case {} stays open, the link to case {} is dropped", sOpenCaseName(), code );
    // only that link: one that came meanwhile is its own, and is asked about in its turn
    CaseManagement::updateOpenCaseRequest(
        [&code]( CaseManagement::OpenCaseRequest& request )
        {
            if ( request.caseCode == code )
                request = {};
        } );
}

void OpenCasePlugin::saveAndSwitchCase_()
{
    takeLinkForSwitch_();
    // as the Save of Close Case: the plugins let go first, so the previews of all setups lose nothing
    CaseManagement::disablePluginsSaveAndCloseCaseWithProgress(
        [this]() { openSwitchedLink_(); }, [this]( const std::string& ) { dropSwitchedLink_( "is not saved" ); },
        // what the save asks of the case and its tools, once the tools are let go; told as a save that failed
        [this]()
        {
            constexpr bool runDataModelCheckers = true;
            if ( const auto check = PluginsManager::checkSaveAvailable( runDataModelCheckers ); !check )
            {
                CaseManagement::showSaveError( check.error() );
                dropSwitchedLink_( "cannot be saved" );
                return false;
            }
            switchUnderWay_ = true;
            return true;
        } );
}

void OpenCasePlugin::closeAndSwitchCase_()
{
    Logs::info(
        "Case {} has no unsaved changes: it is closed, case {} from the link opens", sOpenCaseName(),
        CaseManagement::getOpenCaseRequest().caseCode );
    takeLinkForSwitch_();
    // as the Don't save of Close Case
    CaseManagement::disablePluginsAndCloseCaseWithProgress(
        [this]() { openSwitchedLink_(); }, [this]() { switchUnderWay_ = true; } );
}

void OpenCasePlugin::takeLinkForSwitch_()
{
    switchLink_ = CaseManagement::getOpenCaseRequest();
    CaseManagement::clearOpenCaseRequest();
}

void OpenCasePlugin::openSwitchedLink_()
{
    switchUnderWay_ = false;
    // closing the open case dropped the request with it (CaseClosed): the link's is given back, the usual way opens it
    if ( !switchLink_ )
        return;
    Logs::info( "The open case is closed, case {} from the link opens", switchLink_->caseCode );
    CaseManagement::setOpenCaseRequest( *std::exchange( switchLink_, std::nullopt ) );
}

void OpenCasePlugin::dropSwitchedLink_( const char* why )
{
    switchUnderWay_ = false;
    // the link that waited may be one that came during the save, in place of the one the user chose
    Logs::warn(
        "Case {} {}: it stays open, the link to case {} is dropped", sOpenCaseName(), why,
        switchLink_ ? switchLink_->caseCode : std::string() );
    switchLink_.reset();
}

bool OpenCasePlugin::refuseOverOpenCase_( const std::string& code )
{
    if ( !DataModel::isCaseOpened() )
        return false;
    // a case opened while the choice was on screen - by a link - stays; the copy waits for its case to be opened
    const auto openCaseId = sOpenCaseId();
    warning_ = fmt::format( f_tr( CASE_IS_OPEN_FMT ), openCaseId );
    Logs::warn( "Case {} is not opened. {}", code, fmt::format( CASE_IS_OPEN_FMT, openCaseId ) );
    CaseManagement::clearOpenCaseRequest();
    return true;
}

void OpenCasePlugin::tellRestoreFailed_()
{
    const auto code = std::exchange( restoreFailedCode_, {} );
    if ( code.empty() )
        return;
    Logs::warn( "{}", fmt::format( BACKUP_RESTORE_FAILED_FMT, code ) );
    const auto text = fmt::format( f_tr( BACKUP_RESTORE_FAILED_FMT ), code );
    MR::pushNotification( { .text = text, .type = MR::NotificationType::Warning } );
    HelpersUI::ImGuiShowModalDialog(
        { .dialogType = HelpersUI::ModalDialogType::Warning,
          .name = s_tr( BACKUP_RESTORE_HEADER ),
          .texts = { text } } );
}

void OpenCasePlugin::offerStartupBackup_( std::vector<std::filesystem::path> skipped )
{
    // an error of the restore is closed into nothing: the user asked for no Open Case dialog
    showDialogAfterError_ = false;
    AutosavePlugin::getBackupData(
        {}, skipped,
        [this, skipped]( const AutosavePlugin::BackupData& backup )
        {
            // in wasm the answer comes from a promise between frames: a frame is asked for, the dialog is drawn
            sDrawAnswer();
            if ( backup.folder.empty() )
                return;
            Logs::info( "Autosave backup found: {}", PathUtils::pathToString( backup.folder ) );
            if ( backup.local )
            {
                // no cloud case to open instead: the copy is restored or discarded
                WebServices::CaseDataResult desc;
                desc.code = backup.caseId;
                offerBackup_( desc, backup, {} );
                return;
            }
            // the cloud's time of the case, to set beside the copy's, and the way to open it instead
            sGetCaseInfoInBackground(
                backup.caseId,
                [this, backup, skipped]( const MR::Expected<WebServices::CaseDataResult>& caseInfo )
                {
                    // a copy set aside does not stand in the way of the others: the next newest one is looked for
                    auto offerNext = [this, &backup, skipped]() mutable
                    {
                        AutosavePlugin::setBackupAside( backup.folder );
                        skipped.push_back( backup.folder );
                        offerStartupBackup_( std::move( skipped ) );
                    };
                    if ( !caseInfo )
                    {
                        // the cloud out of reach: the copy waits for the next start, or for its case to be opened
                        Logs::warn( "Autosave backup of case {} is not offered: {}", backup.caseId, caseInfo.error() );
                        offerNext();
                        return;
                    }
                    if ( sIsLockedByAnotherForUs( *caseInfo ) )
                    {
                        // someone else works on the case now: the copy waits, as it may hold work that never reached
                        // the cloud, and the user is told of it - nothing else would show it is there
                        Logs::warn(
                            "Case {} is locked by another user: its autosave backup {} is kept till the case is free",
                            backup.caseId, PathUtils::pathToString( backup.folder ) );
                        const auto text =
                            fmt::format( f_tr( CASE_ALREADY_LOCKED_BY_ANOTHER_USER_FMT ), backup.caseId ) + " " +
                            s_tr( BACKUP_KEPT_WHILE_LOCKED );
                        MR::pushNotification( { .text = text, .type = MR::NotificationType::Warning } );
                        // queued: one dialog for each copy kept so, not the last one only
                        HelpersUI::ImGuiShowModalDialog(
                            { .dialogType = HelpersUI::ModalDialogType::Warning,
                              .name = s_tr( BACKUP_CHOICE_HEADER ),
                              .texts = { text } } );
                        offerNext();
                        return;
                    }
                    offerBackup_( *caseInfo, backup, openerOf_( *caseInfo ) );
                } );
        } );
}

std::function<void()> OpenCasePlugin::openerOf_( const WebServices::CaseDataResult& desc )
{
    if ( !sIsNewCase( desc.status ) )
        return [this, desc]()
        {
            openCaseFromServer_( desc );
        };
#ifndef VIEWER_ONLY
    return [this, desc]()
    {
        openNewCaseFromServer_( desc );
    };
#else
    // a viewer makes no case of the scans of a NEW one
    return {};
#endif
}

void OpenCasePlugin::openByCard_( const MR::Expected<WebServices::CaseDataResult>& caseInfo, const bool notifyError )
{
    if ( !caseInfo )
        error_ = caseInfo.error();
    else if ( auto open = openerOf_( *caseInfo ) )
        openOrOfferBackup_( *caseInfo, std::move( open ) );
    else
        error_ = fmt::format(
            f_tr( "Case status is {}" ), CaseManagement::getCaseStatusAsString( CaseManagement::CaseStatus::NEW ) );
    // the link's errors stay in the history of notifications, and what else it asked for is not left for the next case
    // opened - unless another link came while the card was fetched: that one is its own, and keeps its turn; the
    // dialog's are drawn in it
    if ( notifyError && !error_.empty() )
    {
        MR::pushNotification( { .text = error_, .type = MR::NotificationType::Error } );
        if ( !sLinkWaits() )
            CaseManagement::clearOpenCaseRequest();
    }
}

void OpenCasePlugin::downloadCaseFile_( const WebServices::CaseDataResult& desc )
{
    openOrOfferBackup_( desc, [this, desc]() { openCaseFromServer_( desc ); } );
}

void OpenCasePlugin::openCaseFromServer_( const WebServices::CaseDataResult& desc )
{
    showDialog_ = false;

    // the case status and the rest of the card are refreshed from desc inside openCaseFromServerSync
    const auto callbackSuccess = [this]( const std::string& warning )
    {
        // a link that came meanwhile is its own: its turn shows its setup, or refuses over this case
        const bool requestedForbidden = !sLinkWaits() && sOpenTargetSetup();
        // the opening is over only now: a link waits till the setup is shown
        AutosavePlugin::releaseChosenBackup();

        if ( !warning.empty() )
            MR::pushNotification( { .text = warning, .type = MR::NotificationType::Warning } );

        // Restriction warning trumps the generic one so the doctor sees the swap was deliberate.
        if ( requestedForbidden )
            warning_ = s_tr( SETUP_NOT_AVAILABLE );
        else
            warning_ = warning;
        casesList_.clear();
        tellRestoreFailed_();
    };
    const auto callbackError = [this]( const std::string& error )
    {
        MR::pushNotification( { .text = error, .type = MR::NotificationType::Error } );
        error_ = error;
        restoreFailedCode_.clear();
        // the case did not open: the lock taken when it was chosen is let go
        AutosavePlugin::releaseChosenBackup();
    };
    CaseManagement::OpenCaseFromServerParams params;
    params.desc = desc;
    params.previewFile = Application::isDoctorViewer();
    params.ignoreLock = Application::isDoctorViewer();
    // The copy the url asked for is made down where the revisions of other people are merged in, so that one
    // save carries both and nobody sees the case without it. Showing it is ours
    params.cloneAfterOpen = sTakeCloneAfterOpen();
    // what was fetched ahead for the link's case serves this opening once
    CaseManagement::openCaseFromServerWithProgress(
        params, takeCasePrefetch_( desc.code ), callbackSuccess, callbackError );
}

void OpenCasePlugin::createCaseFile_( const WebServices::CaseDataResult& desc )
{
    openOrOfferBackup_( desc, [this, desc]() { openNewCaseFromServer_( desc ); } );
}

void OpenCasePlugin::openNewCaseFromServer_( const WebServices::CaseDataResult& desc )
{
    showDialog_ = false;

    const auto callbackSuccess = [this]( const std::string& warning )
    {
        if ( !warning.empty() )
            MR::pushNotification( { .text = warning, .type = MR::NotificationType::Warning } );
        warning_ = warning;

        DataModel::Case::instance().setCaseStatus(
            CaseManagement::getCaseStatusAsString( CaseManagement::CaseStatus::NEW ) );
        AutosavePlugin::releaseChosenBackup();
        tellRestoreFailed_();
    };
    const auto callbackError = [this, desc]( const std::string& error )
    {
        MR::pushNotification( { .text = error, .type = MR::NotificationType::Error } );
        error_ = error;
        restoreFailedCode_.clear();
        // the case did not open: the lock taken when it was chosen is let go
        AutosavePlugin::releaseChosenBackup();
    };
    CaseManagement::openNewCaseFromScansOnServerWithProgress(
        desc, Application::type(), callbackSuccess, callbackError );
}

void OpenCasePlugin::dragEntrance_( bool enter )
{
    if ( showDialog_ )
        dragActive_ = enter;
}

bool OpenCasePlugin::dragOver_( int x, int y )
{
    dragPos_ = { (float)x, (float)y };
    return dragActive_;
}

bool OpenCasePlugin::onDragEnd_( MR::MouseButton /*button*/, int /*modifiers*/ )
{
    dragActive_ = false;
    return false;
}

bool OpenCasePlugin::dragDrop_( const std::vector<std::filesystem::path>& paths )
{
    if ( !showDialog_ )
        return false;

    dragActive_ = false;
    const auto path = *paths.begin();
    if ( path.empty() || MR::toLower( MR::utf8string( path.extension() ) ) != ".zip" )
        return true;

    pathToLocalFile_ = path;
    return true;
}

RibbonOpenCasePlugin::RibbonOpenCasePlugin()
  : RibbonMenuItem( OPENCASE_PLUGIN_NAME ), Permissions::PermissionChecker( "allow_open_case" )
{
    sInstance = this;
}

RibbonOpenCasePlugin::~RibbonOpenCasePlugin()
{
    sInstance = nullptr;
}

RibbonOpenCasePlugin* RibbonOpenCasePlugin::instance()
{
    return sInstance;
}

bool RibbonOpenCasePlugin::action()
{
    if ( const auto pluginOpenCase = MR::Viewer::instanceRef().getPluginInstance<OpenCasePlugin>() )
    {
        PluginsManager::finalizeCaseAndDo( [pluginOpenCase]() { pluginOpenCase->showDialog(); } );

        return true;
    }
    return false;
}

std::string RibbonOpenCasePlugin::caseOpeningBlockedReason()
{
    // the link's own path takes the code out of the request before it asks isAvailable, so it is not stopped here.
    // Asked every frame: the request is copied only when a code waits in it
    if ( CaseManagement::hasCaseToOpen() )
        return fmt::format( f_tr( CASE_FROM_LINK_IS_OPENING_FMT ), CaseManagement::getOpenCaseRequest().caseCode );
    return sOpeningUnderWayReason();
}

std::string RibbonOpenCasePlugin::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    if ( !Application::isInitialized() )
        return s_tr( APPLICATION_IS_NOT_INITIALIZED );

    if ( auto blocked = caseOpeningBlockedReason(); !blocked.empty() )
        return blocked;

    if ( !MR::Viewer::instanceRef().getPluginInstance<OpenCasePlugin>() )
        return s_tr( "Plugin not found" );

    if ( !isUseCaseStandaloneLocal() && !CaseManagement::isUseCaseManagementServiceCloud() )
        return s_tr( "Disallowed opening case in the config." );

    if ( const auto checkPermissions = checkPermission(); !checkPermissions )
        return checkPermissions.error();

    if ( !isUseCaseStandaloneLocal() )
    {
        if ( const auto checkReadFromCMSPermission = Permissions::checkPermission( "cms_cases_read" );
             !checkReadFromCMSPermission )
            return checkReadFromCMSPermission.error();
    }

    return {};
}

bool RibbonOpenCasePlugin::blocking() const
{
    // we close all plugins before open case in action()
    return false;
}

MRVIEWER_PLUGIN_REGISTRATION( OpenCasePlugin )
MR_REGISTER_RIBBON_ITEM( RibbonOpenCasePlugin )
