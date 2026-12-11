#include "DentalGeometry/MLSegmentation/MLPrepareRestoreSegmentation.h"

#include "DataModel/Case.h"
#include "DataModel/Crown.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/DentalContainer.h"
#include "DataModel/GlobalCoordinateSystem.h"
#include "DataModel/JawScan.h"
#include "DataModel/JawType.h"
#include "DataModel/ToothId.h"

#include "Geometry/AngleUtils.h"
#include "Geometry/MLSegmentation/MLAutoSegmentation.h"
#include "Geometry/MLSegmentation/MLSegmentationLearningUtils.h"
#include "Geometry/MLSegmentation/MLSegmentationPalette.h"

#include "Utils/FileIO.h"
#include "Utils/Logs.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRColor.h"
#include "MRMesh/MRImage.h"
#include "MRMesh/MRImageLoad.h"
#include "MRMesh/MRImageSave.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRStringConvert.h"
#include "MRMesh/MRVector.h"
#include "MRMesh/MRVector3.h"

#include <json/value.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <optional>
#include <string>
#include <system_error>
#include <vector>

namespace DentalGeometry::MLSegmentation
{
namespace
{
int toothClass( const ToothID& id )
{
    const int universal = id.universal();
    if ( !id.isValid() || universal < 1 || universal > 32 )
        return Geometry::MLSegmentation::kWhiteClass;
    return ( universal - 1 ) % Geometry::MLSegmentation::kClassCount + 1;
}

MR::Color getPalleteColor( ToothID id )
{
    return Geometry::MLSegmentation::classColor( toothClass( id ) );
}

// lower jaw: flip image-up so facial points down on the PNG (the same orientation is used on restore)
constexpr bool kLowerJawFacialDown = true;

struct TiltAngle
{
    int phiDeg = 0;
    int thetaDeg = 0;
};

struct ViewFrame
{
    MR::Vector3f occlusal;
    MR::Vector3f facial;
};

ViewFrame tiltedViewFrame( float phi, float theta )
{
    const MR::Vector3f occlusal = DataModel::getGlobalOcclusalDirection().normalized();
    const MR::Vector3f facial = ( DataModel::getGlobalFacialDirection() -
                                  MR::dot( DataModel::getGlobalFacialDirection(), occlusal ) * occlusal )
                                    .normalized();
    const MR::Vector3f lateral = MR::cross( occlusal, facial );

    const MR::Vector3f inPlane = std::cos( theta ) * facial + std::sin( theta ) * lateral;
    const MR::Vector3f tiltedOcclusal = ( std::cos( phi ) * occlusal + std::sin( phi ) * inPlane ).normalized();
    const MR::Vector3f tiltedFacial = ( facial - MR::dot( facial, tiltedOcclusal ) * tiltedOcclusal ).normalized();
    return { tiltedOcclusal, tiltedFacial };
}

struct JawView
{
    MR::Vector3f viewDir;
    MR::Vector3f up;
};
JawView jawView( const ViewFrame& frame, JawType jaw )
{
    const MR::Vector3f viewDir = ( jaw == JawType::Upper ) ? frame.occlusal : -frame.occlusal;
    const MR::Vector3f up = ( jaw == JawType::Lower && kLowerJawFacialDown ) ? -frame.facial : frame.facial;
    return { viewDir, up };
}

std::vector<TiltAngle> buildTiltAngles( const AugmentationParams& aug )
{
    std::vector<TiltAngle> angles;
    angles.push_back( {} );

    const int thetaSteps = std::max( 1, aug.thetaSteps );
    for ( int k = 1; k <= aug.phiCount; ++k )
    {
        const int phiDeg = k * aug.phiStepDeg;
        for ( int t = 0; t < thetaSteps; ++t )
        {
            const int thetaDeg = int( std::lround( 360.0 * t / thetaSteps ) );
            angles.push_back( { phiDeg, thetaDeg } );
        }
    }
    return angles;
}

struct CrownParts
{
    std::vector<MR::Mesh> meshes;
    std::vector<MR::Color> colors;
};
CrownParts buildCrownParts( const DentalContainer<std::shared_ptr<DataModel::Crown>>& crowns )
{
    CrownParts out;
    for ( auto&& entry : crowns )
    {
        const std::shared_ptr<DataModel::Crown>& crown = entry.value();
        if ( !crown || !crown->meshPtr() )
            continue;

        MR::Mesh worldCrown = *crown->meshPtr();
        worldCrown.transform( crown->worldXf() );
        out.meshes.push_back( std::move( worldCrown ) );
        out.colors.push_back( getPalleteColor( crown->getToothID() ) );
    }
    return out;
}

MR::Expected<void> saveImage( const MR::Image& image, const std::filesystem::path& path )
{
    if ( auto res = MR::ImageSave::toAnySupportedFormat( image, path ); !res )
        return MR::unexpected( "failed to save " + MR::utf8string( path ) + ": " + res.error() );
    return {};
}

MR::Expected<void> prepareJawViews(
    const std::shared_ptr<DataModel::JawScan>& scan, const DentalContainer<std::shared_ptr<DataModel::Crown>>& crowns,
    JawType jaw, int resolution, int closeHops, const std::string& caseName, const std::string& caseId,
    const std::vector<TiltAngle>& angles, const std::filesystem::path& outputFolder, Json::Value& outImages )
{
    const auto mesh = scan->meshPtr();
    if ( !mesh )
        return MR::unexpected( "ML Segmentation: scan has no mesh for the " + caseName + " jaw" );

    MR::Mesh worldScan = *mesh;
    worldScan.transform( scan->worldXf() );

    const CrownParts crownParts = buildCrownParts( crowns );
    const std::vector<MR::FaceBitSet> regions =
        Geometry::MLSegmentation::computePartRegions( worldScan, crownParts.meshes, closeHops );

    const std::string jawName = ( jaw == JawType::Upper ) ? "upper" : "lower";
    const std::string baseName = caseName + "_" + jawName;
    const MR::Vector2i resolutionVec( resolution, resolution );

    for ( const TiltAngle& angle : angles )
    {
        const ViewFrame frame =
            tiltedViewFrame( degToRad( float( angle.phiDeg ) ), degToRad( float( angle.thetaDeg ) ) );
        const JawView view = jawView( frame, jaw );
        const MR::MeshToDistanceMapParams params =
            Geometry::MLSegmentation::makeOcclusalProjection( worldScan, view.viewDir, view.up, resolutionVec );
        const Geometry::MLSegmentation::ProjectedScan projected =
            Geometry::MLSegmentation::projectScanOcclusal( worldScan, params );
        const MR::Image label = Geometry::MLSegmentation::Learning::renderLabelImage(
            projected.pixelFaces, regions, crownParts.colors, resolutionVec );

        const std::string suffix = "_" + std::to_string( angle.phiDeg ) + "_" + std::to_string( angle.thetaDeg );
        const std::string hmName = baseName + "_hm" + suffix + ".png";
        const std::string gtName = baseName + "_gt" + suffix + ".png";

        if ( auto res = saveImage( projected.heightMap, outputFolder / hmName ); !res )
            return res;
        if ( auto res = saveImage( label, outputFolder / gtName ); !res )
            return res;

        Json::Value entry( Json::objectValue );
        entry["file_name_hm"] = hmName;
        entry["file_name_gt"] = gtName;
        entry["case_name"] = caseName;
        entry["case_id"] = caseId;
        entry["jaw"] = jawName;
        entry["width"] = params.resolution.x;
        entry["height"] = params.resolution.y;
        entry["phi"] = angle.phiDeg;
        entry["theta"] = angle.thetaDeg;
        outImages.append( std::move( entry ) );
    }

    return {};
}

std::optional<JawType> jawFromFileName( const std::filesystem::path& path )
{
    std::string name = MR::utf8string( path.filename() );
    std::transform(
        name.begin(), name.end(), name.begin(), []( unsigned char c ) { return char( std::tolower( c ) ); } );
    if ( name.find( "upper" ) != std::string::npos )
        return JawType::Upper;
    if ( name.find( "lower" ) != std::string::npos )
        return JawType::Lower;
    return std::nullopt;
}
} // namespace

MR::Expected<void> prepareSegmentationImages(
    const std::shared_ptr<DataModel::JawPair>& jawPair, int resolution, int closeHops,
    const AugmentationParams& augmentation, const std::filesystem::path& outputFolder )
{
    const auto upperScan = DataModel::getJawScan( jawPair, JawType::Upper );
    const auto lowerScan = DataModel::getJawScan( jawPair, JawType::Lower );
    const bool hasUpper = upperScan && upperScan->meshPtr();
    const bool hasLower = lowerScan && lowerScan->meshPtr();
    if ( !hasUpper && !hasLower )
        return MR::unexpected( "ML Segmentation: case has no jaw scan" );

    std::string caseName = DataModel::Case::instance().getCaseName();
    if ( caseName.empty() )
        caseName = MR::utf8string( DataModel::Case::instance().getCaseFileName().stem() );
    if ( caseName.empty() )
        caseName = "case";

    std::string caseId = DataModel::Case::instance().getCloudCMSId();
    if ( caseId.empty() )
    {
        caseId = "local_no_cms";
    }

    std::error_code ec;
    std::filesystem::create_directories( outputFolder, ec );
    auto caseOutputDir = outputFolder / ( caseName + "_" + caseId );
    std::filesystem::create_directories( caseOutputDir, ec );

    const std::vector<TiltAngle> angles = buildTiltAngles( augmentation );

    Json::Value images( Json::arrayValue );

    if ( hasUpper )
        if ( auto res = prepareJawViews(
                 upperScan, DataModel::getCrowns( jawPair, JawType::Upper ), JawType::Upper, resolution, closeHops,
                 caseName, caseId, angles, caseOutputDir, images );
             !res )
            return res;

    if ( hasLower )
        if ( auto res = prepareJawViews(
                 lowerScan, DataModel::getCrowns( jawPair, JawType::Lower ), JawType::Lower, resolution, closeHops,
                 caseName, caseId, angles, caseOutputDir, images );
             !res )
            return res;

    Json::Value root( Json::objectValue );
    root["images"] = std::move( images );

    const std::filesystem::path jsonPath = caseOutputDir / ( caseName + ".json" );
    if ( !Utils::FileIO::saveUTF8JsonToFile( root, jsonPath ) )
        return MR::unexpected( "ML Segmentation: failed to write " + MR::utf8string( jsonPath ) );

    return {};
}

MR::Expected<void> saveColorLegend( const std::filesystem::path& outputFolder )
{
    std::error_code ec;
    std::filesystem::create_directories( outputFolder, ec );

    Json::Value legend( Json::arrayValue );
    for ( int universal = 1; universal <= 32; ++universal )
    {
        const ToothID id = ToothID::fromUniversal( universal );
        const MR::Color color = getPalleteColor( id );

        Json::Value rgb( Json::arrayValue );
        rgb.append( int( color.r ) );
        rgb.append( int( color.g ) );
        rgb.append( int( color.b ) );

        Json::Value entry( Json::objectValue );
        entry["fdi"] = id.fdi();
        entry["jaw"] = id.isUpper() ? "upper" : "lower";
        entry["color"] = std::move( rgb );
        legend.append( std::move( entry ) );
    }

    Json::Value root( Json::objectValue );
    root["legend"] = std::move( legend );

    const std::filesystem::path jsonPath = outputFolder / "legend.json";
    if ( !Utils::FileIO::saveUTF8JsonToFile( root, jsonPath ) )
        return MR::unexpected( "ML Segmentation: failed to write " + MR::utf8string( jsonPath ) );

    return {};
}

MR::Expected<void> restoreSegmentationFromImage(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::filesystem::path& imagePath )
{
    if ( imagePath.empty() )
        return MR::unexpected( "ML Segmentation: empty image path" );

    const auto jaw = jawFromFileName( imagePath );
    if ( !jaw )
        return MR::unexpected(
            "ML Segmentation: cannot tell the jaw from file name " + MR::utf8string( imagePath ) +
            " (expected 'Upper' or 'Lower')" );

    const auto image = MR::ImageLoad::fromAnySupportedFormat( imagePath );
    if ( !image )
        return MR::unexpected(
            "ML Segmentation: failed to load " + MR::utf8string( imagePath ) + ": " + image.error() );

    const auto scan = DataModel::getJawScan( jawPair, *jaw );
    if ( !scan || !scan->meshPtr() )
        return MR::unexpected( "ML Segmentation: no jaw scan for the requested jaw" );

    MR::Mesh worldScan = *scan->meshPtr();
    worldScan.transform( scan->worldXf() );

    const JawView view = jawView( tiltedViewFrame( 0.f, 0.f ), *jaw );
    const MR::MeshToDistanceMapParams params =
        Geometry::MLSegmentation::makeOcclusalProjection( worldScan, view.viewDir, view.up, image->resolution );
    const Geometry::MLSegmentation::ProjectedScan projected =
        Geometry::MLSegmentation::projectScanOcclusal( worldScan, params );

    const std::vector<MR::FaceBitSet> regions = Geometry::MLSegmentation::decodeLabelsToRegions(
        worldScan, projected.pixelFaces, *image, Geometry::MLSegmentation::classByColor,
        Geometry::MLSegmentation::kWhiteClass );

    MR::FaceColors faceColors;
    faceColors.resize( worldScan.topology.faceSize(), MR::Color::gray() );
    for ( size_t cls = 0; cls < regions.size(); ++cls )
    {
        const MR::Color color = Geometry::MLSegmentation::classColor( int( cls ) + 1 );
        for ( const MR::FaceId f : regions[cls] )
            faceColors[f] = color;
    }

    scan->setFacesColorMap( std::move( faceColors ) );
    scan->setColoringType( MR::ColoringType::FacesColorMap );

    Logs::info( "ML Segmentation: restored segmentation from {}", MR::utf8string( imagePath ) );
    return {};
}

} // namespace DentalGeometry::MLSegmentation
