#include "CaseChecks.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/ToothChart.h"
#include "DataModel/ToothStages.h"

#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRMeshLoad.h"
#include "MRMesh/MRObjectMesh.h"
#include "MRMesh/MRZip.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <optional>

namespace SmileInspectorUiTests
{

namespace
{

constexpr float cTolerance = 1e-3f;

bool isUnit( const MR::Vector3f& v )
{
    return std::abs( v.length() - 1.f ) <= cTolerance;
}

// A rotation that neither scales nor shears: determinant one, columns orthonormal.
std::optional<std::string> rigidityError( const MR::Matrix3f& m )
{
    if ( std::abs( m.det() - 1.f ) > cTolerance )
        return fmt::format( "determinant {}", m.det() );
    const auto c = m.transposed(); // its rows are the columns of m
    if ( std::abs( MR::dot( c.x, c.y ) ) > cTolerance || std::abs( MR::dot( c.x, c.z ) ) > cTolerance ||
         std::abs( MR::dot( c.y, c.z ) ) > cTolerance || !isUnit( c.x ) || !isUnit( c.y ) || !isUnit( c.z ) )
        return std::string( "a basis that is not orthonormal" );
    return {};
}

std::string lowered( std::string s )
{
    std::transform( s.begin(), s.end(), s.begin(), []( unsigned char c ) { return char( std::tolower( c ) ); } );
    return s;
}

} // namespace

std::vector<std::string> checkMeshFile( const std::filesystem::path& file, const MeshRules& rules )
{
    const auto name = PathUtils::pathToString( file.filename() );
    auto mesh = MR::MeshLoad::fromAnySupportedFormat( file );
    if ( !mesh )
        return { fmt::format( "{}: cannot be loaded: {}", name, mesh.error() ) };

    std::vector<std::string> errors;
    if ( rules.noSelfCollisions )
    {
        const auto colliding = MR::findSelfCollidingTriangles( *mesh );
        if ( !colliding )
            errors.push_back( fmt::format( "{}: self-collisions could not be found: {}", name, colliding.error() ) );
        else if ( !colliding->empty() )
            errors.push_back( fmt::format( "{}: {} self-colliding triangle pairs", name, colliding->size() ) );
    }

    // the counts of an ObjectMesh, as the application shows them
    MR::ObjectMesh object;
    object.setMesh( std::make_shared<MR::Mesh>( std::move( *mesh ) ) );
    if ( const auto handles = object.numHandles(); rules.noTunnels && handles != 0 )
        errors.push_back( fmt::format( "{}: {} tunnels", name, handles ) );
    if ( const auto holes = object.numHoles(); rules.noHoles && holes != 0 )
        errors.push_back( fmt::format( "{}: {} holes", name, holes ) );
    if ( const auto components = object.numComponents(); int( components ) != rules.components )
        errors.push_back( fmt::format( "{}: {} components, not {}", name, components, rules.components ) );
    return errors;
}

std::vector<std::string> checkSavedCaseFiles(
    const std::filesystem::path& savedCase, const std::filesystem::path& unzipTo )
{
    std::error_code ec;
    std::filesystem::create_directories( unzipTo, ec ); // decompressZip wants its target there already
    if ( ec )
        return { fmt::format( "cannot create {}: {}", PathUtils::pathToString( unzipTo ), ec.message() ) };
    if ( const auto unzip = MR::decompressZip( savedCase, unzipTo ); !unzip )
        return { fmt::format( "the saved case cannot be unzipped: {}", unzip.error() ) };

    std::vector<std::filesystem::path> files;
    for ( const auto& entry : std::filesystem::recursive_directory_iterator( unzipTo ) )
        if ( entry.is_regular_file() )
            files.push_back( entry.path() );

    std::vector<std::string> errors;
    // the saved zip holds the scans and the fake gingiva
    for ( const std::string expected : { "0_JawScan.ctm", "1_GingivaScan.ctm", "2_Fake Gingiva.ctm" } )
        if ( std::none_of(
                 files.begin(), files.end(),
                 [&]( const auto& f )
                 {
                     return PathUtils::pathToString( f.lexically_relative( unzipTo ) ).find( expected ) !=
                         std::string::npos;
                 } ) )
            errors.push_back( expected + " is not in the saved case" );

    // the meshes the saved case holds are sound
    int meshFiles = 0;
    for ( const auto& file : files )
    {
        if ( lowered( PathUtils::pathToString( file.extension() ) ) != ".ctm" )
            continue;
        ++meshFiles;
        const auto pathString = PathUtils::pathToString( file );
        // left alone: scans and attachments may have any defects, and they do
        if ( pathString.find( "GingivaScan" ) != std::string::npos ||
             pathString.find( "JawScan" ) != std::string::npos || pathString.find( "Attachment" ) != std::string::npos )
            continue;
        const bool fakeGingiva = lowered( pathString ).find( "fake gingiva" ) != std::string::npos;
        const bool crown =
            !fakeGingiva && PathUtils::pathToString( file.filename() ).find( "Crown" ) != std::string::npos;
        // the rest are teeth, named like 57_31.ctm
        const MeshRules rules{ .noSelfCollisions = !fakeGingiva, .noHoles = !crown };
        for ( auto& error : checkMeshFile( file, rules ) )
            errors.push_back( std::move( error ) );
    }
    if ( meshFiles == 0 )
        errors.push_back( "the saved case holds no .ctm meshes" );
    return errors;
}

std::vector<std::string> checkOpenCase( const std::vector<int>& missingTeeth )
{
    std::vector<std::string> errors;
    const auto& theCase = DataModel::Case::instance();
    if ( !theCase.hasJawPairs() )
        return { "the case has no jaw pair" };
    const auto& jawPair = theCase.getJawPair( 0 );
    const auto& toothChart = jawPair->getToothChart();

    for ( const int fdi : missingTeeth )
        if ( const auto status = toothChart.getStatus( ToothID::fromFdi( fdi ) ); status != ToothChartStatus::NotExist )
            errors.push_back(
                fmt::format( "tooth {} should be absent, its status is {}", fdi, magic_enum::enum_name( status ) ) );

    for ( auto&& entry : DataModel::getTeeth( jawPair ) )
    {
        const int fdi = entry.id().fdi();
        const auto& tooth = *entry.value();

        if ( !toothChart.hasStatus( entry.id() ) )
            errors.push_back( fmt::format( "tooth {} is in the jaw, but not in the tooth chart", fdi ) );

        // the mesial direction is always there: the data model makes it from the other two when the file has none
        for ( const auto& [name, direction] :
              { std::pair{ "buccal", tooth.getBuccalDirection() }, std::pair{ "mesial", tooth.getMesialDirection() },
                std::pair{ "occlusal", tooth.getOcclusalDirection() } } )
            if ( !isUnit( direction ) )
                errors.push_back(
                    fmt::format(
                        "tooth {}: its {} direction is not a unit vector, length {}", fdi, name, direction.length() ) );

        // the transforms neither scale nor shear
        const auto& stages = tooth.getStages();
        if ( const auto error = rigidityError( stages.getFinalXf().A ) )
            errors.push_back( fmt::format( "tooth {}: the final transform has {}", fdi, *error ) );
        for ( const auto& [index, keyPoint] : stages )
            if ( const auto error = rigidityError( keyPoint.xf.A ) )
                errors.push_back( fmt::format( "tooth {}: the transform of stage {} has {}", fdi, index, *error ) );

        if ( stages.empty() )
            errors.push_back( fmt::format( "tooth {} has no stages", fdi ) );
        else if (
            const auto& last = std::prev( stages.end() )->second; last.type != DataModel::StagingKeyPointType::Final )
            errors.push_back(
                fmt::format( "tooth {}: its last stage is {}, not Final", fdi, magic_enum::enum_name( last.type ) ) );
    }
    return errors;
}

} // namespace SmileInspectorUiTests
