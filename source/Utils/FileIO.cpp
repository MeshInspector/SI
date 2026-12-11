#include "FileIO.h"

#include "Logs.h"
#include "PathUtils.h"

#include "MRMesh/MRStringConvert.h"

#include <json/reader.h>
#include <json/writer.h>

namespace Utils
{
namespace FileIO
{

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

bool saveUTF8JsonToFile( const Json::Value& jsonValue, const std::filesystem::path& filePath )
{
    std::ofstream file( filePath, std::ios::out );
    if ( !file )
        throw std::runtime_error( "open failed" );
    if ( !file.is_open() )
    {
        Logs::error( "Failed to create file: {}", PathUtils::pathToString( filePath ) );
        return false;
    }

    try
    {
        Json::StreamWriterBuilder b;
        b["emitUTF8"] = true;
        std::unique_ptr<Json::StreamWriter> w( b.newStreamWriter() );
        w->write( jsonValue, &file );
        file << '\n';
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

bool saveTextToFile( const std::string& text, const std::filesystem::path& filePath )
{
    std::ofstream file( filePath, std::ios::out );
    if ( !file.is_open() )
    {
        Logs::error( "Failed to create file: {}", PathUtils::pathToString( filePath ) );
        return false;
    }

    file << text;

    if ( !file.good() )
    {
        Logs::error( "Failed to save text to file: {}", PathUtils::pathToString( filePath ) );
        file.close();
        return false;
    }

    file.close();
    return true;
}

MR::Expected<Json::Value> loadJsonFromFile( const std::filesystem::path& filePath )
{
    std::ifstream file( filePath, std::ios::in );
    if ( !file.is_open() )
    {
        std::string error = fmt::format( "Failed to create file: {}", PathUtils::pathToString( filePath ) );
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    Json::CharReaderBuilder reader;
    Json::Value jsonValue;
    std::string errs;

    if ( !Json::parseFromStream( reader, file, &jsonValue, &errs ) )
    {
        std::string error = fmt::format(
            "Failed to parse JSON from file; error: {}, file: {}", errs, PathUtils::pathToString( filePath ) );
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    return jsonValue;
}

bool copyFile(
    const std::filesystem::path& sourceFile, const std::filesystem::path& destFile,
    std::filesystem::copy_options options )
{
    std::error_code ec;

    std::filesystem::create_directories( destFile.parent_path(), ec );
    if ( ec )
    {
        Logs::error( "Failed to create directory: {}", PathUtils::pathToString( destFile.parent_path() ) );
        return false;
    }

    std::filesystem::copy_file( sourceFile, destFile, options, ec );
    if ( ec )
    {
        Logs::error( "Failed to create file: {}", PathUtils::pathToString( destFile ) );
        return false;
    }

    return true;
}

} // namespace FileIO
} // namespace Utils
