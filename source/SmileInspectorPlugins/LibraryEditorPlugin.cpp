#include "LibraryEditorPlugin.h"

#include "CloseCasePlugin.h"
#include "CompassPlugin.h"
#include "MoveObjectByCursorPlugin.h"

#include "SmileInspectorCommonPlugins/ExperimentalMRS/ExperimentalCompassPlugin.h"
#include "SmileInspectorCommonPlugins/OcclusalMidPlaneGraphics.h"
#include "SmileInspectorCommonPlugins/SIUIElements.h"

#include "SmileInspectorBasicUtils/CameraUtils.h"
#include "SmileInspectorBasicUtils/DefaultAppearance.h"

#include "DentalGeometry/MirrorTooth.h"
#include "DentalGeometry/TeethCreationHelpers.h"

#include "DataModelUtils/CaseManagement.h"
#include "DataModelUtils/DataModelCheckers.h"
#include "DataModelUtils/i18n.h"
#include "DataModelUtils/LibrariesTeethManager.h"
#include "DataModelUtils/RecognizeFiles.h"

#include "DataModel/Library.h"

#include "Geometry/MeshFixingUtils.h"
#include "Geometry/MeshGeometryUtils.h"

#include "Utils/JsonReflections.h"
#include "Utils/LastFolderHelper.h"

#include "MRMesh/MRChangeMeshAction.h"
#include "MRMesh/MRChangeXfAction.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRMeshIntersect.h"
#include "MRMesh/MRMeshLoad.h"
#include "MRMesh/MRObjectsAccess.h"
#include "MRMesh/MRObjectSave.h"
#include "MRMesh/MRObjectSaveSettings.h"
#include "MRMesh/MRPointCloud.h"
#include "MRMesh/MRPointCloudTriangulation.h"
#include "MRMesh/MRPointsLoad.h"
#include "MRMesh/MRPositionVertsSmoothly.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRSceneRoot.h"
#include "MRMesh/MRSerializer.h"
#include "MRViewer/MRAppendHistory.h"
#include "MRViewer/MRCommandLoop.h"
#include "MRViewer/MRFileDialog.h"
#include "MRViewer/MRNotificationType.h"
#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRRibbonMenu.h"
#include "MRViewer/MRRibbonSchema.h"

#include <tinyxml2.h>

#include <regex>

// #pragma optimize( "", off )

namespace
{

LibraryEditorPlugin* sInstance{ nullptr };

constexpr const char* cLastFolderHintKey = "LastTeethLibrary";

enum class MainToothAxis
{
    Occlusial,
    Buccal,
    Mesial
};

std::shared_ptr<DataModel::Library> getLibraryFromScene()
{
    return DataModel::getLibraryFromScene();
}

std::optional<ToothID> sFdiFromFilename( const std::string& filename, std::string patternStr )
{
    std::regex pattern( patternStr );
    std::smatch match;
    if ( std::regex_match( filename, match, pattern ) )
    {
        auto tid = ToothID::fromFdi( std::stoi( match[1].str() ) );
        if ( tid.isValid() )
            return tid;
    }
    return std::nullopt;
}

std::optional<ToothID> sUniversalFromFilename( const std::string& filename, const std::string& /*pattern*/ )
{
    static const std::regex pattern( R"((?:^|[\\/])(\d{1,2})\.[^.\\/]+$)" );

    std::smatch match;
    if ( std::regex_search( filename, match, pattern ) )
    {
        int n = std::stoi( match[1].str() );
        auto tid = ToothID::fromUniversal( n );
        if ( tid.isValid() )
            return tid;
    }
    return std::nullopt;
}
std::shared_ptr<MR::Object> sGetLibraryTeethObjectByToothId( ToothID tid )
{
    const auto& library = getLibraryFromScene();
    return DataModel::getTeethTree( library, ( tid.isUpper() ? JawType::Upper : JawType::Lower ) );
}

void sTransformLibraryTooth( std::shared_ptr<DataModel::Tooth> tooth, const MR::AffineXf3f& transform )
{
    tooth->updateAnatomicalBasis( transform );
    tooth->varMesh()->transform( transform );
    tooth->varMesh()->invalidateCaches();
    tooth->setDirtyFlags( MR::DIRTY_ALL );
}

void sTransformLibraryTeeth(
    DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const MR::AffineXf3f& transform )
{
    for ( std::shared_ptr<DataModel::Tooth>& tooth : teeth )
    {
        sTransformLibraryTooth( tooth, transform );
    }
}

void sPerJawGroupMovement(
    const std::shared_ptr<DataModel::Library>& library, const MR::Vector3f& direction, float value )
{
    auto teethUpper = DataModel::getTeeth( library, JawType::Upper );
    auto teethLower = DataModel::getTeeth( library, JawType::Lower );

    MR::AffineXf3f transformUpper = MR::AffineXf3f::translation( direction * value );
    MR::AffineXf3f transformLower = MR::AffineXf3f::translation( -direction * value );

    sTransformLibraryTeeth( teethUpper, transformUpper );
    sTransformLibraryTeeth( teethLower, transformLower );
}

void sCloneTooth( std::shared_ptr<DataModel::Tooth> from, ToothID toId, MR::Plane3f plane )
{
    std::shared_ptr<MR::Object> teeth = sGetLibraryTeethObjectByToothId( toId );
    const auto& library = getLibraryFromScene();
    auto newTooth = DataModel::getTooth( library, toId );
    if ( !newTooth )
    {
        newTooth = std::dynamic_pointer_cast<DataModel::Tooth>( from->clone() );
        newTooth->setToothID( toId );
        newTooth->setName( std::to_string( toId.fdi() ) );
        if ( teeth )
            teeth->addChild( newTooth );
    }
    AppendHistory<MR::ChangeObjectAction>( _t( "Mirror Tooth" ), newTooth );
    mirrorTooth( from, newTooth, plane );
}

void sFlipMeshOverPlane( MR::Mesh& mesh, MR::Plane3f plane )
{
    for ( auto& v : mesh.points )
    {
        v = mirrorPoint( v, plane );
    }
}

void sFlipAllSelectedObjects( MainToothAxis axis )
{
    auto selectedObjects =
        MR::getAllObjectsInTree<DataModel::Tooth>( &MR::SceneRoot::get(), MR::ObjectSelectivityType::Selected );
    for ( auto& obj : selectedObjects )
    {
        if ( auto tooth = std::dynamic_pointer_cast<DataModel::Tooth>( obj ) )
        {
            MR::Plane3f plane;

            switch ( axis )
            {
            case MainToothAxis::Occlusial:
                plane = MR::Plane3f(
                    tooth->getOcclusalDirection(), MR::dot( tooth->getOcclusalDirection(), tooth->getOrigin() ) );
                break;
            case MainToothAxis::Buccal:
                plane = MR::Plane3f(
                    tooth->getBuccalDirection(), MR::dot( tooth->getBuccalDirection(), tooth->getOrigin() ) );
                break;
            case MainToothAxis::Mesial:
                plane = MR::Plane3f(
                    tooth->getMesialDirection(), MR::dot( tooth->getMesialDirection(), tooth->getOrigin() ) );
                break;
            default:
                break;
            }

            sFlipMeshOverPlane( *tooth->varMesh(), plane );
            tooth->varMesh()->topology.flipOrientation();
            tooth->setDirtyFlags( MR::DIRTY_ALL );
        }
    }
}

bool sLoadAllTeethXfFromJson( const std::filesystem::path& filename, const TeethNumerationSystem teethNumerationSystem )
{
    auto deserializeTransform = []( const Json::Value& root ) -> std::optional<MR::AffineXf3f>
    {
        if ( !root.isObject() )
        {
            Logs::error( "Load json root obj. problem" );
            return std::nullopt;
        }

        MR::AffineXf3f xf;
        MR::deserializeFromJson( root["XF"], xf );
        return xf;
    };
    auto root = MR::deserializeJsonValue( filename );

    const auto library = getLibraryFromScene();

    for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( library ) )
    {
        int uid = 0;
        if ( teethNumerationSystem == TeethNumerationSystem::universal )
            uid = tooth->getToothID().universal();
        else if ( teethNumerationSystem == TeethNumerationSystem::fdi )
            uid = tooth->getToothID().fdi();

        std::string key = fmt::format( "{:02}", uid );

        const auto& xfJson = ( *root )[key.c_str()];
        auto tr = deserializeTransform( xfJson );
        if ( !tr )
        {
            Logs::error( "Cannot parse transform for tooth {}", uid );
            continue;
        }

        Logs::info( "Update xf for tooth {}", uid );
        AppendHistory<MR::ChangeXfAction>( _t( "Load Transform from File" ), tooth );
        tooth->setXf( *tr );
    }

    return true;
}

// in case of optionalFDI is valid FDI number we will use it as tooth fdi number.
// over vise we will try to parse FDI from filename by given pattern
MR::Expected<std::shared_ptr<MR::Mesh>, std::string> sLoadLibraryToothPointCloud(
    const std::filesystem::path& path, MR::ProgressCallback progressCb,
    const TeethNumerationSystem teethNumerationSystem, std::string patternStr = "", int optionalFDI = 0 )
{
    auto pointsExp = MR::PointsLoad::fromAnySupportedFormat( path, { .callback = progressCb } );
    if ( !pointsExp.has_value() )
    {
        return MR::unexpected( "Error loading point cloud:\n" + MR::utf8string( path ) );
    }

    MR::PointCloud cloud = std::move( pointsExp.value() );

    MR::TriangulationParameters triangParams;

    auto meshOpt = MR::triangulatePointCloud( cloud, triangParams, progressCb );
    if ( !meshOpt.has_value() )
    {
        return MR::unexpected( "Triangulation failed for point cloud:\n" + MR::utf8string( path ) );
    }

    MR::Mesh mesh = std::move( *meshOpt );

    ToothID tid;
    if ( teethNumerationSystem == TeethNumerationSystem::fdi )
    {
        if ( ToothID::isValidFDI( optionalFDI ) )
            tid = ToothID::fromFdi( optionalFDI );
    }
    else
    {
        auto fromNameFDI = sUniversalFromFilename( PathUtils::pathToString( path, false ), patternStr );
        if ( fromNameFDI )
            tid = *fromNameFDI;
    }
    if ( !tid.isValid() )
        Logs::error(
            "Unable to get a valid toothId for new library tooth from point cloud, path: {}",
            PathUtils::pathToString( path ) );

    std::shared_ptr<MR::Object> teeth = sGetLibraryTeethObjectByToothId( tid );

    mesh.pack();
    const std::shared_ptr<MR::Mesh> libraryToothMesh = std::make_shared<MR::Mesh>( std::move( mesh ) );

    auto tooth = std::make_shared<DataModel::Tooth>();
    tooth->setMesh( libraryToothMesh );

    tooth->setOcclusalDirection( tid.isUpper() ? MR::Vector3f::minusZ() : MR::Vector3f::plusZ() );
    tooth->setBuccalDirection( MR::Vector3f::plusY() );

    tooth->setToothID( tid );
    tooth->setName( std::to_string( tid.fdi() ) );

    if ( !teeth )
    {
        teeth = MR::SceneRoot::getSharedPtr();
        Logs::error(
            "Unable to get a valid jaw for toothId {} (from point cloud), path: {}", tid.fdi(),
            PathUtils::pathToString( path ) );
    }

    teeth->addChild( tooth );
    // the material and the point size of a tooth, no colour: the library is outside the case
    Coloring::applyDefaultMaterial( tooth );

    Logs::info(
        "Added new library tooth (from point cloud) (id:{}), path: {}", tid.fdi(), PathUtils::pathToString( path ) );

    return libraryToothMesh;
}

// in case of optionalFDI is valid FDI number we will use it as tooth fdi number.
// over vise we will try to parse FDI from filename by given pattern
MR::Expected<std::shared_ptr<MR::Mesh>, std::string> sLoadLibraryTooth(
    const std::filesystem::path& path, MR::ProgressCallback progressCb,
    const TeethNumerationSystem teethNumerationSystem, std::string patternStr = "", int optionalFDI = 0 )
{
    auto mesh = MR::MeshLoad::fromAnySupportedFormat( path, { .callback = progressCb } );
    if ( !mesh.has_value() )
    {
        return MR::unexpected( "Error of loading scan:\n" + MR::utf8string( path ) );
    }

    ToothID tid;
    if ( teethNumerationSystem == TeethNumerationSystem::fdi )
    {
        if ( ToothID::isValidFDI( optionalFDI ) )
            tid = ToothID::fromFdi( optionalFDI );
    }
    else
    {
        auto fromNameFDI = sFdiFromFilename( PathUtils::pathToString( path, false ), patternStr );
        if ( fromNameFDI )
            tid = *fromNameFDI;
    }

    if ( !tid.isValid() )
        Logs::error(
            "Unable to get a valid  toothId for new library tooth, path: {}", PathUtils::pathToString( path ) );

    std::shared_ptr<MR::Object> teeth = sGetLibraryTeethObjectByToothId( tid );

    mesh.value().pack();
    const std::shared_ptr<MR::Mesh> libraryToothMesh = std::make_shared<MR::Mesh>( std::move( mesh.value() ) );
    auto tooth = std::make_shared<DataModel::Tooth>();
    tooth->setMesh( libraryToothMesh );

    tooth->setOcclusalDirection( tid.isUpper() ? MR::Vector3f::minusZ() : MR::Vector3f::plusZ() );
    tooth->setBuccalDirection( MR::Vector3f::plusY() );

    tooth->setToothID( tid );
    tooth->setName( std::to_string( tid.fdi() ) );

    if ( !teeth )
    {
        teeth = MR::SceneRoot::getSharedPtr();
        Logs::error(
            "Unable to get a valid  jaw for toothId {}, for new library tooth, path: {}", tid.fdi(),
            PathUtils::pathToString( path ) );
    }

    teeth->addChild( tooth );
    // the material and the point size of a tooth, no colour: the library is outside the case
    Coloring::applyDefaultMaterial( tooth );

    Logs::info( "Add new library tooth (id:{}), path: {}", tid.fdi(), PathUtils::pathToString( path ) );

    return libraryToothMesh;
}

void sLoadLibraryTeethFromDirectory(
    const std::filesystem::path& directory, const std::string& pattern, TeethNumerationSystem teethNumerationSystem )
{
    for ( const auto& elem : std::filesystem::directory_iterator( directory ) )
    {
        std::filesystem::path file = elem;
        if ( std::filesystem::is_directory( file ) )
        {
            continue;
        }
        if ( recognizeFileType( file ) )
        {
            (void)sLoadLibraryTooth( file, {}, teethNumerationSystem, pattern ); // TODO: process potential error
        }
    }
}

void sLoadLibraryTeethPointCloudFromDirectory(
    const std::filesystem::path& directory, const std::string& pattern, TeethNumerationSystem teethNumerationSystem )
{
    for ( const auto& elem : std::filesystem::directory_iterator( directory ) )
    {
        std::filesystem::path file = elem;
        if ( std::filesystem::is_directory( file ) )
        {
            continue;
        }
        if ( recognizeFileTypePointCloud( file ) )
        {
            (void)sLoadLibraryToothPointCloud(
                file, {}, teethNumerationSystem, pattern ); // TODO: process potential error
        }
    }
}

std::shared_ptr<DataModel::Library> sCreateEmptyLibrary()
{
    auto library = std::make_shared<DataModel::Library>();

    library->setName( "Library" );
    library->setGlobalFacialOcclusalDirections(
        DataModel::getGlobalFacialDirection(), DataModel::getGlobalOcclusalDirection() );
    library->setLocked( true );

    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
    {
        const auto jaw = std::make_shared<DataModel::Jaw>();
        jaw->setJawType( jawType );
        const auto teeth = std::make_shared<DataModel::Teeth>();
        teeth->setName( "Library teeth" );
        jaw->addChild( teeth );
        library->addChild( jaw );
        // copy fully exist toothChart from system library
        library->setToothChart(
            Libraries::LibrariesTeeth::instance().getLibrary( DataModel::getActiveCaseType() )->getToothChart() );
    }

    return library;
}

} // namespace

struct LibraryEditorDialogStyle : public BaseDialogStyle
{
    LibraryEditorDialogStyle()
    {
        dialogWidth_ = MLHelpers::getConfig<float, "technical.Plugins.LibraryEditorPlugin.DialogStyle.dialogWidth">();
    }
};

LibraryEditorPlugin::LibraryEditorPlugin() : SmileBasePlugin( "Library Editor Plugin" )
{
    sInstance = this;
}

LibraryEditorPlugin::~LibraryEditorPlugin()
{
    sInstance = nullptr;
}

LibraryEditorPlugin* LibraryEditorPlugin::instance()
{
    return sInstance;
}

std::string LibraryEditorPlugin::disableReason_() const
{
    if ( const auto checkDefaultTeethLibraryAvailable =
             Libraries::checkDefaultTeethLibraryAvailable( DataModel::getActiveCaseType() );
         !checkDefaultTeethLibraryAvailable )
        return checkDefaultTeethLibraryAvailable.error();

    return {};
}

void LibraryEditorPlugin::addAllTeethHistoryCheckPoint_( std::string chechPointName )
{
    SCOPED_HISTORY( chechPointName );
    auto library = getLibraryFromScene();
    if ( library )
        for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( library ) )
        {
            MR::AppendHistory<MR::ChangeXfAction>( "Change tooth xf " + toString( tooth->getToothID() ), tooth );
            MR::AppendHistory<MR::ChangeMeshPointsAction>(
                "Change tooth points " + toString( tooth->getToothID() ), tooth );
        }
}

void LibraryEditorPlugin::selectedFacesToCrown()
{
    auto library = getLibraryFromScene();
    auto libraryTeeth = DataModel::getTeeth( library );

    for ( std::shared_ptr<DataModel::Tooth>& t : libraryTeeth )
    {
        MR::FaceBitSet selectedFaces = t->getSelectedFaces();
        if ( selectedFaces.any() )
            t->setCrownFaces( selectedFaces );
    }
}

void LibraryEditorPlugin::setupTeethFromXML( const std::filesystem::path& path )
{
    using namespace tinyxml2;

    tinyxml2::XMLDocument doc;
    if ( doc.LoadFile( PathUtils::pathToString( path, false ).c_str() ) != XML_SUCCESS )
    {
        Logs::error( "Failed to load XML file" );
        return;
    }

    const XMLElement* root = doc.FirstChildElement( "ToothBow" );
    if ( !root )
    {
        Logs::error( "Invalid XML structure" );
        return;
    }

    const XMLElement* modelTooth = root->FirstChildElement( "ModelTeeth" )->FirstChildElement( "ModelTooth" );
    while ( modelTooth )
    {
        int number = modelTooth->FirstChildElement( "Number" )->IntText();

        const XMLElement* position = modelTooth->FirstChildElement( "Position" );
        MR::Vector3f positionVector(
            position->FirstChildElement( "x" )->FloatText(), position->FirstChildElement( "y" )->FloatText(),
            position->FirstChildElement( "z" )->FloatText() );

        const XMLElement* axisOcclusal = modelTooth->FirstChildElement( "AxisOcclusal" );
        MR::Vector3f occlusalVector(
            axisOcclusal->FirstChildElement( "x" )->FloatText(), axisOcclusal->FirstChildElement( "y" )->FloatText(),
            axisOcclusal->FirstChildElement( "z" )->FloatText() );

        const XMLElement* axisMesial = modelTooth->FirstChildElement( "AxisMesial" );
        MR::Vector3f mesialVector(
            axisMesial->FirstChildElement( "x" )->FloatText(), axisMesial->FirstChildElement( "y" )->FloatText(),
            axisMesial->FirstChildElement( "z" )->FloatText() );
        auto bucal = MR::cross( occlusalVector, mesialVector );

        modelTooth = modelTooth->NextSiblingElement( "ModelTooth" );

        ToothID tid = ( teethNumerationSystem_ == TeethNumerationSystem::fdi ) ? ToothID::fromFdi( number )
                                                                               : ToothID::fromUniversal( number );
        auto tooth = DataModel::getTooth( getLibraryFromScene(), tid );
        if ( !tooth )
        {
            Logs::warn( "Tooth {} not fond in scene", number );
            continue;
        }

        MR::AffineXf3f originalBasis;

        MR::AffineXf requestedToothBasis = XfUtils::worldToBasis( bucal, occlusalVector, positionVector );
        auto transformXf = requestedToothBasis * originalBasis.inverse();
        tooth->varMesh()->transform( transformXf );
        tooth->varMesh()->invalidateCaches();
        tooth->setDirtyFlags( MR::DIRTY_ALL );
        tooth->setOcclusalDirection( occlusalVector );
        tooth->setBuccalDirection( bucal );
        tooth->setOrigin( positionVector );
        Logs::warn( "Tooth {} orientation and basis updated by XML", number );
    }
}

void LibraryEditorPlugin::transformTeethMesh()
{
    const auto& library = getLibraryFromScene();
    auto teeth = DataModel::getTeeth( library );

    for ( std::shared_ptr<DataModel::Tooth>& tooth : teeth )
    {
        if ( tooth->xf() != MR::AffineXf3f() )
        {
            sTransformLibraryTooth( tooth, tooth->xf() );
            tooth->setXf( MR::AffineXf3f() );
        }
    }
}

void LibraryEditorPlugin::flipUpper()
{
    const auto& library = getLibraryFromScene();
    auto teeth = DataModel::getTeeth( library, JawType::Upper );
    auto facial = *library->getGlobalFacialDirection();
    MR::AffineXf3f transform;
    transform.A = MR::Matrix3f::rotation( facial, MR::PI_F );
    sTransformLibraryTeeth( teeth, transform );
}

void LibraryEditorPlugin::occlusialGropeMovemnt( float value )
{
    const auto& library = getLibraryFromScene();
    auto occlusial = library->getGlobalOcclusalDirection();
    if ( !occlusial )
    {
        Logs::warn( "Occlusial direction does not setup" );
        return;
    }
    sPerJawGroupMovement( library, *occlusial, value );
}

void LibraryEditorPlugin::facialGropeMovemnt( float value )
{
    const auto& library = getLibraryFromScene();
    auto facial = library->getGlobalFacialDirection();
    if ( !facial )
    {
        Logs::warn( "Facial direction does not setup" );
        return;
    }
    sPerJawGroupMovement( library, *facial, value );
}

void LibraryEditorPlugin::archExpandShrinkMovement( float value, JawType jawType )
{
    const auto& library = getLibraryFromScene();
    auto teethLowerLeft = DataModel::getQuadrantTeeth( library, JawQuadrant::LowerLeft );
    auto teethUpperLeft = DataModel::getQuadrantTeeth( library, JawQuadrant::UpperLeft );
    auto teethLowerRight = DataModel::getQuadrantTeeth( library, JawQuadrant::LowerRight );
    auto teethUpperRight = DataModel::getQuadrantTeeth( library, JawQuadrant::UpperRight );

    auto occlusial = library->getGlobalOcclusalDirection();
    auto facial = library->getGlobalFacialDirection();

    if ( ( !occlusial ) || ( !facial ) )
    {
        Logs::warn( "Occlusial or facial direction does not setup" );
        return;
    }

    auto xDir = MR::cross( *occlusial, *facial );
    Logs::debug(
        "xDirection lengt: {}, ocl: {} fac: {}, dot: {}", xDir.length(), occlusial->length(), facial->length(),
        MR::dot( *occlusial, *facial ) );

    MR::AffineXf3f transformLeft = MR::AffineXf3f::translation( xDir * value );
    MR::AffineXf3f transformRight = MR::AffineXf3f::translation( -xDir * value );

    if ( ( jawType == JawType::Upper ) || ( jawType == JawType::Unknown ) )
    {
        sTransformLibraryTeeth( teethUpperLeft, transformLeft );
        sTransformLibraryTeeth( teethUpperRight, transformRight );
    }

    if ( ( jawType == JawType::Lower ) || ( jawType == JawType::Unknown ) )
    {
        sTransformLibraryTeeth( teethLowerRight, transformRight );
        sTransformLibraryTeeth( teethLowerLeft, transformLeft );
    }
}

void LibraryEditorPlugin::jawXfToTeethTransform()
{
    auto library = getLibraryFromScene();
    auto teethUpper = DataModel::getTeeth( library, JawType::Upper );
    auto teethLower = DataModel::getTeeth( library, JawType::Lower );

    MR::AffineXf3f transformUpper = DataModel::getJaw( library, JawType::Upper )->xf();
    MR::AffineXf3f transformLower = DataModel::getJaw( library, JawType::Lower )->xf();

    sTransformLibraryTeeth( teethUpper, transformUpper );
    sTransformLibraryTeeth( teethLower, transformLower );

    DataModel::getJaw( library, JawType::Upper )->setXf( MR::AffineXf3f() );
    DataModel::getJaw( library, JawType::Lower )->setXf( MR::AffineXf3f() );
}

bool LibraryEditorPlugin::transformToNewOFDirections( const MR::Vector3f& newFacial, const MR::Vector3f& newOcclusial )
{
    auto library = getLibraryFromScene();

    const auto& originFacial = library->getGlobalFacialDirection();
    const auto& originOcclusial = library->getGlobalOcclusalDirection();

    if ( !originFacial || !originOcclusial )
    {
        Logs::warn( "Unable transformToNewOFDirections due to library O/F directions does not set" );
        return false;
    }
    auto transform = XfUtils::alignTwoOrtogonalVectors( *originFacial, *originOcclusial, newFacial, newOcclusial );
    library->setGlobalFacialOcclusalDirections( newFacial, newOcclusial );
    auto teeth = DataModel::getTeeth( library );
    sTransformLibraryTeeth( teeth, transform );
    return true;
}

void LibraryEditorPlugin::selectCrowns()
{
    auto library = getLibraryFromScene();
    auto libraryTeeth = DataModel::getTeeth( library );

    for ( std::shared_ptr<DataModel::Tooth>& t : libraryTeeth )
    {
        auto crown = t->getCrownFaces();
        if ( ( crown ) && ( crown->count() > 0 ) )
            t->selectFaces( *crown );
    }
}

void LibraryEditorPlugin::drawDialogAdvancedNewLibraryGeneration_()
{
    auto library = getLibraryFromScene();

    if ( MR::UI::button( _tr( "Generate Empty Library" ) ) )
    {
        if ( auto emptyLibrary = sCreateEmptyLibrary() )
        {
            emptyLibrary->setVisible( true );
            MR::SceneRoot::get().addChild( emptyLibrary );

            updatePlanesGfx_();
        }
    }

    MR::UI::transparentText( _tr(
        "Insert teeth to library.\nFor get tooth number from file name it must be in *_FDI* format.\nWhere FDI is a 2 digit, meands tooth number in FDI format." ) );

    ImGui::InputText( _tr( "Pattern:" ), fdiFromFilenameParsingPattern_ );

    if ( MR::UI::button( _tr( "Load directory with teeth" ), ( library != nullptr ) ) )
    {
        MR::openFolderDialogAsync(
            [this]( const std::filesystem::path& directory )
            {
                if ( directory.empty() )
                    return;

                std::set<std::filesystem::path> files, recognizedUpper, recognizedLower;
                sLoadLibraryTeethFromDirectory( directory, fdiFromFilenameParsingPattern_, teethNumerationSystem_ );
            } );
    }
    ImGui::SameLine();
    if ( MR::UI::button( _tr( "Load directory with PointClouds" ), ( library != nullptr ) ) )
    {
        MR::openFolderDialogAsync(
            [this]( const std::filesystem::path& directory )
            {
                if ( directory.empty() )
                    return;

                std::set<std::filesystem::path> files, recognizedUpper, recognizedLower;
                sLoadLibraryTeethPointCloudFromDirectory(
                    directory, fdiFromFilenameParsingPattern_, teethNumerationSystem_ );
            } );
    }

    ImGui::DragInt( _tr( "ToothId" ), &addToothId, 0, 48 );

    if ( MR::UI::button( _tr( "Load 1 tooth" ), ( library != nullptr ) ) )
    {
        MR::openFileDialogAsync(
            [this]( const std::filesystem::path& path )
            {
                const auto progress = MR::ProgressBar::callBackSetProgress;
                float startProgress = 0, endProgress = 1;
                auto mesh = sLoadLibraryTooth(
                    path, MR::subprogress( progress, startProgress, endProgress ), teethNumerationSystem_,
                    fdiFromFilenameParsingPattern_, addToothId );
                startProgress = endProgress;
            } );
    }
}

void LibraryEditorPlugin::drawDialogAdvancedGlobalOcclusialFacialSetup_()
{
    auto library = getLibraryFromScene();

    MR::UI::transparentText( _tr(
        "Setup global occlusial and facial direction.\n Use camera for setup occlusial and facial view.\n Then press O/F button.\n Then press 'Set to Case'" ) );

    if ( MR::UI::button( _tr( "Occlusial" ), ( library != nullptr ) ) )
    {
        setOcclusialDirection();
    }

    ImGui::SameLine();

    if ( MR::UI::button( _tr( "Facial" ), ( library != nullptr ) ) )
    {
        setFacialDirection();
    }

    ImGui::SameLine();

    if ( MR::UI::button( _tr( "Set to Case" ), ( facialDir_ ) && ( occlusialDir_ ) ) )
    {
        setOcclusialFacialDirectionToLibrary();
        updatePlanesGfx_();
    }

    ImGui::SameLine();

    if ( MR::UI::button( _tr( "to: -Y+Z " ), ( library != nullptr ) ) )
    {
        auto newFacial = MR::Vector3f( 0.0f, -1.0f, 0.0f );
        auto newOcclusial = MR::Vector3f( 0.0f, 0.0f, 1.0f );

        transformToNewOFDirections( newFacial, newOcclusial );
        updatePlanesGfx_();
    }

    ImGui::SameLine();

    if ( MR::UI::button( _tr( "to: +Z+Y " ), ( library != nullptr ) ) )
    {
        auto newFacial = MR::Vector3f( 0.0f, 0.0f, 1.0f );
        auto newOcclusial = MR::Vector3f( 0.0f, 1.0f, 0.0f );
        transformToNewOFDirections( newFacial, newOcclusial );
        updatePlanesGfx_();
    }
    ImGui::DragFloat( _tr( "ExtendRoot [mm]" ), &rootPointShift_, 0.1f, 0.0f, 10.f );

    if ( MR::UI::button( _tr( "align Bounding Box Center to [0,0,0]" ) ) )
    {
        transformTeethToAlignJawPairCenterWithBoundingBoxCenter();
        updatePlanesGfx_();
    }
}

void LibraryEditorPlugin::drawDialogAdvancedTeethBasisSetup_()
{
    auto library = getLibraryFromScene();

    MR::UI::transparentText(
        _tr( "Teeth occlusial / bucal dir. approximation. Force will rewrite all prev. manual setups" ) );
    MR::UI::transparentText( _tr( "Use L->R and L<-R buttons for copy user input to simmetrical teeth" ) );

    SI::UI::checkbox( _tr( "Force" ), &forceApproximation_ );
    ImGui::SameLine();
    if ( MR::UI::button(
             _tr( "Teeth O/B direction approximation" ),
             ( library != nullptr ) && library->getGlobalFacialDirection() && library->getGlobalOcclusalDirection() ) )
    {
        auto libraryTeeth = DataModel::getTeeth( library );
        for ( auto t : libraryTeeth )
        {
            // non force setup default basis
            DentalUtils::setupDefaultToothBasis( library, t, forceApproximation_ );
        }
    }

    MR::UI::transparentText( _tr(
        "Setup teeth anatomical basis. One can copy one side to another one.\nGreen axis -- is buccal direction\nBlue axis -- occlusial directrion" ) );

    if ( MR::UI::button( _tr( "Setup Teeth Basis" ), ( library != nullptr ) ) )
    {
        Logs::info( "Setup Basis mode" );
        if ( const auto compassPlugin = CompassPlugin::instance() )
        {
            if ( !compassPlugin->isActive() && library )
            {
                compassPlugin->action();
            }
            compassPlugin->enableDetaching( true );
        }
    }
    ImGui::SameLine();

    MR::UI::transparentText( _tr( "Update Metadata following XML document and possibility to flip jaw" ) );
    SI::UI::comboByEnum( _tr( "Teeth System" ), &teethNumerationSystem_ );
    if ( MR::UI::button( _tr( "UpdateMetadata by XML" ), ( library != nullptr ) ) )
    {
        MR::openFileDialogAsync(
            [this]( const std::filesystem::path& file )
            {
                if ( file.empty() )
                    return;
                setupTeethFromXML( file );
            } );
    }
    ImGui::SameLine();
    if ( MR::UI::button( _tr( "Load All XFs from JSON" ), ( library != nullptr ) ) )
    {
        auto filename = MR::openFileDialog( { .filters = { { _tr( "JSON (.json)" ), "*.json" } } } );
        if ( !filename.empty() )
        {
            sLoadAllTeethXfFromJson( filename, teethNumerationSystem_ );
        }

        ImGui::CloseCurrentPopup();
    }

    MR::UI::transparentText(
        _tr( "Just in case of library in the scene is aligned to SI local library one can use:" ) );
    if ( MR::UI::button( _tr( "Clone directions from stored library" ), ( library != nullptr ) ) )
    {
        cloneDirectionsFromStoredLibrary();
    }
}

void LibraryEditorPlugin::updatePlanesGfx_()
{
    // We may have loaded another library - simply do reattach alway
    planesGfx_->detachFromParent();
    auto library = getLibraryFromScene();

    if ( library )
    {
        library->addChild( planesGfx_ );
    }

    const bool hasOcclusal = library && library->getGlobalOcclusalDirection().has_value();
    const bool hasFacial = library && library->getGlobalFacialDirection().has_value();
    if ( !hasOcclusal )
    {
        // force hide
        planesGfx_->setOcclusalPlaneVisible( false );
    }

    if ( !hasOcclusal || !hasFacial )
    {
        // force hide
        planesGfx_->setMidplanelVisible( false );
    }

    if ( hasOcclusal )
    {
        const MR::Vector3f& occlusal = library->getGlobalOcclusalDirection().value();
        // if no facial it midplane is anyway hidden
        const MR::Vector3f facial = library->getGlobalFacialDirection().value_or( occlusal.perpendicular().first );
        planesGfx_->updatePosition( MR::Vector3f(), occlusal, facial, MR::cross( occlusal, facial ) );
    }
}

void LibraryEditorPlugin::clearPlanesGfx_()
{
    if ( planesGfx_ )
    {
        planesGfx_->detachFromParent();
        planesGfx_.reset();
    }
}

void LibraryEditorPlugin::drawDialogAdvanced_( ImGuiContext* )
{
    auto library = getLibraryFromScene();
    MR::UI::transparentText(
        _tr( "Function on this area is dev. only. App may works incorrect if one will use in on incorrect order." ) );

    if ( MR::UI::button( _tr( "Fill Root Hole And Extend Root" ), ( library != nullptr ) ) )
    {
        fillAllHolesOnLibraryTeethWithRootExtend();
    }

    MR::UI::transparentText( _tr( "Library and Scene" ) );

    if ( MR::UI::button( _tr( "Pick From Scene" ), ( library != nullptr ) ) )
    {
        pullLibraryFromScene();
    }
    ImGui::SameLine();
    if ( MR::UI::button( _tr( "Push library to scene" ) ) )
    {
        pushLibraryToScene();
    }

    ImGui::SameLine();
    if ( MR::UI::button( _tr( "Clone tooth chart from stored library" ), ( library != nullptr ) ) )
    {
        cloneToothChart();
    }

    MR::UI::transparentText( _tr( "Crown selector" ), ( library != nullptr ) );
    if ( MR::UI::button( _tr( "Selection to crown" ), ( library != nullptr ) ) )
    {
        selectedFacesToCrown();
    }
    ImGui::SameLine();
    if ( MR::UI::button( _tr( "Select crowns" ), ( library != nullptr ) ) )
    {
        selectCrowns();
    }

    if ( SI::UI::collapsingHeader( _tr( "New library creation from source files" ), ImGuiTreeNodeFlags_DefaultOpen ) )
    {
        drawDialogAdvancedNewLibraryGeneration_();
    }

    if ( SI::UI::collapsingHeader( _tr( "Library global O/F directions setup" ), ImGuiTreeNodeFlags_DefaultOpen ) )
    {
        drawDialogAdvancedGlobalOcclusialFacialSetup_();
    }

    if ( SI::UI::collapsingHeader( _tr( "Teeth local basis setup" ), ImGuiTreeNodeFlags_DefaultOpen ) )
    {
        drawDialogAdvancedTeethBasisSetup_();
    }

    if ( SI::UI::collapsingHeader( _tr( "Teeth group movements" ), ImGuiTreeNodeFlags_DefaultOpen ) )
    {
        drawDialogAdvancedTeethGropeMovements_();
    }
}

void LibraryEditorPlugin::drawDialogContent_( ImGuiContext* ctx )
{
    auto library = getLibraryFromScene();

    MR::UI::transparentText( _tr( "Load / Save library" ) );

    if ( MR::UI::button( _tr( "Save Library As" ), ( library != nullptr ) ) )
    {
        addAllTeethHistoryCheckPoint_( "Transform mesh" );
        Logs::info( "Transform all meshed before save" );
        transformTeethMesh();

        const auto saveAs = []( const std::filesystem::path& path )
        {
            if ( path.empty() )
                return;

            MR::ProgressBar::orderWithMainThreadPostProcessing(
                _tr( "Save Library As" ),
                [path]() -> std::function<void()>
                {
                    const auto res = DataModel::saveToFile(
                        *getLibraryFromScene(), path, DataModel::CaseFileType::Default, {},
                        MR::ProgressBar::callBackSetProgress );

                    return [res]()
                    {
                        if ( !res )
                            MR::pushNotification(
                                { .text = translateError( res.error() ), .type = MR::NotificationType::Error } );
                    };
                } );
        };
        MR::FileParameters params;
        params.baseFolder = DataModel::Case::instance().getCasePath();
        params.filters.push_back( { _tr( "ZIP File" ), "*.zip" } );
        MR::saveFileDialogAsync( saveAs, params );
        saveDialogVisible_ = false;
    }

    ImGui::SameLine();

    if ( MR::UI::button( _tr( "Load Library" ) ) )
    {
        const auto open = [this]( const std::filesystem::path& path )
        {
            if ( path.empty() )
                return;
            if ( Libraries::LibrariesTeeth::instance().loadLibrary( path ) )
            {
                auto library = Libraries::LibrariesTeeth::instance().getLibrary( DataModel::getActiveCaseType() );
                std::shared_ptr<MR::Object> tmpRoot = std::make_shared<MR::Object>();
                tmpRoot->addChild( library );
                // the library is already in memory, so only the second half of opening a case is needed
                if ( const auto res = CaseManagement::attachCase(
                         { .caseTree = { .root = tmpRoot, .dataModelVersion = DataModel::ApplicationDataModelVersion },
                           .fileName = path.filename(),
                           .caseFolder = path.parent_path() },
                         /*sendSignal=*/true ) )
                    LastFolderHelper::setLastFolder( cLastFolderHintKey, path.parent_path() );
                else
                    MR::pushNotification( { .text = res.error(), .type = MR::NotificationType::Error } );

                CameraUtils::setFrontView( {} );

                // Show planes on library load
                planesGfx_->setOcclusalPlaneVisible( true );
                planesGfx_->setMidplanelVisible( true );
                updatePlanesGfx_();
            }
        };

        MR::FileParameters params;
        params.filters.push_back( { _tr( "ZIP File" ), "*.zip" } );
        params.baseFolder = LastFolderHelper::getLastFolder( cLastFolderHintKey );
        MR::openFileDialogAsync( open, params );
    }

    ImGui::SameLine();
    if ( MR::UI::button( _tr( "Remove library from scene" ), ( library != nullptr ) ) )
    {
        MR::CommandLoop::appendCommand(
            [this]
            {
                removeLibraryFromScene();
                updatePlanesGfx_();
            } );
    }

    ImGui::Separator();

    const bool hasOcclusal = library && library->getGlobalOcclusalDirection().has_value();
    const bool hasFacial = library && library->getGlobalFacialDirection().has_value();
    ImGui::BeginDisabled( !hasOcclusal );
    bool visibleOcclusal = planesGfx_->isOcclusalPlaneVisible();
    if ( SI::UI::checkbox( _tr( "Show occlusal plane" ), &visibleOcclusal ) )
    {
        planesGfx_->setOcclusalPlaneVisible( visibleOcclusal ); // if pointer empty control is disabled
    }
    ImGui::EndDisabled();

    ImGui::BeginDisabled( !hasOcclusal || !hasFacial );
    bool visibleMidplane = planesGfx_->isMidPlaneVisible();
    if ( SI::UI::checkbox( _tr( "Show mid. plane" ), &visibleMidplane ) )
    {
        planesGfx_->setMidplanelVisible( visibleMidplane );
    }
    ImGui::EndDisabled();

    ImGui::Separator();

    MR::UI::transparentText( _tr( "Library Mirror Symmetrical Teeth and Transform" ) );

    if ( MR::UI::button( _tr( "Reflect Right teeth (R -> L)" ), ( library != nullptr ) ) )
    {
        SCOPED_HISTORY( _t( "R->L" ) );
        Logs::info( "Copy basis from right side to left side" );
        transformTeethMesh();
        copyLibraryTeethBasis( false );
    }

    ImGui::SameLine();

    if ( MR::UI::button( _tr( "Reflect Left Teeth (R <- L)" ), ( library != nullptr ) ) )
    {
        SCOPED_HISTORY( _t( "R<-L" ) );
        Logs::info( "Copy basis from left side to right side" );
        transformTeethMesh();
        copyLibraryTeethBasis( true );
    }

    if ( SI::UI::collapsingHeader( _tr( "Advanced options" ), ImGuiTreeNodeFlags_None ) )
    {
        drawDialogAdvanced_( ctx );
    }
}

void LibraryEditorPlugin::drawDialogAdvancedTeethGropeMovements_()
{
    auto library = getLibraryFromScene();

    if ( MR::UI::button( _tr( "Flip Upper." ), ( library != nullptr ) ) )
    {
        flipUpper();
    }

    ImGui::SameLine();

    if ( MR::UI::button( _tr( "Transform (xf to mesh)" ), ( library != nullptr ) ) )
    {
        Logs::info( "Transform all teeth meshes for make trivial xf (xf to mesh)" );
        transformTeethMesh();
    }

    MR::UI::transparentText( _tr( "This is a possibility to group motion of teeth" ) );

    ImGui::DragFloat( _tr( "[mm]" ), &motionModule_, 0.01f, 0.0f, 1.0f );
    if ( MR::UI::button( _tr( "Occl. close" ), ( library != nullptr ) ) )
    {
        occlusialGropeMovemnt( -motionModule_ );
    }
    ImGui::SameLine();
    if ( MR::UI::button( _tr( "Occl. open" ), ( library != nullptr ) ) )
    {
        occlusialGropeMovemnt( motionModule_ );
    }
    ImGui::SameLine();
    if ( MR::UI::button( _tr( "Facl. close" ), ( library != nullptr ) ) )
    {
        facialGropeMovemnt( -motionModule_ );
    }
    ImGui::SameLine();
    if ( MR::UI::button( _tr( "Facl. open" ), ( library != nullptr ) ) )
    {
        facialGropeMovemnt( motionModule_ );
    }
    ImGui::SameLine();
    if ( MR::UI::button( _tr( "Jaw XF to teeth transform" ), ( library != nullptr ) ) )
    {
        jawXfToTeethTransform();
    }

    if ( MR::UI::button( _tr( "Arch expand" ), ( library != nullptr ) ) )
    {
        archExpandShrinkMovement( motionModule_, JawType::Unknown );
    }
    ImGui::SameLine();
    {
        const auto label = s_tr( "Lower" ) + "##Arch expand";
        if ( MR::UI::button( label.c_str(), ( library != nullptr ) ) )
        {
            archExpandShrinkMovement( motionModule_, JawType::Lower );
        }
    }
    ImGui::SameLine();
    {
        const auto label = s_tr( "Upper" ) + "##Arch expand";
        if ( MR::UI::button( label.c_str(), ( library != nullptr ) ) )
        {
            archExpandShrinkMovement( motionModule_, JawType::Upper );
        }
    }

    if ( MR::UI::button( _tr( "Arch shrink" ), ( library != nullptr ) ) )
    {
        archExpandShrinkMovement( -motionModule_, JawType::Unknown );
    }
    ImGui::SameLine();
    {
        const auto label = s_tr( "Lower" ) + "##Arch shrink";
        if ( MR::UI::button( label.c_str(), ( library != nullptr ) ) )
        {
            archExpandShrinkMovement( -motionModule_, JawType::Lower );
        }
    }
    ImGui::SameLine();
    {
        const auto label = s_tr( "Upper" ) + "##Arch shrink";
        if ( MR::UI::button( label.c_str(), ( library != nullptr ) ) )
        {
            archExpandShrinkMovement( -motionModule_, JawType::Upper );
        }
    }

    //
    ImGui::Text( "%s", _tr( "Flip all selected objects" ) );
    {
        const auto label = s_tr( "Occlusial" ) + "##Flip all selected objects";
        if ( MR::UI::button( label.c_str(), ( library != nullptr ) ) )
        {
            sFlipAllSelectedObjects( MainToothAxis::Occlusial );
        }
    }
    ImGui::SameLine();
    {
        const auto label = s_tr( "Mesial" ) + "##Flip all selected objects";
        if ( MR::UI::button( label.c_str(), ( library != nullptr ) ) )
        {
            sFlipAllSelectedObjects( MainToothAxis::Mesial );
        }
    }
    ImGui::SameLine();
    {
        const auto label = s_tr( "Buccal" ) + "##Flip all selected objects";
        if ( MR::UI::button( label.c_str(), ( library != nullptr ) ) )
        {
            sFlipAllSelectedObjects( MainToothAxis::Buccal );
        }
    }
}

void LibraryEditorPlugin::setFacialDirection()
{
    facialDir_ = MR::Viewer::instance()->viewport().getBackwardDirection().normalized();
    Logs::info(
        "Library facial approximation: {}",
        MLHelpers::JsonReflection::serializeObject( *facialDir_ ).toStyledString() );
}

void LibraryEditorPlugin::setOcclusialDirection()
{
    occlusialDir_ = MR::Viewer::instance()->viewport().getBackwardDirection().normalized();
    Logs::info(
        "Library occlusial approximation: {}",
        MLHelpers::JsonReflection::serializeObject( *occlusialDir_ ).toStyledString() );
}

void LibraryEditorPlugin::setOcclusialFacialDirectionToLibrary()
{
    if ( ( facialDir_ ) && ( occlusialDir_ ) )
    {
        Libraries::getLibrary( DataModel::getActiveCaseType() )
            ->setGlobalFacialOcclusalDirections( *facialDir_, *occlusialDir_ );
        Logs::info(
            "Library occlusial/ facial store in case approximation: {}/{}",
            MLHelpers::JsonReflection::serializeObject( *facialDir_ ).toStyledString(),
            MLHelpers::JsonReflection::serializeObject( *occlusialDir_ ).toStyledString() );
    }
}

void LibraryEditorPlugin::copyLibraryTeethBasis( bool isLeftToRight )
{
    const auto library = getLibraryFromScene();

    MR::Plane3f OFPlane;
    if ( library && library->getGlobalOcclusalDirection() && library->getGlobalFacialDirection() )
        OFPlane = MR::Plane3f(
            MR::cross( library->getGlobalOcclusalDirection().value(), library->getGlobalFacialDirection().value() ),
            0.0f );

    for ( const std::shared_ptr<DataModel::Tooth>& from : DataModel::getTeeth( library ) )
    {
        if ( from->xf() != MR::AffineXf3f() )
        {
            sTransformLibraryTooth( from, from->xf() );
            from->setXf( MR::AffineXf3f() );
        }
        if ( !( from->getToothID().isLeftSide() ^ isLeftToRight ) )
        {
            auto toId = from->getToothID().symmetric();
            auto to = DataModel::getTooth( library, toId );
            if ( to && from )
            {
                AppendHistory<MR::ChangeObjectAction>( _t( "Mirror Tooth" ), to );
                mirrorTooth( from, to, OFPlane );
            }

            if ( !to && from )
                sCloneTooth( from, toId, OFPlane );
        }
    }
}

void LibraryEditorPlugin::setupToothAnatomicalBasisByCompass( std::shared_ptr<DataModel::Tooth>& t )
{
    if ( const auto compassPlugin = CompassPlugin::instance() )
    {
        auto basis = compassPlugin->getCompassBasis();
        t->setAnatomicalBasis( basis );
    }
}

void LibraryEditorPlugin::setupToothAnatomicalBasisByExperimentalCompass( std::shared_ptr<DataModel::Tooth>& t )
{
    if ( const auto experimentalCompassPlugin = ExperimentalCompassPlugin::instance() )
    {
        auto basis = experimentalCompassPlugin->getCompassBasis();
        t->setAnatomicalBasis( basis );
    }
}

void LibraryEditorPlugin::createDialogStyle_()
{
    style_ = std::make_unique<LibraryEditorDialogStyle>();
}

bool LibraryEditorPlugin::onSmilePluginEnable_()
{
    setupMRS_();

    OcclusalMidPlaneGraphics::Params params;
    params.occlusalPlaneColors.color =
        MR::Color( MLHelpers::getConfig<MR::Vector4i, "technical.Plugins.LibraryEditorPlugin.OcclusalPlaneColor">() );

    params.midPlaneColors.color =
        MR::Color( MLHelpers::getConfig<MR::Vector4i, "technical.Plugins.LibraryEditorPlugin.MidPlaneColor">() );

    params.occlusalPlaneColors.borderColor = MR::Color(
        MLHelpers::getConfig<MR::Vector4i, "technical.Plugins.LibraryEditorPlugin.OcclusalPlaneBorderColor">() );

    params.midPlaneColors.borderColor =
        MR::Color( MLHelpers::getConfig<MR::Vector4i, "technical.Plugins.LibraryEditorPlugin.MidPlaneBorderColor">() );

    params.highlightBorders = MLHelpers::getConfig<bool, "technical.Plugins.LibraryEditorPlugin.HighlightBorders">();
    params.radius = MLHelpers::getConfig<float, "technical.Plugins.LibraryEditorPlugin.planesRadius">();
    params.pointsCount = 100;

    planesGfx_ = std::make_shared<OcclusalMidPlaneGraphics>( params );

    // Currently we may already have some library loaded
    updatePlanesGfx_();

    return true;
}

bool LibraryEditorPlugin::onSmilePluginDisable_()
{
    removeLibraryFromScene();
    resetMRS_();
    clearPlanesGfx_();
    return true;
}

void LibraryEditorPlugin::pullLibraryFromScene()
{
    Logs::warn( "Debug only! Use DataModel::getLibrary() instead." );

    auto libraryObject = getLibraryFromScene();

    if ( libraryObject )
    {
        auto library = std::dynamic_pointer_cast<DataModel::Library>( libraryObject );
        if ( Libraries::LibrariesTeeth::instance().setLibrary( library, {} ) )
            Logs::info( "Library from scene was set as current" );
        else
            Logs::info( "Cannot set library from scene, maybe it's the same object already." );
    }
    else
    {
        Logs::warn( "Cannot find teeth library node in the sceen graph." );
    }
}

void LibraryEditorPlugin::pushLibraryToScene()
{
    if ( auto library = Libraries::getLibrary( DataModel::getActiveCaseType() ) )
    {
        if ( library != getLibraryFromScene() )
        {
            removeLibraryFromScene();

            MR::SceneRoot::get().addChild( library );
            // outside the case: the material and the point size, no colour
            Coloring::applyDefaultMaterialTree( library );
        }
        else
            Logs::info( "Library in the scene is the same, skip changing." );
    }
    else
        Logs::warn( "Cannot load empty teeth library into the scene." );
}

void LibraryEditorPlugin::cloneToothChart()
{
    auto sceneLibrary = getLibraryFromScene();
    auto library = Libraries::getLibrary( DataModel::getActiveCaseType() );
    sceneLibrary->setToothChart( library->getToothChart() );
}

void LibraryEditorPlugin::cloneDirectionsFromStoredLibrary()
{
    auto sceneLibrary = getLibraryFromScene();
    auto library = Libraries::getLibrary( DataModel::getActiveCaseType() );

    if ( !library || !sceneLibrary )
        return;

    sceneLibrary->setGlobalFacialOcclusalDirections(
        *library->getGlobalFacialDirection(), *library->getGlobalOcclusalDirection() );

    auto libraryTeeth = DataModel::getTeeth( sceneLibrary );
    for ( const std::shared_ptr<DataModel::Tooth>& sceneTooth : DataModel::getTeeth( library ) )
    {
        auto storedTooth = DataModel::getTooth( library, sceneTooth->getToothID() );
        sceneTooth->setAnatomicalBasis( storedTooth->getAnatomicalBasis() );
    }
}

void LibraryEditorPlugin::removeLibraryFromScene()
{
    // Now, LibraryEditorPlugin add Library to Scene not for all cases. For example `advanced` feature CreateNewLibrary
    // just create library object. So for protection try to just remove library from Scene.
    auto sceneLibrary = getLibraryFromScene();
    if ( sceneLibrary )
    {
        if ( MR::Viewer::instanceRef().getPluginInstance<CloseCasePlugin>() )
        {
            Logs::info( "Close previous case before open next one" );
            CaseManagement::closeCase( true );
        }

        MR::SceneRoot::get().removeChild( sceneLibrary );

        Logs::info( "Teeth library was removed from the scene." );
    }
    else
    {
        Logs::info( "Cannot remove teeth library - here is nothing to remove." );
    }
}

void LibraryEditorPlugin::transformTeethToAlignJawPairCenterWithBoundingBoxCenter()
{
    // This code need not optimization. It called ones per library setup only.

    // Compute full bounding box
    auto sceneLibrary = getLibraryFromScene();
    auto libraryTeeth = DataModel::getTeeth( sceneLibrary );
    MR::Mesh tmpFullLibraryMesh;
    for ( const std::shared_ptr<DataModel::Tooth>& tooth : libraryTeeth )
        tmpFullLibraryMesh.addMesh( *tooth->meshPtr() );

    auto boundingBoxCenter = tmpFullLibraryMesh.computeBoundingBox().center();
    MR::AffineXf3f shift;
    shift.b = -boundingBoxCenter;
    sTransformLibraryTeeth( libraryTeeth, shift );
}

void LibraryEditorPlugin::fillAllHolesOnLibraryTeethWithRootExtend()
{
    auto sceneLibrary = getLibraryFromScene();
    auto libraryTeeth = DataModel::getTeeth( sceneLibrary );
    constexpr bool exceptLargest = false;
    for ( const std::shared_ptr<DataModel::Tooth>& tooth : libraryTeeth )
    {
        auto newFaces = MeshFixingUtils::fillAllHolesComplexWithAvgEdgeSize( *tooth->varMesh(), exceptLargest );
        for ( auto& facesForSmooth : newFaces )
        {
            MR::VertBitSet vertsForSmooth = MR::getInnerVerts( tooth->meshPtr()->topology, facesForSmooth );
            auto antiOcclusialDirection = -tooth->getOcclusalDirection();
            MR::Line3f antiOcclusialRay( tooth->getOrigin(), antiOcclusialDirection );
            auto rootPoint = MR::rayMeshIntersect( *tooth->varMesh(), antiOcclusialRay );
            if ( facesForSmooth.test( rootPoint.proj.face ) && ( rootPointShift_ > 0.0f ) )
            {
                auto rootVert =
                    tooth->meshPtr()->topology.org( rootPoint.mtp( tooth->meshPtr()->topology ).e.undirected() );
                tooth->varMesh()->points[rootVert] += antiOcclusialDirection * rootPointShift_;
                tooth->setDirtyFlags( MR::DIRTY_MESH );
                vertsForSmooth = vertsForSmooth.set( rootVert, false );
            }
            MR::positionVertsSmoothly( *tooth->varMesh(), vertsForSmooth );
        }
        tooth->setDirtyFlags( MR::DIRTY_MESH );
    }
}

void LibraryEditorPlugin::setupMRS_()
{
    // library teeth may be scaled while the editor is active
    if ( const auto library = getLibraryFromScene() )
        for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( library ) )
            if ( tooth )
                tooth->setAllowsScalingXf( true );

    compassPlugin_ = ExperimentalCompassPlugin::instance();
    if ( compassPlugin_ )
    {
        ExperimentalCompassPlugin::SetupObject object;
        // we want to transform all jaw-related objects
        object.pick = []( const std::shared_ptr<MR::Object>& obj ) -> bool
        {
            if ( std::dynamic_pointer_cast<DataModel::Tooth>( obj ) )
            {
                return true;
            }
            return false;
        };
        object.setupCompassCallback = []( std::shared_ptr<MR::Object> obj, MR::Box3f& box, MR::AffineXf3f& controlsXf )
        {
            if ( auto toothObj = std::dynamic_pointer_cast<DataModel::Tooth>( obj ) )
            {
                controlsXf = toothObj->worldXf() * toothObj->getBasis();
                MR::Vector3f size = box.size();
                box.min = MR::Vector3f{} - size / 2.f;
                box.max = box.min + size;
            }
        };
        object.setupCompassScalingAllowedCallback = []( std::shared_ptr<MR::Object> obj )
        {
            const auto dental = std::dynamic_pointer_cast<DataModel::DentalMeshObject>( obj );
            return dental && dental->allowsScalingXf();
        };
        object.historyEnabled = true;
        registeredCompassObject_ = compassPlugin_->registerObject( object );

        compassConnection_ = compassPlugin_->signal.connect(
            [this]( const CompassEvent& event )
            {
                const auto data = (const CompassEventData*)event.data();
                if ( !data || !data->picked || data->picked.key != registeredCompassObject_ )
                    return;

                auto toothObj = std::dynamic_pointer_cast<DataModel::Tooth>( data->picked.obj );
                if ( !toothObj )
                    return;

                if ( event.type() == CompassEvent::Type::EndModify )
                {
                    setupToothAnatomicalBasisByExperimentalCompass( toothObj );
                }
            } );
    }

    if ( const auto compassPlugin = CompassPlugin::instance() )
    {
        compassPlugin->setCustomStopModifyCallback(
            [this]( std::shared_ptr<MR::VisualObject>& modifiedObject )
            {
                auto t = std::dynamic_pointer_cast<DataModel::Tooth>( modifiedObject );
                if ( t )
                    setupToothAnatomicalBasisByCompass( t );
            } );
        compassPlugin->setSetupCompassCallback(
            []( std::shared_ptr<MR::VisualObject> obj, MR::Box3f& box, MR::AffineXf3f& xf )
            {
                if ( auto toothObj = std::dynamic_pointer_cast<DataModel::Tooth>( obj ) )
                {
                    xf = toothObj->worldXf() * toothObj->getBasis();
                    MR::Vector3f size = box.size();
                    box.min = MR::Vector3f{} - size / 2.f;
                    box.max = box.min + size;
                }
            } );

        compassPlugin->setAvailableCallback( []() { return ""; } );
        compassPlugin->setPickObjectCallback(
            []( std::shared_ptr<MR::VisualObject>& obj )
            {
                if ( const auto tooth = std::dynamic_pointer_cast<DataModel::Tooth>( obj ) )
                {
                    if ( const auto library = DataModel::getLibraryFromScene() )
                    {
                        if ( tooth == DataModel::getTooth( library, tooth->getToothID() ) )
                            return true;
                    }
                }
                return false;
            } );

        if ( compassPlugin->isActive() )
            compassPlugin->action();
    }

    if ( const auto moveObjectPlugin = MoveObjectByCursorPlugin::instance() )
    {
        moveObjectPlugin->setAvailableCallback( []() { return ""; } );
        moveObjectPlugin->setPickObjectCallback( []( const std::shared_ptr<MR::VisualObject>& ) { return true; } );
        moveObjectPlugin->allowZoom( true );
    }
}

void LibraryEditorPlugin::resetMRS_()
{
    if ( const auto library = getLibraryFromScene() )
        for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeeth( library ) )
            if ( tooth )
                tooth->resetAllowsScalingXf();

    if ( compassPlugin_ )
    {
        compassConnection_.disconnect();
        compassPlugin_->unregisterObject( registeredCompassObject_ );
        if ( !compassPlugin_->isAvailable() )
            compassPlugin_->enable( false );
    }

    if ( const auto compassPlugin = CompassPlugin::instance() )
    {
        if ( compassPlugin->isActive() )
            compassPlugin->action();

        compassPlugin->setCustomStopModifyCallback( {} );
        compassPlugin->setSetupCompassCallback( {} );
        compassPlugin->setAvailableCallbackDefault();
        compassPlugin->setPickObjectCallback( []( std::shared_ptr<MR::VisualObject>& ) { return false; } );
    }
    if ( const auto moveObjectPlugin = MoveObjectByCursorPlugin::instance() )
    {
        moveObjectPlugin->setAvailableCallbackDefault();
        moveObjectPlugin->setPickObjectCallback( []( const std::shared_ptr<MR::VisualObject>& ) { return false; } );
        moveObjectPlugin->allowZoom( false );
    }
}

MR_REGISTER_RIBBON_ITEM( LibraryEditorPlugin )
