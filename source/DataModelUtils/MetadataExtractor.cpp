#include "MetadataExtractor.h"
#include "MRMesh/MRObjectFactory.h"

#if ( defined( __APPLE__ ) && defined( __clang__ ) ) || defined( __EMSCRIPTEN__ )
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wnullability-extension"
#endif

#include <zip.h>

#if ( defined( __APPLE__ ) && defined( __clang__ ) ) || defined( __EMSCRIPTEN__ )
#pragma clang diagnostic pop
#endif

#include <json/json.h>
#include <string_view>

namespace MetadataExtractor
{
MR::Expected<void> read( const std::filesystem::path& path, const char* password, std::vector<char>& fileBufer )
{
    int err = 0;
    auto handle = zip_open( MR::utf8string( path ).c_str(), ZIP_RDONLY, &err );
    if ( !handle )
        return MR::unexpected( "Error opening zip file" );

    if ( password )
        zip_set_default_password( handle, password );
    zip_stat_t stats;
    zip_file_t* zfile;
    for ( int i = 0; i < zip_get_num_entries( handle, 0 ); ++i )
    {
        if ( zip_stat_index( handle, i, 0, &stats ) == -1 )
            return MR::unexpected( "Cannot process zip content" );

        std::string nameFixed = stats.name;
        if ( nameFixed == "Root.json" )
        {
            zfile = zip_fopen_index( handle, i, 0 );
            if ( !zfile )
                return MR::unexpected( "Cannot open zip file " + nameFixed );

            fileBufer.resize( stats.size );
            auto bitesRead = zip_fread( zfile, (void*)fileBufer.data(), fileBufer.size() );
            if ( bitesRead != (zip_int64_t)stats.size )
                return MR::unexpected( "Cannot read file from zip " + nameFixed );

            zip_fclose( zfile );
        }
    }
    zip_close( handle );
    handle = nullptr;
    return {};
}

bool parse( std::string_view sv, Json::Value& out, std::string& errs )
{
    Json::CharReaderBuilder b;
    auto r = std::unique_ptr<Json::CharReader>( b.newCharReader() );
    return r->parse( sv.data(), sv.data() + sv.size(), &out, &errs );
}

MR::Expected<DataModel::CaseMetadata> extract( const std::filesystem::path& path, const char* password )
{
    std::vector<char> fileBufer;
    auto readres = read( path, password, fileBufer );
    if ( !readres )
        return MR::unexpected( readres.error() );

    Json::Value root;
    std::string errs;
    std::string_view sv( fileBufer.data(), fileBufer.size() );
    parse( sv, root, errs );
    if ( !errs.empty() )
        return MR::unexpected( errs );

    DataModel::CaseMetadata res;

    if ( !root["Children"].isNull() )
    {
        for ( const std::string& childKey : root["Children"].getMemberNames() )
        {
            const auto& child = root["Children"][childKey];
            if ( child.isNull() )
                continue;

            if ( child["Type"].isNull() )
                continue;

            auto typeTreeSize = child["Type"].size();
            std::shared_ptr<MR::Object> childObj;
            for ( int i = typeTreeSize - 1; i >= 0; --i )
            {
                const auto& type = child["Type"][unsigned( i )];
                if ( type.isString() && type.asString() == "CaseMetadata" )
                {
                    childObj = MR::createObject( type.asString() );
                    if ( !childObj )
                        return MR::unexpected( "Failed to create \"CaseMetadata\"" );
                    auto childRes = childObj->deserializeRecursive( "", child );
                    if ( !childRes.has_value() )
                        return MR::unexpected( "Failed to read \"CaseMetadata\" with error: " + childRes.error() );

                    if ( std::shared_ptr<DataModel::CaseMetadata> caseMeta =
                             std::dynamic_pointer_cast<DataModel::CaseMetadata>( childObj ) )
                        return std::move( *caseMeta );
                    else
                        return MR::unexpected(
                            "Failed to cast \"CaseMetadata\" MR::Object to DataModel::CaseMetadata" );
                }
            }
        }
    }
    std::string error_str = "Failed to extract case info from Root.json";
    return MR::unexpected( error_str );
}

} // namespace MetadataExtractor
