// Desktop only: a folder of training data is written on a computer, not in a browser
#ifndef __EMSCRIPTEN__

#include "FinalPosMlExport.h"

#include "DataModel/Case.h"
#include "DataModel/Crown.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/Event.h"
#include "DataModel/GingivaScan.h"
#include "DataModel/JawPair.h"
#include "DataModel/JawScan.h"
#include "DataModel/JawType.h"
#include "DataModel/OriginalScan.h"
#include "DataModel/TeethContact.h"
#include "DataModel/Tooth.h"
#include "DataModel/ToothChart.h"
#include "DataModel/ToothStages.h"
#include "DataModel/ToothStagesUtils.h"

#include "Geometry/GeometryDumper.h"
#include "Geometry/MeshFixingUtils.h"
#include "Geometry/MeshGeometryUtils.h"
#include "Geometry/ObjectsNonSolidTransformation.h"
#include "Geometry/PointCloudUtils.h"
#include "Geometry/PolylineUtils.h"
#include "Geometry/TrimlineUtils.h"
#include "Geometry/VectorUtils.h"
#include "Geometry/XfUtils.h"

#include "Utils/CaseType.h"
#include "Utils/FileIO.h"
#include "Utils/Logs.h"
#include "Utils/StringUtils.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MREdgePaths.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRFillContour.h"
#include "MRMesh/MRLinesSave.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshFixer.h"
#include "MRMesh/MRMeshLoad.h"
#include "MRMesh/MRMeshPart.h"
#include "MRMesh/MRMeshSave.h"
#include "MRMesh/MRObjectLoad.h"
#include "MRMesh/MRPointCloud.h"
#include "MRMesh/MRPointsLoad.h"
#include "MRMesh/MRPointsSave.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRQuaternion.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRStringConvert.h"
#include "MRMesh/MRTunnelDetector.h"
#include "MRMesh/MRVector3.h"

#include <fmt/format.h>
#include <json/value.h>
#include <tbb/parallel_for.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cfloat>
#include <climits>
#include <cmath>
#include <numeric>
#include <optional>
#include <regex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace
{

constexpr size_t kMlExportCrownCloudPointCount = 1024;

/// Normalized MeshLib quaternion from `xf.A` plus `xf.b` as `translation`. Matches `XF.A`/`XF.b` only when
/// `xf.A` is a rotation matrix; for non-orthogonal `xf.A`, `Matrix3f(quat)` may differ.
Json::Value mlExportFinalPoseQuatJsonFromAffineXf( const MR::AffineXf3f& xf )
{
    Json::Value root( Json::objectValue );
    const MR::Quaternionf q = MR::Quaternionf( xf.A ).normalized();
    root["quat"]["a"] = q.a;
    root["quat"]["b"] = q.b;
    root["quat"]["c"] = q.c;
    root["quat"]["d"] = q.d;
    MR::serializeToJson( xf.b, root["translation"] );
    return root;
}

/// Universal 1..9 -> "01".."09" for -save ML export filenames and JSON keys; 10+ unchanged.
std::string mlExportToothKey( int universal )
{
    if ( universal >= 1 && universal <= 9 )
        return fmt::format( "{:02d}", universal );
    return fmt::format( "{}", universal );
}

/// `status_block` / `statuses` may be absent or ill-typed - then `[]` (never fails export).
Json::Value metadataStatusesForExport( const std::optional<std::filesystem::path>& revisionsJsonForMetadata )
{
    Json::Value arr( Json::arrayValue );
    if ( !revisionsJsonForMetadata || revisionsJsonForMetadata->empty() ||
         !std::filesystem::is_regular_file( *revisionsJsonForMetadata ) )
        return arr;

    const auto jsonRes = MR::deserializeJsonValue( *revisionsJsonForMetadata );
    if ( !jsonRes )
        return arr;

    const Json::Value& root = jsonRes.value();
    if ( !root.isObject() || !root.isMember( "status_block" ) || !root["status_block"].isObject() )
        return arr;

    const Json::Value& sb = root["status_block"];
    if ( !sb.isMember( "statuses" ) || !sb["statuses"].isArray() )
        return arr;

    arr = sb["statuses"];
    return arr;
}

} // namespace

namespace Ml
{

MR::Expected<ExportOutcome> exportForFinalPosModelLearning(
    const std::filesystem::path& exportFolderParent, ExportForMlOptions options )
{
    if ( !DataModel::isCaseOpened() )
        return MR::unexpected( std::string( "No case is open." ) );

    // `--staging-only`: emit just the staging file; suppress every other artifact (and metadata.json).
    if ( options.stagingOnly )
    {
        options.exportMeshes = false;
        options.exportClouds = false;
        options.exportBases = false;
        options.exportFinalXfs = false;
        options.exportCrownsInFinalPose = false;
        options.exportStaging = true;
    }

    const bool anyFinalCrownOutputs =
        options.exportCrownsInFinalPose && ( options.exportMeshes || options.exportClouds );
    if ( !options.exportMeshes && !options.exportClouds && !options.exportBases && !options.exportFinalXfs &&
         !anyFinalCrownOutputs && !options.exportStaging )
        return MR::unexpected( std::string( "exportForML: all export parts disabled (nothing to write)." ) );

    const int jpCount = DataModel::getJawPairCount();
    if ( jpCount < 1 )
        return MR::unexpected( std::string( "exportForML: case has no jaw pairs." ) );

    int mainIdx = options.overrideMainJawPairIndex.value_or( DataModel::Case::instance().getMainJawPairIndex() );
    if ( mainIdx < 0 || mainIdx >= jpCount )
    {
        Logs::warn(
            "exportForML: main setup index {} is out of range [0, {}); fallback to setup 1 (index 0).", mainIdx,
            jpCount );
        mainIdx = 0;
    }

    const std::shared_ptr<DataModel::JawPair>& jpMain = DataModel::getJawPair( mainIdx );
    if ( !jpMain )
        return MR::unexpected( std::string( "exportForML: invalid main jaw pair." ) );

    // Basis normalisation: identity unless toMlBasisXf is set, then all geometry/transforms map into the ML basis.
    // preXf is rotation-only; directions use preXf.A, points use preXf(), transforms are conjugated preXf*xf*preXfInv.
    // toMlBasisXf starts from axes of config, and JawPair::xf() brings case recorded along other axes to them
    const bool applyBasis = options.toMlBasisXf.has_value();
    const MR::AffineXf3f preXf = applyBasis ? *options.toMlBasisXf * jpMain->xf() : MR::AffineXf3f{};
    const MR::AffineXf3f preXfInv = preXf.inverse();

    Logs::info(
        "exportForML: using main setup selected during open-case stage: revision {} (jaw pair index {}).", mainIdx + 1,
        mainIdx );

    // Write nothing when no setup has a non-identity final transform (no FinalPos signal for ML); checked before
    // any directory is created so a skipped case leaves no output behind.
    bool anyNonIdentityFinal = false;
    for ( int j = 0; j < jpCount && !anyNonIdentityFinal; ++j )
    {
        const std::shared_ptr<DataModel::JawPair>& jp = DataModel::getJawPair( j );
        if ( !jp )
            continue;
        for ( const std::shared_ptr<DataModel::Tooth>& tooth :
              DataModel::getTeethPresented( jp, INT_MAX, JawType::Unknown ) )
        {
            if ( tooth &&
                 !XfUtils::closeEnough(
                     tooth->getStages().getFinalXf(), MR::AffineXf3f{}, DataModel::ToothStages::COMBINED_XF_EPSILON ) )
            {
                anyNonIdentityFinal = true;
                break;
            }
        }
    }
    // batch skips such case (see final-pos-ml.md TODO)
    if ( !anyNonIdentityFinal )
        return ExportOutcome::NoFinalPosSignal;

    const std::string caseStem = MR::utf8string( DataModel::Case::instance().getCaseFileName() );
    // Leaf output folder: case file stem by default, or an explicit caller-supplied name; must be non-empty.
    const std::string outFolderName = options.outputSubfolderName.value_or( caseStem );
    if ( outFolderName.empty() )
        return MR::unexpected( std::string( "exportForML: output folder name (case file stem) is empty." ) );

    std::error_code ec;
    std::filesystem::create_directories( exportFolderParent, ec );
    if ( ec )
    {
        return MR::unexpected( fmt::format( "exportForML: cannot create output directory: {}", ec.message() ) );
    }

    const std::filesystem::path outDir = exportFolderParent / outFolderName;
    std::filesystem::create_directories( outDir, ec );
    if ( ec )
    {
        return MR::unexpected(
            fmt::format( "exportForML: cannot create {}: {}", MR::utf8string( outDir ), ec.message() ) );
    }

    const bool exportFinalCrownFiles =
        options.exportCrownsInFinalPose && ( options.exportMeshes || options.exportClouds );
    const bool needCrownMesh = options.exportMeshes || options.exportClouds || exportFinalCrownFiles;

    const std::shared_ptr<DataModel::JawPair>& jpPick = DataModel::getJawPair( mainIdx );
    if ( exportFinalCrownFiles && !jpPick )
        return MR::unexpected(
            fmt::format( "exportForML: jaw pair at index {} is null (for --export-in-final).", mainIdx ) );

    const std::filesystem::path objsDir = outDir / "objs";
    const std::filesystem::path cloudsDir = outDir / "clouds";
    if ( needCrownMesh && options.exportMeshes )
    {
        std::error_code ecObj;
        std::filesystem::create_directories( objsDir, ecObj );
        if ( ecObj )
        {
            return MR::unexpected(
                fmt::format( "exportForML: cannot create {}: {}", MR::utf8string( objsDir ), ecObj.message() ) );
        }
    }
    if ( needCrownMesh && options.exportClouds )
    {
        std::error_code ecCloud;
        std::filesystem::create_directories( cloudsDir, ecCloud );
        if ( ecCloud )
        {
            return MR::unexpected(
                fmt::format( "exportForML: cannot create {}: {}", MR::utf8string( cloudsDir ), ecCloud.message() ) );
        }
    }

    const std::filesystem::path basesDir = outDir / "bases";
    if ( options.exportBases )
    {
        std::error_code ecBases;
        std::filesystem::create_directories( basesDir, ecBases );
        if ( ecBases )
        {
            return MR::unexpected(
                fmt::format( "exportForML: cannot create {}: {}", MR::utf8string( basesDir ), ecBases.message() ) );
        }
    }

    // Teeth marked Extracted on the main revision are excluded from every ML export site (crowns/clouds/bases
    // and per-revision final-XF JSONs).
    Json::Value basesRoot( Json::objectValue );
    for ( const std::shared_ptr<DataModel::Tooth>& tooth :
          DataModel::getTeethPresented( jpMain, INT_MAX, JawType::Unknown ) )
    {
        if ( !tooth )
            continue;
        const int u = tooth->getToothID().universal();

        if ( options.exportBases )
        {
            const MR::AffineXf3f basisXf = tooth->getBasis();
            if ( !XfUtils::isOrthonormal( basisXf.A ) )
            {
                return MR::unexpected(
                    fmt::format(
                        "exportForML: tooth U{} (FDI {}) anatomical basis linear part is not orthonormal (see bases.json "
                        "requirement).",
                        u, tooth->getToothID().fdi() ) );
            }
            Json::Value bucc( Json::objectValue );
            Json::Value occ( Json::objectValue );
            MR::Vector3f bu = tooth->getBuccalDirection();
            MR::Vector3f oc = tooth->getOcclusalDirection();
            MR::Vector3f org = tooth->getOrigin();
            if ( applyBasis )
            {
                bu = preXf.A * bu; // directions: rotate by the linear part only
                oc = preXf.A * oc;
                org = preXf( org ); // origin is a point
            }
            bucc["x"] = bu.x;
            bucc["y"] = bu.y;
            bucc["z"] = bu.z;
            occ["x"] = oc.x;
            occ["y"] = oc.y;
            occ["z"] = oc.z;
            Json::Value ori( Json::objectValue );
            ori["x"] = org.x;
            ori["y"] = org.y;
            ori["z"] = org.z;
            Json::Value per( Json::objectValue );
            per["buccal"] = std::move( bucc );
            per["occlusal"] = std::move( occ );
            per["origin"] = std::move( ori );
            basesRoot[mlExportToothKey( u )] = std::move( per );

            constexpr float kBasisArrowLength = 10.f;
            MR::Polyline3 basisArrows;
            PolylineUtils::appendDirectionArrowToPolyline( basisArrows, bu, org, kBasisArrowLength );
            PolylineUtils::appendDirectionArrowToPolyline( basisArrows, oc, org, kBasisArrowLength );
            basisArrows.invalidateCaches();
            const std::filesystem::path basisLinesPath =
                basesDir / fmt::format( "Basis_{}.ply", mlExportToothKey( u ) );
            if ( const auto lr = MR::LinesSave::toPly( basisArrows, basisLinesPath ); !lr.has_value() )
            {
                return MR::unexpected(
                    fmt::format( "exportForML: failed to save {}: {}", MR::utf8string( basisLinesPath ), lr.error() ) );
            }
        }

        if ( !needCrownMesh )
            continue;

        const auto& crownOpt = tooth->getCrownFaces();
        if ( !crownOpt || crownOpt->none() )
        {
            return MR::unexpected(
                fmt::format(
                    "exportForML: tooth U{} (FDI {}) has no crown faces (required for mesh/cloud export).", u,
                    tooth->getToothID().fdi() ) );
        }
        if ( !tooth->meshPtr() )
        {
            return MR::unexpected(
                fmt::format(
                    "exportForML: tooth U{} (FDI {}) has no mesh (required for mesh/cloud export).", u,
                    tooth->getToothID().fdi() ) );
        }

        MR::Mesh crownMesh;
        crownMesh.addMeshPart( MR::MeshPart( *tooth->meshPtr(), &( *crownOpt ) ) );
        crownMesh.pack();
        if ( applyBasis )
            crownMesh.transform( preXf ); // crown geometry into ML-model basis; the cloud below follows from it
        if ( GeometryUtils::isEmpty( MR::MeshPart{ crownMesh, nullptr } ) )
        {
            return MR::unexpected(
                fmt::format(
                    "exportForML: crown mesh for tooth U{} (FDI {}) is empty after extraction.", u,
                    tooth->getToothID().fdi() ) );
        }
        if ( const size_t crownVertCount = crownMesh.topology.numValidVerts();
             crownVertCount < kMlExportCrownCloudPointCount )
        {
            Logs::warn(
                "exportForML: crown mesh for tooth U{} (FDI {}) has {} vertices (<{}); FPS sampling (if applied) will pad by cycling.",
                u, tooth->getToothID().fdi(), crownVertCount, kMlExportCrownCloudPointCount );
        }

        constexpr bool doApplyFPS = false;

        // Build cloud once; non-final and final outputs reuse it via in-place transform. With doApplyFPS, vertices
        // are deterministically downsampled to a fixed count (padded by cycling); otherwise exported as-is.
        MR::PointCloud cloud;
        if ( options.exportClouds )
        {
            if ( doApplyFPS )
            {
                std::vector<MR::Vector3f> crownPoints;
                crownPoints.reserve( crownMesh.topology.numValidVerts() );
                for ( const MR::VertId v : crownMesh.topology.getValidVerts() )
                    crownPoints.push_back( crownMesh.points[v] );

                const auto sampledIdx =
                    PointCloudUtils::farthestPointSampleDeterministic( crownPoints, kMlExportCrownCloudPointCount );
                if ( !sampledIdx )
                {
                    return MR::unexpected(
                        fmt::format(
                            "exportForML: FPS sampling failed for tooth U{} (FDI {}): {}", u, tooth->getToothID().fdi(),
                            sampledIdx.error() ) );
                }

                cloud.points.reserve( sampledIdx->size() );
                for ( const size_t idx : *sampledIdx )
                    cloud.addPoint( crownPoints[idx] );
            }
            else
            {
                // crownMesh.pack() above makes verts dense, so points/validPoints can be lifted directly.
                cloud.points = crownMesh.points;
                cloud.validPoints = crownMesh.topology.getValidVerts();
            }
        }

        if ( options.exportMeshes )
        {
            const std::filesystem::path objPath = objsDir / fmt::format( "Crown_{}.obj", mlExportToothKey( u ) );
            if ( const auto saved = MR::MeshSave::toAnySupportedFormat( crownMesh, objPath ); !saved.has_value() )
            {
                return MR::unexpected(
                    fmt::format( "exportForML: failed to save {}: {}", MR::utf8string( objPath ), saved.error() ) );
            }
        }

        if ( options.exportClouds )
        {
            const std::filesystem::path xyzPath = cloudsDir / fmt::format( "Crown_{}.xyz", mlExportToothKey( u ) );
            if ( const auto pr = MR::PointsSave::toXyz( cloud, xyzPath ); !pr.has_value() )
            {
                return MR::unexpected(
                    fmt::format( "exportForML: failed to save {}: {}", MR::utf8string( xyzPath ), pr.error() ) );
            }
        }

        if ( exportFinalCrownFiles )
        {
            const MR::AffineXf3f& finalXf = tooth->getStages().getFinalXf();
            // The crown is already in ML basis (preXf applied), so move it to final pose with the conjugated xf.
            const MR::AffineXf3f finalXfOut = applyBasis ? ( preXf * finalXf * preXfInv ) : finalXf;

            // Non-final outputs are already written - apply final xf in place (no full mesh/cloud copy) and reuse.
            crownMesh.transform( finalXfOut );
            if ( options.exportClouds )
                cloud.transform( finalXfOut );

            if ( options.exportMeshes )
            {
                const std::filesystem::path objFinalPath =
                    objsDir / fmt::format( "Crown_{}_final.obj", mlExportToothKey( u ) );
                if ( const auto saved = MR::MeshSave::toAnySupportedFormat( crownMesh, objFinalPath );
                     !saved.has_value() )
                {
                    return MR::unexpected(
                        fmt::format(
                            "exportForML: failed to save {}: {}", MR::utf8string( objFinalPath ), saved.error() ) );
                }
            }
            if ( options.exportClouds )
            {
                const std::filesystem::path xyzFinalPath =
                    cloudsDir / fmt::format( "Crown_{}_final.xyz", mlExportToothKey( u ) );
                if ( const auto pr = MR::PointsSave::toXyz( cloud, xyzFinalPath ); !pr.has_value() )
                {
                    return MR::unexpected(
                        fmt::format(
                            "exportForML: failed to save {}: {}", MR::utf8string( xyzFinalPath ), pr.error() ) );
                }
            }
        }
    }

    if ( options.exportBases )
    {
        if ( !Utils::FileIO::saveUTF8JsonToFile( basesRoot, outDir / "bases.json" ) )
            return MR::unexpected( std::string( "exportForML: failed to write bases.json." ) );
    }

    if ( options.exportFinalXfs )
    {
        const std::filesystem::path revisionsDir = outDir / "revisions";
        std::error_code ecRev;
        std::filesystem::create_directories( revisionsDir, ecRev );
        if ( ecRev )
        {
            return MR::unexpected(
                fmt::format( "exportForML: cannot create {}: {}", MR::utf8string( revisionsDir ), ecRev.message() ) );
        }

        const auto writeRevisionForJawIdx = [&]( int jawPairIdx ) -> MR::Expected<void>
        {
            const std::shared_ptr<DataModel::JawPair>& jp = DataModel::getJawPair( jawPairIdx );
            if ( !jp )
                return MR::unexpected( fmt::format( "exportForML: jaw pair at index {} is null.", jawPairIdx ) );

            Json::Value revisionRoot( Json::objectValue );
            Json::Value quatsRoot( Json::objectValue );
            for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( jp, JawType::Unknown ) )
            {
                if ( !tooth )
                    continue;
                // Use the same presence predicate (on jpMain) as the crowns/bases loop, so every exported XF key
                // has a matching Crown_<U>/bases entry (no transforms without geometry).
                if ( !DataModel::isToothPresented( jpMain, tooth->getToothID(), INT_MAX ) )
                    continue;
                const int u = tooth->getToothID().universal();
                const MR::AffineXf3f finalXf = tooth->getStages().getFinalXf();
                const MR::AffineXf3f finalXfOut = applyBasis ? ( preXf * finalXf * preXfInv ) : finalXf;
                const std::string toothKey = mlExportToothKey( u );
                revisionRoot[toothKey] = DataModel::meshLibTransformJsonFromAffineXf( finalXfOut );
                quatsRoot[toothKey] = mlExportFinalPoseQuatJsonFromAffineXf( finalXfOut );
            }
            const int revisionNumber = jawPairIdx + 1;
            const std::filesystem::path revPath = revisionsDir / fmt::format( "Revision_{}.json", revisionNumber );
            const std::filesystem::path quatsPath =
                revisionsDir / fmt::format( "Revision_{}_quats.json", revisionNumber );
            if ( !Utils::FileIO::saveUTF8JsonToFile( revisionRoot, revPath ) )
            {
                return MR::unexpected( fmt::format( "exportForML: failed to write {}.", MR::utf8string( revPath ) ) );
            }
            if ( !Utils::FileIO::saveUTF8JsonToFile( quatsRoot, quatsPath ) )
            {
                return MR::unexpected( fmt::format( "exportForML: failed to write {}.", MR::utf8string( quatsPath ) ) );
            }
            return {};
        };

        if ( options.exportMainRevisionOnly )
        {
            if ( auto w = writeRevisionForJawIdx( mainIdx ); !w )
                return MR::unexpected( w.error() );
            Logs::info(
                "exportForML: revisions/Revision_{}.json and Revision_{}_quats.json use case main setup (jaw pair index {}).",
                mainIdx + 1, mainIdx + 1, mainIdx );
        }
        else
        {
            for ( int j = 0; j < jpCount; ++j )
            {
                if ( auto w = writeRevisionForJawIdx( j ); !w )
                    return MR::unexpected( w.error() );
            }
            Logs::info(
                "exportForML: wrote revisions/Revision_1..Revision_{} and matching Revision_*_quats.json (all setups). "
                "Case main setup remains revision {} (jaw pair index {}).",
                jpCount, mainIdx + 1, mainIdx );
        }
    }

    if ( options.exportStaging )
    {
        // Full per-tooth staging of the main revision (same keyset as crowns/bases/revisions); key-points-only,
        // which after import is the full per-stage trajectory.
        Json::Value teethStaging =
            DataModel::stagingToMeshLibJson( jpMain, INT_MAX, /*keyPointsOnly=*/true, applyBasis ? &preXf : nullptr );

        int stageCount = 0;
        for ( const std::shared_ptr<DataModel::Tooth>& tooth :
              DataModel::getTeethPresented( jpMain, INT_MAX, JawType::Unknown ) )
        {
            if ( tooth && tooth->getStages().count() > stageCount )
                stageCount = tooth->getStages().count();
        }

        Json::Value stagingRoot( Json::objectValue );
        stagingRoot["MainRevision"] = mainIdx + 1;
        stagingRoot["StageCount"] = stageCount;
        stagingRoot["Teeth"] = std::move( teethStaging );

        const std::filesystem::path stagingPath =
            outDir / ( "staging-for-revision" + std::to_string( mainIdx + 1 ) + ".json" );
        if ( !Utils::FileIO::saveUTF8JsonToFile( stagingRoot, stagingPath ) )
            return MR::unexpected( fmt::format( "exportForML: failed to write {}.", MR::utf8string( stagingPath ) ) );
        Logs::info( "exportForML: wrote {}", MR::utf8string( stagingPath ) );
    }

    if ( !options.stagingOnly )
    {
        Json::Value metadataRoot( Json::objectValue );
        metadataRoot["MainRevision"] = mainIdx + 1;
        metadataRoot["StatusBlock"] = metadataStatusesForExport( options.revisionsJsonForMetadata );
        if ( !Utils::FileIO::saveUTF8JsonToFile( metadataRoot, outDir / "metadata.json" ) )
            return MR::unexpected( std::string( "exportForML: failed to write metadata.json." ) );
    }

    Logs::info( "exportForML: wrote outputs under {}", MR::utf8string( std::filesystem::absolute( outDir ) ) );
    return ExportOutcome::Written;
}

} // namespace Ml

#endif // !__EMSCRIPTEN__
