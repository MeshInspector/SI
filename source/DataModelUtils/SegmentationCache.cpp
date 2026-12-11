#include "SegmentationCache.h"

#include "Utils/sha256utils.h"

#include "MRMesh/MRMeshSave.h"
#include "MRMesh/MRRingIterator.h"
#include "MRMesh/MRSerializer.h"

namespace SegmentationCache
{

struct SegmentationCacheParams
{
    std::string cacheFolderPath;
    bool createCacheFolderIfNotExist;
    bool saveScanToCache;
    MLHELPERS_REFLECTED((cacheFolderPath)(createCacheFolderIfNotExist)(saveScanToCache))
};

std::vector<std::byte> meshToHash( const MR::Mesh& mesh )
{
    std::vector<unsigned int> edges;
    for ( const auto vertId : mesh.topology.getValidVerts() )
    {
        size_t rank = 0;
        for ( [[maybe_unused]] auto _ : MR::orgRing( mesh.topology, vertId ) )
        {
            ++rank;
        }
        if ( edges.size() <= rank )
        {
            edges.resize( rank + 1, 0 );
        }
        ++edges[rank];
    }
    std::vector<std::byte> out( edges.size() * sizeof( unsigned int ) );
    std::memcpy( out.data(), edges.data(), out.size() );
    return out;
}

std::optional<std::filesystem::path> getCachePath()
{
    // asked every time: folder may appear or vanish while app runs
    const std::optional<std::filesystem::path> path = []() -> std::optional<std::filesystem::path>
    {
        const std::string pathStr =
            MLHelpers::getConfig<SegmentationCacheParams, "technical.SegmentationCache">().cacheFolderPath;
        const bool createCacheFolder =
            MLHelpers::getConfig<SegmentationCacheParams, "technical.SegmentationCache">().createCacheFolderIfNotExist;
        try
        {
            const std::filesystem::path dirPath = std::filesystem::absolute( pathStr );
            if ( dirPath.empty() )
            {
                Logs::info( "Segmentation cache folder is not set" );
                return std::nullopt;
            }
            if ( !std::filesystem::exists( dirPath ) )
            {
                if ( !createCacheFolder )
                {
                    Logs::info( "Segmentation cache folder does not exist and its creation is not requested" );
                    return std::nullopt;
                }
                if ( std::filesystem::create_directories( dirPath ) )
                {
                    Logs::info( "Segmentation cache folder is created: {}", PathUtils::pathToString( dirPath ) );
                }
                else
                {
                    Logs::error( "Failed to create segmentation cache folder: {}", PathUtils::pathToString( dirPath ) );
                    return std::nullopt;
                }
            }
            else if ( !std::filesystem::is_directory( dirPath ) )
            {
                Logs::error( "Segmentation cache folder path is not a folder: {}", PathUtils::pathToString( dirPath ) );
                return std::nullopt;
            }
            Logs::info( "Segmentation cache folder path is set: {}", PathUtils::pathToString( dirPath ) );
            return std::optional<std::filesystem::path>{ dirPath };
        }
        catch ( const std::exception& e )
        {
            Logs::error(
                "Failed to process cache folder path; error: {}, path: {}", MR::systemToUtf8( e.what() ), pathStr );
            return std::nullopt;
        }
    }();
    return path;
}

bool saveScanToCache()
{
    return MLHelpers::getConfig<SegmentationCacheParams, "technical.SegmentationCache">().saveScanToCache;
}

std::optional<std::filesystem::path> getCacheFolderPath( const MR::Mesh& jawScan )
{
#ifndef EMSCRIPTEN
    const auto cachePathOpt = getCachePath();
    if ( !cachePathOpt )
    {
        return std::nullopt;
    }
    const auto sha256StrOpt = calculateSHA256( meshToHash( jawScan ) );
    if ( !sha256StrOpt )
    {
        return std::nullopt;
    }
    const auto& cachePath = cachePathOpt.value();
    const auto& sha256Str = sha256StrOpt.value();
    return cachePath / sha256Str;
#else
    return std::nullopt;
#endif // !EMSCRIPTEN
}

bool saveJsonToFile( const Json::Value& jsonValue, const std::filesystem::path& filePath )
{
    std::ofstream file( filePath, std::ios::out );
    if ( !file.is_open() )
    {
        Logs::error( "Failed to create file: {}", PathUtils::pathToString( filePath ) );
        return false;
    }

    try
    {
        file << jsonValue;
    }
    catch ( const std::exception& e )
    {
        Logs::error(
            "Exception during JSON write; error: {}, file: {}", MR::systemToUtf8( e.what() ),
            PathUtils::pathToString( filePath ) );
        file.close();
        return false;
    }
    catch ( ... )
    {
        Logs::error( "Unknown exception during JSON write; file: {}", PathUtils::pathToString( filePath ) );
        file.close();
        return false;
    }
    if ( !file.good() )
    {
        Logs::error( "Failed to save JSON to file; file: {}", PathUtils::pathToString( filePath ) );
        file.close();
        return false;
    }

    file.close();
    return true;
}

std::optional<Json::Value> loadJsonFromFile( const std::filesystem::path& filePath )
{
    std::ifstream file( filePath, std::ios::in );
    if ( !file.is_open() )
    {
        return std::nullopt;
    }

    Json::CharReaderBuilder reader;
    Json::Value jsonValue;
    std::string errs;

    if ( !Json::parseFromStream( reader, file, &jsonValue, &errs ) )
    {
        Logs::error( "Failed to parse JSON from file; error: {}, file: {}", errs, PathUtils::pathToString( filePath ) );
        return std::nullopt;
    }

    return jsonValue;
}

std::filesystem::path makeSegmentPath( const std::filesystem::path& folderPath, const ToothID tid )
{
    return folderPath / ( std::to_string( tid.fdi() ) + ".json" );
}

std::filesystem::path makeScanPath( const std::filesystem::path& folderPath )
{
    return folderPath / "jawScan.obj";
}

bool saveSegment( const std::filesystem::path& folderPath, const ToothID tid, const MR::FaceBitSet& bitset )
{
    Json::Value json;
    MR::serializeToJson( bitset, json );
    return saveJsonToFile( json, makeSegmentPath( folderPath, tid ) );
}

std::optional<MR::FaceBitSet> loadSegment( const std::filesystem::path& folderPath, const ToothID tid )
{
    const auto jsonOpt = loadJsonFromFile( makeSegmentPath( folderPath, tid ) );
    if ( !jsonOpt )
    {
        return std::nullopt;
    }
    const auto& json = jsonOpt.value();
    MR::FaceBitSet bitset;
    MR::deserializeFromJson( json, bitset );
    return bitset;
}

std::optional<std::map<ToothID, MR::FaceBitSet>> findSegments( const MR::Mesh& jawScan )
{
    const auto folderPathOpt = getCacheFolderPath( jawScan );
    if ( !folderPathOpt )
    {
        return std::nullopt;
    }
    const auto& folderPath = folderPathOpt.value();
    if ( !std::filesystem::exists( folderPath ) )
    {
        return std::nullopt;
    }
    std::map<ToothID, MR::FaceBitSet> segments;
    for ( const auto tid : DentalBitset::Presets::allTeeth() )
    {
        if ( const auto segment = loadSegment( folderPath, tid ) )
        {
            segments[tid] = segment.value();
        }
    }
    if ( segments.empty() )
    {
        Logs::error( "Failed to find segments in {}", PathUtils::pathToString( folderPath ) );
        return std::nullopt;
    }
    return segments;
}

void removeFolder( const std::filesystem::path& path )
{
    try
    {
        std::filesystem::remove( path );
    }
    catch ( const std::exception& ex )
    {
        Logs::error(
            "Failed to remove segmentation cache folder; error:{}, path: {}", MR::systemToUtf8( ex.what() ),
            PathUtils::pathToString( path ) );
        return;
    }
    Logs::info( "Folder removed; path: {}", PathUtils::pathToString( path ) );
}

bool saveSegments( const MR::Mesh& jawScan, std::map<ToothID, MR::FaceBitSet> segments )
{
    const auto folderPathOpt = getCacheFolderPath( jawScan );
    if ( !folderPathOpt )
    {
        return false;
    }
    const auto& folderPath = folderPathOpt.value();
    if ( segments.empty() )
    {
        Logs::error( "Failed to save empty segments set; path: {}", PathUtils::pathToString( folderPath ) );
        return false;
    }
    try
    {
        if ( !std::filesystem::exists( folderPath ) )
        {
            if ( !std::filesystem::create_directories( folderPath ) )
            {
                Logs::error( "Failed to create folder; path: {}", PathUtils::pathToString( folderPath ) );
                return false;
            }
        }
    }
    catch ( const std::exception& e )
    {
        Logs::error(
            "Failed to create folder; error: {}, path: {}", MR::systemToUtf8( e.what() ),
            PathUtils::pathToString( folderPath ) );
        return false;
    }
    if ( saveScanToCache() )
    {
        const auto scanPath = makeScanPath( folderPath );
        const auto saveMeshResult = MR::MeshSave::toAnySupportedFormat( jawScan, scanPath );
        if ( !saveMeshResult.has_value() )
        {
            Logs::error(
                "Failed to save jaw scan; error: {}, path: {}", saveMeshResult.error(),
                PathUtils::pathToString( scanPath ) );
            removeFolder( folderPath );
            return false;
        }
    }

    bool success = true;
    for ( const auto& it : segments )
    {
        if ( !saveSegment( folderPath, it.first, it.second ) )
        {
            success = false;
        }
    }
    if ( success )
    {
        Logs::info( "Segmentation cache saved sucsessfully; path: {}", PathUtils::pathToString( folderPath ) );
    }
    else
    {
        Logs::error( "Failed to save segmentation" );
        removeFolder( folderPath );
    }
    return success;
}

bool isCacheActive()
{
    return getCachePath().has_value();
}

bool isSaveScanModeActive()
{
    return saveScanToCache();
}

}; // namespace SegmentationCache
