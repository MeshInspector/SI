#include "GeometryDumper.h"

#include "ContourUtils.h"
#include "MeshGeometryUtils.h"
#include "PointCloudUtils.h"
#include "PolylineUtils.h"

#include "Utils/Logs.h"
#include "Utils/RandomUtils.h"

#include "MRMesh/MRImageSave.h"
#include "MRMesh/MRLinesSave.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshSave.h"
#include "MRMesh/MRPointsSave.h"
#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRStringConvert.h"

#include <cstdlib>
#include <iomanip>

static constexpr const char cEnvVarDebugFolder[] = "SI_DEBUG_FOLDER";

static constexpr const char cMrmeshExtension[] = ".mrmesh";
static constexpr const char cPlyExtension[] = ".ply";
static constexpr const char cMrlinesExtension[] = ".mrlines";
static constexpr const char cBmpExtension[] = ".bmp";
static constexpr const char cMruExtension[] = ".mru";

GeometryDumper& GeometryDumper::getInstance()
{
    static GeometryDumper instance;
    instance.configureDump();
    return instance;
}

void GeometryDumper::configureDump()
{
    std::call_once( checkedOnce_, [this] { checkEnvVarPath_(); } );
}

bool GeometryDumper::dumpFolderDefined()
{
    const auto& inst = getInstance();
    return inst.pathToDebugFolder_.has_value();
}

void GeometryDumper::checkEnvVarPath_()
{
    const char* envPath = std::getenv( cEnvVarDebugFolder );
    if ( envPath == nullptr || envPath[0] == '\0' )
        return;

    try
    {
        std::filesystem::path debugPath( envPath );
        if ( !debugPath.is_absolute() )
            debugPath = std::filesystem::absolute( debugPath );

        if ( canWriteToFolder_( debugPath ) )
        {
            pathToDebugFolder_ = debugPath;
            doDumpGlobal_ = true;
            return;
        }
        else
            Logs::error( "Debug folder is not writable: {}", MR::utf8string( debugPath ) );
    }
    catch ( const std::exception& e )
    {
        Logs::error( "Invalid debug folder: {}", MR::systemToUtf8( e.what() ) );
    }
    doDumpGlobal_ = false;
}

bool GeometryDumper::canWriteToFolder_( const std::filesystem::path& debugPath ) const
{
    if ( !std::filesystem::exists( debugPath ) )
    {
        Logs::error( "Debug folder doesn't exist: {}", MR::utf8string( debugPath ) );
        return false;
    }

    if ( !std::filesystem::is_directory( debugPath ) )
    {
        Logs::error( "Debug path is not a directory: {}", MR::utf8string( debugPath ) );
        return false;
    }

    const std::string tmpFileName = Utils::Random::generateUuidStr();
    const std::filesystem::path tmpFile = debugPath / tmpFileName;
    std::ofstream ofs( tmpFile, std::ios::out | std::ios::binary );
    if ( !ofs )
    {
        Logs::error( "Failed to create a temporary file: {}", MR::utf8string( tmpFile ) );
        return false;
    }
    ofs.close();

    std::error_code ec;
    std::filesystem::remove( tmpFile, ec );
    if ( ec )
    {
        Logs::error(
            "Failed to remove a temporary file: {} ({})", MR::utf8string( tmpFile ), MR::systemToUtf8( ec.message() ) );
        return false;
    }

    return true;
}

std::optional<std::filesystem::path> GeometryDumper::makeExportPath_(
    std::string_view name, int lineNum, std::string_view postfix, std::string_view extension ) const
{
    if ( !pathToDebugFolder_ )
        return std::nullopt;

    const std::string fileName = [=]()
    {
        std::ostringstream os;
        os << 'L' << std::setw( 5 ) << std::setfill( '0' ) << lineNum << '_' << name;
        if ( !postfix.empty() )
            os << "_" << postfix;
        os << extension;
        return os.str();
    }();

    const std::filesystem::path exportPath = pathToDebugFolder_.value() / fileName;

    std::error_code ec;
    std::filesystem::remove( exportPath, ec );
    if ( ec )
    {
        Logs::error( "Failed to remove file: {} ({})", MR::utf8string( exportPath ), MR::systemToUtf8( ec.message() ) );
        return std::nullopt;
    }

    return exportPath;
}

void GeometryDumper::dumpMeshPart(
    bool doDumpLocal, const MR::MeshPart& mp, std::string_view name, int lineNum,
    std::string_view postfix /* = "" */ ) const
{
    if ( !doDumpGlobal_ || !doDumpLocal )
        return;

    if ( mp.region )
    {
        MR::Mesh copy;

        // EK: to avoid crash in case of an invalid initial region
        const MR::FaceBitSet& initRegion = *mp.region;
        const MR::FaceBitSet finalRegion = initRegion & mp.mesh.topology.getValidFaces();
        if ( initRegion != finalRegion )
        {
            Logs::error(
                "Invalid region in MeshPart. Faces count before validation: {}, after: {}", initRegion.count(),
                finalRegion.count() );

            copy.addMeshPart( { mp.mesh, &finalRegion } );
        }
        else
        {
            copy.addMeshPart( mp );
        }

        dumpMesh( doDumpLocal, copy, name, lineNum, postfix );
    }
    else // the entire mesh
    {
        dumpMesh( doDumpLocal, mp.mesh, name, lineNum, postfix );
    }
}

void GeometryDumper::dumpMesh(
    bool doDumpLocal, const MR::Mesh& mesh, std::string_view name, int lineNum,
    std::string_view postfix /* = "" */ ) const
{
    if ( !doDumpGlobal_ || !doDumpLocal )
        return;

    std::lock_guard<std::mutex> lock( dumpMutex_ );

    auto maybeExportPath = makeExportPath_( name, lineNum, postfix, cMrmeshExtension );
    if ( !maybeExportPath )
        return;

    const std::filesystem::path& exportPath = maybeExportPath.value();

    MR::Expected<void> maybeDumpMrmesh = MR::MeshSave::toMrmesh( mesh, exportPath );
    if ( maybeDumpMrmesh )
        Logs::debug( "Mesh dump: {}", MR::utf8string( exportPath ) );
    else
        Logs::error( "Failed mesh dump to: {}, error: {}", MR::utf8string( exportPath ), maybeDumpMrmesh.error() );
}

void GeometryDumper::dumpPlane(
    bool doDumpLocal, const MR::Vector3f& dir, const MR::Vector3f& pt, const float radius, std::string_view name,
    int lineNum, std::string_view postfix /*= ""*/ ) const
{
    if ( !doDumpGlobal_ || !doDumpLocal )
        return;

    MR::Mesh planeMesh = GeometryUtils::makeCircle( pt, dir, radius, 64 );
    dumpMesh( doDumpLocal, planeMesh, name, lineNum, postfix );
}

void GeometryDumper::dumpCloud(
    bool doDumpLocal, const MR::PointCloud& cloud, std::string_view name, int lineNum,
    std::string_view postfix /* = "" */ ) const
{
    if ( !doDumpGlobal_ || !doDumpLocal )
        return;

    std::lock_guard<std::mutex> lock( dumpMutex_ );

    auto maybeExportPath = makeExportPath_( name, lineNum, postfix, cPlyExtension );
    if ( !maybeExportPath )
        return;

    const std::filesystem::path& exportPath = maybeExportPath.value();
    if ( auto maybeDumpPly = MR::PointsSave::toPly( cloud, exportPath ) )
        Logs::debug( "Point cloud dump: {}", MR::utf8string( exportPath ) );
    else
        Logs::error( "Failed point cloud dump to: {}, error: {}", MR::utf8string( exportPath ), maybeDumpPly.error() );
}

void GeometryDumper::dumpPoly(
    bool doDumpLocal, const MR::Polyline3& poly, std::string_view name, int lineNum,
    std::string_view postfix /* = "" */ ) const
{
    if ( !doDumpGlobal_ || !doDumpLocal )
        return;

    std::lock_guard<std::mutex> lock( dumpMutex_ );

    auto maybeExportPath = makeExportPath_( name, lineNum, postfix, cMrlinesExtension );
    if ( !maybeExportPath )
        return;

    const std::filesystem::path& exportPath = maybeExportPath.value();
    if ( auto maybeDumpMrlines = MR::LinesSave::toMrLines( poly, exportPath ) )
        Logs::debug( "Polyline dump: {}", MR::utf8string( exportPath ) );
    else
        Logs::error( "Failed polyline dump to: {}, error: {}", MR::utf8string( exportPath ), maybeDumpMrlines.error() );
}

void GeometryDumper::dumpEdgeLoop(
    bool doDumpLocal, const MR::EdgeLoop& loop, std::string_view name, int lineNum, const MR::Mesh& mesh,
    std::string_view postfix /* = "" */ ) const
{
    if ( !doDumpGlobal_ || !doDumpLocal )
        return;

    const MR::Polyline3 poly = PolylineUtils::makeClosedPolylineFromEdgeLoop( mesh, loop );
    dumpPoly( doDumpLocal, poly, name, lineNum, postfix );
}

void GeometryDumper::dumpEdgePath(
    bool doDumpLocal, const MR::EdgePath& path, std::string_view name, int lineNum, const MR::Mesh& mesh,
    std::string_view postfix /* = "" */ ) const
{
    if ( !doDumpGlobal_ || !doDumpLocal )
        return;

    const MR::Contour3f contour = ContourUtils::edgePathToContour( mesh, path );
    const MR::Polyline3 poly = PolylineUtils::makePolylineFromContour( contour, false );
    dumpPoly( doDumpLocal, poly, name, lineNum, postfix );
}

void GeometryDumper::dumpEdges(
    bool doDumpLocal, const MR::Mesh& mesh, const MR::UndirectedEdgeBitSet& uebs, std::string_view name, int lineNum,
    std::string_view postfix /*= ""*/ ) const
{
    if ( !doDumpGlobal_ || !doDumpLocal )
        return;

    MR::Polyline3 poly = PolylineUtils::makePolylineFromEdges( mesh, uebs );
    dumpPoly( doDumpLocal, poly, name, lineNum, postfix );
}

void GeometryDumper::dumpEdges(
    bool doDumpLocal, const MR::Mesh& mesh, const MR::EdgeBitSet& ebs, std::string_view name, int lineNum,
    std::string_view postfix /*= ""*/ ) const
{
    if ( !doDumpGlobal_ || !doDumpLocal )
        return;

    MR::Polyline3 poly = PolylineUtils::makePolylineFromEdges( mesh, ebs );
    dumpPoly( doDumpLocal, poly, name, lineNum, postfix );
}

void GeometryDumper::dumpPoints(
    bool doDumpLocal, const std::vector<MR::Vector3f>& pts, std::string_view name, int lineNum,
    std::string_view postfix /* = "" */ ) const
{
    if ( !doDumpGlobal_ || !doDumpLocal )
        return;

    MR::PointCloud cloud = PointCloudUtils::makePointCloudFromPts( pts );
    dumpCloud( doDumpLocal, cloud, name, lineNum, postfix );
}

void GeometryDumper::dumpVerts(
    bool doDumpLocal, const std::vector<MR::VertId>& pts, std::string_view name, int lineNum, const MR::Mesh& mesh,
    std::string_view postfix /* = "" */ ) const
{
    if ( !doDumpGlobal_ || !doDumpLocal )
        return;

    std::vector<MR::Vector3f> points;
    points.reserve( pts.size() );
    for ( const MR::VertId v : pts )
    {
        if ( mesh.topology.hasVert( v ) )
            points.emplace_back( mesh.points[v] );
    }

    dumpPoints( doDumpLocal, points, name, lineNum, postfix );
}

void GeometryDumper::dumpPoint(
    bool doDumpLocal, const MR::Vector3f& pt, std::string_view name, int lineNum,
    std::string_view postfix /* = "" */ ) const
{
    if ( !doDumpGlobal_ || !doDumpLocal )
        return;

    return dumpPoints( doDumpLocal, { pt }, name, lineNum, postfix );
}

void GeometryDumper::dumpDirection(
    bool doDumpLocal, const MR::Vector3f& direction, const MR::Vector3f& point, const float length,
    std::string_view name, int lineNum, std::string_view postfix /* = "" */ ) const
{
    if ( !doDumpGlobal_ || !doDumpLocal )
        return;

    MR::Polyline3 poly;
    PolylineUtils::appendDirectionArrowToPolyline( poly, direction, point, length );
    poly.invalidateCaches();
    dumpPoly( doDumpLocal, poly, name, lineNum, postfix );
}

void GeometryDumper::dumpVBV(
    bool doDumpLocal, const MR::VertBitSet& vbv, const MR::Mesh& mesh, std::string_view name, int lineNum,
    std::string_view postfix /*= ""*/ ) const
{
    if ( !doDumpGlobal_ || !doDumpLocal )
        return;

    std::vector<MR::Vector3f> pts;
    pts.reserve( vbv.count() );
    for ( const MR::VertId v : vbv )
        pts.emplace_back( mesh.points[v] );

    return dumpPoints( doDumpLocal, pts, name, lineNum, postfix );
}

void GeometryDumper::dumpMeshVertPart(
    bool doDumpLocal, const MR::MeshVertPart& mvp, std::string_view name, int lineNum,
    std::string_view postfix /* = "" */ ) const
{
    if ( !doDumpGlobal_ || !doDumpLocal )
        return;

    if ( mvp.region )
    {
        // EK: to avoid crash in case of an invalid initial region
        const MR::VertBitSet& initRegion = *mvp.region;
        const MR::VertBitSet finalRegion = initRegion & mvp.mesh.topology.getValidVerts();
        if ( initRegion != finalRegion )
        {
            Logs::error(
                "Invalid region in MeshVertPart. Verts count before validation: {}, after: {}", initRegion.count(),
                finalRegion.count() );
        }

        dumpVBV( doDumpLocal, finalRegion, mvp.mesh, name, lineNum, postfix );
    }
    else // the entire mesh
    {
        dumpVBV( doDumpLocal, mvp.mesh.topology.getValidVerts(), mvp.mesh, name, lineNum, postfix );
    }
}

void GeometryDumper::dumpImage(
    bool doDumpLocal, const MR::Image& image, std::string_view name, int lineNum,
    std::string_view postfix /*= "" */ ) const
{
    if ( !doDumpGlobal_ || !doDumpLocal )
        return;

    std::lock_guard<std::mutex> lock( dumpMutex_ );

    auto maybeExportPath = makeExportPath_( name, lineNum, postfix, cBmpExtension );
    if ( !maybeExportPath )
        return;

    const std::filesystem::path& exportPath = maybeExportPath.value();
    if ( auto maybeDumpBmp = MR::ImageSave::toBmp( image, exportPath ) )
        Logs::debug( "Image dump: {}", MR::utf8string( exportPath ) );
    else
        Logs::error( "Failed image dump to: {}, error: {}", MR::utf8string( exportPath ), maybeDumpBmp.error() );
}

void GeometryDumper::dumpMeshWithSelection(
    bool doDumpLocal, const MR::Mesh& mesh, std::string_view name, int lineNum, std::string_view postfix /* = "" */,
    const MR::FaceBitSet* selection /*= nullptr*/ ) const
{
    if ( !doDumpGlobal_ || !doDumpLocal )
        return;

    std::lock_guard<std::mutex> lock( dumpMutex_ );

    auto maybeExportPath = makeExportPath_( name, lineNum, postfix, cMruExtension );
    if ( !maybeExportPath )
        return;

    const std::filesystem::path& exportPath = maybeExportPath.value();
    if ( auto maybeMeshSerialized = MR::serializeMesh( mesh, exportPath, selection ) )
        Logs::debug( "Serialize mesh: {}", MR::utf8string( exportPath ) );
    else
        Logs::error(
            "Failed mesh serialization to: {}, error: {}", MR::utf8string( exportPath ), maybeMeshSerialized.error() );
}

void GeometryDumper::printMeshTriPoints(
    bool doDumpLocal, const std::vector<MR::MeshTriPoint>& mtps, std::ostream& out /*= std::cout*/ ) const
{
    if ( !doDumpGlobal_ || !doDumpLocal )
        return;

    std::lock_guard<std::mutex> lock( dumpMutex_ );

    const std::streamsize defaultPrecision = out.precision();

    constexpr int precision = std::numeric_limits<double>::digits10;
    out << std::setprecision( precision );

    out << "{\n";
    for ( const MR::MeshTriPoint& mtp : mtps )
        out << "{" << mtp.e << "_e, {" << mtp.bary.a << "f, " << mtp.bary.b << "f}}," << "\n";
    out << "}" << std::endl;

    out << std::setprecision( defaultPrecision ); // restore defaults
}
