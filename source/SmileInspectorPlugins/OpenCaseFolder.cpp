// Web build has no case folder on computer: item is not registered there, and header skips its name
#ifndef __EMSCRIPTEN__

#include "SmileInspectorCommonPlugins/UIShowModal.h"

#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/WebServices/LCSCommunication.h"

#include "Utils/execute.h"
#include "Utils/FatalErrors.h"

#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonMenu.h"

#include <chrono>
#include <cmath>
#include <mutex>
#include <optional>
#include <thread>

namespace
{

using CaseFolder = MR::Expected<WebServices::LCS::CaseFolderAnswer>;

// Bar is driven by time alone - LCS tells no progress: quick at first, ever slower, never full before answer
constexpr float cProgressSeconds = 10.f; // by then bar is two thirds full

// Folder LCS answered with, if it can be opened here: path may be on another computer, or on a share - which
// can take long to answer, hence on worker. Missing one is told by us; one denied is left to file manager to tell
CaseFolder sCheckCaseFolder( CaseFolder answer )
{
    if ( !answer || answer->syncing )
        return answer;
    std::error_code ec;
    const auto type = std::filesystem::status( answer->folder, ec ).type();
    if ( type == std::filesystem::file_type::directory )
        return answer;
    if ( type == std::filesystem::file_type::not_found || ec == std::errc::no_such_file_or_directory || !ec )
    {
        Logs::warn( "Folder LCS answered with is not here: {}", PathUtils::pathToString( answer->folder ) );
        return MR::unexpected( LCS_CASE_FOLDER_NOT_FOUND );
    }
    // file manager would not even be started for a path whose state cannot be read: error of system is told
    Logs::warn(
        "Folder LCS answered with cannot be read: {}: {}", PathUtils::pathToString( answer->folder ), ec.message() );
    return MR::unexpected( ec.message() );
}

// Asks LCS for folder on worker and moves progress bar meanwhile: for thread of progress dialog
CaseFolder sGetCaseFolderWithProgress( const std::string& codeCMSId )
{
    struct Asked
    {
        std::mutex mutex;
        std::optional<CaseFolder> answer;
    };
    const auto asked = std::make_shared<Asked>();
    Threading::runInBackgroundImpl(
        Threading::MainThread::viewer(),
        [asked, codeCMSId]
        {
            auto answer = sCheckCaseFolder( WebServices::LCS::getCaseFolder( codeCMSId ) );
            std::lock_guard lock( asked->mutex );
            asked->answer = std::move( answer );
        } );

    const auto startedAt = std::chrono::steady_clock::now();
    while ( true )
    {
        {
            std::lock_guard lock( asked->mutex );
            if ( asked->answer )
                return *asked->answer;
        }
        // ending application opens no folder: dialog ends now, while request already sent still holds exit till LCS
        // answers or its timeout
        if ( Threading::stopRequested() )
            return MR::unexpected( MR::stringOperationCanceled() );
        const float seconds = std::chrono::duration<float>( std::chrono::steady_clock::now() - startedAt ).count();
        MR::ProgressBar::simpleCallBackSetProgress( 1.f - std::exp( -seconds / cProgressSeconds ) );
        std::this_thread::sleep_for( std::chrono::milliseconds( 100 ) );
    }
}

} // namespace

// Opens folder of opened case in file manager: its own for local case, copy laid out by LCS for case of server
class RibbonOpenCaseFolder : public MR::RibbonMenuItem
{
public:
    RibbonOpenCaseFolder();
    virtual ~RibbonOpenCaseFolder() = default;

    virtual bool action() override;
    virtual std::string isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const override;
    virtual bool blocking() const override { return false; }
    virtual std::string getDynamicTooltip() const override;
};

RibbonOpenCaseFolder::RibbonOpenCaseFolder() : RibbonMenuItem( "Open Case Folder" )
{}

std::string RibbonOpenCaseFolder::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();

    const auto& theCase = DataModel::Case::instance();
    // local case has a folder once it is saved
    if ( !theCase.isFromCMS() )
        return theCase.getCasePath().empty() ? s_tr( LCS_CASE_HAS_NO_FOLDER ) : std::string{};
    if ( !WebServices::LCS::isLCSRunning() )
        return s_tr( LCS_NOT_RUNNING );

    using WebServices::LCS::CaseSyncState;
    switch ( WebServices::LCS::caseSyncState( theCase.getCloudCMSId() ) )
    {
    // no answer on state does not lock button: press asks again and tells what it finds
    case CaseSyncState::InSync:
    case CaseSyncState::Unknown:
        return {};
    case CaseSyncState::NoCase:
        return s_tr( LCS_CASE_HAS_NO_FOLDER );
    case CaseSyncState::Syncing:
        return s_tr( "Synchronizing case" );
    }
    MLHelpers::fatalError( "Unknown state of case in LCS" );
}

bool RibbonOpenCaseFolder::action()
{
    const auto& theCase = DataModel::Case::instance();
    if ( !theCase.isFromCMS() )
    {
        // moved or deleted since it was opened
        std::error_code ec;
        if ( !std::filesystem::is_directory( theCase.getCasePath(), ec ) )
        {
            Logs::warn( "Folder of case is not there: {}", PathUtils::pathToString( theCase.getCasePath() ) );
            HelpersUI::ImGuiShowModalDialog(
                HelpersUI::ModalDialogType::Error, s_tr( "Open Case Folder" ), s_tr( LCS_CASE_FOLDER_NOT_FOUND ) );
            return true;
        }
        Platform::openFolderInFileExplorer( theCase.getCasePath() );
        return true;
    }

    // LCS lays folder out for seconds: behind progress dialog with no Cancel - request sent cannot be stopped
    const std::string codeCMSId = theCase.getCloudCMSId();
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Open Case Folder" ),
        [codeCMSId]() -> std::function<void()>
        {
            auto folder = sGetCaseFolderWithProgress( codeCMSId );
            return [codeCMSId, folder = std::move( folder )]()
            {
                // ending application, or another case by now: neither folder nor message is of any use
                if ( Threading::stopRequested() || !DataModel::isCaseOpened() ||
                     DataModel::Case::instance().getCloudCMSId() != codeCMSId )
                    return;
                if ( !folder )
                {
                    HelpersUI::ImGuiShowModalDialog(
                        HelpersUI::ModalDialogType::Error, s_tr( "Open Case Folder" ),
                        translateError( folder.error() ) );
                    return;
                }
                // not an error: button stays disabled till LCS is done, then it is pressed again
                if ( folder->syncing )
                {
                    HelpersUI::ImGuiShowModalDialog(
                        HelpersUI::ModalDialogType::Warning, s_tr( "Open Case Folder" ),
                        s_tr( LCS_CASE_IS_SYNCHRONIZING ) );
                    return;
                }
                Platform::openFolderInFileExplorer( folder->folder );
            };
        } );
    return true;
}

std::string RibbonOpenCaseFolder::getDynamicTooltip() const
{
    return s_tr( TOOLTIP_OPEN_CASE_FOLDER );
}

MR_REGISTER_RIBBON_ITEM( RibbonOpenCaseFolder )

#endif
