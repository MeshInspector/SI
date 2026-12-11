#include "RecognizeFiles.h"

#include "Utils/StringUtils.h"

#include "MRMesh/MRIOFormatsRegistry.h"

bool recognizeFileType( const std::filesystem::path& file )
{
    const auto ext = "*" + MR::toLower( MR::utf8string( file.extension() ) );

    auto filters = MR::MeshLoad::getFilters();
    auto itF = std::find_if(
        filters.begin(), filters.end(),
        [ext]( const MR::IOFilter& filter ) { return filter.extensions.find( ext ) != std::string::npos; } );
    if ( itF == filters.end() )
        return false;

    const auto loader = MR::MeshLoad::getMeshLoader( *itF );
    if ( !loader.fileLoad )
        return false;
    return true;
}

bool recognizeFileTypePointCloud( const std::filesystem::path& file )
{
    const auto ext = "*" + MR::toLower( MR::utf8string( file.extension() ) );

    auto filters = MR::PointsLoad ::getFilters();
    auto itF = std::find_if(
        filters.begin(), filters.end(),
        [ext]( const MR::IOFilter& filter ) { return filter.extensions.find( ext ) != std::string::npos; } );
    if ( itF == filters.end() )
        return false;

    const auto loader = MR::PointsLoad::getPointsLoader( *itF );
    if ( !loader.fileLoad )
        return false;
    return true;
}

bool recognizeJawType( const std::filesystem::path& file, JawType& jawType )
{
    const auto fileName = MR::toLower( MR::utf8string( file.stem() ) );
    const std::vector<std::string> lowerTemplates = { "_l_", "lower", "mandible", "mandibular" };
    const std::vector<std::string> upperTemplates = { "_u_", "upper", "maxilla", "maxillary" };

    auto checkPattern = []( const std::string& text, const std::vector<std::string>& templates )
    {
        for ( const auto& pattern : templates )
            if ( text.find( pattern ) != std::string::npos )
                return true;
        return false;
    };

    if ( checkPattern( fileName, upperTemplates ) )
    {
        jawType = JawType::Upper;
    }
    else if ( checkPattern( fileName, lowerTemplates ) )
    {
        jawType = JawType::Lower;
    }
    else
    {
        return false;
    }
    return true;
}
