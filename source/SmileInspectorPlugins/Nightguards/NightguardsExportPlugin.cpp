#include "NightguardsExportPlugin.h"

#include "SmileInspectorPlugins/CaseExportBilling.h"
#include "SmileInspectorPlugins/SaveCasePlugin.h"

#include "SmileInspectorCommonPlugins/CaseManagementWithProgress.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/UIShowModal.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DentalGeometry/PrintableModelUtils.h"

#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/ExportApproval.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/WebServices/CMSCommunication.h"

#include "DataModel/Nightguard.h"

#include "Utils/execute.h"
#include "Utils/LastFolderHelper.h"

#include "MRMesh/MRMeshSave.h"
#include "MRMesh/MRSystem.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRFileDialog.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonRegisterItem.h"

namespace
{
constexpr const char* NIGHTGUARDS_EXPORT_PLUGIN_NAME = "Nightguards Export";
NightguardsExportPlugin* sInstance{ nullptr };
constexpr const char* cLastFolderHintKey = "LastNightguardsExportFolder";
} // namespace

NightguardsExportPlugin::NightguardsExportPlugin()
  : SmileBasePlugin(
        NIGHTGUARDS_EXPORT_PLUGIN_NAME, WorkflowType::NightguardsExport, MR::StatePluginTabs::Other,
        "workflow_nightguard_export" )
{
    sInstance = this;
}

NightguardsExportPlugin::~NightguardsExportPlugin()
{
    sInstance = nullptr;
}

NightguardsExportPlugin* NightguardsExportPlugin::instance()
{
    return sInstance;
}

std::string NightguardsExportPlugin::disableReason_() const
{
    if ( const auto& jawPair = DataModel::getActiveJawPair() )
        for ( const auto jawType : DataModel::getActiveJawTypes() )
        {
            if ( DataModel::getNightguard( jawPair, jawType ) )
            {
                return "";
            }
        }
    return s_tr( "No any Nightguard generated" );
}

bool NightguardsExportPlugin::onSmilePluginEnable_()
{
    openCaseFolderAfterExport_ = MLHelpers::getConfig<bool, "technical.Export.openFileDialogAfterExport">();
    if ( const auto& jawPair = DataModel::getActiveJawPair() )
    {
        Visibility::hideAll( jawPair );
        Visibility::setNightguardsVisible( true, jawPair );
    }
    if ( ExportApproval::onExportEntered( "Nightguards Export" ) )
        HelpersUI::ImGuiShowModalDialog(
            HelpersUI::ModalDialogType::Warning, {}, ExportApproval::getUnapprovedWarning() );
    return true;
}

void NightguardsExportPlugin::visibilityOnEnable_()
{}

bool NightguardsExportPlugin::onSmilePluginDisable_()
{
    return true;
}

namespace
{

void writeAndUploadNightguards( bool rotateToXyBase, bool openCaseFolderAfterExport )
{
    std::filesystem::path exportFolder;
    std::string baseName;
    if ( DataModel::isCaseOpenedFromCMS() )
    {
        baseName = PathUtils::sanitizeFilename( DataModel::Case::instance().getCaseName() );
    }
    else
    {
        exportFolder = DataModel::Case::instance().getCasePath();
        std::error_code ec;
        if ( ( !std::filesystem::is_directory( exportFolder, ec ) ) && ( std::filesystem::exists( exportFolder, ec ) ) )
            exportFolder = exportFolder.parent_path();
        baseName = PathUtils::pathToString( DataModel::Case::instance().getCaseFileName() );
    }
    std::vector<std::filesystem::path> exportedFiles;
    for ( const auto jawType : DataModel::getActiveJawTypes() )
    {
        if ( auto nightguard = DataModel::getNightguard( DataModel::getActiveJawPair(), jawType ) )
        {
            auto data = std::dynamic_pointer_cast<DataModel::Nightguard>( nightguard->clone() );
            if ( rotateToXyBase )
            {
                CaseExport::convertToXYBase( data, DataModel::getActiveJawPair(), jawType );
            }

            std::filesystem::path filename( baseName + "_Nightguard_" + toString( jawType ) + ".stl" );
#ifdef EMSCRIPTEN
            if ( exportFolder.empty() )
                exportFolder = MR::GetTempDirectory();
            auto exportFile = exportFolder / filename;
            openCaseFolderAfterExport = false;
#else
            MR::FileParameters params;
            if ( exportFolder.empty() )
                params.baseFolder = LastFolderHelper::getLastFolder( cLastFolderHintKey );
            else
                params.baseFolder = exportFolder;
            params.filters.push_back( { _tr( "STL File" ), "*.stl" } );
            params.fileName = MR::utf8string( filename );

            auto exportFile = MR::saveFileDialog( params );
#endif // EMSCRIPTEN

            if ( exportFile.empty() )
            {
                return;
            }
            if ( const MR::Mesh* mesh = data->meshPtr() )
            {
                auto res = MR::MeshSave::toBinaryStl( *mesh, exportFile );
                if ( !res.has_value() )
                {
                    Logs::error(
                        "Failed to save Nightguard mesh; path: {}, error: {}", PathUtils::pathToString( exportFile ),
                        res.error() );
                    break;
                }
                exportedFiles.push_back( exportFile );
            }
            exportFolder = exportFile.parent_path();
            LastFolderHelper::setLastFolder( cLastFolderHintKey, exportFolder );
        }
    }

    const auto openFolder = [openCaseFolderAfterExport, exportFolder]()
    {
        std::error_code ec;
        if ( openCaseFolderAfterExport && std::filesystem::exists( exportFolder, ec ) )
            Platform::openFolderInFileExplorer( exportFolder );
    };
    // The case is DONE once it carries the nightguards: the status follows the upload, not the save.
    // setCaseStatus still waits on the main thread here; it moves off it with runInBackground
    const auto markDoneAndOpenFolder = [openFolder]()
    {
        if ( DataModel::isCaseOpenedFromCMS() )
        {
            const auto& cloudId = DataModel::Case::instance().getCloudCMSId();
            if ( const auto res = WebServices::setCaseStatus(
                     cloudId, CaseManagement::getCaseStatusAsString( CaseManagement::CaseStatus::DONE ) );
                 !res )
                Logs::warn( "Case status {} is not updated: {}", cloudId, res.error() );
        }
        openFolder();
    };
    const auto uploadToCase = [exportedFiles, markDoneAndOpenFolder, openFolder]()
    {
        if ( exportedFiles.empty() )
        {
            Logs::warn( "No nightguard was exported, so none is saved to the case and its status stays" );
            openFolder();
            return;
        }
        std::vector<CaseManagement::SaveFileData> filesToUpload;
        for ( const auto& filePath : exportedFiles )
            filesToUpload.push_back( { .path = filePath, .allowDeleteSourceFile = false } );

        CaseManagement::saveFilesToCaseWithProgress(
            filesToUpload, markDoneAndOpenFolder,
            [openFolder]( const std::string& error )
            {
                Logs::error( "Nightguards are not saved to the case: {}", error );
                HelpersUI::ImGuiShowModalDialog(
                    { .dialogType = HelpersUI::ModalDialogType::Error,
                      .name = s_tr( "Export error" ),
                      .texts = { error } } );
                openFolder();
            } );
    };

    // a case that failed to save gets no nightguards either: SaveCasePlugin has shown why, the files stay exported
    if ( const auto savePlugin = MR::Viewer::instanceRef().getPluginInstance<SaveCasePlugin>() )
        savePlugin->saveCase( uploadToCase, openFolder );
    else
        uploadToCase();
}

} // namespace

void exportNightguards( bool rotateToXyBase, bool openCaseFolderAfterExport )
{
    CaseExportBilling::chargeThenExport(
        Utils::CaseType::Nightguards, [rotateToXyBase, openCaseFolderAfterExport]()
        { writeAndUploadNightguards( rotateToXyBase, openCaseFolderAfterExport ); } );
}

void NightguardsExportPlugin::drawDialogContent_( ImGuiContext* )
{
    const float menuScaling = MR::UI::scale();

    const float buttonWidth = ImGuiHelpers::calcItemWidth( 2 );
    const float smallButtonWidth = buttonWidth / 2.f;
    const ImVec2 smallButtonSize( smallButtonWidth, 32 * menuScaling );
    float rightPos = ImGui::GetContentRegionAvail().x - smallButtonWidth + ImGui::GetStyle().FramePadding.x;

#ifdef EMSCRIPTEN
    openCaseFolderAfterExport_ = false;
#else
    SI::UI::checkbox( _tr( "Open Folder After Export" ), &openCaseFolderAfterExport_ );
#endif // EMSCRIPTEN

    const auto disableExportReason = CaseExportBilling::isChargeInProgress()
        ? CaseExportBilling::chargeInProgressReason()
        : ExportApproval::getDisableReason();

    ImGui::SetCursorPosX( rightPos );
    if ( SI::UI::button(
             SI::UI::ButtonType::Main, _tr( "Export" ), smallButtonSize, nullptr, disableExportReason.c_str() ) )
        exportNightguards( true, openCaseFolderAfterExport_ );
}

Workflow::IWorkflowState::Work NightguardsExportPlugin::hasWork(
    const std::shared_ptr<DataModel::JawPair>& /*jawPair*/ )
{
    return { isAvailable(), {} };
}

MR_REGISTER_RIBBON_ITEM( NightguardsExportPlugin )
