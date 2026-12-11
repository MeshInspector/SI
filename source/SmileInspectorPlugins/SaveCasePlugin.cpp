#include "SaveCasePlugin.h"

#include "LibraryEditorPlugin.h"

#include "SmileInspectorCommonPlugins/CaseManagementWithProgress.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"
#include "SmileInspectorCommonPlugins/UIShowModal.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"

#include "MRMesh/MRExpected.h"
#include "MRViewer/MRFileDialog.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonMenu.h"

namespace
{

SaveAsMenuItem* sInstanceSaveAs{ nullptr };
SaveMenuItem* sInstanceSave{ nullptr };
const std::string SAVE_CASE_PLUGIN_NAME = "Save";
const std::string SAVE_AS_CASE_PLUGIN_NAME = "Save As";

void sSaveCaseImpl(
    const bool saveViewerPreviewFile, const std::unordered_set<std::string>& revisionsUids,
    std::function<void()> callbackAfterSave, std::function<void()> callbackAfterError )
{
    const auto callbackSuccess = [callbackAfterSave]()
    {
        MR::getViewerInstance().getGlobalHistoryStore()->setSavedState();

        if ( callbackAfterSave )
            callbackAfterSave();
    };
    const auto callbackError = [callbackAfterError]( const std::string& error )
    {
        SaveCasePlugin::showSaveError( error, callbackAfterError );
    };
    CaseManagement::saveCaseWithProgress(
        { .saveViewerPreviewFile = saveViewerPreviewFile,
          .revisionsUids = revisionsUids,
          .previews = CaseManagement::Previews::OnSave },
        callbackSuccess, callbackError );
}

} // namespace

void SaveCasePlugin::init( MR::Viewer* viewer_ )
{
    MR::ViewerPlugin::init( viewer_ );
}

void SaveCasePlugin::shutdown()
{
    MR::ViewerPlugin::shutdown();
}

void SaveCasePlugin::saveCase( std::function<void()> callbackAfterSave, std::function<void()> callbackAfterError )
{
    sSaveCaseImpl(
        CaseManagement::isSaveViewerPreviewFileEveryCaseSaving(), {}, callbackAfterSave, callbackAfterError );
}

void SaveCasePlugin::saveCaseWithPreviewFile(
    const std::unordered_set<std::string>& revisionsUidsToExport, std::function<void()> callbackAfterSave,
    std::function<void()> callbackAfterError )
{
    sSaveCaseImpl( true, revisionsUidsToExport, callbackAfterSave, callbackAfterError );
}

void SaveCasePlugin::showSaveError( const std::string& error, std::function<void()> onClosed )
{
    CaseManagement::showSaveError( error, std::move( onClosed ) );
}

void SaveCasePlugin::saveCaseAs( const std::filesystem::path& path, std::function<void()> callback )
{
    if ( path.empty() )
        return;

#ifndef EMSCRIPTEN
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Save case" ),
        [path, callback]() -> std::function<void()>
        {
            std::string error;
            if ( !std::filesystem::is_directory( path.parent_path() ) )
            {
                error = s_tr( "Bad path" );
            }
            else
            {
                const auto res = DataModel::Case::instance().save( path, MR::ProgressBar::callBackSetProgress );
                if ( res )
                {
                    // if case is opened from server we should not switch to local version of case
                    if ( !DataModel::isCaseOpenedFromCMS() )
                    {
                        DataModel::Case::instance().setCaseFolder( path.parent_path() );
                        DataModel::Case::instance().setCaseFileName( path.filename() );
                    }
                }
                else
                {
                    error = translateError( res.error() );
                }
            }
            return [error, callback]()
            {
                if ( !error.empty() )
                    MR::pushNotification( { .text = error, .type = MR::NotificationType::Error } );
                else
                {
                    if ( !DataModel::isCaseOpenedFromCMS() )
                        MR::getViewerInstance().getGlobalHistoryStore()->setSavedState();

                    if ( callback )
                        callback();
                }
            };
        } );
#else
    const auto res = DataModel::Case::instance().save( path, MR::ProgressBar::callBackSetProgress );
    if ( !res )
        MR::pushNotification( { .text = translateError( res.error() ), .type = MR::NotificationType::Error } );
    else
    {
        // if case is opened from server we should not switch to local version of case
        if ( !DataModel::isCaseOpenedFromCMS() )
        {
            if ( !std::filesystem::is_directory( path.parent_path() ) )
                DataModel::Case::instance().setCaseFolder( "." );
            else
                DataModel::Case::instance().setCaseFolder( path.parent_path() );
            DataModel::Case::instance().setCaseFileName( path.filename() );

            MR::getViewerInstance().getGlobalHistoryStore()->setSavedState();
        }

        if ( callback )
            callback();
    }
#endif
}

void SaveCasePlugin::openSaveAsDialog( std::function<void()> callback )
{
    const auto saveAs = [&, callback]( const std::filesystem::path& path )
    {
        saveCaseAs( path, callback );
    };
    MR::FileParameters params;
    params.baseFolder = DataModel::Case::instance().getCasePath();
    params.fileName = PathUtils::sanitizeFilename( DataModel::Case::instance().getCaseName() );
    params.filters.push_back( { s_tr( "ZIP File" ), "*.zip" } );
    MR::saveFileDialogAsync( saveAs, params );
}

RibbonSaveCasePlugin::RibbonSaveCasePlugin( const std::string& pluginName, bool saveAsMode )
  : RibbonMenuItem( pluginName ), Permissions::PermissionChecker( "allow_save_case" ), saveAsMode_( saveAsMode )
{}

RibbonSaveCasePlugin::~RibbonSaveCasePlugin()
{}

bool RibbonSaveCasePlugin::action()
{
    if ( !isAvailable( {} ).empty() )
        return false;

    constexpr bool runDataModelCheckers = true;
    if ( const auto check = PluginsManager::checkSaveAvailable( runDataModelCheckers ); !check )
    {
        Logs::warn( "{}", check.error() );
        HelpersUI::ImGuiShowModalDialog( {
            .dialogType = HelpersUI::ModalDialogType::Warning,
            .name = s_tr( "Save Is Not Available" ),
            .texts = { { check.error() } },
        } );
        return false;
    }

    if ( const auto plugin = MR::Viewer::instanceRef().getPluginInstance<SaveCasePlugin>() )
    {
        if ( saveAsMode_ )
            plugin->openSaveAsDialog();
        else
            plugin->saveCase();

        return true;
    }
    return false;
}

std::string RibbonSaveCasePlugin::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    if ( const auto checkPermissions = checkPermission(); !checkPermissions )
        return checkPermissions.error();
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        return checkCaseEditable.error();

    if ( Application::isDoctorViewer() )
        return s_tr( "Case is not editable." );

    constexpr bool runDataModelCheckers = false;
    if ( const auto checkSaveAvailable = PluginsManager::checkSaveAvailable( runDataModelCheckers );
         !checkSaveAvailable )
        return checkSaveAvailable.error();
    if ( !saveAsMode_ )
    {
        if ( DataModel::isCaseOpenedFromCMS() )
        {
            if ( const auto checkWritePermission = Permissions::checkPermission( "cms_cases_write" );
                 !checkWritePermission )
                return checkWritePermission.error();
        }
#ifdef EMSCRIPTEN
        else
        {
            return s_tr( "Use 'Save As' to save case locally" );
        }
#endif
    }

    if ( !MR::Viewer::instanceRef().getPluginInstance<SaveCasePlugin>() )
    {
        return s_tr( "Plugin not found" );
    }
    if ( const LibraryEditorPlugin* libraryEditorPlugin = LibraryEditorPlugin::instance() )
    {
        if ( libraryEditorPlugin->isActive() )
            return s_tr( "Use \"Save Library As\" functionality in the Library Editor" );
    }
    return {}; // plugin is Available
}

bool RibbonSaveCasePlugin::blocking() const
{
    return false;
}

SaveAsMenuItem::SaveAsMenuItem() : RibbonSaveCasePlugin( SAVE_AS_CASE_PLUGIN_NAME, true )
{
    sInstanceSaveAs = this;
}
SaveAsMenuItem::~SaveAsMenuItem()
{
    sInstanceSaveAs = nullptr;
}

SaveAsMenuItem* SaveAsMenuItem::instance()
{
    return sInstanceSaveAs;
}

std::string SaveAsMenuItem::disableReason() const
{
    return isAvailable( {} );
}

SaveMenuItem::SaveMenuItem() : RibbonSaveCasePlugin( SAVE_CASE_PLUGIN_NAME, false )
{
    sInstanceSave = this;
}
SaveMenuItem::~SaveMenuItem()
{
    sInstanceSave = nullptr;
}

SaveMenuItem* SaveMenuItem::instance()
{
    return sInstanceSave;
}

std::string SaveMenuItem::disableReason() const
{
    return isAvailable( {} );
}

MRVIEWER_PLUGIN_REGISTRATION( SaveCasePlugin )
MR_REGISTER_RIBBON_ITEM( SaveMenuItem )
MR_REGISTER_RIBBON_ITEM( SaveAsMenuItem )
