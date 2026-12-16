#include "OpenCase.h"

#ifndef EMSCRIPTEN
#include "SmileInspectorCommonPlugins/StagePlayerPlugin.h"
#endif

#include "SmileInspectorBasicUtils/AnimationWidget.h"
#include "SmileInspectorBasicUtils/CameraUtils.h"
#include "SmileInspectorBasicUtils/ColorGingiva.h"
#include "SmileInspectorBasicUtils/DefaultAppearance.h"
#include "SmileInspectorBasicUtils/VisibilityUtils.h"

#include "DataModelUtils/Application.h"
#include "DataModelUtils/CaseManagementOpenCase.h"
#include "DataModelUtils/CaseManagementOpenRequest.h"
#include "DataModelUtils/Gingiva.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/MainThread.h"
#include "DataModelUtils/Threading.h"
#include "DataModelUtils/VirtualBiteUtils.h"
#include "DataModelUtils/WebServices/CMSCommunication.h"
#include "DataModelUtils/WebServices/PatientServiceCommunication.h"
#include "DataModelUtils/WebServices/WebAuthorization.h"

#include "Utils/PathUtils.h"
#include "Utils/StringUtils.h"

#include "MRMesh/MRObjectLoad.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"
#include "MRViewer/MRShowModal.h"

namespace
{

OpenCase* sInstance{ nullptr };

void sSetJawsTransforms( const std::shared_ptr<DataModel::JawPair>& jawPair, const int stage )
{
    const bool useVirtualBite = DataModel::isVirtualBiteApplied( jawPair );
    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        if ( const auto jaw = DataModel::getJaw( jawPair, jawType ) )
            jaw->setXf( getJawTransform( jawPair, jawType, stage, useVirtualBite ) );
    }
}

void sSetTeethTransforms( const std::shared_ptr<DataModel::JawPair>& jawPair, const int stage )
{
    DentalContainer<MR::AffineXf3f> teethTransforms;
    for ( const auto& tooth : DataModel::getTeethPresented( jawPair, INT_MAX ) )
    {
        const auto xf = DataModel::calcToothStageTransform( *tooth, stage );
        teethTransforms[tooth.id()] = xf;
        ( *tooth )->setXf( xf );
    }

    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        auto gingivaData = generateGingivaData(
            jawPair, jawType, DataModel::getTeethPresented( jawPair, INT_MAX, jawType ), teethTransforms, nullptr,
            Coloring::getColorGumParamsRef(), true );
        if ( !gingivaData )
        {
            Logs::error( "No gingiva in case: {}", gingivaData.error() );
            continue;
        }
        std::vector<GingivaData> gingivaDatas;
        gingivaDatas.push_back( std::move( *gingivaData ) );
        Gingiva::applyOnMainThread( std::move( gingivaDatas ), Threading::MainThread::viewer() );
    }
}

void sSetupVisibilityOnCaseOpened()
{
    // hide all revisions; the config wins over the colours read from the file
    for ( int index = 0; index < DataModel::getJawPairCount(); ++index )
    {
        const auto revision = DataModel::getJawPair( index );
        revision->setVisible( false );
        Coloring::applyDefaultAppearanceTree( revision );
    }
    const auto& jawPair = DataModel::getActiveJawPair();
    Coloring::setColorizeGingiva( jawPair, Coloring::isColorizeGingiva() );

    // the final stage is active by now: the animation and InitialFinal take the teeth from there
    Visibility::setupOnCaseOpened( jawPair, DataModel::getActiveStageIndex() );
    jawPair->setVisible( true );
}

// the browser throws on a header with "…" of a link cut short, and then the request never gets an answer
bool sCanBeSentInHeader( const std::string& token )
{
    if ( token.empty() )
        return false;
    for ( const unsigned char symbol : token )
    {
        if ( symbol <= ' ' || symbol >= 0x7F )
            return false;
    }
    return true;
}

// The preview of the link once read, and the folder it was downloaded to, which has to live until then
struct DownloadedPreview
{
    std::shared_ptr<MR::UniqueTemporaryFolder> folder;
    CaseManagement::ParsedCase parsed;
};

// The patient's preview among the files the link opens
MR::Expected<WebServices::PatientService::FileData> sFindPreviewFile(
    const std::string& cloudId, const MR::Expected<std::vector<WebServices::PatientService::FileData>>& files )
{
    if ( !files )
        return MR::unexpected( files.error() );
    const auto prefix = fmt::format( "case_si_{}_preview", cloudId );
    std::optional<WebServices::PatientService::FileData> preview;
    for ( const auto& fileData : *files )
    {
        if ( fileData.filePath.starts_with( prefix ) )
            preview = fileData;
    }
    if ( !preview || preview->url.empty() )
        return MR::unexpected(
            std::string(
                _t( "This case has not been published for viewing yet. Ask your doctor to share it again." ) ) );
    return *preview;
}

MR::Expected<DownloadedPreview> sReadPreview(
    std::shared_ptr<MR::UniqueTemporaryFolder> folder, const std::filesystem::path& path )
{
    auto parsed = CaseManagement::readCase( path, DataModel::CaseFileType::PreviewPatient, /*openCaseLocally=*/false );
    if ( !parsed )
        return MR::unexpected( parsed.error() );
    return DownloadedPreview{ std::move( folder ), std::move( *parsed ) };
}

// A worker of the multithreaded build: the list of files, the preview and its reading, each waited for
MR::Expected<DownloadedPreview> sDownloadPreviewSync( const std::string& cloudId )
{
    const auto file = sFindPreviewFile(
        cloudId,
        WebServices::PatientService::getFilesData(
            cloudId, WebServices::WebAuthorization::instance().getAccessToken() ) );
    if ( !file )
        return MR::unexpected( file.error() );
    auto folder = std::make_shared<MR::UniqueTemporaryFolder>();
    const auto path = *folder / PathUtils::stringToPath( file->filePath );
    if ( const auto downloaded = WebServices::downloadFile( file->url, path ); !downloaded )
        return MR::unexpected( downloaded.error() );
    return sReadPreview( std::move( folder ), path );
}

// The single threaded build may not wait on its only thread: the list and the preview come back in callbacks, the
// preview by fetch, and it is read when it is here. A failed request answers with its error instead of throwing
void sDownloadPreviewAsync(
    const std::string& cloudId, std::function<void( const MR::Expected<DownloadedPreview>& )> onDone )
{
    WebServices::PatientService::getFilesDataAsync(
        cloudId, WebServices::WebAuthorization::instance().getAccessToken(),
        [cloudId,
         onDone = std::move( onDone )]( const MR::Expected<std::vector<WebServices::PatientService::FileData>>& files )
        {
            const auto file = sFindPreviewFile( cloudId, files );
            if ( !file )
            {
                onDone( MR::unexpected( file.error() ) );
                return;
            }
            auto folder = std::make_shared<MR::UniqueTemporaryFolder>();
            WebServices::DownloadParams params;
            params.url = file->url;
            params.filePath = *folder / PathUtils::stringToPath( file->filePath );
            params.async = true;
            params.postCollback = [folder, onDone]( const std::filesystem::path& path, const std::string& error )
            {
                if ( !error.empty() )
                {
                    onDone( MR::unexpected( error ) );
                    return;
                }
                onDone( sReadPreview( folder, path ) );
            };
            WebServices::downloadFile( params );
        } );
}

} // namespace

OpenCase::OpenCase()
{
    sInstance = this;
}

OpenCase::~OpenCase()
{
    sInstance = nullptr;
}

OpenCase* OpenCase::instance()
{
    return sInstance;
}

void OpenCase::init( MR::Viewer* viewer_ )
{
    MR::ViewerPlugin::init( viewer_ );
    connect( viewer_ );
}

void OpenCase::shutdown()
{
    disconnect();
    MR::ViewerPlugin::shutdown();
}

void OpenCase::setTokenAndOpenCase_(
    const std::string& token, const std::string& cloudId, const std::string& revisionUid )
{
    const auto publicToken = Utils::Strings::trimAscii( token );
    if ( !sCanBeSentInHeader( publicToken ) )
    {
        Logs::error( "The public token of the link is empty or holds characters a request header cannot carry" );
        reportOpenError_(
            _t( "This link is incomplete or damaged. Open the whole link from your doctor's message, or "
                "ask your doctor to send it again." ) );
        return;
    }

    WebServices::WebAuthorization::instance().setPublicToken( publicToken );
    downloadCaseFile_( cloudId, revisionUid );
}

void OpenCase::reportOpenError_( const std::string& error )
{
    MR::showError( fmt::format( "{}\n\n{}", s_tr( "Cannot open the case." ), translateError( error ) ) );
    initializeApp_ = true;
}

void OpenCase::preDraw_()
{
    // asked for by argv or the page query; taken once
    if ( CaseManagement::hasCaseToOpen() )
    {
        CaseManagement::OpenCaseRequest request;
        CaseManagement::updateOpenCaseRequest(
            [&request]( CaseManagement::OpenCaseRequest& stored )
            {
                request = stored;
                stored.caseCode.clear();
            } );
        setTokenAndOpenCase_( request.publicToken, request.caseCode, request.revisionUid );
    }

    if ( initializeApp_ )
    {
        initializeApp_ = false;
        Application::markInitialized();
    }

    /*
            if ( const auto preloadPlugin = PreloadPlugin::instance();
                 preloadPlugin && !preloadPlugin->isPreloadComplete() )
            {
                return;
            }
    */
}

void OpenCase::downloadCaseFile_( const std::string& cloudId, const std::string& revisionUid )
{
    Logs::info( "Opening case from server with id {}", cloudId );

    const auto callbackSuccess = [this, revisionUid]()
    {
        // switch to prefer revision with uid after case opening ( may be name of revision instead uid )
        if ( !revisionUid.empty() )
        {
            auto jawPair = DataModel::getJawPairByUid( revisionUid );
            if ( !jawPair )
                jawPair = DataModel::getJawPairByRevisionName( revisionUid );
            if ( jawPair && jawPair != DataModel::getActiveJawPair() )
            {
                DataModel::getActiveJawPair()->setVisible( false );
                DataModel::switchJawPair( DataModel::getJawPairIndex( jawPair ) );
            }
        }

        const auto& jawPair = DataModel::getActiveJawPair();

        // Jump is shown as config says, as it is in the other applications; AfterFinal opens on its stage
        jawPair->enableVirtualBiteJump( DataModel::isVirtualBiteShownOnCaseOpen( jawPair ) );
        auto& stageController = DataModel::StageController::instance();
        const bool withBiteJump = DataModel::hasBiteJumpStage( jawPair );
        if ( withBiteJump || !stageController.isFinalActive() )
            (void)stageController.switchToFinal( withBiteJump );

        sSetJawsTransforms( jawPair, DataModel::StageController::instance().getFinal().index );
        sSetTeethTransforms( jawPair, DataModel::StageController::instance().getFinal().index );

        DataModel::signal()( Event::Type::CaseOpened );

        sSetupVisibilityOnCaseOpened();

        CameraUtils::setFrontView( MR::Viewer::instance()->viewport().id );

#ifndef EMSCRIPTEN
        // enable animation mode in staging player
        if ( const auto stagePlayerPlugin = StagePlayerPlugin::instance() )
            stagePlayerPlugin->enableAnimatingMode( true );
#endif
        AnimationWidget::instance()->initData(
            jawPair, DataModel::ExactToothType::Any, MR::Viewer::instanceRef().viewport_list[0].id );
        AnimationWidget::instance()->start();

        initializeApp_ = true;
    };
    // the curtain of the page stays up until the application is initialized, so no progress of our own is shown
    const auto onDownloaded = [cloudId, callbackSuccess, this]( const MR::Expected<DownloadedPreview>& downloaded )
    {
        if ( !downloaded )
        {
            reportOpenError_( downloaded.error() );
            return;
        }
        if ( const auto attached = CaseManagement::attachCase( downloaded->parsed ); !attached )
        {
            reportOpenError_( attached.error() );
            return;
        }
        DataModel::Case::instance().setCloudCMSId( cloudId );
        callbackSuccess();
    };

    if ( Threading::isSingleThread() )
        sDownloadPreviewAsync( cloudId, onDownloaded );
    else
        Threading::runInBackground(
            Threading::MainThread::viewer(), [cloudId]() { return sDownloadPreviewSync( cloudId ); }, onDownloaded );
}

MRVIEWER_PLUGIN_REGISTRATION( OpenCase )
