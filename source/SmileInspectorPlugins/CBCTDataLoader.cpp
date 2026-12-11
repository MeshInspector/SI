#include "CBCTDataLoader.h"

#include "CBCT/AICBCTSegmentationManager.h"

#include "SmileInspectorCommonPlugins/UIShowModal.h"

#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"

#include "DataModel/CBCTLoader.h"
#include "DataModel/SkullVoxels.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"
#include "MRMesh/MRZip.h"
#include "MRViewer/MRCommandLoop.h"

#include <fmt/ranges.h>

#include <algorithm>

namespace
{

CBCTDataLoader* sInstance{ nullptr };

// a name recorded before the archives were named in full stands for cbct_<name>.zip
std::string sArchiveNameOnServer( const std::filesystem::path& cbctDataName )
{
    return cbctDataName.extension() == u8".zip" ? PathUtils::pathToString( cbctDataName )
                                                : "cbct_" + PathUtils::pathToString( cbctDataName ) + ".zip";
}

std::vector<WebServices::CMSFileInfo> sLatestFirst( std::vector<WebServices::CMSFileInfo> files )
{
    // ISO 8601 timestamps compare as text
    std::sort(
        files.begin(), files.end(), []( const WebServices::CMSFileInfo& a, const WebServices::CMSFileInfo& b )
        { return a.updatedAt > b.updatedAt; } );
    return files;
}

// the exact length keeps the uploads of a folder "scan_old" out of those of "scan"
bool sIsUploadOfFolder( const std::string& key, const std::string& folderUploadStart )
{
    constexpr size_t cTimeDigits = 14;
    const std::string_view zipExtension = ".zip";
    if ( key.size() != folderUploadStart.size() + cTimeDigits + zipExtension.size() ||
         !key.starts_with( folderUploadStart ) || !key.ends_with( zipExtension ) )
        return false;
    const auto timeBegin = key.begin() + folderUploadStart.size();
    return std::all_of( timeBegin, timeBegin + cTimeDigits, []( char c ) { return c >= '0' && c <= '9'; } );
}

bool sHasFile( const std::vector<WebServices::CMSFileInfo>& caseFiles, const std::string& key )
{
    return std::any_of(
        caseFiles.begin(), caseFiles.end(),
        [&key]( const WebServices::CMSFileInfo& file ) { return file.key == key; } );
}

} // namespace

CBCTDataLoader::CBCTDataLoader()
{
    sInstance = this;
}

CBCTDataLoader::~CBCTDataLoader()
{
    sInstance = nullptr;
}

CBCTDataLoader* CBCTDataLoader::instance()
{
    return sInstance;
}

void CBCTDataLoader::init( MR::Viewer* _viewer )
{
    MR::ViewerPlugin::init( _viewer );
    dataConnection_ = DataModel::signal().connect(
        [this]( const Event& event )
        {
            if ( event.type() == Event::Type::CaseOpened )
            {
                runTaskLoadCBCT_();
            }
            else if ( event.type() == Event::Type::CaseClosed )
            {
                stopTaskLoadCBCT_();
            }
        } );
}

void CBCTDataLoader::shutdown()
{
    dataConnection_.disconnect();
    MR::ViewerPlugin::shutdown();
}

bool CBCTDataLoader::isCBCTLoading() const
{
    const auto state = TaskManager::instance().getTaskState( taskId_ );
    return state && ( *state == TaskManager::TaskState::Pending || *state == TaskManager::TaskState::Running );
}

MR::Expected<void> CBCTDataLoader::checkCBCTScanAvailable( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    if ( sInstance && sInstance->isCBCTLoading() )
        return MR::unexpected( CBCT_LOADING );

    if ( const auto checkExists = DataModel::checkCBCTScanExists( jawPair ); !checkExists )
        return checkExists;

    return {};
}

std::string CBCTDataLoader::uploadedArchivePrefix( const std::filesystem::path& folder )
{
    // a folder picked with a trailing separator has no file name of its own
    std::string folderName =
        PathUtils::pathToString( ( folder.has_filename() ? folder : folder.parent_path() ).filename() );
    // a dot would be taken for the extension when the archive gets its .zip
    std::replace( folderName.begin(), folderName.end(), '.', '_' );
    return folderName + "_";
}

void CBCTDataLoader::runTaskLoadCBCT_()
{
    taskId_ = -1;
    ++caseGeneration_;

    const DataModel::CBCTSource source = DataModel::getCaseCBCTSource();
    for ( const auto& jawPair : DataModel::Case::instance().getJawPairs() )
    {
        if ( !jawPair->getCBCTSource().empty() && jawPair->getCBCTSource() != source )
            Logs::warn( "Load CBCT: jaw pair {} recorded another CBCT, it takes that of the case", jawPair->getUid() );
    }
    // a case saved with several CBCTs keeps the one chosen now, whichever setup gets active meanwhile
    DataModel::setCaseCBCTSource( source );
    const bool fromCloud = DataModel::isCaseOpenedFromCMS();
    // a new case comes with the skull of its own data already loaded
    const auto skull = DataModel::getCBCT( DataModel::getActiveJawPair() );
    if ( source.empty() || ( skull && skull->getSource().sameData( source ) ) )
        return;
    if ( source.folder.empty() && !fromCloud )
    {
        Logs::warn(
            "Load CBCT: the CBCT is kept in the cloud as {}, and the case is not opened from the cloud",
            PathUtils::pathToString( source.nameOnServer ) );
        return;
    }

    std::shared_ptr<TaskLoader> task = std::make_shared<TaskLoader>();
    task->name = "Load CBCT for case " +
        ( fromCloud ? DataModel::Case::instance().getCloudCMSId() : DataModel::Case::instance().getCaseName() );
    task->priority = 0;
    task->source_ = source;
    if ( fromCloud )
        task->caseCode_ = DataModel::Case::instance().getCloudCMSId();
    task->caseGeneration_ = caseGeneration_;
    task->onError = [caseGeneration = caseGeneration_]( const std::string& error )
    {
        MR::CommandLoop::appendCommand( [error, caseGeneration]() { showLoadFailed_( error, caseGeneration ); } );
    };
    taskId_ = TaskManager::instance().addTask( std::move( task ) );
}

void CBCTDataLoader::stopTaskLoadCBCT_()
{
    ++caseGeneration_;
    TaskManager::instance().stopTask( taskId_ );
    TaskManager::instance().blockRunTask( taskId_ );
}

bool CBCTDataLoader::isCaseOpenedAs_( int caseGeneration )
{
    return sInstance && sInstance->caseGeneration_ == caseGeneration && DataModel::isCaseOpened();
}

void CBCTDataLoader::setCaseSkull_(
    const std::shared_ptr<DataModel::SkullVoxels>& skullObject, const DataModel::CBCTSource& recordedSource,
    int caseGeneration )
{
    // another case is opened, or the CBCT of this one replaced meanwhile
    if ( !isCaseOpenedAs_( caseGeneration ) || DataModel::getCaseCBCTSource() != recordedSource )
        return;
    DataModel::setCaseCBCT( recordedSource, skullObject );
}

void CBCTDataLoader::showLoadFailed_( const std::string& error, int caseGeneration )
{
    if ( error == MR::stringOperationCanceled() || !isCaseOpenedAs_( caseGeneration ) )
        return;
    HelpersUI::ImGuiShowModalDialog(
        { .dialogType = HelpersUI::ModalDialogType::Error,
          .name = s_tr( "CBCT not loaded" ),
          .texts = { { fmt::format( f_tr( "The CBCT of the case could not be loaded:\n{}" ), error ) } } } );
}

MR::Expected<std::shared_ptr<TaskManager::ITaskResult>> CBCTDataLoader::TaskLoader::run()
{
    if ( !DataModel::isCaseOpened() )
        return MR::unexpected( CHECKER_NO_CASE_OPENED );

    failures_.clear();
    const auto skullObject = loadSkull_();
    if ( isCanceled() )
        return MR::unexpected( MR::stringOperationCanceled() );
    if ( !skullObject )
        return MR::unexpected( failuresText_() );

    MR::CommandLoop::appendCommand( [skullObject, source = source_, caseGeneration = caseGeneration_]
                                    { setCaseSkull_( skullObject, source, caseGeneration ); } );
    return std::make_shared<TaskManager::ITaskResult>();
}

std::shared_ptr<DataModel::SkullVoxels> CBCTDataLoader::TaskLoader::loadSkull_()
{
    std::shared_ptr<DataModel::SkullVoxels> skullObject;
    if ( !source_.folder.empty() )
        skullObject = takeSkull_( readFolder_( source_.folder, PathUtils::pathToString( source_.folder ) ) );
    if ( skullObject || caseCode_.empty() || isCanceled() )
        return skullObject;

    const auto downloadFolder = MR::UniqueTemporaryFolder();
    // a recorded archive that failed is a failure, not a reason to take another one in its place
    if ( !source_.nameOnServer.empty() )
        skullObject = takeSkull_( readServerArchive_( sArchiveNameOnServer( source_.nameOnServer ), downloadFolder ) );
    else
        skullObject = loadMissingFolderFromCloud_( downloadFolder );
    return skullObject;
}

std::shared_ptr<DataModel::SkullVoxels> CBCTDataLoader::TaskLoader::loadMissingFolderFromCloud_(
    const std::filesystem::path& downloadFolder )
{
    const auto caseZips = CaseManagement::findCaseFilesOnServerByExtension( caseCode_, ".zip" );
    if ( !caseZips )
    {
        Logs::warn( "Load CBCT: the files of the cloud case are not listed: {}", caseZips.error() );
        failures_.push_back(
            fmt::format( f_tr( "Failed to look for CBCT data in the cloud case: {}" ), caseZips.error() ) );
        return nullptr;
    }

    const auto archives = cloudArchivesForFolder_( caseZips.value() );
    if ( archives.empty() )
    {
        Logs::warn(
            "Load CBCT: no CBCT data found in the cloud case in place of {}",
            PathUtils::pathToString( source_.folder ) );
        failures_.push_back( s_tr( "No CBCT data found in the cloud case to load instead" ) );
    }

    std::shared_ptr<DataModel::SkullVoxels> skullObject;
    for ( auto archive = archives.begin(); archive != archives.end() && !skullObject && !isCanceled(); ++archive )
    {
        skullObject = takeSkull_( readServerArchive_( *archive, downloadFolder ) );
        if ( skullObject )
            Logs::info(
                "Load CBCT: folder {} is missing, loaded {} from the cloud case",
                PathUtils::pathToString( source_.folder ), *archive );
    }
    return skullObject;
}

std::vector<std::string> CBCTDataLoader::TaskLoader::cloudArchivesForFolder_(
    const std::vector<WebServices::CMSFileInfo>& caseZips ) const
{
    const std::string folderUploadStart =
        DataModel::composeCaseFileCbctNameForCMS( caseCode_, uploadedArchivePrefix( source_.folder ) );
    const std::string uploadStart = DataModel::composeCaseFileCbctNameForCMS( caseCode_, {} );
    std::vector<std::string> ownUploads;
    std::vector<WebServices::CMSFileInfo> otherUploads;
    for ( const auto& file : caseZips )
    {
        if ( sIsUploadOfFolder( file.key, folderUploadStart ) )
            ownUploads.push_back( file.key );
        else if ( file.key.starts_with( uploadStart ) )
            otherUploads.push_back( file );
    }
    // the time in the name has a fixed width: the latest sorts first as text
    std::sort( ownUploads.begin(), ownUploads.end(), std::greater<>() );

    std::vector<std::string> archivesMostFittingFirst = std::move( ownUploads );
    for ( const auto& file : sLatestFirst( std::move( otherUploads ) ) )
        archivesMostFittingFirst.push_back( file.key );
    for ( const std::string& preparedForAI :
          { AICBCTSegmentationManager::preparedCTDataNames( caseCode_ ).zip,
            AICBCTSegmentationManager::legacyPreparedCTDataNames().zip } )
    {
        if ( sHasFile( caseZips, preparedForAI ) )
            archivesMostFittingFirst.push_back( preparedForAI );
    }
    return archivesMostFittingFirst;
}

std::shared_ptr<DataModel::SkullVoxels> CBCTDataLoader::TaskLoader::takeSkull_(
    MR::Expected<std::shared_ptr<DataModel::SkullVoxels>> attempt )
{
    if ( attempt )
        return std::move( attempt.value() );
    if ( attempt.error() != MR::stringOperationCanceled() )
        failures_.push_back( std::move( attempt.error() ) );
    return nullptr;
}

std::string CBCTDataLoader::TaskLoader::failuresText_() const
{
    if ( failures_.empty() )
        return s_tr( "No CBCT data loaded" );
    return fmt::format( "{}", fmt::join( failures_, "\n" ) );
}

MR::Expected<std::shared_ptr<DataModel::SkullVoxels>> CBCTDataLoader::TaskLoader::readFolder_(
    const std::filesystem::path& folder, const std::string& sourceText )
{
    std::error_code ec;
    if ( !std::filesystem::exists( folder, ec ) )
    {
        Logs::warn( "Load CBCT: folder not found: {}", sourceText );
        return MR::unexpected( fmt::format( f_tr( "CBCT folder not found: {}" ), sourceText ) );
    }
    if ( isCanceled() )
        return MR::unexpected( MR::stringOperationCanceled() );

    auto dicom = Utils::loadCBCTData( folder, 4 );
    auto skullObject = dicom ? Utils::createSkullObject( std::move( dicom ), source_ ) : nullptr;
    if ( !skullObject )
    {
        Logs::warn( "Load CBCT: no CBCT data read from {}", sourceText );
        return MR::unexpected( fmt::format( f_tr( "No CBCT data read from {}" ), sourceText ) );
    }
    return skullObject;
}

MR::Expected<std::shared_ptr<DataModel::SkullVoxels>> CBCTDataLoader::TaskLoader::readServerArchive_(
    const std::string& fileNameOnServer, const std::filesystem::path& downloadFolder )
{
    const auto downloaded = downloadFromServer_( fileNameOnServer, downloadFolder );
    if ( !downloaded )
    {
        Logs::warn( "Load CBCT: archive {} not downloaded: {}", fileNameOnServer, downloaded.error() );
        return MR::unexpected(
            fmt::format( f_tr( "CBCT archive {} not downloaded: {}" ), fileNameOnServer, downloaded.error() ) );
    }
    if ( isCanceled() )
        return MR::unexpected( MR::stringOperationCanceled() );

    const auto unpackedFolder = downloadFolder / PathUtils::stringToPath( fileNameOnServer ).stem();
    std::error_code ec;
    std::filesystem::create_directories( unpackedFolder, ec );
    if ( const auto unzipped = MR::decompressZip( downloaded.value(), unpackedFolder ); !unzipped )
    {
        Logs::warn( "Load CBCT: archive {} not unpacked: {}", fileNameOnServer, unzipped.error() );
        return MR::unexpected(
            fmt::format( f_tr( "CBCT archive {} not unpacked: {}" ), fileNameOnServer, unzipped.error() ) );
    }
    if ( isCanceled() )
        return MR::unexpected( MR::stringOperationCanceled() );

    return readFolder_( unpackedFolder, fileNameOnServer );
}

MR::Expected<std::filesystem::path> CBCTDataLoader::TaskLoader::downloadFromServer_(
    const std::string& fileNameOnServer, const std::filesystem::path& targetFolder )
{
    const auto res = CaseManagement::getFileFromCaseSync(
        targetFolder, fileNameOnServer, false, getDownloadProgressCallback_( fileNameOnServer ) );
    if ( res )
        return res.value().path;

    return MR::unexpected( res.error() );
}

MR::ProgressCallback CBCTDataLoader::TaskLoader::getDownloadProgressCallback_( const std::string& fileName )
{
    auto lastPercent = std::make_shared<int>( -1 );
    return [fileName, lastPercent, this]( float progress )
    {
        if ( isCanceled() )
            return false;

        int percent = static_cast<int>( progress * 100.0f );
        if ( percent > *lastPercent )
        {
            *lastPercent = percent;
            Logs::info( "Downloading \"{}\" - {}%", fileName, percent );
        }
        return true;
    };
}

MRVIEWER_PLUGIN_REGISTRATION( CBCTDataLoader )
