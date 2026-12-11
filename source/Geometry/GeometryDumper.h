#pragma once
#include "exports.h"

#include "MRMesh/MRMeshFwd.h"

#include <filesystem>
#include <iostream>
#include <mutex>
#include <optional>
#include <string_view>

#if defined( __EMSCRIPTEN__ ) || defined( __APPLE__ ) /*|| defined( BUILD_MACHINE_SPECIFIC_VARIABLE )*/
#define GEOMETRY_DUMPER_ENABLED 0
#else
#define GEOMETRY_DUMPER_ENABLED 1
#endif

#if GEOMETRY_DUMPER_ENABLED

// takes the stringified expression ( e.g. #mesh )
// strips all leading/trailing non-identifier symbols (*, &, spaces, (), [], etc.)
// replaces in-between separators (., ->, ::) with "_"
// removes any other in-between symbols
inline std::string makeDumpName( std::string_view name )
{
    auto expectedSymbol = []( unsigned char c ) -> bool
    {
        return std::isalnum( c ) || c == '_';
    };

    while ( !name.empty() && !expectedSymbol( static_cast<unsigned char>( name.front() ) ) )
        name.remove_prefix( 1 );

    while ( !name.empty() && !expectedSymbol( static_cast<unsigned char>( name.back() ) ) )
        name.remove_suffix( 1 );

    std::string dumpName;
    dumpName.reserve( name.size() );

    auto addUnderscoreIfNeeded = [&]
    {
        if ( !dumpName.empty() && dumpName.back() != '_' )
            dumpName.push_back( '_' );
    };

    for ( size_t i = 0; i < name.size(); )
    {
        if ( i + 1 < name.size() && name[i] == '-' && name[i + 1] == '>' )
        {
            addUnderscoreIfNeeded();
            i += 2;
            continue;
        }

        if ( i + 1 < name.size() && name[i] == ':' && name[i + 1] == ':' )
        {
            addUnderscoreIfNeeded();
            i += 2;
            continue;
        }

        if ( name[i] == '.' || name[i] == ',' )
        {
            addUnderscoreIfNeeded();
            ++i;
            continue;
        }

        auto c = static_cast<unsigned char>( name[i] );
        if ( expectedSymbol( c ) )
            dumpName.push_back( name[i] );

        ++i;
    }

    return dumpName;
}

#define GEOMETRY_DUMPER( doDump ) \
    auto& dumper = GeometryDumper::getInstance(); \
    bool __scopedDoDump = doDump;
#define DUMP_MESH_PART( mp, ... ) \
    dumper.dumpMeshPart( __scopedDoDump, mp, makeDumpName( #mp ).c_str(), __LINE__ __VA_OPT__(, ) __VA_ARGS__ );
#define DUMP_MESH( mesh, ... ) \
    dumper.dumpMesh( __scopedDoDump, mesh, makeDumpName( #mesh ).c_str(), __LINE__ __VA_OPT__(, ) __VA_ARGS__ );
#define DUMP_PLANE( dir, pt, radius, ... ) \
    dumper.dumpPlane( \
        __scopedDoDump, dir, pt, radius, makeDumpName( #dir ).c_str(), __LINE__ __VA_OPT__(, ) __VA_ARGS__ );
#define DUMP_CLOUD( cloud, ... ) \
    dumper.dumpCloud( __scopedDoDump, cloud, makeDumpName( #cloud ).c_str(), __LINE__ __VA_OPT__(, ) __VA_ARGS__ );
#define DUMP_POLY( poly, ... ) \
    dumper.dumpPoly( __scopedDoDump, poly, makeDumpName( #poly ).c_str(), __LINE__ __VA_OPT__(, ) __VA_ARGS__ );
#define DUMP_EDGE_LOOP( loop, mesh, ... ) \
    dumper.dumpEdgeLoop( \
        __scopedDoDump, loop, makeDumpName( #loop ).c_str(), __LINE__, mesh __VA_OPT__(, ) __VA_ARGS__ );
#define DUMP_EDGE_PATH( path, mesh, ... ) \
    dumper.dumpEdgePath( \
        __scopedDoDump, path, makeDumpName( #path ).c_str(), __LINE__, mesh __VA_OPT__(, ) __VA_ARGS__ );
#define DUMP_POINTS( pts, ... ) \
    dumper.dumpPoints( __scopedDoDump, pts, makeDumpName( #pts ).c_str(), __LINE__ __VA_OPT__(, ) __VA_ARGS__ );
#define DUMP_VERTS( verts, mesh, ... ) \
    dumper.dumpVerts( \
        __scopedDoDump, verts, makeDumpName( #verts ).c_str(), __LINE__, mesh __VA_OPT__(, ) __VA_ARGS__ );
#define DUMP_POINT( pt, ... ) \
    dumper.dumpPoint( __scopedDoDump, pt, makeDumpName( #pt ).c_str(), __LINE__ __VA_OPT__(, ) __VA_ARGS__ );
#define DUMP_DIRECTION( dir, pt, len, ... ) \
    dumper.dumpDirection( \
        __scopedDoDump, dir, pt, len, makeDumpName( #dir ).c_str(), __LINE__ __VA_OPT__(, ) __VA_ARGS__ );
#define DUMP_VBV( vbv, mesh, ... ) \
    dumper.dumpVBV( __scopedDoDump, vbv, mesh, makeDumpName( #vbv ).c_str(), __LINE__ __VA_OPT__(, ) __VA_ARGS__ );
#define DUMP_MESH_VERT_PART( mvp, ... ) \
    dumper.dumpMeshPart( __scopedDoDump, mvp, makeDumpName( #mvp ).c_str(), __LINE__ __VA_OPT__(, ) __VA_ARGS__ );
#define DUMP_IMAGE( image, ... ) \
    dumper.dumpImage( __scopedDoDump, image, makeDumpName( #image ).c_str(), __LINE__ __VA_OPT__(, ) __VA_ARGS__ );
#define DUMP_MESH_WITH_SELECTION( mesh, ... ) \
    dumper.dumpMeshWithSelection( \
        __scopedDoDump, mesh, makeDumpName( #mesh ).c_str(), __LINE__ __VA_OPT__(, ) __VA_ARGS__ );
#else
#define GEOMETRY_DUMPER( doDump ) NO_DUMPING;
#define DUMP_MESH_PART( mp, ... ) NO_DUMPING;
#define DUMP_MESH( mesh, ... ) NO_DUMPING;
#define DUMP_PLANE( dir, pt, radius, ... ) NO_DUMPING;
#define DUMP_CLOUD( cloud, ... ) NO_DUMPING;
#define DUMP_POLY( poly, ... ) NO_DUMPING;
#define DUMP_EDGE_LOOP( loop, mesh, ... ) NO_DUMPING;
#define DUMP_EDGE_PATH( path, mesh, ... ) NO_DUMPING;
#define DUMP_POINTS( pts, ... ) NO_DUMPING;
#define DUMP_VERTS( verts, mesh, ... ) NO_DUMPING;
#define DUMP_POINT( pt, ... ) NO_DUMPING;
#define DUMP_DIRECTION( dir, pt, len, ... ) NO_DUMPING;
#define DUMP_VBV( vbv, mesh, ... ) NO_DUMPING;
#define DUMP_MESH_VERT_PART( mp, ... ) NO_DUMPING;
#define DUMP_IMAGE( image, ... ) NO_DUMPING;
#define DUMP_MESH_WITH_SELECTION( mesh, ... ) NO_DUMPING;
#define NO_DUMPING \
    do \
    { \
    } \
    while ( 0 );
#endif

// The class for dumping geometric objects to a pre-defined folder. For debugging purposes only!
// The folder from the environment variable must already exist, it will not be created automatically.
class GeometryDumper
{
public:
    GeometryDumper( const GeometryDumper& ) = delete;
    GeometryDumper& operator=( const GeometryDumper& ) = delete;

    GEOMETRY_API static GeometryDumper& getInstance();
    GEOMETRY_API void configureDump();
    GEOMETRY_API static bool dumpFolderDefined();

    // in a .mrmesh format
    GEOMETRY_API void dumpMeshPart(
        bool doDumpLocal, const MR::MeshPart& mp, std::string_view name, int lineNum,
        std::string_view postfix = "" ) const;

    // in a .mrmesh format
    GEOMETRY_API void dumpMesh(
        bool doDumpLocal, const MR::Mesh& mesh, std::string_view name, int lineNum,
        std::string_view postfix = "" ) const;

    // a circle, in a .mrmesh format
    GEOMETRY_API void dumpPlane(
        bool doDumpLocal, const MR::Vector3f& dir, const MR::Vector3f& pt, const float radius, std::string_view name,
        int lineNum, std::string_view postfix = "" ) const;

    // in a .ply format
    GEOMETRY_API void dumpCloud(
        bool doDumpLocal, const MR::PointCloud& cloud, std::string_view name, int lineNum,
        std::string_view postfix = "" ) const;

    // in a .mrlines format
    GEOMETRY_API void dumpPoly(
        bool doDumpLocal, const MR::Polyline3& poly, std::string_view name, int lineNum,
        std::string_view postfix = "" ) const;

    // in a .mrlines format
    GEOMETRY_API void dumpEdgeLoop(
        bool doDumpLocal, const MR::EdgeLoop& loop, std::string_view name, int lineNum, const MR::Mesh& mesh,
        std::string_view postfix = "" ) const;

    // in a .mrlines format
    GEOMETRY_API void dumpEdgePath(
        bool doDumpLocal, const MR::EdgePath& path, std::string_view name, int lineNum, const MR::Mesh& mesh,
        std::string_view postfix = "" ) const;

    // in a .mrlines format
    GEOMETRY_API void dumpEdges(
        bool doDumpLocal, const MR::Mesh& mesh, const MR::UndirectedEdgeBitSet& uebs, std::string_view name,
        int lineNum, std::string_view postfix = "" ) const;

    // in a .mrlines format
    GEOMETRY_API void dumpEdges(
        bool doDumpLocal, const MR::Mesh& mesh, const MR::EdgeBitSet& ebs, std::string_view name, int lineNum,
        std::string_view postfix = "" ) const;

    // in a .ply format
    GEOMETRY_API void dumpPoints(
        bool doDumpLocal, const std::vector<MR::Vector3f>& pts, std::string_view name, int lineNum,
        std::string_view postfix = "" ) const;

    // in a .ply format
    GEOMETRY_API void dumpVerts(
        bool doDumpLocal, const std::vector<MR::VertId>& pts, std::string_view name, int lineNum, const MR::Mesh& mesh,
        std::string_view postfix = "" ) const;

    // in a .ply format
    GEOMETRY_API void dumpPoint(
        bool doDumpLocal, const MR::Vector3f& pt, std::string_view name, int lineNum,
        std::string_view postfix = "" ) const;

    GEOMETRY_API void dumpDirection(
        bool doDumpLocal, const MR::Vector3f& direction, const MR::Vector3f& point, const float length,
        std::string_view name, int lineNum, std::string_view postfix = "" ) const;

    // in a .ply format
    GEOMETRY_API void dumpVBV(
        bool doDumpLocal, const MR::VertBitSet& vbv, const MR::Mesh& mesh, std::string_view name, int lineNum,
        std::string_view postfix = "" ) const;

    // in a .ply format
    GEOMETRY_API void dumpMeshVertPart(
        bool doDumpLocal, const MR::MeshVertPart& mp, std::string_view name, int lineNum,
        std::string_view postfix /* = "" */ ) const;

    // in a .bmp format
    GEOMETRY_API void dumpImage(
        bool doDumpLocal, const MR::Image& image, std::string_view name, int lineNum,
        std::string_view postfix = "" ) const;

    // dumps in .mru format, generally for MeshLib issues
    // saveMeshFormat parameter shows only how the mesh would be packed
    GEOMETRY_API void dumpMeshWithSelection(
        bool doDumpLocal, const MR::Mesh& mesh, std::string_view name, int lineNum, std::string_view postfix = "",
        const MR::FaceBitSet* selection = nullptr ) const;

    // not actually a dumping, just print to cout for MeshLib debugging
    GEOMETRY_API void printMeshTriPoints(
        bool doDumpLocal, const std::vector<MR::MeshTriPoint>& mtps, std::ostream& out = std::cout ) const;
private:
    GeometryDumper() = default;

    bool doDumpGlobal_ = false;

    void checkEnvVarPath_();
    bool canWriteToFolder_( const std::filesystem::path& debugPath ) const;

    std::optional<std::filesystem::path> makeExportPath_(
        std::string_view name, int lineNum, std::string_view postfix, std::string_view extension ) const;

    mutable std::mutex dumpMutex_; // locking only in methods that export files directly
    std::once_flag checkedOnce_; // to check a pre-defined debug folder only once

    std::optional<std::filesystem::path> pathToDebugFolder_;
};
