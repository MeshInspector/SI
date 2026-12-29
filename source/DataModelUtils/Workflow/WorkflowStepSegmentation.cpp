#include "WorkflowStepSegmentation.h"

#include "../LibrariesTeethManager.h"
#include "../MainThread.h"
#include "../PermissionsUtils.h"
#include "../SegmentationCache.h"
#include "../WebServices/CMSCommunication.h"
#include "../WebServices/SegmentationProcessor.h"
#include "../WebServices/WebSettings.h"
#include "WorkflowAvailability.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/JawPair.h"
#include "DataModel/Library.h"

#include "Geometry/BitSetUtils.h"
#include "Geometry/TrimlineUtils.h"

#include "Utils/Reflection.h"

#include "MRMesh/MRConstants.h"
#include "MRMesh/MREdgePaths.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRMeshProject.h"
#include "MRMesh/MRPointToPointAligningTransform.h"
#include "MRMesh/MRRegionBoundary.h"

#include <algorithm>
#include <cmath>
#include <sstream>

namespace
{

struct JawScanAutoCleanupParams
{
    int exandHopsTeethPath;
    float dilateRangeTeethPath;

    int exandHopsAroundTeeth;
    float dilateRangeAroundTeeth;

    int exandCollisionWithLibraryArea;
    float dilateCollisionWithLibraryArea;

    MLHELPERS_REFLECTED((exandHopsAroundTeeth)(dilateRangeAroundTeeth)
        (exandHopsTeethPath)(dilateRangeTeethPath)
        (exandCollisionWithLibraryArea)(dilateCollisionWithLibraryArea))
};

// Calculate for all crown boundingBox center. project it into a crown and calculate path between this points.
// Convert edgePath to FaceBitSet as a left + right triangles joined to this edje.
MR::FaceBitSet sFindMiddleTeethPathOnJawScan( const std::shared_ptr<DataModel::JawScan>& jawScan )
{
    // Find path between teeth path for filling gaps.
    // Convert path to FaceBitSet
    std::vector<MR::MeshTriPoint> teethPathKeyPoints;

    for ( MR::FaceBitSet toothArea : jawScan->getTeethArea() )
    {
        MR::MeshPart tooth = MR::MeshPart( *jawScan->meshPtr(), &toothArea );

        auto toothCenter = jawScan->meshPtr()->computeBoundingBox( &toothArea ).center();
        auto projection = MR::findProjection( toothCenter, tooth );
        teethPathKeyPoints.push_back( projection.mtp( jawScan->meshPtr()->topology ) );
    }

    constexpr bool noNeedClosePath = false;
    auto path = TrimlineUtils::getShortestEdgePath( *jawScan->meshPtr(), teethPathKeyPoints, FLT_MAX, noNeedClosePath );

    MR::VertBitSet teethByTeethVertPath;
    teethByTeethVertPath.resize( jawScan->meshPtr()->topology.lastValidVert() + 1 );
    for ( auto pathEdje : path )
    {
        teethByTeethVertPath.set( jawScan->meshPtr()->topology.org( pathEdje ), true );
        teethByTeethVertPath.set( jawScan->meshPtr()->topology.dest( pathEdje ), true );
    }
    return MR::getIncidentFaces( jawScan->meshPtr()->topology, teethByTeethVertPath );
}

// Supplementary function for autocleanup. Detect intersection between jawScan and library. Calculate best library
// shift inside.
MR::FaceBitSet sJawScanAndLibraryIntersection(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::shared_ptr<DataModel::JawScan>& jawScan )
{
    auto jawType = jawScan->getJawType();

    // 1 calculate approximate library transform
    const auto library = Libraries::getLibrary( jawPair->getCaseType() );
    if ( !library )
    {
        Logs::error( "Segmentation :: AutoCleanupJawScan :: upable to load library" );
        return {};
    }

    // Use raw ICP for obtain library transform, compare bounding boxes of real crowns and library teeth crowns
    MR::PointToPointAligningTransform ppat;
    for ( const auto& crown : DataModel::getCrowns( jawPair, jawType ) )
    {
        auto libraryTooth = DataModel::getTooth( library, crown.value()->getToothID() );
        MR::FaceBitSet* libraryToothCrownPtr = nullptr;
        MR::FaceBitSet libraryToothCrown;
        if ( const auto& maybeCrownFaces = libraryTooth->getCrownFaces() )
        {
            libraryToothCrown = *maybeCrownFaces;
            libraryToothCrownPtr = &libraryToothCrown;
        }
        ppat.add(
            MR::Vector3d( libraryTooth->worldXf()(
                libraryTooth->meshPtr()->computeBoundingBox( libraryToothCrownPtr ).center() ) ),
            MR::Vector3d( crown.value()->worldXf()( crown.value()->meshPtr()->computeBoundingBox().center() ) ) );
    }

    // 2) Calculate transformation
    auto commontTranslation = MR::AffineXf3f::translation( MR::Vector3f( ppat.findBestTranslation() ) );

    // 3) Calculate intersected region JS and all current jaw teeth from library.
    MR::FaceBitSet jawScanCollidingTrianglesWithTeeth;
    for ( const auto& t : DataModel::getTeeth( library, jawType ) )
    {
        auto txf = t.value()->worldXf();
        auto libToothToJawScanXf = commontTranslation * txf;
        auto faceface = MR::findCollidingTriangles( *jawScan->meshPtr(), *t.value()->meshPtr(), &libToothToJawScanXf );
        MR::FaceBitSet currentToothScansCollidingTriangles;
        currentToothScansCollidingTriangles.resize( jawScan->meshPtr()->topology.lastValidFace() + 1, false );
        BitSetUtils::convertFaceFaceToFaceBitSets( faceface, &currentToothScansCollidingTriangles, nullptr );
        jawScanCollidingTrianglesWithTeeth = jawScanCollidingTrianglesWithTeeth | currentToothScansCollidingTriangles;
    }

    return jawScanCollidingTrianglesWithTeeth;
}

// Expand and dilate 3 region types for calculate protected JS region. First is segmented crown area. Second is a
// bridges between  segmented crown area. 3-th is a colliding triangles of all library teeth; library is transformed
// ( shifted ) for best correspond with segmented crowns
void sJawScanAutoCleanup(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::shared_ptr<DataModel::JawScan>& jawScan )
{
    JawScanAutoCleanupParams params =
        MLHelpers::getConfig<JawScanAutoCleanupParams, "technical.JawScanAutoCleanupParams">();

    // Prepare expanded teeth region
    MR::FaceBitSet collisionWithLibraryArea = sJawScanAndLibraryIntersection( jawPair, jawScan );
    MR::FaceBitSet collisionWithLibraryAreaExpanded = collisionWithLibraryArea;
    MR::FaceBitSet collisionWithLibraryAreaDilated = collisionWithLibraryArea;

    MR::expand( jawScan->meshPtr()->topology, collisionWithLibraryAreaExpanded, params.exandCollisionWithLibraryArea );
    MR::dilateRegion( *jawScan->meshPtr(), collisionWithLibraryAreaDilated, params.dilateCollisionWithLibraryArea );

    MR::FaceBitSet teethArea;
    teethArea.resize( jawScan->meshPtr()->topology.lastValidFace() + 1 );
    for ( MR::FaceBitSet toothArea : jawScan->getTeethArea() )
    {
        teethArea = teethArea | toothArea;
    }
    MR::FaceBitSet dilatedRegion = teethArea;
    MR::FaceBitSet exandedRegion = teethArea;
    MR::expand( jawScan->meshPtr()->topology, exandedRegion, params.exandHopsAroundTeeth );
    MR::dilateRegion( *jawScan->meshPtr(), dilatedRegion, params.dilateRangeAroundTeeth );

    // Prepare teethPath regions for fill free space between teeth.
    MR::FaceBitSet teethByTeethFacePathExpanded = sFindMiddleTeethPathOnJawScan( jawScan );
    MR::FaceBitSet teethByTeethFacePathDilated = teethByTeethFacePathExpanded;
    MR::expand( jawScan->meshPtr()->topology, teethByTeethFacePathExpanded, params.exandHopsTeethPath );
    MR::dilateRegion( *jawScan->meshPtr(), teethByTeethFacePathDilated, params.dilateRangeTeethPath );

    // Keep on scan all region calculated above, and remove other faces
    auto removedRegion = jawScan->meshPtr()->topology.getValidFaces() - dilatedRegion - exandedRegion -
        teethByTeethFacePathDilated - teethByTeethFacePathExpanded - teethArea - collisionWithLibraryAreaExpanded -
        collisionWithLibraryAreaDilated;

    jawScan->varMesh()->deleteFaces( removedRegion );
    jawScan->varMesh()->invalidateCaches();
    jawScan->setDirtyFlags( MR::DIRTY_MESH );
}

// Lower first: articulation keeps it still, and axes of pair are read off it, as Fast Forward does
JawType sNextJawToSegment( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    for ( const JawType jawType : { JawType::Lower, JawType::Upper } )
    {
        if ( DataModel::getJawScan( jawPair, jawType ) && !DataModel::hasCrowns( jawPair, jawType ) )
            return jawType;
    }
    return JawType::Unknown;
}

} // namespace

namespace Workflow::Segmentation
{

Step::Step() : WorkflowStateWithProgress( WorkflowType::Segmentation )
{}

void Step::setStartWork( std::optional<std::function<void()>> startWork )
{
    startWork_ = std::move( startWork );
}

bool Step::isAvailable() const
{
    return Permissions::checkPermission( "workflow_segmentation" ).has_value();
}

const std::string& Step::stepName() const
{
    static const std::string name = "Segmentation";
    return name;
}

IWorkflowState::Work Step::hasWork( const std::shared_ptr<DataModel::JawPair>& jawPair )
{
    Work work;
    if ( !jawPair )
        return work;

    if ( !checkWorkflowTypeAvailable( jawPair->getCaseType(), workflowType_, jawPair ) )
        return work;

    // Done once every scanned jaw has its crowns
    const auto unsegmented = [&jawPair]( const JawType jawType )
    {
        return DataModel::getJawScan( jawPair, jawType ) && !DataModel::hasCrowns( jawPair, jawType );
    };
    if ( !unsegmented( JawType::Upper ) && !unsegmented( JawType::Lower ) )
        return work;

    work.hasWork = true;
    if ( startWork_ )
    {
        work.callback = *startWork_;
        return work;
    }
    // No dialog: step runs itself and tells of failure the way walk over path reads it
    work.callback = [this, jawPair]()
    {
        runHeadless( jawPair, {}, []( MR::Expected<void> ) {} );
    };
    return work;
}

void Step::runHeadless(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const HeadlessRun& run,
    std::function<void( MR::Expected<void> )> onDone )
{
    const JawType jawType = sNextJawToSegment( jawPair );
    const auto request = makeRequest( DataModel::Case::instance(), run.chargeMeteredAction );
    // held until scene is changed, so walk and fast forward see step busy till then
    auto progressHolder = startProgressHolding_();

    // Scene part, on main thread
    auto finish = [this, jawPair, jawType, run, onDone = std::move( onDone )]( const AiSegmentationResult& result )
    {
        if ( result.canceled )
        {
            cancelProgress_();
            return onDone( MR::unexpected( MR::stringOperationCanceled() ) );
        }
        if ( auto applied = applyAiSegmentation( jawPair, jawType, result ); !applied )
        {
            failProgress_( applied.error() );
            return onDone( std::move( applied ) );
        }
        // step is whole: other jaw goes right after, before any other step
        if ( hasWork( jawPair ).hasWork )
            return runHeadless( jawPair, run, onDone );
        onDone( {} );
    };

    Threading::runInBackground(
        [jawPair, jawType, request]() { return runAiSegmentation( jawPair, jawType, request ); },
        [progressHolder, finish = std::move( finish )]( const AiSegmentationResult& result ) { finish( result ); } );
}

std::optional<MR::AffineXf3f> separateTeeth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<MR::FaceBitSet>& teeth, const std::vector<ToothContour>& contours, const bool autoCleanup,
    const std::function<void()>& beforeChange /*= {}*/ )
{
    const auto jawScan = DataModel::getJawScan( jawPair, jawType );
    if ( !jawScan )
    {
        Logs::error( "Teeth are not separated: no scan of the jaw" );
        return std::nullopt;
    }

    if ( beforeChange )
        beforeChange();

    Logs::info( "Separate log" );

    MR::FaceBitSet teethArea;

#ifndef EMSCRIPTEN
    auto& toothChart = jawPair->getToothChartRef();

    const bool resetToothChart = WebServices::resetToothChartWithAiSegmentation();
    if ( resetToothChart )
    {
        for ( const auto& tid : DentalBitset::Presets::jawTeeth( jawType ) )
        {
            toothChart.setStatus( tid, ToothChartStatus::NotExist );
        }
    }
    std::map<ToothID, MR::FaceBitSet> finalSegments;
#endif
    for ( const auto& mappedTooth : teeth )
    {
        if ( !mappedTooth.id().isValid() )
        {
            Logs::warn(
                "Try to segment tooth with invalid number: index: {} fdi: {}. Looks line ?? not been resolved",
                mappedTooth.id().index(), mappedTooth.id().fdi() );
            continue;
        }
        std::shared_ptr<MR::Mesh> newMesh = std::make_shared<MR::Mesh>();
        newMesh->addMeshPart( MR::MeshPart( *jawScan->meshPtr(), &( *mappedTooth ) ) );
        std::shared_ptr<DataModel::Crown> crownObject = std::make_shared<DataModel::Crown>();
        crownObject->setMesh( newMesh );
        crownObject->setToothID( ToothID( mappedTooth.id() ) );
        std::ostringstream objName;
        objName << "Crown " << mappedTooth.id().fdi();
        crownObject->setName( objName.str() );
        crownObject->setVisible( true );
        DataModel::addCrown( jawPair, crownObject );
        teethArea = teethArea | *mappedTooth;
#ifndef EMSCRIPTEN
        finalSegments[mappedTooth.id()] = *mappedTooth;
        if ( resetToothChart )
        {
            toothChart.setStatus( mappedTooth.id(), ToothChartStatus::Exist );
        }
#endif
    }

#ifndef EMSCRIPTEN
    SegmentationCache::saveSegments( *jawScan->meshPtr(), finalSegments );
    if ( resetToothChart )
        logToothChartFormula( jawPair, jawType, "Teeth separation" );
#endif

    jawScan->clearTeethAreaPoints();
    for ( const ToothContour& contour : contours )
        jawScan->addTeethAreaPoints( contour.points, contour.toothId, contour.isOrdered );
    jawScan->setTeethArea( teeth );

    // for correct work jawScanAutoCleanup must be called before GingivaScan creation.
    if ( autoCleanup )
        sJawScanAutoCleanup( jawPair, jawScan );

    const auto pairTurn = setupGlobalDentalAxes( jawPair, jawType );

    MR::Mesh gingivaScanMesh;
    auto addedToGingivaJawScanPart = jawScan->meshPtr()->topology.getValidFaces() - teethArea;
    gingivaScanMesh.addMeshPart( MR::MeshPart( *jawScan->meshPtr(), &addedToGingivaJawScanPart ) );
    DataModel::addGingivaScan( jawPair, jawType, DataModel::makeGingivaScan( std::move( gingivaScanMesh ) ) );
    return pairTurn;
}

AiSegmentationRequest makeRequest( const DataModel::Case& theCase, const bool chargeMeteredAction )
{
    const auto& cloudId = theCase.getCloudCMSId();
    return {
        .jobReferenceId = cloudId.empty() ? theCase.getCaseName() : cloudId,
        // workflow-jobs-service charges job of its own once it completes
        .meteredCaseId = chargeMeteredAction && theCase.isFromCMS() &&
                WebServices::getWebJobsParams().segmentationApi != WebServices::SegmentationApiType::workflowJobs
            ? cloudId
            : std::string{},
        .webJobsParams = WebServices::getWebJobsParams(),
        .workflowParams = WebServices::getWorkflowSegmentationParams() };
}

AiSegmentationResult runAiSegmentation(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const AiSegmentationRequest& request,
    const std::function<void( const std::string& stage )>& onStage /*= {}*/,
    const MR::ProgressCallback progressCb /*= {}*/ )
{
    AiSegmentationResult result;

    const auto jawScan = DataModel::getJawScan( jawPair, jawType );
    if ( !jawScan || !jawScan->meshPtr() )
    {
        result.error = "No jaw scan to segment";
        return result;
    }

    result.segments = SegmentationCache::findSegments( *jawScan->meshPtr() );
    if ( result.segments )
        return result;

    if ( !request.meteredCaseId.empty() )
    {
        const auto charged =
            WebServices::chargeMeteredAction( request.meteredCaseId, WebServices::MeteredAction::AI_SEGMENTATION_GL );
        if ( !charged )
        {
            result.error = charged.error();
            return result;
        }
    }

    WebServices::SegmentationProcessor segmentation( request.webJobsParams, request.workflowParams );

    // Pair with axes sends scan as articulation does: occlusal +Z, facial -Y, whatever axes case and config have.
    // Without axes direction is unknown, service finds it itself
    const bool hasAxes = jawPair->getGlobalOcclusalDirection() && jawPair->getGlobalFacialDirection();
    const MR::AffineXf3f scanXf = hasAxes
        ? DataModel::getJawWorldFacialOcclusalTransform( jawPair, jawType, 0, false ) * jawScan->xf()
        : jawScan->worldXf();
    // own copy: scan may change while service works
    segmentation.initialize(
        { { jawType, { std::make_shared<const MR::Mesh>( *jawScan->meshPtr() ), scanXf } } },
        hasAxes ? std::optional( MR::Vector3f::plusZ() ) : std::nullopt, jawType == JawType::Upper,
        jawType == JawType::Lower, request.jobReferenceId );
    // asked after every step, so a cancel - the user's, or the application ending - is noticed while service still
    // works
    const bool completed = segmentation.executeCycle(
        [&onStage, report = Threading::stoppable( progressCb ),
         named = std::string{}]( const float progress, const std::string& stage ) mutable
        {
            if ( named != stage )
            {
                named = stage;
                if ( onStage )
                    onStage( stage );
            }
            return report( progress );
        } );
    result.debugArtifactsFolder = segmentation.retrieveDebugArtifactsFolder();

    if ( !completed )
    {
        result.canceled = true;
        return result;
    }

    const auto status = segmentation.retrieveStatus();
    if ( status.first <= 0 )
    {
        result.error = status.second;
        return result;
    }

    result.segments = segmentation.retrieveResult( jawType == JawType::Upper );
    return result;
}

DentalContainer<MR::FaceBitSet> acceptAiSegments(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const std::map<ToothID, MR::FaceBitSet>& segments )
{
    DentalContainer<MR::FaceBitSet> teeth;
    const auto jawScan = DataModel::getJawScan( jawPair, jawType );
    if ( !jawScan || !jawScan->meshPtr() )
        return teeth;

    const MR::Mesh& mesh = *jawScan->meshPtr();
    SegmentationCache::saveSegments( mesh, segments );

    MR::FaceBitSet borderFaces = MR::getIncidentFaces( mesh.topology, mesh.topology.findBdVerts() );
    MR::expand( mesh.topology, borderFaces, 3 );

    auto& toothChart = jawPair->getToothChartRef();
    const bool resetToothChart = WebServices::resetToothChartWithAiSegmentation();
    if ( resetToothChart )
    {
        for ( const auto tid : DentalBitset::Presets::jawTeeth( jawType ) )
            toothChart.setStatus( tid, ToothChartStatus::NotExist );
    }

    for ( const auto& [toothId, faces] : segments )
    {
        if ( resetToothChart )
            toothChart.setStatus( toothId, ToothChartStatus::Exist );
        else if ( toothChart.getStatus( toothId ) != ToothChartStatus::Exist )
            continue;
        teeth[toothId] = faces - borderFaces;
    }
    logToothChartFormula( jawPair, jawType, "AI segmentation" );
    return teeth;
}

MR::Expected<void> applyAiSegmentation(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const AiSegmentationResult& result )
{
    if ( !result.error.empty() )
        return MR::unexpected( result.error );
    if ( !result.segments )
        return MR::unexpected( std::string( "AI segmentation returned no teeth" ) );

    const auto teeth = acceptAiSegments( jawPair, jawType, *result.segments );
    const auto minTeethCount = MLHelpers::getConfig<float, "technical.Segmentation.minimumValidTeethCountForGoNext">();
    if ( float( teeth.count() ) < minTeethCount )
        return MR::unexpected(
            fmt::format( "AI segmentation found {} teeth, at least {} are needed", teeth.count(), minTeethCount ) );

    separateTeeth(
        jawPair, jawType, teeth, {}, MLHelpers::getConfig<bool, "technical.Segmentation.jawScanAutoCleanup">() );
    return {};
}

AiSegmentationResult segment(
    const DataModel::Case& theCase, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const bool chargeMeteredAction /*= false*/, const MR::ProgressCallback progressCb /*= {}*/ )
{
    auto result = runAiSegmentation( jawPair, jawType, makeRequest( theCase, chargeMeteredAction ), {}, progressCb );
    if ( result.canceled )
        return result;
    if ( const auto applied = applyAiSegmentation( jawPair, jawType, result ); !applied )
        result.error = applied.error();
    return result;
}

void logToothChartFormula(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const std::string& context )
{
    const auto& toothChart = jawPair->getToothChart();
    std::string formula;
    for ( const auto tid : DentalBitset::Presets::jawTeeth( jawType ) )
        formula += fmt::format( "{}:{} ", tid.fdi(), magic_enum::enum_name( toothChart.getStatus( tid ) ) );
    Logs::info( "{} tooth chart ({} jaw): {}", context, jawType == JawType::Upper ? "upper" : "lower", formula );
}

std::optional<MR::AffineXf3f> setupGlobalDentalAxes(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    // Below this the jaw disagrees with the axes of the pair by more than a right angle
    constexpr float cMinCosWithPairAxes = 0.7f;

    if ( !jawPair )
        return std::nullopt;

    DentalContainer<MR::Vector3f> teethCenters;
    for ( const std::shared_ptr<DataModel::Crown>& crown : DataModel::getCrowns( jawPair, jawType ) )
    {
        if ( crown && crown->meshPtr() )
            teethCenters[crown->getToothID()] = crown->meshPtr()->findCenterFromPoints();
    }

    const auto orientation = DataModel::findGlobalDentalOrientation( teethCenters, jawType );
    if ( !orientation )
        return std::nullopt;

    if ( !jawPair->getGlobalOcclusalDirection() || !jawPair->getGlobalFacialDirection() )
    {
        const auto applied = DataModel::transformJawPairToDefaultFacialOcclusalAxis(
            jawPair, orientation->facialDirection, orientation->occlusialDirection, orientation->center );
        if ( !applied )
        {
            Logs::error( "Global dental axes are not set: {}", applied.error() );
            return std::nullopt;
        }
        return *applied;
    }

    const float cosWithPairAxes = MR::dot( orientation->occlusialDirection, DataModel::getGlobalOcclusalDirection() );
    if ( cosWithPairAxes < cMinCosWithPairAxes )
    {
        Logs::warn(
            "{} jaw occlusal axis is {:.0f} degrees off the axes of the pair: the scans look as if they were never in a bite",
            jawType == JawType::Upper ? "Upper" : "Lower",
            std::acos( std::clamp( cosWithPairAxes, -1.f, 1.f ) ) * 180.f / MR::PI_F );
    }
    return std::nullopt;
}

} // namespace Workflow::Segmentation
