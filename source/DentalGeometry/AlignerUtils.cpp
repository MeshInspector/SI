#include "AlignerUtils.h"

#include "AlignerGeneration.h"
#include "TrimlineDentalUtils.h"

#include "DataModel/DataModelUtils.h"
#include "DataModel/PrintableModel.h"

#include "Geometry/GeometryDumper.h"
#include "Geometry/MeshFixingUtils.h"
#include "Geometry/MeshGeometryUtils.h"

#include "MRMesh/MRBestFit.h"
#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRContoursCut.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshSave.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRVoxels/MROffset.h"

namespace
{

// Return true if direction of a trimline is likely wrong; mesh is the model the aligner is made over
bool correctTrimlineDirectionAsMakeAligner(
    const MR::Mesh& mesh, const DentalContainer<MR::FaceBitSet>& crowns, MR::Polyline3& trimline,
    const bool ignoreReversing, const float offset, const float voxelSize )
{
    const auto contours = trimline.contours();
    if ( contours.empty() )
    {
        Logs::error( "correctTrimlineDirectionAsMakeAligner: Invalid trimline is using to correct direction." );
        return false;
    }
    else if ( contours.size() > 1 )
    {
        Logs::warn( "correctTrimlineDirectionAsMakeAligner: More than one contour of the trimline." );
        for ( int idx = 0; idx < int( trimline.contours().size() ); ++idx )
        {
            Logs::warn( "Trimline contour with idx {} points count: {}", idx, contours[idx].size() );
        }
        // no return, we'll just get the first one
    }

    MR::OffsetParameters op;
    op.voxelSize = voxelSize;
    op.signDetectionMode = MR::SignDetectionMode::OpenVDB;
    auto maybePMMeshOffset = MR::doubleOffsetMesh( MR::MeshPart{ mesh }, offset, -offset, op );
    if ( !maybePMMeshOffset )
    {
        Logs::error(
            "correctTrimlineDirectionAsMakeAligner: failed to create double offset, align generation should fail later" );
        return false;
    }

    const auto maybeInnerFaces = MR::cutMeshByContour( *maybePMMeshOffset, contours[0] );
    if ( !maybeInnerFaces )
    {
        Logs::error(
            "correctTrimlineDirectionAsMakeAligner: failed to cut offset mesh, align generation should fail later" );
        return false;
    }

    const int crownFacesCountLimitToShrink =
        MLHelpers::getConfig<int, "technical.Trimline.teethFacesCountLimForShrink">();
    // crownFacesShrinkSteps and crownVertsShrinkSteps have the same value
    const int crownVertsShrinkSteps = MLHelpers::getConfig<int, "technical.Trimline.teethFacesShrinkSteps">();

    // Project crown faces of a printable model into double-offset mesh
    // If trimline direction is ok, inner part of a trimline has more proj results than outer
    int countInside = 0;
    int countOutside = 0;
    const float maxProjDsitSq = 4.f * offset * offset;
    for ( const auto& itFbs : crowns )
    {
        MR::VertBitSet crownVerts = MR::getInnerVerts( mesh.topology, itFbs );
        if ( itFbs->count() > crownFacesCountLimitToShrink )
        {
            MR::shrink( mesh.topology, crownVerts, crownVertsShrinkSteps );
        }

        MR::VertBitSet projResults( mesh.topology.vertSize() );
        MR::BitSetParallelFor(
            crownVerts,
            [&]( const MR::VertId v )
            {
                if ( const auto proj = maybePMMeshOffset->projectPoint( mesh.points[v], maxProjDsitSq ) )
                {
                    if ( ( *maybeInnerFaces ).test( proj.proj.face ) )
                        projResults.set( v );
                }
            } );
        countInside += int( projResults.count() );
        countOutside += int( crownVerts.count() - projResults.count() );
    }

    Logs::debug( "correctTrimlineDirectionAsMakeAligner: countInside {}, countOutside {}", countInside, countOutside );
    const bool shouldBeReversed = ( countInside < countOutside );
    if ( shouldBeReversed )
    {
        Logs::warn(
            "correctTrimlineDirectionAsMakeAligner: Trimline direction should be reversed (inside faces count: {}, outside faces count: {})",
            countInside, countOutside );

        if ( !ignoreReversing )
        {
            Logs::warn( "correctTrimlineDirectionAsMakeAligner: performing direction reversing of the trimline." );
            trimline.topology.flip();
        }
        else
        {
            Logs::warn(
                "correctTrimlineDirectionAsMakeAligner: not performing direction reversing of a trimline as defined by ignoreReversing" );
        }
    }

    return shouldBeReversed;
}

std::optional<MR::VertBitSet> findPosteriorVerts(
    const MR::Mesh& printableModel, const DentalContainer<MR::FaceBitSet>& crownFaces )
{
    MR::FaceBitSet posteriorFaces;
    for ( const auto& it : crownFaces )
        if ( it.id().isPosterior() )
            posteriorFaces |= *it;

    if ( posteriorFaces.none() )
        return std::nullopt;

    return MR::getIncidentVerts( printableModel.topology, posteriorFaces );
}

} // namespace

namespace CaseExport
{

std::optional<DataModel::AlignerGeometry> generateAligner(
    const std::shared_ptr<DataModel::PrintableModel> initPrintableModel, const StageAndJaw& stageAndJaw,
    const MR::ProgressCallback progressCallback, const AlignerParams& alignerParams )
{
    const std::string stageAndJawStr = toString( stageAndJaw );

    if ( !initPrintableModel )
    {
        Logs::error( "Failed to get printable model for aligner {}.", stageAndJawStr );
        return std::nullopt;
    }

    const std::vector<MR::MeshTriPoint> trimlineMtps = initPrintableModel->getTrimline();
    if ( trimlineMtps.size() < 3 )
    {
        Logs::error(
            "Not enough points (3 required) to cut line for aligner; {}, pointsCount: {}.", stageAndJawStr,
            trimlineMtps.size() );
        return std::nullopt;
    }

    const MR::Mesh& initModelMesh = *initPrintableModel->meshPtr();
    const std::vector<MR::Vector3f> trimlinePoints = initPrintableModel->getTrimlinePoints();

    MR::Mesh modelMeshForAligner = initModelMesh; // copy

    if ( const auto modelType = initPrintableModel->getModelType();
         ( modelType == DataModel::PrintableModelType::HollowOpen ||
           modelType == DataModel::PrintableModelType::HollowClosed ) )
    {
        const MR::FaceBitSet regionToDelete =
            initPrintableModel->getRegions().inner | initPrintableModel->getRegions().bottom;

        modelMeshForAligner.deleteFaces( regionToDelete );
        MeshFixingUtils::removeComponentsExceptLargest( modelMeshForAligner );
        // GeometryUtils::fillMeshHole( modelMeshForAligner );
    }

    const bool useSplinesTrimlineInterpolation =
        MLHelpers::getConfig<bool, "technical.Export.TrimlineOptions.UseSplinesTrimlineInterpolation">();

    MR::Expected<MR::Polyline3> maybeTrimlineExported;
    if ( useSplinesTrimlineInterpolation )
    {
        const bool projectSplineTrimlineOntoMesh =
            MLHelpers::getConfig<bool, "technical.Export.TrimlineOptions.ProjectSplineTrimlineOntoPrintableModel">();

        auto splineContour = TrimlineExportUtils::makeExportedTrimlineBySpline(
            trimlinePoints, modelMeshForAligner,
            TrimlineExportUtils::getPrintableModelAllowedRegionForTrimline( initPrintableModel ),
            projectSplineTrimlineOntoMesh );

        MR::Polyline3 trimlineAsPolyline;
        trimlineAsPolyline.addFromPoints( splineContour.contour.data(), splineContour.contour.size() );

        maybeTrimlineExported = trimlineAsPolyline;
    }
    else
    {
        maybeTrimlineExported =
            TrimlineExportUtils::makeExportedTrimlineBySurfacePath( trimlineMtps, modelMeshForAligner );
    }

    if ( !maybeTrimlineExported )
    {
        Logs::error(
            "Failed to build trimline for aligner; {}, use splines: {}", stageAndJawStr,
            useSplinesTrimlineInterpolation );
        return std::nullopt;
    }

    MR::Polyline3 trimline = std::move( *maybeTrimlineExported );
    if ( trimline.points.empty() )
    {
        Logs::error( "Failed to build polyline for aligner; {}", stageAndJawStr );
        return std::nullopt;
    }

    const bool doCheckTrimlineDir =
        MLHelpers::getConfig<bool, "technical.Trimline.checkTrimlineDirectionWhenGeneratingAligner">();
    if ( doCheckTrimlineDir )
    {
        correctTrimlineDirectionAsMakeAligner(
            modelMeshForAligner, initPrintableModel->getRegions().crowns, trimline, false, alignerParams.initialOffset,
            alignerParams.voxelSize );
    }

    Logs::debug(
        "Voxel size for aligner generation: {}, initial offset: {}, base thickness: {}, offset from mesh: {}, extra posterior thickness: {}",
        alignerParams.voxelSize, alignerParams.initialOffset, alignerParams.thickness, alignerParams.offsetFromMesh,
        alignerParams.extraPosteriorThickness );

    DentalGeneration::GenerateAlignerParams generateAlignerParams{
        .voxelSize = alignerParams.voxelSize,
        .initialOffset = alignerParams.initialOffset,
        .baseThickness = alignerParams.thickness,
        .offsetFromMesh = alignerParams.offsetFromMesh };

    if ( alignerParams.extraPosteriorThickness > 0 )
    {
        if ( auto maybeVerts =
                 findPosteriorVerts( modelMeshForAligner, initPrintableModel->getRegions().crowns ) ) // !!
        {
            generateAlignerParams.interpolationDist = alignerParams.extraPosteriorThickness;
            generateAlignerParams.regions.emplace_back(
                std::move( *maybeVerts ), alignerParams.extraPosteriorThickness );
        }
        else
        {
            Logs::error( "Failed to create posterior vertices set, no posterior, {}", stageAndJawStr );
            return std::nullopt;
        }
    }

    generateAlignerParams.cb = progressCallback;

    auto maybeAlignerMesh = DentalGeneration::generateAligner( modelMeshForAligner, trimline, generateAlignerParams );
    if ( !maybeAlignerMesh )
    {
        Logs::error( "Failed to create aligner: {}, {}", maybeAlignerMesh.error(), stageAndJawStr );
        return std::nullopt;
    }

    MR::Mesh alignerMesh = std::move( *maybeAlignerMesh );
    const MR::VertBitSet& alignerVerts = alignerMesh.topology.getValidVerts();
    const float thresholdDist = 0.33f * alignerParams.thickness;
    const float thresholdDistSq = MR::sqr( thresholdDist );

    MR::VertBitSet innerVerts( alignerVerts.size(), false );
    MR::BitSetParallelFor(
        alignerVerts,
        [&]( const MR::VertId v )
        {
            bool ok = modelMeshForAligner.projectPoint( alignerMesh.points[v], thresholdDistSq ).valid();
            innerVerts.set( v, ok );
        } );

    MR::FaceBitSet innerFaces = MR::getIncidentFaces( alignerMesh.topology, innerVerts );
    MR::expand( alignerMesh.topology, innerFaces, 3 );
    GeometryUtils::floodFillHolesExceptLargestInsideRegion( alignerMesh, innerFaces );
    MR::shrink( alignerMesh.topology, innerFaces, 3 );

    return DataModel::AlignerGeometry{
        .mesh = std::move( alignerMesh ), .xf = initPrintableModel->xf(), .inner = std::move( innerFaces ) };
}

} // namespace CaseExport
