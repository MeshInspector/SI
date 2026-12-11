#include "CaseManagementFiles.h"

#include "CaseManagementInternal.h"
#include "DataModelCheckers.h"
#include "i18n.h"
#include "Threading.h"
#include "WebServices/LCSCommunication.h"

#include "Utils/StringUtils.h"

#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"

namespace
{

constexpr bool sSaveManifestOnServer = false;
// How many files of a case one request of the list asks for
constexpr int cCaseFilesPageSize = 50;

MR::Expected<std::filesystem::path> sCreateManifestFileFromManifestData(
    const Json::Value& manifestJson, const std::filesystem::path& folder )
{
    auto manifestFile = folder / MANIFEST_FILE_NAME;
    if ( !MR::serializeJsonValue( manifestJson, manifestFile ) )
        return MR::unexpected( fmt::format( f_tr( "Cannot write manifest file {}" ), MR::utf8string( manifestFile ) ) );

    return manifestFile;
}

CaseManagement::ManifestFilesDesc sGetManifestFilesDesc( const Json::Value& manifestJson )
{
    CaseManagement::ManifestFilesDesc files;
    MLHelpers::JsonReflection::deserializeObject<
        MLHelpers::JsonReflection::Flags::allowRawJson | MLHelpers::JsonReflection::Flags::allowUnusedItems |
        MLHelpers::JsonReflection::Flags::allowMissingItems>( files, manifestJson["files"] );
    return files;
}

std::vector<CaseManagement::ManifestFileDesc> sGetFilesListByType(
    const Json::Value& manifestJson, const WebServices::CMSFileType type )
{
    std::vector<CaseManagement::ManifestFileDesc> files;
    for ( const auto& [name, desc] : sGetManifestFilesDesc( manifestJson ) )
    {
        if ( desc.type == type )
        {
            files.push_back( { name, desc } );
        }
    }
    return files;
}

MR::Expected<std::vector<std::filesystem::path>> sSaveFilesLocally(
    const std::filesystem::path& folderTo, const std::vector<CaseManagement::SaveFileData>& filesData,
    MR::ProgressCallback progressCb )
{
    std::vector<std::filesystem::path> targetPaths;

    const auto countFiles = filesData.size();
    float progressStep = 1.f / countFiles;
    float progressEnd = 0.f;
    for ( const auto& fileData : filesData )
    {
        auto filePathRelative = MR::pathFromUtf8( fileData.pathOnServer );
        if ( filePathRelative.empty() )
            filePathRelative = fileData.path.filename();

        const auto fileFolder = folderTo / filePathRelative.parent_path();
        std::error_code ec;
        std::filesystem::create_directories( fileFolder, ec );
        if ( ec )
            return MR::unexpected(
                fmt::format(
                    f_tr( "Create directories {} failed: {}" ), MR::utf8string( fileFolder ),
                    MR::systemToUtf8( ec.message() ) ) );

        const auto filePathTo = fileFolder / filePathRelative.filename();

        if ( filePathTo != fileData.path )
        {
            Logs::debug( "{} -> {}", MR::utf8string( fileData.path ), MR::utf8string( filePathTo ) );

            if ( fileData.allowDeleteSourceFile )
            {
                std::filesystem::rename( fileData.path, filePathTo, ec );
                if ( ec )
                    return MR::unexpected(
                        fmt::format(
                            f_tr( "Can't move file {} to {} failed: {}" ), MR::utf8string( fileData.path ),
                            MR::utf8string( filePathTo ), MR::systemToUtf8( ec.message() ) ) );
                Logs::debug(
                    "Move file {} to {} successfully", MR::utf8string( fileData.path ), MR::utf8string( filePathTo ) );
            }
            else
            {
                std::filesystem::copy_file( fileData.path, filePathTo, ec );
                if ( ec )
                    return MR::unexpected(
                        fmt::format(
                            f_tr( "Can't copy file {} to {} failed: {}" ), MR::utf8string( fileData.path ),
                            MR::utf8string( filePathTo ), MR::systemToUtf8( ec.message() ) ) );
                Logs::debug(
                    "Copy file {} to {} successfully", MR::utf8string( fileData.path ), MR::utf8string( filePathTo ) );
            }
        }
        progressEnd += progressStep;
        if ( !MR::reportProgress( progressCb, progressEnd ) )
            return MR::unexpected( MR::stringOperationCanceled() );

        targetPaths.push_back( filePathTo );
    }
    return targetPaths;
}

void sUpdateManifest(
    const std::vector<WebServices::CMSFile>& uploaded,
    const std::vector<std::optional<WebServices::CMSFileDescription>>& descForManifest )
{
    if ( descForManifest.empty() )
        return;

    if ( uploaded.size() != descForManifest.size() )
    {
        MLHelpers::fatalError( "Invalid parameters" );
        return;
    }

    // append new files descriptions to manifest
    bool needToUpdate = false;
    CaseManagement::ManifestFilesDesc manifestFilesDesc;
    for ( size_t index = 0; index < uploaded.size(); ++index )
    {
        if ( descForManifest[index] )
        {
            auto descWithUid = descForManifest[index].value();
            descWithUid.uuid = uploaded[index].uuid;
            manifestFilesDesc[uploaded[index].name] = descWithUid;
            needToUpdate = true;
        }
    }
    if ( needToUpdate )
        (void)CaseManagement::updateManifest( manifestFilesDesc, {}, false );
}

#ifndef EMSCRIPTEN
MR::Expected<std::vector<WebServices::CMSFileDownloadResult>> sGetFilesLocally(
    const std::filesystem::path& folderFrom, const std::filesystem::path& folderTo,
    const std::vector<std::string>& files, MR::ProgressCallback progressCb )
{
    std::vector<CaseManagement::SaveFileData> filesData;
    for ( const auto& relativePath : files )
    {
        const auto pathFrom = folderFrom / MR::pathFromUtf8( relativePath );
        if ( !std::filesystem::exists( pathFrom ) )
            return MR::unexpected( fmt::format( f_tr( "File {} not found" ), MR::utf8string( pathFrom ) ) );

        filesData.push_back(
            CaseManagement::SaveFileData{
                .path = pathFrom, .pathOnServer = relativePath, .allowDeleteSourceFile = false } );
    }
    const auto res = sSaveFilesLocally( folderTo, filesData, progressCb );
    if ( !res )
        return MR::unexpected( res.error() );

    std::vector<WebServices::CMSFileDownloadResult> results;
    int index = 0;
    for ( const auto& pathTo : res.value() )
    {
        WebServices::CMSFileDownloadResult result;
        result.path = pathTo;
        result.cmsFile.name = files[index++];
        results.push_back( result );
    }
    return results;
}
#endif

// The files of one page of the list that are in place on the server and that @p pickPredicate wants
void sPickCaseFiles(
    const WebServices::CMSFilesInfoResult& page,
    const std::function<bool( const WebServices::CMSFileInfo& )>& pickPredicate,
    std::vector<WebServices::CMSFileInfo>& files )
{
    for ( const auto& fileInfo : page.data )
    {
        if ( ( fileInfo.status == "UPLOADED" || fileInfo.status == "REUPLOAD" ) && pickPredicate( fileInfo ) )
            files.push_back( fileInfo );
    }
}

struct FindCaseFilesAsyncState
{
    std::string codeCMSId;
    std::string searchTerm;
    std::function<bool( const WebServices::CMSFileInfo& )> pickPredicate;
    WebServices::CaseFilesOrder order = WebServices::CaseFilesOrder::UpdatedDesc;
    std::vector<WebServices::CMSFileInfo> files;
    std::function<void( const MR::Expected<std::vector<WebServices::CMSFileInfo>>& )> onDone;
    std::function<void( const std::string& error )> onPageFailed;
};

// One page after another, as the synchronous search goes: the callback of each asks for the next. A page that does
// not come ends the search with what the pages before it gave, as the synchronous one does
void sFindNextCaseFilesPageAsync( const std::shared_ptr<FindCaseFilesAsyncState>& state, const int page )
{
    WebServices::getCaseFilesListAsync(
        state->codeCMSId, state->searchTerm, { .page = page, .pageSize = cCaseFilesPageSize, .order = state->order },
        [state]( const MR::Expected<WebServices::CMSFilesInfoResult>& result )
        {
            if ( !result )
            {
                if ( state->onPageFailed )
                    state->onPageFailed( result.error() );
                state->onDone( state->files );
                return;
            }
            sPickCaseFiles( *result, state->pickPredicate, state->files );
            if ( !result->hasNext )
            {
                state->onDone( state->files );
                return;
            }
            sFindNextCaseFilesPageAsync( state, result->pageNumber + 1 );
        } );
}

} // namespace

namespace CaseManagement
{

Json::Value createManifestJson( const std::vector<ManifestFileDesc>& filesDesc )
{
    Json::Value json;

    std::map<std::string, WebServices::CMSFileDescription> files;
    for ( const auto& [fileName, desc] : filesDesc )
        files[fileName] = desc;

    json["files"] = MLHelpers::JsonReflection::serializeObject<MLHelpers::JsonReflection::Flags::allowRawJson>( files );
    return json;
}

MR::Expected<std::filesystem::path> createManifestFile(
    const std::filesystem::path& folder,
    const std::vector<std::pair<std::string, WebServices::CMSFileDescription>>& files )
{
    const auto manifestJson = createManifestJson( files );
    return sCreateManifestFileFromManifestData( manifestJson, folder );
}

MR::Expected<Json::Value> getManifest( const bool )
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return MR::unexpected( checkCaseOpened.error() );

    auto& caseInst = DataModel::Case::instance();
    // Lazily materialize a manifest for cases that don't have one yet (e.g. local cases),
    // so manifest-dependent operations work without eager creation at case-open time.
    if ( caseInst.getManifestJson().empty() )
        caseInst.setManifestJson( createManifestJson( {} ) );

    return caseInst.getManifestJson();
}

MR::Expected<std::vector<ManifestFileDesc>> getFilesListFromManifestByType(
    const WebServices::CMSFileType type, const bool forceUpdateFromServer )
{
    const auto manifestJson = getManifest( forceUpdateFromServer );
    if ( !manifestJson )
        return MR::unexpected( manifestJson.error() );

    return sGetFilesListByType( manifestJson.value(), type );
}

MR::Expected<void> updateManifest(
    const ManifestFilesDesc& filesDesc, const std::vector<std::string>& filesToDelete,
    const bool forceLoadManifestFromServer )
{
    if ( filesDesc.empty() && filesToDelete.empty() )
        return MR::unexpected( s_tr( "No files to update" ) );

    const auto resGetManifest = getManifest( forceLoadManifestFromServer );
    if ( !resGetManifest )
        return MR::unexpected( resGetManifest.error() );

    auto manifestJson = resGetManifest.value();
    auto manifestFilesDesc = sGetManifestFilesDesc( manifestJson );
    // add files
    for ( const auto& [name, desc] : filesDesc )
    {
        manifestFilesDesc[name] = desc;
    }
    // remove files
    for ( const auto& name : filesToDelete )
    {
        if ( manifestFilesDesc.contains( name ) )
            manifestFilesDesc.erase( name );
    }
    manifestJson["files"] =
        MLHelpers::JsonReflection::serializeObject<MLHelpers::JsonReflection::Flags::allowRawJson>( manifestFilesDesc );

    if ( DataModel::isCaseOpenedFromCMS() && sSaveManifestOnServer )
    {
        // create manifest file
        MR::UniqueTemporaryFolder tempFolder( nullptr );
        const auto resCreateManifestFile = sCreateManifestFileFromManifestData( manifestJson, tempFolder );
        if ( !resCreateManifestFile )
            return MR::unexpected( resCreateManifestFile.error() );

        // upload manifest file to server
        const auto result = WebServices::uploadFileToServerSync(
            DataModel::Case::instance().getCloudCMSId(), resCreateManifestFile.value() );
        if ( result )
            DataModel::Case::instance().setManifestJson( std::move( manifestJson ) );
        else
            return MR::unexpected( fmt::format( f_tr( "Failed to upload manifest to server: {} " ), result.error() ) );
    }
    else
        DataModel::Case::instance().setManifestJson( std::move( manifestJson ) );

    return {};
}

MR::Expected<WebServices::CMSFileDownloadResult> getFileFromCaseByTypeFromManifest(
    const std::filesystem::path& folder, const WebServices::CMSFileType type, const bool forceLoadManifestFromServer,
    const bool ignoreLock, MR::ProgressCallback progressCb )
{
    const auto resFindFiles = getFilesListFromManifestByType( type, forceLoadManifestFromServer );
    if ( !resFindFiles )
        return MR::unexpected( resFindFiles.error() );

    std::string error;
    std::vector<WebServices::CMSFileDownloadResult> results;
    for ( const auto& fileInfo : resFindFiles.value() )
    {
        const auto resLoad = getFileFromCaseSync( folder, fileInfo.first, ignoreLock, progressCb );
        if ( resLoad )
            return resLoad.value();
        error = resLoad.error();
    }
    if ( !error.empty() )
        return MR::unexpected( error );

    return MR::unexpected( s_tr( "File not found" ) );
}

MR::Expected<std::vector<WebServices::CMSFileDownloadResult>> getFilesFromCaseByTypeFromManifest(
    const std::filesystem::path& folder, const WebServices::CMSFileType type, const bool forceLoadManifestFromServer,
    const bool ignoreLock, MR::ProgressCallback progressCb )
{
    const auto resFindFiles = getFilesListFromManifestByType( type, forceLoadManifestFromServer );
    if ( !resFindFiles )
        return MR::unexpected( resFindFiles.error() );

    std::string error;
    std::vector<WebServices::CMSFileDownloadResult> results;
    for ( const auto& fileInfo : resFindFiles.value() )
    {
        const auto resLoad = getFileFromCaseSync( folder, fileInfo.first, ignoreLock, progressCb );
        if ( resLoad )
            results.push_back( resLoad.value() );
        else
            error = resLoad.error();
    }
    if ( results.empty() && !error.empty() )
        return MR::unexpected( error );

    return results;
}

MR::Expected<void> deleteFileFromServerWithUpdatingManifest(
    const WebServices::CMSFile& file, const bool forceLoadManifestFromServer, MR::ProgressCallback progressCb )
{
    return deleteFilesFromServerWithUpdatingManifest( { file }, forceLoadManifestFromServer, progressCb );
}

MR::Expected<void> deleteFilesFromServerWithUpdatingManifest(
    const std::vector<WebServices::CMSFile>& files, const bool forceLoadManifestFromServer,
    MR::ProgressCallback progressCb )
{
    if ( const auto checkCaseOpenedFromCMS = DataModel::checkCaseOpenedFromCMS(); !checkCaseOpenedFromCMS )
        return MR::unexpected( checkCaseOpenedFromCMS.error() );

    if ( files.size() < 1 )
        return MR::unexpected( s_tr( "No files for deleting" ) );

    const auto cloudId = DataModel::Case::instance().getCloudCMSId();

    const auto resGetManifest = getManifest( forceLoadManifestFromServer );
    if ( !resGetManifest )
        return MR::unexpected( resGetManifest.error() );

    const auto manifestFilesDesc = sGetManifestFilesDesc( resGetManifest.value() );
    const auto countFiles = files.size();

    std::vector<std::string> filesToDeleteFromManifest;
    std::string error;
    float progressStep = 1.f / countFiles;
    for ( size_t index = 0; index < countFiles; ++index )
    {
        const auto& file = files[index];

        if ( manifestFilesDesc.contains( file.name ) )
            filesToDeleteFromManifest.push_back( file.name );

        auto resDelete = WebServices::deleteFileOnServer( cloudId, file.name );
        if ( resDelete )
            filesToDeleteFromManifest.push_back( file.name );
        else
            error = resDelete.error();

        const auto progressEnd = ( index + 1 ) * progressStep;
        if ( !MR::reportProgress( progressCb, progressEnd ) )
            error = MR::stringOperationCanceled();
    }

    if ( !filesToDeleteFromManifest.empty() )
    {
        const auto resUpdateManifest = updateManifest( {}, filesToDeleteFromManifest, false );
        if ( !resUpdateManifest )
            return MR::unexpected( resUpdateManifest.error() );
    }

    if ( !error.empty() )
        return MR::unexpected( error );

    return {};
}

MR::Expected<std::vector<WebServices::CMSFileInfo>> findCaseFilesOnServerByExtension(
    const std::string& codeCMSId, const std::string& extension )
{
    if ( !extension.starts_with( "." ) )
        return MR::unexpected( s_tr( "Incorrect file extesion" ) );

    return findCaseFilesOnServerByExtensions( codeCMSId, { extension } );
}

MR::Expected<std::vector<WebServices::CMSFileInfo>> findCaseFilesOnServerByExtensions(
    const std::string& codeCMSId, const std::vector<std::string>& extensions )
{
    if ( extensions.empty() )
        return MR::unexpected( s_tr( "No file extesions" ) );

    const auto checkExtension = [extensions]( const WebServices::CMSFileInfo& fileInfo )
    {
        const std::filesystem::path path = MR::pathFromUtf8( fileInfo.key );
        const auto extension = Utils::Strings::toLowerAnsi( PathUtils::pathToString( path.extension() ) );
        return std::find_if(
                   extensions.begin(), extensions.end(),
                   [extension]( const auto& value ) { return extension == value; } ) != extensions.end();
    };
    return findCaseFilesOnServer( codeCMSId, {}, checkExtension );
}

MR::Expected<std::vector<WebServices::CMSFileInfo>> findCaseFilesOnServer(
    const std::string& codeCMSId, const std::string& searchTerm,
    std::function<bool( const WebServices::CMSFileInfo& )> pickPredicate )
{
    std::vector<WebServices::CMSFileInfo> files;
    int page = 0;
    while ( true )
    {
        const auto result =
            WebServices::getCaseFilesList( codeCMSId, searchTerm, { .page = page, .pageSize = cCaseFilesPageSize } );
        if ( !result )
            break;

        sPickCaseFiles( *result, pickPredicate, files );
        if ( !result->hasNext )
            break;
        page = result->pageNumber + 1;
    }
    return files;
}

void findCaseFilesOnServerAsync(
    const std::string& codeCMSId, const std::string& searchTerm,
    std::function<bool( const WebServices::CMSFileInfo& )> pickPredicate,
    std::function<void( const MR::Expected<std::vector<WebServices::CMSFileInfo>>& files )> onDone,
    const WebServices::CaseFilesOrder order, std::function<void( const std::string& error )> onPageFailed )
{
    sFindNextCaseFilesPageAsync(
        std::make_shared<FindCaseFilesAsyncState>( FindCaseFilesAsyncState{
            .codeCMSId = codeCMSId,
            .searchTerm = searchTerm,
            .pickPredicate = std::move( pickPredicate ),
            .order = order,
            .onDone = std::move( onDone ),
            .onPageFailed = std::move( onPageFailed ) } ),
        0 );
}

MR::Expected<WebServices::CMSFileDownloadResult> getFileFromCaseOnServerSync(
    const std::string& cloudId, const std::filesystem::path& folder, const std::string& fileServerPath,
    const bool ignoreLock, MR::ProgressCallback progressCb )
{
    const auto res = getFilesFromCaseOnServerSync( cloudId, folder, { fileServerPath }, ignoreLock, progressCb );
    if ( res )
        return res.value()[0];
    return MR::unexpected( res.error() );
}

MR::Expected<std::vector<WebServices::CMSFileDownloadResult>> getFilesFromCaseOnServerSync(
    const std::string& cloudId, const std::filesystem::path& folder, const std::vector<std::string>& fileServerPaths,
    const bool ignoreLock, MR::ProgressCallback progressCb )
{
    if ( Threading::isMultiThread() )
    {
        if ( Threading::isMainThread() )
        {
            const std::string error = "Call getFilesFromCaseOnServerSync() from main thread!!!";
            MLHelpers::fatalError( error );
        }
    }

    if ( cloudId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    if ( fileServerPaths.empty() )
        return MR::unexpected( s_tr( "No files for loading" ) );

#if !defined( EMSCRIPTEN ) && !defined( VIEWER_ONLY )
    if ( WebServices::LCS::isLCSRunning() )
    {
        const auto res = WebServices::LCS::getFiles( cloudId, folder, fileServerPaths, progressCb );
        if ( res )
            return res.value();
        Logs::warn( "Get files from LCS error: {}", res.error() );
        // asked of progress itself, not read from error text
        if ( !MR::reportProgress( progressCb, 0.f ) )
            return MR::unexpected( MR::stringOperationCanceled() );
    }
#endif // !EMSCRIPTEN
    return WebServices::downloadFilesFromServerSync( cloudId, folder, fileServerPaths, ignoreLock, progressCb );
}

void getFileFromCaseOnServerAsync(
    const std::string& cloudId, const std::filesystem::path& folder, const std::string& fileServerPath,
    WebServices::PostCMSDownloadCallback postCallback, const bool ignoreLock, MR::ProgressCallback progressCb )
{
    WebServices::downloadFileFromServerAsync( cloudId, folder, fileServerPath, ignoreLock, progressCb, postCallback );
}

MR::Expected<WebServices::CMSFile> saveFileToCaseOnServerSync(
    const std::string& cloudId, const WebServices::UploadFileData& fileData, const bool ignoreLock,
    MR::ProgressCallback progressCb )
{
    const auto res = saveFilesToCaseOnServerSync(
        cloudId, std::vector<WebServices::UploadFileData>{ fileData }, ignoreLock, progressCb );
    if ( res )
        return res.value()[0];
    return MR::unexpected( res.error() );
}

void saveFileToCaseOnServerAsync(
    const std::string& cloudId, const WebServices::UploadFileData& fileData, const bool ignoreLock,
    std::function<void( const MR::Expected<WebServices::CMSFile>& saved )> onDone,
    const MR::ProgressCallback& progressCb )
{
    saveFilesToCaseOnServerAsync(
        cloudId, { fileData }, ignoreLock,
        [onDone = std::move( onDone )]( const MR::Expected<std::vector<WebServices::CMSFile>>& saved )
        {
            if ( saved )
                onDone( saved->front() );
            else
                onDone( MR::unexpected( saved.error() ) );
        },
        progressCb );
}

MR::Expected<std::vector<WebServices::CMSFile>> saveFilesToCaseOnServerSync(
    const std::string& cloudId, const std::vector<WebServices::UploadFileData>& filesData, const bool ignoreLock,
    MR::ProgressCallback progressCb )
{
    if ( Threading::isMultiThread() )
    {
        if ( Threading::isMainThread() )
        {
            const std::string error = "Call saveFilesToCaseOnServerSync() from main thread!!!";
            MLHelpers::fatalError( error );
        }
    }

    if ( cloudId.empty() )
        return MR::unexpected( CASE_CMS_CODE_NOT_SET );

    if ( filesData.empty() )
        return MR::unexpected( s_tr( "No files for loading" ) );

#if !defined( EMSCRIPTEN ) && !defined( VIEWER_ONLY )
    if ( WebServices::LCS::isLCSRunning() )
    {
        const auto res = WebServices::LCS::saveFiles( cloudId, filesData, progressCb );
        if ( res )
            return res.value();
        Logs::warn( "Save files to LCS error: {}", res.error() );
        if ( !MR::reportProgress( progressCb, 0.f ) )
            return MR::unexpected( MR::stringOperationCanceled() );
    }
#endif // !EMSCRIPTEN
    return WebServices::uploadFilesToServerSync( cloudId, filesData, ignoreLock, progressCb );
}

void saveFilesToCaseOnServerAsync(
    const std::string& cloudId, const std::vector<WebServices::UploadFileData>& filesData, const bool ignoreLock,
    WebServices::PostCMSUploadFilesCallback onDone, const MR::ProgressCallback& progressCb )
{
    // no local service: it lives on the desktop, which saves through saveFilesToCaseOnServerSync. The code of the case
    // and the files are checked by the upload itself
    WebServices::uploadFilesToServerAsync( cloudId, filesData, ignoreLock, std::move( onDone ), progressCb );
}

////////////////////////////////////////////////////////////////////////////
// common functions for work with already opened case ( local or on server )

MR::Expected<std::vector<WebServices::CMSFileInfo>> findCaseFiles(
    const std::string& searchTerm, std::function<bool( const WebServices::CMSFileInfo& )> pickPredicate )
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return MR::unexpected( checkCaseOpened.error() );

    if ( DataModel::isCaseOpenedFromCMS() )
        return findCaseFilesOnServer( DataModel::Case::instance().getCloudCMSId(), searchTerm, pickPredicate );

    std::vector<WebServices::CMSFileInfo> results;
    const auto caseFolder = DataModel::Case::instance().getCasePath();
    const auto prefix = MR::utf8string( caseFolder );
    for ( auto const& dir_entry : std::filesystem::recursive_directory_iterator{ caseFolder } )
    {
        if ( dir_entry.is_directory() )
            continue;

        const std::string relativePath =
            MR::utf8string( dir_entry.path() ).substr( prefix.size() + 1, std::string_view::npos );
        WebServices::CMSFileInfo fileInfo;
        fileInfo.key = relativePath;
        if ( fileInfo.key.find( searchTerm ) != std::string::npos && pickPredicate( fileInfo ) )
            results.push_back( fileInfo );
    }
    return results;
}

MR::Expected<std::vector<WebServices::CMSFileInfo>> findCaseFileByExtension( const std::string& extension )
{
    if ( !extension.starts_with( "." ) )
        return MR::unexpected( s_tr( "Incorrect file extesion" ) );

    return findCaseFilesByExtensions( { extension } );
}

MR::Expected<std::vector<WebServices::CMSFileInfo>> findCaseFilesByExtensions(
    const std::vector<std::string>& extensions )
{
    if ( extensions.empty() )
        return MR::unexpected( s_tr( "No file extesions" ) );

    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return MR::unexpected( checkCaseOpened.error() );

    if ( DataModel::isCaseOpenedFromCMS() )
        return findCaseFilesOnServerByExtensions( DataModel::Case::instance().getCloudCMSId(), extensions );

    const auto checkExtension = [extensions]( const WebServices::CMSFileInfo& fileInfo )
    {
        const std::filesystem::path path = MR::pathFromUtf8( fileInfo.key );
        const auto extension = Utils::Strings::toLowerAnsi( PathUtils::pathToString( path.extension() ) );
        return std::find_if(
                   extensions.begin(), extensions.end(),
                   [extension]( const auto& value ) { return extension == value; } ) != extensions.end();
    };
    return findCaseFiles( {}, checkExtension );
}

bool isServiceJobFile( const std::string& key )
{
    const auto path = PathUtils::stringToPath( key );
    auto it = path.begin();
    if ( it == path.end() )
        return false;
    const auto folder = *it;
    // file itself lies one level deeper, in job's folder
    if ( ++it == path.end() )
        return false;
    return folder == "articulation" || folder == "segmentation";
}

MR::Expected<WebServices::CMSFileDownloadResult> getFileFromCaseSync(
    const std::filesystem::path& folder, const std::string& fileServerPath, const bool ignoreLock,
    MR::ProgressCallback progressCb )
{
    const auto res = getFilesFromCaseSync( folder, { fileServerPath }, ignoreLock, progressCb );
    if ( res )
        return res.value()[0];
    return MR::unexpected( res.error() );
}

MR::Expected<std::vector<WebServices::CMSFileDownloadResult>> getFilesByExtensionsSync(
    const std::vector<std::string>& extensions, const std::filesystem::path& folder, const bool ignoreLock,
    const std::function<bool( const WebServices::CMSFileInfo& )>& pickPredicate,
    const MR::ProgressCallback& progressCb )
{
    const auto found = findCaseFilesByExtensions( extensions );
    if ( !found )
        return MR::unexpected( found.error() );

    std::vector<std::string> fileServerPaths;
    for ( const auto& fileInfo : *found )
    {
        if ( pickPredicate && !pickPredicate( fileInfo ) )
            continue;
        fileServerPaths.push_back( fileInfo.key );
    }
    if ( fileServerPaths.empty() )
        return std::vector<WebServices::CMSFileDownloadResult>{};
    return getFilesFromCaseSync( folder, fileServerPaths, ignoreLock, progressCb );
}

MR::Expected<std::vector<WebServices::CMSFileDownloadResult>> getFilesFromCaseSync(
    const std::filesystem::path& folder, const std::vector<std::string>& fileServerPaths, const bool ignoreLock,
    MR::ProgressCallback progressCb )
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return MR::unexpected( checkCaseOpened.error() );

    if ( fileServerPaths.empty() )
        return MR::unexpected( s_tr( "No files for loading" ) );

    // check if case opened from CMS
    if ( DataModel::isCaseOpenedFromCMS() )
    {
        return getFilesFromCaseOnServerSync(
            DataModel::Case::instance().getCloudCMSId(), folder, fileServerPaths, ignoreLock, progressCb );
    }
    else // case opened locally
    {
#ifndef EMSCRIPTEN
        return sGetFilesLocally( DataModel::Case::instance().getCasePath(), folder, fileServerPaths, progressCb );
#else
        return MR::unexpected( s_tr( "Possibility of saving files to case directory is not implemented for WASM" ) );
#endif // !EMSCRIPTEN
    }
}

MR::Expected<void> saveFileToCaseSync(
    const SaveFileData& fileData, const bool ignoreLock, MR::ProgressCallback progressCb )
{
    return saveFilesToCaseSync( std::vector<SaveFileData>{ fileData }, ignoreLock, progressCb );
}

MR::Expected<void> saveFileToCaseSync(
    const std::filesystem::path& filePath, const bool ignoreLock, MR::ProgressCallback progressCb )
{
    return saveFileToCaseSync(
        SaveFileData{ .path = filePath, .pathOnServer = MR::utf8string( filePath.filename() ) }, ignoreLock,
        progressCb );
}

MR::Expected<void> saveFilesToCaseSync(
    const std::vector<std::filesystem::path>& filePaths, const bool ignoreLock, MR::ProgressCallback progressCb )
{
    std::vector<SaveFileData> filesData;
    for ( const auto& filePath : filePaths )
        filesData.push_back( { .path = filePath, .pathOnServer = MR::utf8string( filePath.filename() ) } );
    return saveFilesToCaseSync( filesData, ignoreLock, progressCb );
}

MR::Expected<void> saveFilesToCaseSync(
    const std::vector<SaveFileData>& filesData, const bool ignoreLock, MR::ProgressCallback progressCb )
{
    if ( const auto checkCaseOpened = DataModel::checkCaseOpened(); !checkCaseOpened )
        return checkCaseOpened;

    if ( filesData.empty() )
        return MR::unexpected( s_tr( "No files for uploading" ) );

    // check if case opened from CMS
    if ( DataModel::isCaseOpenedFromCMS() )
    {
        // it waits for the upload, which the main thread of a running window - the browser's in wasm - must not
        if ( Threading::isMultiThread() && Threading::isMainThread() )
            MLHelpers::fatalError(
                "saveFilesToCaseSync() called on the main thread: use saveFilesToCaseWithProgress()" );

        const auto cloudId = DataModel::Case::instance().getCloudCMSId();

        std::vector<WebServices::UploadFileData> uploadData;
        std::vector<std::optional<WebServices::CMSFileDescription>> manifestDescs;
        for ( const auto& fileData : filesData )
        {
            uploadData.push_back(
                { .path = fileData.path,
                  .pathOnServer = fileData.pathOnServer.empty() ? MR::utf8string( fileData.path.filename() )
                                                                : fileData.pathOnServer } );
            manifestDescs.push_back( fileData.manifestDesc );
        }
        const auto resUpload =
            CaseManagement::saveFilesToCaseOnServerSync( cloudId, uploadData, ignoreLock, progressCb );
        if ( !resUpload )
            return MR::unexpected( resUpload.error() );
        sUpdateManifest( resUpload.value(), manifestDescs );
    }
    else // case opened locally
    {
#ifndef EMSCRIPTEN
        const auto res = sSaveFilesLocally( DataModel::Case::instance().getCasePath(), filesData, progressCb );
        if ( res )
        {
            std::vector<WebServices::CMSFile> fakeUploaded;
            std::vector<std::optional<WebServices::CMSFileDescription>> manifestDescs;
            for ( const auto& fileData : filesData )
            {
                fakeUploaded.push_back(
                    { .name = fileData.pathOnServer.empty() ? MR::utf8string( fileData.path.filename() )
                                                            : fileData.pathOnServer } );
                manifestDescs.push_back( fileData.manifestDesc );
            }
            sUpdateManifest( fakeUploaded, manifestDescs );
        }
        else
            return MR::unexpected( res.error() );
#else
        return MR::unexpected( s_tr( "Possibility of saving files to case directory is not implemented for WASM" ) );
#endif // !EMSCRIPTEN
    }
    return {};
}

MR::Expected<std::vector<SaveFileData>> stageFilesToFolder(
    const std::filesystem::path& folder, const std::vector<SaveFileData>& filesData )
{
    const auto staged = sSaveFilesLocally( folder, filesData, {} );
    if ( !staged )
        return MR::unexpected( staged.error() );

    std::vector<SaveFileData> stagedFilesData;
    for ( size_t i = 0; i < filesData.size(); ++i )
    {
        stagedFilesData.push_back(
            { .path = staged.value()[i],
              .pathOnServer = filesData[i].pathOnServer.empty()
                  ? PathUtils::pathToString( filesData[i].path.filename() )
                  : filesData[i].pathOnServer,
              .manifestDesc = filesData[i].manifestDesc,
              .allowDeleteSourceFile = true } );
    }
    return stagedFilesData;
}

} // namespace CaseManagement
