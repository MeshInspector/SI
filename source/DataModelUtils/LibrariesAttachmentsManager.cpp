#include "LibrariesAttachmentsManager.h"

#include "Application.h"
#include "LibrariesManager.h"
#include "WebServices/CMSCommunication.h"

#include "DataModel/Attachment.h"
#include "DataModel/AttachmentShape.h"
#include "DataModel/AttachmentsLibrary.h"

#include "MRMesh/MRMeshLoad.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"
#include "MRMesh/MRZip.h"

namespace
{

// The reflection throws on a field it cannot read: a bad block leaves the shape with the default parameters
DataModel::VolumeModificationParams sReadVolumeModificationParams(
    const Json::Value& paramsJson, const std::filesystem::path& jsonPath )
{
    DataModel::VolumeModificationParams params;
#ifndef __EMSCRIPTEN__
    try
#endif
    {
        MLHelpers::JsonReflection::deserializeObject( params, paramsJson );
    }
#ifndef __EMSCRIPTEN__
    catch ( const std::exception& e )
    {
        Logs::warn(
            "Attachments library json: the volume parameters of {} are not read: {}",
            PathUtils::pathToString( jsonPath ), e.what() );
        params = {};
    }
#endif
    return params;
}

std::vector<std::shared_ptr<DataModel::AttachmentsLibrary>> sCollectShapesRecursive(
    const std::filesystem::path& folder, const std::string& baseName )
{
    std::vector<std::shared_ptr<DataModel::AttachmentsLibrary>> libraries;

    // library from given level
    std::shared_ptr<DataModel::AttachmentsLibrary> library = std::make_shared<DataModel::AttachmentsLibrary>();
    library->setLibraryName( baseName );
    for ( const auto& entry : std::filesystem::directory_iterator( folder ) )
    {
        if ( entry.is_directory() )
        {
            // subdirectories collect collect as separate libraries
            auto pathSubDir = entry.path();
            const std::string baseNameRecusive = MR::utf8string( pathSubDir.filename() ) + "/" + baseName;
            std::vector<std::shared_ptr<DataModel::AttachmentsLibrary>> subCollection =
                sCollectShapesRecursive( pathSubDir, baseNameRecusive );

            std::move( std::begin( subCollection ), std::end( subCollection ), std::back_inserter( libraries ) );
        }
        if ( entry.is_regular_file() )
        {
            auto path = entry.path();
            if ( auto mayBeMesh = MR::MeshLoad::fromAnySupportedFormat( path ) )
            {
                std::shared_ptr<MR::Mesh> loadedMesh = std::make_shared<MR::Mesh>( std::move( mayBeMesh.value() ) );
                const std::string name = MR::utf8string( path.stem() );

                DataModel::VolumeModificationParams params;
                DataModel::AttachmentCheckExceptions checkExceptions;

                // Try to load orientation data.
                // If no data mesh should have been created with correct orientation.
                path.replace_extension( ".json" );
                if ( std::filesystem::exists( path ) )
                {
                    std::ifstream in( path );
                    Json::Value root;
                    in >> root;
                    in.close();
                    checkExceptions = DataModel::AttachmentCheckExceptions::fromJson(
                        root, fmt::format( "Attachments library {}", PathUtils::pathToString( path ) ) );
                    if ( root.isMember( ATTACHMENT_BASIS ) )
                    {
                        DataModel::AttachmentBasis basis;
                        MLHelpers::JsonReflection::deserializeObject( basis, root[ATTACHMENT_BASIS] );

                        const MR::Vector3f rightDir = MR::cross( basis.toothDir, basis.upDir );
                        const MR::Vector3f outDir = -basis.toothDir;

                        // Now transform loaded mesh to properly oriented shape.
                        // Rotate to +X, +Y, +Z then to final destination.
                        MR::Matrix3f rotation = MR::Matrix3f::fromColumns(
                                                    DataModel::AttachmentDirs::upDir, DataModel::AttachmentDirs::outDir,
                                                    DataModel::AttachmentDirs::rightDir ) *
                            MR::Matrix3f::fromRows( basis.upDir, outDir, rightDir );

                        MR::AffineXf3f xf =
                            MR::AffineXf3f::linear( rotation ) * MR::AffineXf3f::translation( -basis.point );

                        // We do not need to remember it in the shape.
                        // Just correctly oriented mesh is what we need.
                        loadedMesh->transform( xf );
                    }
                    else
                    {
                        Logs::info(
                            "Attachments library json has no basis, the mesh is taken as it stands: {}",
                            PathUtils::pathToString( path ) );
                    }
                    // the library editor writes them for a shape without a basis as well
                    if ( root.isMember( VOLUME_MODIFICATION_PARAMS ) )
                        params = sReadVolumeModificationParams( root[VOLUME_MODIFICATION_PARAMS], path );
                }

                std::shared_ptr<DataModel::AttachmentShape> shape = std::make_shared<DataModel::AttachmentShape>();
                shape->setMesh( std::move( loadedMesh ) );
                shape->setShapeName( name );
                shape->setVolumeModificationParams( params );
                shape->setCheckExceptions( checkExceptions );

                library->addShape( std::move( shape ) );
            }
        }
    }

    if ( !library->getShapes().empty() )
    {
        libraries.emplace_back( std::move( library ) );
    }

    return libraries;
}

} // namespace

namespace Libraries
{

LibrariesAttachments& LibrariesAttachments::instance()
{
    static LibrariesAttachments instance;
    return instance;
}

std::string LibrariesAttachments::defaultLibraryName( const Utils::CaseType caseType ) const
{
    const auto& defaultNames = MLHelpers::getConfig<
        std::unordered_map<Utils::CaseType, std::string>, "technical.Attachments.DefaultLibrariesByCaseType">();
    auto it = defaultNames.find( caseType );
    if ( it != defaultNames.end() )
        return it->second;
    else
        return MLHelpers::getConfig<std::string, "technical.Attachments.DefaultLibrary">();
}

WebServices::CMSFileType LibrariesAttachments::fileType_() const
{
    return WebServices::CMSFileType::LibraryAttachments;
}

std::filesystem::path LibrariesAttachments::cacheFolder_() const
{
    return Application::folderLibrariesAttachments();
}

bool LibrariesAttachments::loadFromServer_() const
{
    return MLHelpers::getConfig<bool, "technical.Attachments.LoadFromServer">();
}

const std::optional<std::vector<Utils::CaseType>>& LibrariesAttachments::loadFromServerOnlyForCaseTypes_() const
{
    return MLHelpers::getConfig<
        std::optional<std::vector<Utils::CaseType>>, "technical.Attachments.LoadFromServerOnlyForCaseTypes">();
}

bool LibrariesAttachments::loadFromConfigurationService_() const
{
    return MLHelpers::getConfig<bool, "technical.Attachments.LoadFromConfigurationService">();
}

const AvailableLibraries* LibrariesAttachments::availableLibraries_() const
{
    return &MLHelpers::getConfig<AvailableLibraries, "technical.Attachments.AvailableLibraries">();
}

const std::vector<std::string>& LibrariesAttachments::lookUpFolders_() const
{
    return MLHelpers::getConfig<std::vector<std::string>, "technical.Attachments.LibrariesLookUpFolders">();
}

std::vector<std::shared_ptr<DataModel::AttachmentsLibrary>> LibrariesAttachments::collectZipAttachmentLibraries(
    const std::filesystem::path& path )
{
    MR::UniqueTemporaryFolder tmpPath( nullptr );
    if ( !tmpPath )
    {
        Logs::error( "Cannot create temporary folder" );
        return {};
    }

    auto res = MR::decompressZip( path, tmpPath );
    if ( !res.has_value() )
    {
        Logs::error( "Decompression failed: {}", res.error() );

        // a cached download that does not open goes, to be fetched anew; a file of the user stays
        if ( path.parent_path() != Application::folderLibrariesAttachments() )
            return {};
        std::error_code ec;
        Logs::error( "Removing corrupted attachments library file: {}", PathUtils::pathToString( path ) );
        std::filesystem::remove( path, ec );
        if ( ec )
            Logs::error(
                "Failed to delete corrupted attachments library {} : {}", PathUtils::pathToString( path ),
                MR::systemToUtf8( ec.message() ) );

        return {};
    }

    std::vector<std::shared_ptr<DataModel::AttachmentsLibrary>> libraries;

    // Actually we expect only 1 subfolder with name the same as archive.stem()
    for ( const auto& entry : std::filesystem::directory_iterator( tmpPath ) )
    {
        if ( entry.is_directory() )
        {
            const std::filesystem::path archiveSubFolder = entry.path();
            // process folder
            std::string baseName = MR::utf8string( archiveSubFolder.stem() );
            for ( auto& lib : sCollectShapesRecursive( archiveSubFolder, baseName ) )
            {
                if ( !lib->getShapes().empty() )
                {
                    addLibraryWithOverrideIfNameExists( lib, libraries );
                }
            }
        }
    }
    return libraries;
}

void LibrariesAttachments::addLibraryWithOverrideIfNameExists(
    std::shared_ptr<DataModel::AttachmentsLibrary> library,
    std::vector<std::shared_ptr<DataModel::AttachmentsLibrary>>& libraries )
{
    if ( !library || library->getShapes().empty() )
        return;

    auto erasedCount = std::erase_if(
        libraries,
        [justLoadedLibName =
             library->getLibraryName()]( const std::shared_ptr<DataModel::AttachmentsLibrary>& loadedBefore )
        { return loadedBefore->getLibraryName().compare( justLoadedLibName ) == 0; } );

    if ( erasedCount > 0 )
    {
        Logs::warn(
            "Library with existing name detected and replaced with the new one: {}", library->getLibraryName() );
    }
    else
    {
        Logs::info( "Loaded library: {}", library->getLibraryName() );
    }
    libraries.emplace_back( std::move( library ) );
}

std::vector<std::shared_ptr<DataModel::AttachmentsLibrary>> LibrariesAttachments::loadShapeLibraries(
    const Utils::CaseType caseType )
{
    std::vector<std::shared_ptr<DataModel::AttachmentsLibrary>> libraries;
    // manager lists files highest priority first, so lowest go in first and are replaced
    const auto files = instance().getAvailableLibrariesForCaseType( caseType );
    for ( auto it = files.rbegin(); it != files.rend(); ++it )
    {
        for ( auto& lib : collectZipAttachmentLibraries( it->path ) )
            addLibraryWithOverrideIfNameExists( lib, libraries );
    }
    if ( libraries.empty() )
        Logs::error( "No attachments library loaded." );
    return libraries;
}

} // namespace Libraries
