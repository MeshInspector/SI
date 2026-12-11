#include "LoadCBCTFolderPlugin.h"

#include "CBCTDataLoader.h"

#include "SmileInspectorCommonPlugins/ProgressBarStages.h"
#include "SmileInspectorCommonPlugins/UIShowModal.h"

#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "DataModel/CBCTLoader.h"
#include "DataModel/SkullVoxels.h"

#include "Utils/LastFolderHelper.h"

#include "MRMesh/MRObjectLoad.h"
#include "MRMesh/MRSerializer.h"
#include "MRViewer/MRFileDialog.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonMenu.h"

#include <fmt/chrono.h>

#include <chrono>

namespace
{

RibbonLoadCBCTFolderPlugin* sInstance{ nullptr };
const std::string OPENCBCTDIR_DIALOG_ID = "Open CBCT Directory";
constexpr const char* cLastCBCTFolderMenuKey = "LastCBCTFolderMenu";

} // namespace

void LoadCBCTFolderPlugin::showOpenDialog()
{
    MR::openFolderDialogAsync(
        [this]( const std::filesystem::path& path ) { confirmAndLoadFolder_( path ); },
        LastFolderHelper::getLastFolder( cLastCBCTFolderMenuKey ) );
}

void LoadCBCTFolderPlugin::confirmAndLoadFolder_( const std::filesystem::path& path )
{
    if ( path.empty() )
        return;

    LastFolderHelper::setLastFolder( cLastCBCTFolderMenuKey, path );

    if ( DataModel::getCaseCBCTSource().empty() )
    {
        loadFolder_( path );
        return;
    }
    HelpersUI::ImGuiShowModalDialog(
        HelpersUI::ModalDialogType::YesNo, s_tr( "Replace existing CBCT data?" ),
        s_tr( "The case already has CBCT data, one for all its setups.\nWould you like to replace it?" ),
        [this, path]() { loadFolder_( path ); }, []() {} );
}

void LoadCBCTFolderPlugin::loadFolder_( const std::filesystem::path& path )
{
    const std::string caseCode =
        DataModel::isCaseOpenedFromCMS() ? DataModel::Case::instance().getCloudCMSId() : std::string();
    MR::ProgressBar::orderWithMainThreadPostProcessing(
        _tr( "Load CBCT Directory" ),
        [this, path, caseCode]() -> std::function<void()> { return loadFolderInBackground_( path, caseCode ); } );
}

std::function<void()> LoadCBCTFolderPlugin::loadFolderInBackground_(
    const std::filesystem::path& path, const std::string& caseCode )
{
    ProgressBarStages stages;
    LoadedFolder loaded{ .path = path };
    const float readProgress = caseCode.empty() ? 1.f : .5f;
    auto dicom = Utils::loadCBCTData( path, 4, MR::subprogress( stages.progress(), 0.f, readProgress ) );
    loaded.skullObject = dicom ? Utils::createSkullObject( std::move( dicom ), { .folder = path } ) : nullptr;
    loaded.canceled = MR::ProgressBar::isCanceled();
    if ( loaded.skullObject && !loaded.canceled && !caseCode.empty() )
    {
        // no Cancel: an upload stopped halfway leaves the file broken on the server
        stages.onStage()( { .name = _t( "Upload CBCT Data" ), .cancelable = false } );
        uploadFolder_( loaded, caseCode, MR::subprogress( stages.progress(), readProgress, 1.f ) );
    }
    return [this, loaded]()
    {
        finishLoading_( loaded );
    };
}

void LoadCBCTFolderPlugin::uploadFolder_(
    LoadedFolder& loaded, const std::string& caseCode, const MR::ProgressCallback& progress )
{
    // a name of its own for every upload: another folder of the same name must not overwrite the archive
    const std::filesystem::path cbctDataName = CBCTDataLoader::uploadedArchivePrefix( loaded.path ) +
        fmt::format( "{:%Y%m%d%H%M%S}", std::chrono::floor<std::chrono::seconds>( std::chrono::system_clock::now() ) );
    const auto uploaded = CaseManagement::uploadCBCTScansOnServerSync(
        { .cbctDataName = cbctDataName, .cbctDataPath = loaded.path }, progress );
    if ( uploaded )
        loaded.nameOnServer = DataModel::composeCaseFileCbctNameForCMSWithExtension( caseCode, cbctDataName );
    else
        loaded.uploadError = uploaded.error();
}

void LoadCBCTFolderPlugin::finishLoading_( const LoadedFolder& loaded )
{
    if ( loaded.canceled )
        return;
    if ( !loaded.skullObject )
    {
        HelpersUI::ImGuiShowModalDialog(
            { .dialogType = HelpersUI::ModalDialogType::Error,
              .name = s_tr( "CBCT not loaded" ),
              .texts = {
                  { fmt::format( f_tr( "No CBCT data read from {}" ), PathUtils::pathToString( loaded.path ) ) } } } );
        return;
    }

    addLoadedSkull_( loaded );
    if ( loaded.uploadError.empty() )
        return;
    Logs::warn( "Open CBCT Directory: the CBCT is not uploaded to the cloud case: {}", loaded.uploadError );
    HelpersUI::ImGuiShowModalDialog(
        { .dialogType = HelpersUI::ModalDialogType::Warning,
          .name = s_tr( "CBCT not uploaded" ),
          .texts = { { fmt::format(
              f_tr(
                  "The CBCT is loaded, but not uploaded to the cloud case: {}\n"
                  "The case will open with it on this computer only." ),
              loaded.uploadError ) } } } );
}

void LoadCBCTFolderPlugin::addLoadedSkull_( const LoadedFolder& loaded )
{
    const auto& jawPair = DataModel::getActiveJawPair();
    if ( !jawPair )
        return;

    DataModel::setCaseCBCT( { .folder = loaded.path, .nameOnServer = loaded.nameOnServer }, loaded.skullObject );
    Visibility::setCBCTVisible( true, jawPair );
    viewer->preciseFitDataViewport();
}

LoadCBCTFolderPlugin::LoadCBCTFolderPlugin()
{
    DataModel::signal().connect(
        []( const Event& event )
        {
            if ( event.type() == Event::Type::CaseOpened )
            {
                Visibility::setCBCTVisible(
                    Visibility::isCBCTVisible( DataModel::getActiveJawPair() ), DataModel::getActiveJawPair() );
            }
        } );
}

void LoadCBCTFolderPlugin::init( MR::Viewer* viewer_ )
{
    MR::ViewerPlugin::init( viewer_ );
}

void LoadCBCTFolderPlugin::shutdown()
{
    MR::ViewerPlugin::shutdown();
}

RibbonLoadCBCTFolderPlugin::RibbonLoadCBCTFolderPlugin() : RibbonMenuItem( OPENCBCTDIR_DIALOG_ID )
{
    sInstance = this;
}

RibbonLoadCBCTFolderPlugin::~RibbonLoadCBCTFolderPlugin()
{
    sInstance = nullptr;
}

RibbonLoadCBCTFolderPlugin* RibbonLoadCBCTFolderPlugin::instance()
{
    return sInstance;
}

bool RibbonLoadCBCTFolderPlugin::action()
{
    if ( const auto plugin = MR::Viewer::instanceRef().getPluginInstance<LoadCBCTFolderPlugin>() )
    {
        plugin->showOpenDialog();
        return true;
    }
    return false;
}

std::string RibbonLoadCBCTFolderPlugin::isAvailable( const std::vector<std::shared_ptr<const MR::Object>>& ) const
{
    if ( auto plugin = MR::Viewer::instanceRef().getPluginInstance<LoadCBCTFolderPlugin>(); !plugin )
    {
        return _tr( "Plugin not found" );
    }
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened.error();
    if ( const auto checkCaseEditable = DataModel::checkCaseEditable(); !checkCaseEditable )
        return checkCaseEditable.error();

    if ( CBCTDataLoader::instance() && CBCTDataLoader::instance()->isCBCTLoading() )
        return CBCT_LOADING;

    return "";
}

bool RibbonLoadCBCTFolderPlugin::blocking() const
{
    return true;
}

MRVIEWER_PLUGIN_REGISTRATION( LoadCBCTFolderPlugin )
MR_REGISTER_RIBBON_ITEM( RibbonLoadCBCTFolderPlugin )
