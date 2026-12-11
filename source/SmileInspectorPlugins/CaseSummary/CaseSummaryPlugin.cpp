#include "CaseSummaryPlugin.h"

#include "CaseSummaryHtml.h"
#ifdef _WIN32
#include "CaseSummaryPdf.h"
#endif

#include "SmileInspectorCommonPlugins/CaseManagementWithProgress.h"
#include "SmileInspectorCommonPlugins/DeveloperModePlugin.h"
#include "SmileInspectorCommonPlugins/OpenCasePlugin.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/CaseSummaryJson.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "MRMesh/MRSystem.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"
#include "MRViewer/MRFileDialog.h"
#include "MRViewer/MRRibbonRegisterItem.h"

#ifdef EMSCRIPTEN
#include <emscripten.h>
#include <fstream>
#endif

namespace
{

CaseSummaryPlugin* sInstance = nullptr;

// The report is put among the files of the case behind a progress dialog; a failure only reaches the log
void sSaveReportToCase( const std::filesystem::path& report )
{
    CaseManagement::saveFileToCaseWithProgress(
        report, nullptr, [report]( const std::string& error )
        { Logs::error( "Report {} is not saved to the case: {}", PathUtils::pathToString( report ), error ); } );
}

} // namespace

CaseSummaryPlugin::CaseSummaryPlugin() : PluginParent( "Case Summary" )
{
    sInstance = this;
}

CaseSummaryPlugin::~CaseSummaryPlugin()
{
    sInstance = nullptr;
}

CaseSummaryPlugin* CaseSummaryPlugin::instance()
{
    return sInstance;
}

std::string CaseSummaryPlugin::disableReason_() const
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    return {};
}

bool CaseSummaryPlugin::onSmilePluginEnable_()
{
    std::error_code ec;
    std::filesystem::remove_all( folderImages_, ec );
    downloadedFiles_.reset();
    return true;
}

bool CaseSummaryPlugin::onSmilePluginDisable_()
{
    std::error_code ec;
    std::filesystem::remove_all( folderImages_, ec );
    downloadedFiles_.reset();
    return true;
}

void CaseSummaryPlugin::drawDialogContent_( ImGuiContext* )
{
    std::string disableReason;
    if ( const auto checkCaseOpenedFromCMS = DataModel::checkCaseOpenedFromCMS(); !checkCaseOpenedFromCMS )
        disableReason = checkCaseOpenedFromCMS.error();
    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        if ( ImGui::BeginTable( "#buttons_table", 2, ImGuiTableFlags_NoSavedSettings ) )
        {
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, ImGui::GetContentRegionAvail().x * 0.5f );
            ImGui::TableSetupColumn( "", ImGuiTableColumnFlags_WidthFixed, ImGui::GetContentRegionAvail().x * 0.5f );

#ifdef _WIN32
            ImGui::TableNextColumn();
            if ( ImGuiHelpers::button( _tr( "Save Photo pdf" ), { 0.f, 0.f }, nullptr, disableReason.c_str() ) )
            {
                savePdf_( {}, true, true );
            }
            ImGui::TableNextColumn();
            if ( ImGuiHelpers::button( _tr( "Save Photo pdf as" ), { 0.f, 0.f }, nullptr, disableReason.c_str() ) )
            {
                openPdfSaveAsDialog_( true );
            }

            ImGui::TableNextRow();

            ImGui::TableNextColumn();
            if ( ImGuiHelpers::button( _tr( "Save pdf" ), { 0.f, 0.f } ) )
            {
                savePdf_( {}, false, true );
            }
            ImGui::TableNextColumn();
            if ( ImGuiHelpers::button( _tr( "Save pdf As" ), { 0.f, 0.f } ) )
            {
                openPdfSaveAsDialog_( false );
            }

            ImGui::TableNextRow();
#endif

            ImGui::TableNextColumn();
            if ( ImGuiHelpers::button( _tr( "Save json" ), { 0.f, 0.f } ) )
            {
                saveJson_( {}, true );
            }

            ImGui::TableNextColumn();
            if ( ImGuiHelpers::button( _tr( "Save json As" ), { 0.f, 0.f } ) )
            {
                openJsonSaveAsDialog_();
            }

            ImGui::EndTable();
        }
    }
    if ( ImGuiHelpers::button( _tr( "Summary Report" ), { 0.f, 0.f } ) )
    {
        openHtmlReport_( true );
    }
    if ( DeveloperModePlugin::isDeveloperModeEnabled() )
    {
        if ( ImGuiHelpers::button( _tr( "Download Case Images" ), { 0.f, 0.f }, nullptr, disableReason.c_str() ) )
        {
            downloadImagesWithProgressAndCallback_();
        }
    }
}

void CaseSummaryPlugin::openHtmlReport_( bool saveToCase )
{
    if ( !downloadedFiles_ )
    {
        // download images and re-run
        const auto callbackAfterDownload = [this, saveToCase]()
        {
            openHtmlReport_( saveToCase );
        };
        downloadImagesWithProgressAndCallback_( callbackAfterDownload );
        return;
    }

    std::filesystem::path tmpFolder = Application::tempFolder();
    auto report = CaseSummaryHtml::getHtmlFile( tmpFolder, &*downloadedFiles_ );
    if ( std::filesystem::exists( report ) )
    {
#ifdef EMSCRIPTEN
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdollar-in-identifier-extension"
#define JUST_SAVE_HTML
#ifdef JUST_SAVE_HTML
        Logs::info( "Download html report {} into downloads", report.string() );
        EM_ASM( save_file( UTF8ToString( $0 ) ), report.string().c_str() );
#else
        Logs::info( "Try to open link {} in another browser tab", report.string() );
        // IDBFS files cannot be opened as file:// URLs in the browser.
        // Read the file content, wrap it in a Blob, and open the resulting object URL.
        {
            std::ifstream htmlFile( report, std::ios::binary );
            if ( htmlFile.is_open() )
            {
                std::string htmlContent(
                    ( std::istreambuf_iterator<char>( htmlFile ) ), std::istreambuf_iterator<char>() );
                EM_ASM(
                    {
                        var html = UTF8ToString( $0, $1 );
                        var blob = new Blob(
                            [html],
                            {
                                type:
                                    'text/html'
                            } );
                        var url = URL.createObjectURL( blob );
                        window.open( url, '_blank' );
                        setTimeout( function() { URL.revokeObjectURL( url ); }, 60000 );
                    },
                    htmlContent.c_str(), (int)htmlContent.size() );
            }
            else
            {
                Logs::error( "Failed to read HTML report for browser: {}", report.string() );
            }
        }
#endif // JUST_SAVE_HTML
#pragma clang diagnostic pop
#else
        Logs::info( "Try to open link {} in browser", report.string() );
#ifdef __APPLE__
        if ( !MR::OpenDocument( report ) )
            Logs::error( "Failed to open HTML report {}", report.string() );
#else
        MR::OpenLink( report.string() );
#endif
#endif
        if ( saveToCase )
        {
            auto report1 = report.parent_path();
            report1 /= "CaseSummary.html";
            std::error_code ec;
            Logs::info( "Try to copy file from {} to {}", report.string(), report1.string() );
            if ( std::filesystem::copy_file( report, report1, std::filesystem::copy_options::overwrite_existing, ec ) &&
                 !bool( ec ) )
            {
                sSaveReportToCase( report1 );
            }
            else
            {
                Logs::error(
                    "Failed to copy file from {} to {}\n Error: {}", report.string(), report1.string(), ec.message() );
            }
        }
    }
}

void CaseSummaryPlugin::downloadImagesWithProgressAndCallback_( std::function<void()> callbackAfterDownload )
{
    std::error_code ec;
    const auto tmp = std::filesystem::temp_directory_path( ec );
    folderImages_ = tmp / "caseImages";
    std::filesystem::remove_all( folderImages_, ec );
    downloadedFiles_.reset();

    if ( !std::filesystem::exists( folderImages_, ec ) )
    {
        if ( !std::filesystem::create_directories( folderImages_, ec ) )
        {
            folderImages_.clear();
        }
    }
    if ( !folderImages_.empty() )
    {
        static std::vector<std::string> extensions = { ".jpg", ".jpeg", ".png" };

        auto callbackSuccess =
            [this, callbackAfterDownload]( const std::vector<WebServices::CMSFileDownloadResult>& downloadedFiles )
        {
            downloadedFiles_ = std::vector<std::filesystem::path>{};
            for ( const auto& file : downloadedFiles )
                downloadedFiles_->push_back( file.path );

            if ( callbackAfterDownload )
                callbackAfterDownload();
        };
        // Job outputs (pair.png and alike) are technical: report shows only case's own images
        const auto pickCaseOwnFile = []( const WebServices::CMSFileInfo& fileInfo )
        {
            return !CaseManagement::isServiceJobFile( fileInfo.key );
        };
        CaseManagement::getFilesByExtensionsWithProgress(
            extensions, folderImages_, callbackSuccess, nullptr, false, pickCaseOwnFile );
    }
}

#ifdef _WIN32
void CaseSummaryPlugin::savePdf_( const std::filesystem::path& pathAs, const bool withPhoto, const bool saveToCase )
{
    if ( withPhoto && !downloadedFiles_ )
    {
        // download images and run saving pdf
        const auto callbackAfterDownload = [this, pathAs, withPhoto, saveToCase]()
        {
            savePdf_( pathAs, withPhoto, saveToCase );
        };
        downloadImagesWithProgressAndCallback_( callbackAfterDownload );
        return;
    }

    std::unique_ptr<MR::UniqueTemporaryFolder> tmpFolder;
    auto savePath = pathAs;
    if ( savePath.empty() )
    {
        tmpFolder = std::make_unique<MR::UniqueTemporaryFolder>( MR::FolderCallback{} );
        savePath = *tmpFolder / CaseSummaryPdf::getSummaryPdfFileNameWithExtension();
    }
    CaseSummaryPdf::pdf( savePath, withPhoto ? &( *downloadedFiles_ ) : nullptr );

    if ( saveToCase )
        sSaveReportToCase( savePath );
}

void CaseSummaryPlugin::openPdfSaveAsDialog_( const bool withPhoto )
{
    const auto saveAs = [&]( const std::filesystem::path& path )
    {
        if ( path.empty() )
            return;

        savePdf_( path, withPhoto, false );
    };
    MR::FileParameters params;
    params.baseFolder = DataModel::Case::instance().getCasePath();
    params.fileName = MR::utf8string( CaseSummaryPdf::getSummaryPdfFileNameWithExtension().stem() );
    params.filters.push_back( { s_tr( "Portable Document Format (.pdf)" ), "*.pdf" } );
    MR::saveFileDialogAsync( saveAs, params );
}
#endif

void CaseSummaryPlugin::saveJson_( const std::filesystem::path& pathAs, const bool saveToCase )
{
    std::unique_ptr<MR::UniqueTemporaryFolder> tmpFolder;
    auto savePath = pathAs;
    if ( savePath.empty() )
    {
        tmpFolder = std::make_unique<MR::UniqueTemporaryFolder>( MR::FolderCallback{} );
        savePath = *tmpFolder / CaseSummaryJson::getSummaryJsonFileNameWithExtension();
    }
    CaseSummaryJson::saveJsonIfApplicable( savePath );

    if ( saveToCase )
        sSaveReportToCase( savePath );
}

void CaseSummaryPlugin::openJsonSaveAsDialog_()
{
    const auto saveAs = [&]( const std::filesystem::path& path )
    {
        if ( path.empty() )
            return;

        saveJson_( path, false );
    };
    MR::FileParameters params;
    params.baseFolder = DataModel::Case::instance().getCasePath();
    params.fileName = MR::utf8string( CaseSummaryJson::getSummaryJsonFileNameWithExtension().stem() );
    params.filters.push_back( { s_tr( "JSON (.json)" ), "*.json" } );
    MR::saveFileDialogAsync( saveAs, params );
}

MR_REGISTER_RIBBON_ITEM( CaseSummaryPlugin )
