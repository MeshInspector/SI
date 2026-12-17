#include "LibrariesFixtureBaseManager.h"

#include "Application.h"
#include "i18n.h"
#include "WebServices/CMSCommunication.h"

#include "DataModel/GlobalCoordinateSystem.h"

#include "Geometry/MeshGeometryUtils.h"

#include "Utils/FileIO.h"
#include "Utils/JsonUtils.h"
#include "Utils/StringUtils.h"

#include "MRMesh/MRMeshDecimate.h"
#include "MRMesh/MRMeshLoad.h"
#include "MRMesh/MRMeshSubdivide.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"
#include "MRMesh/MRZip.h"

namespace
{

using namespace DataModel::FixtureBase;

bool sParseMergeType( const std::string& s, MergeType& out )
{
    const auto t = MR::toLower( s );
    if ( t == "sub" || t == "subtract" || t == "subtractive" )
    {
        out = MergeType::Subtractive;
        return true;
    }
    if ( t == "add" || t == "additive" )
    {
        out = MergeType::Additive;
        return true;
    }
    return false;
}

std::filesystem::path sNormalizePath( const std::string& input )
{
    std::string res;
    res.reserve( input.size() );
    for ( size_t i = 0; i < input.size(); ++i )
    {
        if ( input[i] == '\\' )
        {
            res.push_back( '/' );
            if ( i + 1 < input.size() && input[i + 1] == '\\' )
                ++i;
        }
        else
            res.push_back( input[i] );
    }
    return std::filesystem::absolute( res );
}

void sReadBasis( const Json::Value& configRoot, Settings& settings, std::vector<std::string>& warnings )
{
    bool foundOcclusal{ false }, foundFacial{ false }, foundOrigin{ false };
    if ( configRoot.isMember( "basis" ) && configRoot["basis"].isObject() )
    {
        const Json::Value& basisRoot = configRoot["basis"];
        if ( basisRoot.isMember( "occlusal" ) && JsonUtils::isVector3( basisRoot["occlusal"] ) )
        {
            MLHelpers::JsonReflection::deserializeObject( settings.occlusal, basisRoot["occlusal"] );
            if ( settings.occlusal.lengthSq() > 1.e-12f )
            {
                settings.occlusal = settings.occlusal.normalized();
                foundOcclusal = true;
            }
        }
        if ( basisRoot.isMember( "facial" ) && JsonUtils::isVector3( basisRoot["facial"] ) )
        {
            MLHelpers::JsonReflection::deserializeObject( settings.facial, basisRoot["facial"] );
            if ( settings.facial.lengthSq() > 1.e-12f )
            {
                settings.facial = settings.facial.normalized();
                foundFacial = true;
            }
        }
        if ( basisRoot.isMember( "origin" ) && JsonUtils::isVector3( basisRoot["origin"] ) )
        {
            MLHelpers::JsonReflection::deserializeObject( settings.origin, basisRoot["origin"] );
            foundOrigin = true;
        }
    }
    else
    {
        warnings.push_back(
            fmt::format( f_tr(
                "No \"basis\" field (with \"occlusal\", \"facial\" and \"origin\") defined. So occlusal -> global-occlusal, facial -> global-facial, origin -> {{0, 0, 0}}." ) ) );
    }

    if ( !foundOcclusal )
    {
        settings.occlusal = DataModel::getGlobalOcclusalDirection();
        warnings.push_back(
            fmt::format( f_tr(
                "No valid \"occlusal\" array field (inside \"basis\") defined. So occlusal -> global-occlusal." ) ) );
    }
    if ( !foundFacial )
    {
        settings.facial = DataModel::getGlobalFacialDirection();
        warnings.push_back(
            fmt::format(
                f_tr( "No valid \"facial\" array field (inside \"basis\") defined. So facial -> global-facial." ) ) );
    }
    if ( !foundOrigin )
    {
        settings.origin = { 0.f, 0.f, 0.f };
        warnings.push_back(
            fmt::format(
                f_tr( "No valid \"origin\" array field (inside \"basis\") defined. So origin -> {{0, 0, 0}}." ) ) );
    }
}

void sReadOperations( const Json::Value& operationsRoot, Settings& settings, std::vector<std::string>& warnings )
{
    for ( Json::ArrayIndex opIdx = 0; opIdx < operationsRoot.size(); ++opIdx )
    {
        OperationData operationData;
        const Json::Value& operationRoot = operationsRoot[opIdx];

        if ( !operationRoot.isMember( "type" ) || !operationRoot["type"].isString() )
        {
            warnings.push_back(
                fmt::format( f_tr(
                    "Operation defined without a mandatory string \"type\" field (has to be either \"additive\" or \"subtractive\")." ) ) );
            continue;
        }
        const std::string opTypeRaw = operationRoot["type"].asString();
        if ( !sParseMergeType( opTypeRaw, operationData.mergeType ) )
        {
            warnings.push_back(
                fmt::format(
                    f_tr( "Invalid operation type defined - {} - has to be either \"additive\" or \"subtractive\"." ),
                    opTypeRaw ) );
            continue;
        }

        if ( !operationRoot.isMember( "file" ) || !operationRoot["file"].isString() )
        {
            warnings.push_back(
                fmt::format( f_tr( "Operation defined without a mandatory string \"file\" field (path to mesh)." ) ) );
            continue;
        }
        operationData.file = sNormalizePath( operationRoot["file"].asString() );

        settings.operations.emplace_back( std::move( operationData ) );
    }
}

// One engraving, or nothing when it is malformed and the reason is in warnings
std::optional<EngravingData> sReadEngraving( const Json::Value& engravingRoot, std::vector<std::string>& warnings )
{
    EngravingData engravingData;

    if ( !engravingRoot.isMember( "type" ) || !engravingRoot["type"].isString() )
    {
        warnings.push_back(
            fmt::format( f_tr(
                "Engraving defined without a mandatory string \"type\" field (has to be either \"additive\" or \"subtractive\")." ) ) );
        return std::nullopt;
    }
    const std::string engraveTypeRaw = engravingRoot["type"].asString();
    if ( !sParseMergeType( engraveTypeRaw, engravingData.mergeType ) )
    {
        warnings.push_back(
            fmt::format(
                f_tr( "Invalid engraving type defined - {} - has to be either \"additive\" or \"subtractive\"." ),
                engraveTypeRaw ) );
        return std::nullopt;
    }

    if ( !engravingRoot.isMember( "position" ) || !engravingRoot["position"].isString() )
    {
        warnings.push_back(
            fmt::format( f_tr(
                "Engraving defined without a mandatory string \"position\" field (has to be either \"top\" or \"bottom\")." ) ) );
        return std::nullopt;
    }
    const std::string posType = engravingRoot["position"].asString();
    if ( posType.find( "top" ) != std::string::npos )
        engravingData.position = EngravingPosition::Top;
    else if ( posType.find( "bottom" ) != std::string::npos )
        engravingData.position = EngravingPosition::Bottom;
    else
    {
        warnings.push_back(
            fmt::format(
                f_tr( "Invalid engraving position defined - {} - has to be either \"top\" or \"bottom\"." ),
                posType ) );
        return std::nullopt;
    }

    if ( engravingData.position == EngravingPosition::Bottom && engravingData.mergeType == MergeType::Additive )
    {
        warnings.push_back( fmt::format( f_tr( "Bottom engravings have to be only of a subtractive type." ) ) );
        return std::nullopt;
    }

    if ( !engravingRoot.isMember( "text" ) || !engravingRoot["text"].isString() )
    {
        warnings.push_back( fmt::format( f_tr( "Engraving defined without a mandatory string \"text\" field." ) ) );
        return std::nullopt;
    }
    engravingData.lines = Utils::Strings::splitText( engravingRoot["text"].asString(), '\n' );

    if ( !engravingRoot.isMember( "box" ) || !engravingRoot["box"].isObject() )
    {
        warnings.push_back( fmt::format( f_tr( "Engraving defined without a mandatory \"box\" field." ) ) );
        return std::nullopt;
    }
    const Json::Value& boxRoot = engravingRoot["box"];
    if ( !boxRoot.isMember( "top_left" ) || !JsonUtils::isVector2( boxRoot["top_left"] ) )
    {
        warnings.push_back(
            fmt::format( f_tr( "Engraving defined without a mandatory \"box\" -> \"top_left\" array field." ) ) );
        return std::nullopt;
    }
    MLHelpers::JsonReflection::deserializeObject( engravingData.topLeft, boxRoot["top_left"] );
    if ( !boxRoot.isMember( "bottom_right" ) || !JsonUtils::isVector2( boxRoot["bottom_right"] ) )
    {
        warnings.push_back(
            fmt::format( f_tr( "Engraving defined without a mandatory \"box\" -> \"bottom_right\" array field." ) ) );
        return std::nullopt;
    }
    MLHelpers::JsonReflection::deserializeObject( engravingData.bottomRight, boxRoot["bottom_right"] );

    if ( engravingData.bottomRight.x == engravingData.topLeft.x ||
         engravingData.bottomRight.y == engravingData.topLeft.y )
    {
        warnings.push_back( fmt::format( f_tr( "Engraving defined on the region of a 0 area." ) ) );
        return std::nullopt;
    }

    // mandatory, but has a default value of 1 mm
    if ( engravingRoot.isMember( "depth" ) && engravingRoot["depth"].isNumeric() )
    {
        if ( const float depth = engravingRoot["depth"].asFloat(); depth > 0.f )
            engravingData.depth = depth;
    }
    // optional
    if ( engravingRoot.isMember( "height" ) && engravingRoot["height"].isNumeric() )
    {
        if ( const float height = engravingRoot["height"].asFloat(); height > 0.f )
            engravingData.height = height;
    }
    return engravingData;
}

void sReadEngravings( const Json::Value& configRoot, Settings& settings, std::vector<std::string>& warnings )
{
    // engravings are optional
    if ( !configRoot.isMember( "engravings" ) )
    {
        Logs::warn( "No \"engravings\" defined." );
        return;
    }
    const Json::Value& engravingsRoot = configRoot["engravings"];
    if ( !engravingsRoot.isArray() )
    {
        Logs::error( "The \"engravings\" field has to be an array." );
        return;
    }
    for ( Json::ArrayIndex engraveIdx = 0; engraveIdx < engravingsRoot.size(); ++engraveIdx )
    {
        if ( auto engraving = sReadEngraving( engravingsRoot[engraveIdx], warnings ) )
            settings.engravings.emplace_back( std::move( *engraving ) );
    }
    if ( settings.engravings.empty() )
    {
        if ( engravingsRoot.empty() )
            Logs::warn( "No valid \"engravings\" defined." );
        else
            Logs::error( "No valid \"engravings\" defined." );
    }
}

// The settings json, meshes not loaded yet
MR::Expected<Libraries::LoadedFixtureBase> sReadSettings( const std::filesystem::path& configPath )
{
    auto maybeJson = Utils::FileIO::loadJsonFromFile( configPath );
    if ( !maybeJson )
    {
        return MR::unexpected(
            fmt::format(
                f_tr( "Failed fixture base JSON config file loading: {}, error: {}" ), MR::utf8string( configPath ),
                maybeJson.error() ) );
    }
    const Json::Value& configRoot = *maybeJson;

    Libraries::LoadedFixtureBase result;
    auto& settings = result.settings;
    settings.filename = MR::utf8string( configPath.filename() );

    sReadBasis( configRoot, settings, result.warnings );
    if ( MR::dot( settings.occlusal, settings.facial ) > 1.e-3f )
    {
        return MR::unexpected(
            fmt::format(
                f_tr( "Invalid \"occlusal\", \"facial\" fields in \"basis\" defined. Have to be orthogonal." ) ) );
    }

    if ( !configRoot.isMember( "operations" ) || !configRoot["operations"].isArray() )
    {
        return MR::unexpected(
            fmt::format( f_tr( "No mandatory \"operations\" array field defined in the fixture base config file." ) ) );
    }
    sReadOperations( configRoot["operations"], settings, result.warnings );
    if ( settings.operations.empty() )
        return MR::unexpected(
            fmt::format( f_tr( "Invalid \"operations\" defined in the fixture base config file." ) ) );

    sReadEngravings( configRoot, settings, result.warnings );
    return result;
}

MR::Expected<MR::Mesh> sLoadMesh( const std::filesystem::path& pathToMesh, const AppConfigParams& params )
{
    auto maybeMesh = MR::MeshLoad::fromAnySupportedFormat( pathToMesh );
    if ( !maybeMesh )
    {
        return MR::unexpected(
            fmt::format(
                f_tr( "Mesh loading failed: {}, error: {}." ), MR::utf8string( pathToMesh ), maybeMesh.error() ) );
    }

    MR::Mesh fixtureMesh = std::move( *maybeMesh );
    if ( GeometryUtils::isEmpty( fixtureMesh ) )
        return MR::unexpected( fmt::format( f_tr( "Empty mesh loaded: {}." ), MR::utf8string( pathToMesh ) ) );

    if ( params.doRemesh )
    {
        MR::SubdivideSettings subParams;
        subParams.maxDeviationAfterFlip = 1.e-3f; // very small value, since some parts have to be flat
        subParams.maxEdgeSplits = params.subdivideMaxEdgeSplits;
        subParams.maxEdgeLen = params.subdivideMaxEdgeLen;
        MR::subdivideMesh( fixtureMesh, subParams );

        MR::DecimateSettings decimParams;
        decimParams.maxError = 1.e-3f; // very small value, since some parts have to be flat
        decimParams.stabilizer = 1.e-6f; // very small value, since some parts have to be flat
        decimParams.maxEdgeLenAfterCollapse = params.decimateMaxEdgeLen;
        MR::decimateMesh( fixtureMesh, decimParams );

        fixtureMesh.invalidateCaches();
    }
    return fixtureMesh;
}

// Every operation's mesh, taken from `folder` by its file name when one is given, else by its own path
MR::Expected<void> sLoadMeshes(
    Settings& settings, const std::optional<std::filesystem::path>& folder, const AppConfigParams& params )
{
    for ( auto& operationData : settings.operations )
    {
        const auto path = folder ? *folder / operationData.file.filename() : operationData.file;
        auto maybeMesh = sLoadMesh( path, params );
        if ( !maybeMesh )
            return MR::unexpected( std::move( maybeMesh.error() ) );
        operationData.mesh = std::move( *maybeMesh );
    }
    return {};
}

// The first json at the root of the unpacked archive
std::optional<std::filesystem::path> sFindSettingsJson( const std::filesystem::path& folder )
{
    std::error_code ec;
    for ( const auto& entry : std::filesystem::directory_iterator( folder, ec ) )
    {
        if ( entry.is_regular_file( ec ) && MR::toLower( MR::utf8string( entry.path().extension() ) ) == ".json" )
            return entry.path();
    }
    return std::nullopt;
}

bool sIsJson( const std::filesystem::path& path )
{
    return MR::toLower( PathUtils::pathToString( path.extension() ) ) == ".json";
}

} // namespace

namespace Libraries
{

LibrariesFixtureBase& LibrariesFixtureBase::instance()
{
    static LibrariesFixtureBase instance;
    return instance;
}

WebServices::CMSFileType LibrariesFixtureBase::fileType_() const
{
    return WebServices::CMSFileType::FixtureBase;
}

std::filesystem::path LibrariesFixtureBase::cacheFolder_() const
{
    return Application::folderLibrariesFixtureBase();
}

bool LibrariesFixtureBase::loadFromServer_() const
{
    return MLHelpers::getConfig<bool, "technical.FixtureBase.LoadFromServer">();
}

const std::optional<std::vector<Utils::CaseType>>& LibrariesFixtureBase::loadFromServerOnlyForCaseTypes_() const
{
    return MLHelpers::getConfig<
        std::optional<std::vector<Utils::CaseType>>, "technical.FixtureBase.LoadFromServerOnlyForCaseTypes">();
}

bool LibrariesFixtureBase::loadFromConfigurationService_() const
{
    return MLHelpers::getConfig<bool, "technical.FixtureBase.LoadFromConfigurationService">();
}

const std::vector<std::string>& LibrariesFixtureBase::lookUpFolders_() const
{
    return MLHelpers::getConfig<std::vector<std::string>, "technical.FixtureBase.LibrariesLookUpFolders">();
}

std::string LibrariesFixtureBase::defaultLibraryName( const Utils::CaseType caseType ) const
{
    const auto available = getAvailableLibrariesForCaseType( caseType );
    if ( available.empty() )
        return {};

    const auto& byCaseType = MLHelpers::getConfig<
        std::unordered_map<Utils::CaseType, std::string>, "technical.FixtureBase.DefaultLibrariesByCaseType">();
    const auto it = byCaseType.find( caseType );
    const std::string& configured = it != byCaseType.end()
        ? it->second
        : MLHelpers::getConfig<std::string, "technical.FixtureBase.DefaultLibrary">();

    const auto named = [&configured]( const LibraryFileInfo& fileInfo )
    {
        return fileInfo.name == configured;
    };
    if ( !configured.empty() && std::ranges::any_of( available, named ) )
        return configured;
    return available.front().name;
}

MR::Expected<LoadedFixtureBase> loadFixtureBaseFile( const std::filesystem::path& path, const AppConfigParams& params )
{
    return sIsJson( path ) ? loadFixtureBaseJson( path, params ) : loadFixtureBaseArchive( path, params );
}

MR::Expected<LoadedFixtureBase> loadFixtureBaseArchive(
    const std::filesystem::path& zipPath, const AppConfigParams& params )
{
    MR::UniqueTemporaryFolder tmpFolder;
    if ( !tmpFolder )
        return MR::unexpected( s_tr( "Cannot create temporary folder" ) );
    const std::filesystem::path& folder = tmpFolder;

    if ( const auto unzipRes = MR::decompressZip( zipPath, folder ); !unzipRes )
    {
        // libzip's code is for the log; the user is told what it means
        Logs::error( "Failed to decompress zip {}: {}", PathUtils::pathToString( zipPath ), unzipRes.error() );
        return MR::unexpected(
            fmt::format(
                f_tr( "{} is not a zip archive or is damaged." ), PathUtils::pathToString( zipPath.filename() ) ) );
    }

    const auto jsonPath = sFindSettingsJson( folder );
    if ( !jsonPath )
        return MR::unexpected( s_tr( "Failed to find a JSON config file in the archive." ) );

    auto loaded = sReadSettings( *jsonPath );
    if ( !loaded )
        return loaded;
    if ( auto meshes = sLoadMeshes( loaded->settings, folder, params ); !meshes )
        return MR::unexpected( std::move( meshes.error() ) );
    return loaded;
}

MR::Expected<LoadedFixtureBase> loadFixtureBaseJson(
    const std::filesystem::path& jsonPath, const AppConfigParams& params )
{
    auto loaded = sReadSettings( jsonPath );
    if ( !loaded )
        return loaded;
    if ( auto meshes = sLoadMeshes( loaded->settings, std::nullopt, params ); !meshes )
        return MR::unexpected( std::move( meshes.error() ) );
    return loaded;
}

} // namespace Libraries
