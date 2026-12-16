#include "PrintableModelUtils.h"

#include "AttachmentFitCorrection.h"
#include "CaseExport.h"
#include "CutRootsByGingiva.h"
#include "DentalBoolean.h"
#include "DentalUtils.h"
#include "GingivaData.h"
#include "RealGingiva/GingivaDeformers.h"
#include "TrimlineDentalUtils.h"

#include "DataModel/Attachment.h"
#include "DataModel/AttachmentShape.h"
#include "DataModel/PrintableModel.h"
#include "DataModel/RealGingiva.h"
#include "DataModel/TemplatePlaceholders.h"

#include "Geometry/DentalMeshGeometryUtils.h"
#include "Geometry/FixSelfIntersections.h"
#include "Geometry/GeometryDumper.h"
#include "Geometry/MeshFixingUtils.h"
#include "Geometry/MeshGeometryUtils.h"
#include "Geometry/PartialOffsetHealing.h"
#include "Geometry/PlanarContours.h"
#include "Geometry/VectorUtils.h"

#include "Utils/StringUtils.h"

#include "MRMesh/MR2to3.h"
#include "MRMesh/MRBestFit.h"
#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRCube.h"
#include "MRMesh/MREdgePaths.h"
#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRFillContours2D.h"
#include "MRMesh/MRFixSelfIntersections.h"
#include "MRMesh/MRMeshBoolean.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshDecimate.h"
#include "MRMesh/MRMeshFillHole.h"
#include "MRMesh/MRMeshFixer.h"
#include "MRMesh/MRMeshIntersect.h"
#include "MRMesh/MRMeshSubdivide.h"
#include "MRMesh/MRMeshTrimWithPlane.h"
#include "MRMesh/MRPartMappingAdapters.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRSymbolMesh/MRAlignTextToMesh.h"
#include "MRVoxels/MRFillingSurface.h"
#include "MRVoxels/MROffset.h"

#include <tbb/parallel_for_each.h>

namespace
{

// Maximum |dot(facialDir, occlusalDir)| accepted as orthogonal for a GingivaBasis. Above this value
// the basis is considered tilted/skewed and the consumer either orthogonalizes or warns about a
// missing source-side orthogonalization in generateFakeGingivaMesh.
constexpr float kFacialOcclusalOrthogonalityTolerance = 1e-4f;

std::string makeLabelOnGingivaText(
    const StageAndJaw& stageAndJaw, const CaseExport::LabelOnGingivaParams& labelOnGingivaParams )
{
    auto placeholdersMap = DataModel::templatePlaceholders( stageAndJaw );
    // the label on the gingiva always wrote the stages with two digits
    placeholdersMap["Stage"] = fmt::format( "{:02}", stageAndJaw.stageIndex );
    placeholdersMap["MaxStage"] = fmt::format( "{:02}", DataModel::StageController::instance().getFinal().index );

    return Utils::Strings::replacePlaceholders( labelOnGingivaParams.text, placeholdersMap );
}

// localFacial x localOcclusal is the patient's right, since localOcclusal points up for both jaws
MR::Vector3f computeLabelOnGingivaSideDir(
    const MR::Vector3f& localFacial, const MR::Vector3f& localOcclusal, const CaseExport::LabelOnGingivaSide side )
{
    const MR::Vector3f rightSideDir = MR::cross( localFacial, localOcclusal );
    return side == CaseExport::LabelOnGingivaSide::Left ? -rightSideDir : rightSideDir;
}

bool isLabelOnGingivaUpsideDown(
    const JawType jawType, const CaseExport::LabelOnUpperGingivaOrientation upperOrientation )
{
    return jawType == JawType::Upper && upperOrientation == CaseExport::LabelOnUpperGingivaOrientation::UpsideDown;
}

// teeth must not be empty
DentalContainer<std::shared_ptr<DataModel::Tooth>>::ConstIterator findLabelOnGingivaAnchorTooth(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const JawType jawType,
    const CaseExport::LabelOnGingivaSide side )
{
    // tooth indices run from 18 to 28 on the upper jaw and from 38 to 48 on the lower one
    const bool anchorHasFirstIndex = ( jawType == JawType::Upper ) == ( side == CaseExport::LabelOnGingivaSide::Right );
    return anchorHasFirstIndex ? teeth.range().begin() : teeth.rangeReversed().begin();
}

struct PrintableModelResult
{
    MR::Mesh mesh;
    DataModel::PrintableModelRegions regions;
};

float sGetTrimlineBackSidePointVerticalShift()
{
    const float backSidePointVerticalShift =
        MLHelpers::getConfig<float, "technical.Export.TrimlineOptions.BackSidePointVerticalShift">();
    return backSidePointVerticalShift;
}

bool sAddAttachmentsToPrintableModel()
{
    return MLHelpers::getConfig<bool, "technical.Export.AddAttachmentsToPrintableModel">();
}

float sCrownRegionTransferMaxDistance()
{
    return MLHelpers::getConfig<float, "technical.Export.CrownRegionTransferMaxDistance">();
}

float sCrownRegionApicalExpansion()
{
    return MLHelpers::getConfig<float, "technical.Export.CrownRegionApicalExpansion">();
}

float sMinComponentArea()
{
    return MLHelpers::getConfig<float, "technical.Export.MinComponentArea">();
}

// an open or crumpled component has a volume of no sign, so only a closed one is taken for a void when negative
bool isInsideOut( const MR::Mesh& mesh, const MR::FaceBitSet& component )
{
    return MR::getBoundaryVerts( mesh.topology, &component ).none() && mesh.volume( &component ) < 0;
}

MR::FaceBitSet findSmallLooseComponents( const MR::Mesh& mesh, const MR::FaceBitSet& largest, const float minArea )
{
    return mesh.topology.getValidFaces() - MR::MeshComponents::getLargeByAreaComponents( mesh, minArea, nullptr ) -
        largest;
}

// on the export, not the zero stage: a case's saved data is not changed without a new format version
void dropLooseGingivaPieces( DataModel::GingivaResult& gingiva, const StageAndJaw& stageAndJaw )
{
    const float minArea = sMinComponentArea();
    if ( minArea <= 0.f )
        return;
    const MR::FaceBitSet looseFaces =
        findSmallLooseComponents( gingiva.mesh, MR::MeshComponents::getLargestComponent( gingiva.mesh ), minArea );
    if ( looseFaces.none() )
        return;
    gingiva.mesh.deleteFaces( looseFaces );
    gingiva.regions.dropDeletedFaces( gingiva.mesh.topology );
    Logs::info(
        "Raw export gingiva of stage {} {}: {} faces dropped in loose pieces smaller than {} mm^2",
        stageAndJaw.stageIndex, toString( stageAndJaw.jawType ), looseFaces.count(), minArea );
}

// the union of crowns that touch leaves slivers closed on themselves, and a root may close a void against the gingiva
void dropDebris( MR::Mesh& mesh, DataModel::PrintableModelRegions& regions )
{
    const float minArea = sMinComponentArea();
    if ( minArea <= 0.f )
        return;
    const MR::FaceBitSet largest = MR::MeshComponents::getLargestComponent( mesh );
    MR::FaceBitSet debris = findSmallLooseComponents( mesh, largest, minArea );
    for ( const MR::FaceBitSet& component : MR::MeshComponents::getAllComponents( mesh ) )
        if ( !component.intersects( largest ) && isInsideOut( mesh, component ) )
            debris |= component;
    if ( debris.none() )
        return;
    mesh.deleteFaces( debris );
    regions.update( [&debris]( MR::FaceBitSet& region ) { region -= debris; } );
    Logs::info(
        "generatePrintableModel: {} faces dropped in components smaller than {} mm^2 or inside out", debris.count(),
        minArea );
}

// faces farther than maxDist from the source mesh are left out: they are new geometry, not a moved region
MR::FaceBitSet transferFaceRegionByProjection(
    const MR::Mesh& targetMesh, const MR::Mesh& sourceMesh, const MR::FaceBitSet& sourceRegion, const float maxDist )
{
    MR::FaceBitSet transferredRegion( targetMesh.topology.faceSize(), false );
    const float maxDistSq = maxDist * maxDist;
    sourceMesh.getAABBTree();
    MR::BitSetParallelFor(
        targetMesh.topology.getValidFaces(),
        [&]( const MR::FaceId f )
        {
            const auto proj = sourceMesh.projectPoint( targetMesh.triCenter( f ), maxDistSq );
            if ( proj && sourceRegion.test( proj.proj.face ) )
                transferredRegion.set( f );
        } );
    return transferredRegion;
}

// Crown region taken before the steps that reindex faces, to re-derive it on the prepared tooth mesh.
class CrownRegionSnapshot
{
public:
    CrownRegionSnapshot( const std::optional<MR::FaceBitSet>& crownFaces, const MR::Mesh& toothMesh )
    {
        if ( !crownFaces || crownFaces->none() )
            return;
        mesh_ = toothMesh;
        faces_ = *crownFaces;
    }

    [[nodiscard]] std::optional<MR::FaceBitSet> transferTo( const MR::Mesh& preparedToothMesh ) const
    {
        if ( !mesh_ )
            return {};

        MR::FaceBitSet transferredFaces =
            transferFaceRegionByProjection( preparedToothMesh, *mesh_, faces_, sCrownRegionTransferMaxDistance() );
        Logs::debug(
            "Crown region transferred onto the prepared tooth: {} of {} faces, {} in the source",
            transferredFaces.count(), preparedToothMesh.topology.numValidFaces(), faces_.count() );

        // an empty transfer silently falls back to "the whole tooth is a crown", i.e. to the roots being tooth again
        if ( transferredFaces.none() )
        {
            Logs::warn(
                "Crown region is lost on the prepared tooth: {} source faces did not project within {} mm",
                faces_.count(), sCrownRegionTransferMaxDistance() );
        }
        return transferredFaces;
    }
private:
    std::optional<MR::Mesh> mesh_;
    MR::FaceBitSet faces_;
};

struct LabelResult
{
    MR::Mesh mesh;
    MR::Vector3f normal; // perpendicular to the surface for label
};

MR::Expected<LabelResult> makeAlignedTextMeshForLabelOnGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const MR::Mesh& modelMesh,
    const MR::FaceBitSet& /*bottomFaces*/, const StageAndJaw& stageAndJaw, const MR::AffineXf3f& toModelMeshXf,
    const CaseExport::LabelOnGingivaParams& labelOnGingivaParams, const DataModel::GingivaBasis& gingivaBasis )
{
    std::string errorStr = fmt::format(
        "Failed to create aligned label for model; case: {}, stage: {}, jawType: {}, error: ",
        DataModel::Case::instance().getCaseName(), stageAndJaw.stageIndex, toString( stageAndJaw.jawType ) );

    const CaseExport::AlignedLabelParams& labelParams = labelOnGingivaParams.alignedLabelParams;
    // Height asked for is a most: tried first, then lower ones of config; without it, first of config that fits
    const std::optional<float> exactHeight = labelOnGingivaParams.exactHeight();
    std::vector<float> fontHeights;
    if ( exactHeight )
    {
        fontHeights.push_back( *exactHeight );
        std::ranges::copy_if(
            labelParams.fontHeights, std::back_inserter( fontHeights ),
            [&]( const float height ) { return height < *exactHeight; } );
    }
    else
        fontHeights = labelParams.fontHeights;
    if ( fontHeights.empty() )
    {
        errorStr += "No font height set in config";
        Logs::error( "{}", errorStr );
        return MR::unexpected( errorStr );
    }

    // gingivaBasis.basePoint is now accurately placed on the physical bottom plane by placeBasisOriginOnCuttingPlane,
    // so we reconstruct the plane from the basis instead of recomputing it from bottomFaces.
    const MR::Plane3f bottomPlane = MR::Plane3f::fromDirAndPt( -gingivaBasis.occlusalDir, gingivaBasis.basePoint );

    // we want the label to be from the same side for both jaws (with "up" direction equal to the lower-occlusal)
    const MR::Vector3f occlusal = gingivaBasis.occlusalDir;
    const MR::Vector3f localOcclusal = ( stageAndJaw.jawType == JawType::Upper )
        ? -occlusal
        : occlusal; // localOcclusal points globally UP for both jaws
    const MR::Vector3f localFacial =
        VectorUtils::normalComponentOfTo( gingivaBasis.facialDir, localOcclusal ).normalized();
    const MR::Vector3f sideDir = computeLabelOnGingivaSideDir( localFacial, localOcclusal, labelOnGingivaParams.side );
    const bool isOnLeftSide = labelOnGingivaParams.side == CaseExport::LabelOnGingivaSide::Left;

    const std::string labelText = makeLabelOnGingivaText( stageAndJaw, labelOnGingivaParams );

    MR::TextMeshAlignParams textParams;
    textParams.text = labelText;
    textParams.pathToFontFile = labelOnGingivaParams.fontFile;
    // read from the left side the text runs backwards, so it ends at the anchor tooth to stay along the arch
    const MR::Vector2f standardPivotPoint = {
        static_cast<float>( isOnLeftSide ), static_cast<float>( stageAndJaw.jawType != JawType::Lower ) };
    const MR::Vector3f standardDirection = isOnLeftSide ? -localFacial : localFacial;
    // the text's up axis follows its direction, so the reversed direction and the opposite pivot keep it in place
    const bool isUpsideDown = isLabelOnGingivaUpsideDown( stageAndJaw.jawType, labelOnGingivaParams.upperOrientation );
    textParams.pivotPoint = isUpsideDown ? MR::Vector2f( 1.0f, 1.0f ) - standardPivotPoint : standardPivotPoint;
    textParams.direction = isUpsideDown ? -standardDirection : standardDirection;
    textParams.textMaximumMovement = labelParams.textMaximumMovement;

    // EK: it would be perfect to calculate average normal of the printable model region
    // that is intersected by the text mesh, but we use MR::alignTextToMesh
    const MR::Vector3f textNormal = ( sideDir + localFacial * labelParams.facialTextNormalFactor ).normalized();
    textParams.textNormal = &textNormal;

    {
        const auto teeth =
            CaseExport::getTeethPresentedForExport( jawPair, stageAndJaw.stageIndex, stageAndJaw.jawType );
        if ( teeth.empty() )
        {
            errorStr += "there is no teeth on jaw";
            Logs::error( "{}", errorStr );
            return MR::unexpected( errorStr );
        }

        const auto toothIt = findLabelOnGingivaAnchorTooth( teeth, stageAndJaw.jawType, labelOnGingivaParams.side );

        // use local transform of tooth on stage and convert tooth mesh to printable model coordinate system
        const MR::AffineXf3f toothToJawXf =
            toModelMeshXf * DataModel::calcToothStageTransform( toothIt.value(), stageAndJaw.stageIndex );

        const MR::Vector3f toothCenter = toothToJawXf( toothIt.value()->getOrigin() );

        const MR::Vector3f projectedToothCenter = bottomPlane.project( toothCenter );
        const MR::Vector3f sideRayPoint = projectedToothCenter -
            bottomPlane.n * labelOnGingivaParams.textDistanceFromBottom +
            sideDir * modelMesh.getBoundingBox().diagonal();

        const auto sideRayRes = MR::rayMeshIntersect( modelMesh, MR::Line3f( sideRayPoint, -sideDir ) );
        if ( !sideRayRes )
        {
            errorStr += "failed to find side point on printable model; toothID: " + toString( toothIt.id() );
            Logs::error( "{}", errorStr );
            return MR::unexpected( errorStr );
        }

        textParams.startPoint = sideRayRes.mtp( modelMesh.topology );
    }

    size_t fontHeightIndex = 0;
    MR::Expected<MR::Mesh> maybeAlignedMesh = MR::unexpected( "Not processed" );
    while ( !maybeAlignedMesh && ( fontHeightIndex < fontHeights.size() ) )
    {
        textParams.fontHeight = fontHeights[fontHeightIndex++];
        maybeAlignedMesh = MR::alignTextToMesh( modelMesh, textParams );
        if ( !maybeAlignedMesh )
        {
            std::string infoMessage = errorStr;
            infoMessage += "Font height " + std::to_string( textParams.fontHeight );
            infoMessage += " leads to error: ";
            infoMessage += maybeAlignedMesh.error();
            Logs::info( "{}", infoMessage );
        }
    }

    if ( !maybeAlignedMesh )
    {
        errorStr += maybeAlignedMesh.error();
        Logs::error( "{}", errorStr );
        return MR::unexpected( errorStr );
    }
    if ( exactHeight && textParams.fontHeight < *exactHeight )
        Logs::info(
            "Label on gingiva: text fits at {:.2f} mm, not at {:.2f} mm asked for", textParams.fontHeight,
            *exactHeight );

    Logs::debug(
        "Added an aligned label on model: '{}'",
        DataModel::templateTextForLog( labelOnGingivaParams.text, labelText ) );

    LabelResult res;
    res.mesh = std::move( *maybeAlignedMesh );
    res.normal = textNormal;
    return res;
}

MR::Expected<LabelResult> makeTextMeshOnBaseForLabelOnGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const MR::Mesh& modelMesh,
    const MR::FaceBitSet& /*bottomFaces*/, const StageAndJaw& stageAndJaw, const MR::AffineXf3f& toMeshXf,
    const CaseExport::LabelOnGingivaParams& labelOnGingivaParams, const DataModel::GingivaBasis& gingivaBasis )
{
    std::string error = fmt::format(
        "Failed to create label on base for model; case: {}, stage: {}, jawType: {}, error: ",
        DataModel::Case::instance().getCaseName(), stageAndJaw.stageIndex, toString( stageAndJaw.jawType ) );

    const auto& labelParams = labelOnGingivaParams.labelOnBaseParams;
    const std::optional<float> exactHeight = labelOnGingivaParams.exactHeight();

    Logs::debug( "AlignedText - Jaw: {}", toString( stageAndJaw.jawType ) );
    Logs::debug(
        "gingivaBasis.occlusal: {}, {}, {}", gingivaBasis.occlusalDir.x, gingivaBasis.occlusalDir.y,
        gingivaBasis.occlusalDir.z );
    // gingivaBasis.basePoint is now accurately placed on the physical bottom plane by placeBasisOriginOnCuttingPlane,
    // so we reconstruct the plane from the basis instead of recomputing it from bottomFaces.
    const MR::Plane3f bottomPlane = MR::Plane3f::fromDirAndPt( -gingivaBasis.occlusalDir, gingivaBasis.basePoint );

    const MR::Vector3f occlusal = gingivaBasis.occlusalDir;
    const MR::Vector3f localOcclusal = ( stageAndJaw.jawType == JawType::Upper ) ? -occlusal : occlusal;
    const MR::Vector3f facial = VectorUtils::normalComponentOfTo( gingivaBasis.facialDir, localOcclusal ).normalized();
    const MR::Vector3f sideDir = computeLabelOnGingivaSideDir( facial, localOcclusal, labelOnGingivaParams.side );

    const std::string labelText = makeLabelOnGingivaText( stageAndJaw, labelOnGingivaParams );

    MR::Mesh textMesh;
    {
        MR::SymbolMeshParams symbolParams;
        symbolParams.text = labelText;
        symbolParams.pathToFontFile = labelOnGingivaParams.fontFile;

        auto maybeTextMesh = MR::createSymbolsMesh( symbolParams );
        if ( !maybeTextMesh )
        {
            error += maybeTextMesh.error();
            Logs::error( "{}", error );
            return MR::unexpected( error );
        }
        textMesh = std::move( *maybeTextMesh );
    }

    { // scale text
        const MR::Box3f textBoundingBox = textMesh.computeBoundingBox();
        const MR::Vector3f textBoundingBoxSize = textBoundingBox.size();

        float scaleX = 1.0f;
        float scaleY = 1.0f;
        float scaleZ = ( labelParams.textAboveBoxHeight + labelParams.textToBoxIntersection ) / textBoundingBoxSize.z;

        // Height asked for is scaled to, up or down, length always bounding it; otherwise text only comes down to
        // MaxTextHeight. MaxTextLength holds either way; text of no width or height is not scaled by it
        if ( ( exactHeight && textBoundingBoxSize.x > 0.f ) || textBoundingBoxSize.x > labelParams.maxTextLength )
        {
            scaleX = labelParams.maxTextLength / textBoundingBoxSize.x;
        }
        if ( exactHeight && textBoundingBoxSize.y > 0.f )
        {
            scaleY = *exactHeight / textBoundingBoxSize.y;
        }
        else if ( textBoundingBoxSize.y > labelParams.maxTextHeight )
        {
            scaleY = labelParams.maxTextHeight / textBoundingBoxSize.y;
        }
        const float scaleXY = std::min( scaleX, scaleY );
        if ( exactHeight && scaleX < scaleY )
        {
            Logs::info(
                "Label on base: text kept within MaxTextLength {} mm is {:.2f} mm tall, not {:.2f} mm asked for",
                labelParams.maxTextLength, textBoundingBoxSize.y * scaleXY, *exactHeight );
        }
        textMesh.transform( MR::AffineXf3f::linear( MR::Matrix3f::scale( scaleXY, scaleXY, scaleZ ) ) );
    }

    { // add box to text
        const MR::Box3f textBoundingBox = textMesh.computeBoundingBox();
        const MR::Vector3f textBoundingBoxSize = textBoundingBox.size();
        MR::Mesh textBaseMesh = MR::makeCube(
            MR::Vector3f{
                textBoundingBoxSize.x + labelParams.textBoxBorder * 2.0f,
                textBoundingBoxSize.y + labelParams.textBoxBorder * 2.0f,
                labelParams.boxDepth + labelParams.textToBoxIntersection },
            textBoundingBox.min -
                MR::Vector3f{ labelParams.textBoxBorder, labelParams.textBoxBorder, labelParams.boxDepth } );

        // TODO: subdivide textBaseMesh before
        auto boolRes = MR::boolean( textMesh, textBaseMesh, MR::BooleanOperation::Union );
        if ( !boolRes )
        {
            error += boolRes.errorString;
            Logs::error( "{}", error );
            return MR::unexpected( error );
        }

        textMesh = std::move( boolRes.mesh );

        // place label in center of coords
        textMesh.transform(
            MR::AffineXf3f::translation(
                { -textBoundingBoxSize.x * 0.5f, -textBoundingBoxSize.y * 0.5f,
                  labelParams.boxAboveGingivaHeight - labelParams.textToBoxIntersection + textBoundingBoxSize.z } ) );
    }

    const auto teeth = CaseExport::getTeethPresentedForExport( jawPair, stageAndJaw.stageIndex, stageAndJaw.jawType );
    if ( teeth.empty() )
    {
        error += "there is no teeth on jaw";
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    const auto toothIt = findLabelOnGingivaAnchorTooth( teeth, stageAndJaw.jawType, labelOnGingivaParams.side );

    // transform tooth mesh to model coordinate system (get tooth transform on stage in local coordinates - not global
    // !!!)
    const MR::AffineXf3f toothToJawXf =
        toMeshXf * DataModel::calcToothStageTransform( toothIt.value(), stageAndJaw.stageIndex );

    const MR::Vector3f toothCenter = toothToJawXf( toothIt.value()->getOrigin() );

    // point on gingiva for center of label search
    const MR::Box3f labelBoundingBox = textMesh.computeBoundingBox();
    const MR::Vector3f labelBoundingBoxSize = labelBoundingBox.size();

    constexpr int cPointsToCheckCount = 10;

    // TODO: calculate honestly the intersection bitset between gingiva and text-mesh to get the normal
    MR::Vector3f avgFaceNormal;
    std::vector<MR::Vector3f> pointsToCheck; // are needed only to calculate an average surface normal
    pointsToCheck.reserve( cPointsToCheckCount );

    for ( int i = 0; i < cPointsToCheckCount; ++i )
    {
        constexpr float sideRayExtraShift = 20.f; // we just need to guarantee the intersection with the model

        const float ratio = (float)i / (float)( cPointsToCheckCount - 1 );
        const MR::Vector3f sideRayPoint = bottomPlane.project( toothCenter ) +
            sideDir * modelMesh.getBoundingBox().diagonal() -
            bottomPlane.n * ( labelOnGingivaParams.textDistanceFromBottom + labelBoundingBoxSize.y * ratio ) +
            facial * labelBoundingBoxSize.x * ratio + sideRayExtraShift * sideDir;

        if ( auto sideRayRes = MR::rayMeshIntersect( modelMesh, MR::Line3f( sideRayPoint, -sideDir ) ) )
        {
            pointsToCheck.emplace_back( std::move( sideRayRes.proj.point ) );
            avgFaceNormal += modelMesh.normal( sideRayRes.mtp( modelMesh.topology ) );
        }
        else
        {
            // EK: possibly if there are not so many molars so not so much space with triangles with similar normals
            Logs::error( "Failed to find side point on gingiva #{}", i );
        }
    }

    if ( pointsToCheck.empty() )
    {
        error += "no valid points for based-label-on-gingiva defined";
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    Logs::debug(
        "makeTextMeshOnBaseForLabelOnGingiva(): amount of points to check: {} out of {}", pointsToCheck.size(),
        cPointsToCheckCount );

    avgFaceNormal /= (float)cPointsToCheckCount;

    float maxProjection = std::numeric_limits<float>::lowest();
    for ( const MR::Vector3f& pt : pointsToCheck )
        if ( const float dot = MR::dot( pt, avgFaceNormal ); dot > maxProjection )
            maxProjection = dot;

    const MR::Vector3f sideRayPoint = bottomPlane.project( toothCenter ) +
        sideDir * modelMesh.getBoundingBox().diagonal() -
        bottomPlane.n * ( labelOnGingivaParams.textDistanceFromBottom + labelBoundingBoxSize.y * 0.5f ) +
        facial * labelBoundingBoxSize.x * 0.5f;

    auto sideRayRes = MR::rayMeshIntersect( modelMesh, MR::Line3f( sideRayPoint, -sideDir ) );
    if ( !sideRayRes )
    {
        error += "failed to find side point on gingiva";
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    // to shift the label base a little bit out of the printable model
    const float diff = maxProjection - MR::dot( avgFaceNormal, sideRayRes.proj.point );

    // place label on the printable model
    const MR::Matrix3f zRotMatrix = MR::Matrix3f::rotation( MR::Vector3f::plusZ(), avgFaceNormal );
    const MR::Vector3f yNewVec = occlusal - avgFaceNormal * MR::dot( occlusal, avgFaceNormal );
    const MR::Vector3f yNewRefVec = zRotMatrix * MR::Vector3f::plusY();
    const MR::Matrix3f labelRotMatrix = MR::Matrix3f::rotation( yNewRefVec, yNewVec ) * zRotMatrix;
    const MR::Vector3f labelTranslation = sideRayRes.proj.point + diff * avgFaceNormal;
    const MR::AffineXf3f labelXf{ labelRotMatrix, labelTranslation };

    Logs::debug(
        "Added a label on base on model: '{}'", DataModel::templateTextForLog( labelOnGingivaParams.text, labelText ) );

    // turned about its own box, which is not centred at the origin: the glyphs start off zero and descend below it
    if ( isLabelOnGingivaUpsideDown( stageAndJaw.jawType, labelOnGingivaParams.upperOrientation ) )
        textMesh.transform(
            MR::AffineXf3f::xfAround(
                MR::Matrix3f::rotation( MR::Vector3f::plusZ(), MR::PI_F ), labelBoundingBox.center() ) );
    textMesh.transform( labelXf );

    LabelResult res;
    res.mesh = std::move( textMesh );
    res.normal = labelXf.A.col( 2 );
    return res;
}

MR::Expected<LabelResult> makeTextMeshOnTooth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw, const MR::AffineXf3f& toMeshXf,
    const std::vector<std::shared_ptr<DataModel::Tooth>>& teethToCheck,
    const CaseExport::LabelOnToothParams& labelOnToothParams )
{
    std::string error = fmt::format(
        "Failed to create tooth label for model; case: {}, stage: {}, jawType: {}, error: ",
        DataModel::Case::instance().getCaseName(), stageAndJaw.stageIndex, toString( stageAndJaw.jawType ) );

    enum class ToothSide
    {
        Buccal,
        Lingual
    };

    std::vector<ToothSide> sidesToCheck;
    if ( labelOnToothParams.allowLingualSide && labelOnToothParams.checkLingualSideFirst )
    {
        sidesToCheck.push_back( ToothSide::Lingual );
        if ( labelOnToothParams.allowBuccalSide )
            sidesToCheck.push_back( ToothSide::Buccal );
    }
    else // check buccal first
    {
        if ( labelOnToothParams.allowBuccalSide )
            sidesToCheck.push_back( ToothSide::Buccal );
        if ( labelOnToothParams.allowLingualSide )
            sidesToCheck.push_back( ToothSide::Lingual );
    }

    if ( sidesToCheck.empty() )
    {
        error += "Empty sides (buccal/lingual) to check.";
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    struct LabelData
    {
        std::shared_ptr<DataModel::Tooth> tooth;
        MR::FaceBitSet region;
        float height = 0;
        ToothSide toothSide = ToothSide::Buccal;
    };

    std::vector<LabelData> labelsData;

    for ( const auto& tooth : teethToCheck )
    {
        Logs::debug( "Check tooth to add label: {}", toString( tooth->getToothID() ) );

        const auto& maybeCrownFaces = tooth->getCrownFaces();
        if ( !maybeCrownFaces )
        {
            error += "No crown faces.";
            Logs::error( "{}", error );
            continue;
        }

        for ( const ToothSide toothSide : sidesToCheck )
        {
            Logs::debug( "Check tooth side to add label: {}", magic_enum::enum_name( toothSide ) );

            LabelData labelData;
            labelData.toothSide = toothSide;
            labelData.tooth = tooth;

            const MR::Mesh& toothMesh = *tooth->meshPtr();

            MR::Vector3f labelDirection = tooth->getBuccalDirection();
            if ( toothSide == ToothSide::Lingual )
                labelDirection *= -1;

            const MR::Vector3f& toothOcclusal = tooth->getOcclusalDirection();

            const MR::MeshPart crownPart( toothMesh, &*maybeCrownFaces );
            MR::Mesh crownMesh;
            crownMesh.addMeshPart( crownPart );

            const MR::Vector3f crownCenter = crownMesh.findCenterFromBBox();

            MR::FaceBitSet labelRegion = *maybeCrownFaces; // init
            Logs::debug( "Init label region faces count: {}", labelRegion.count() );

            const MR::Plane3f planeToCutOppositeSide = MR::Plane3f::fromDirAndPt( labelDirection, crownCenter );
            labelRegion &= GeometryUtils::getFacesAbovePlane( toothMesh, planeToCutOppositeSide );
            Logs::debug( "Label region after cut opposite faces count: {}", labelRegion.count() );

            {
                MR::FaceBitSet occlusalRegion =
                    DentalUtils::getToothOcclusalRegion( tooth, labelOnToothParams.cosThresholdToGetOcclusalRegion );
                GeometryUtils::expandShrinkWithIntermediateFloodFillHoles( toothMesh, occlusalRegion, 5, 3 );

                Logs::debug( "Tooth occlusal region faces count: {}", occlusalRegion.count() );
                labelRegion -= occlusalRegion; // TODO: get occlusal region from occlusogram would be the best
            }

            {
                MR::FaceBitSet mesialRegion =
                    DentalUtils::getToothMesialRegion( tooth, labelOnToothParams.cosThresholdToGetMesialRegion );
                GeometryUtils::expandShrinkWithIntermediateFloodFillHoles( toothMesh, mesialRegion, 5, 2 );

                Logs::debug( "Tooth mesial region faces count: {}", mesialRegion.count() );
                labelRegion -= mesialRegion;
            }

            {
                MR::FaceBitSet distalRegion =
                    DentalUtils::getToothDistalRegion( tooth, labelOnToothParams.cosThresholdToGetBuccalRegion );
                GeometryUtils::expandShrinkWithIntermediateFloodFillHoles( toothMesh, distalRegion, 5, 2 );

                Logs::debug( "Tooth distal region faces count: {}", distalRegion.count() );
                labelRegion -= distalRegion;
            }

            if ( labelRegion.none() )
            {
                error += fmt::format(
                    "Empty label region for tooth: {}, side: {}.", toString( tooth->getToothID() ),
                    magic_enum::enum_name( toothSide ) );
                Logs::error( "{}", error );
                continue;
            }

            // to guarantee a single component
            labelRegion = GeometryUtils::getLargestPartByArea( toothMesh, labelRegion );
            GeometryUtils::expandShrinkWithIntermediateFloodFillHoles( toothMesh, labelRegion, 3, 3 );
            Logs::debug( "Final label region faces count: {}", labelRegion.count() );

            const MR::MeshPart finalLabelRegionPart( toothMesh, &labelRegion );

            {
                const MR::Vector3f& writingDir = ( labelData.toothSide == ToothSide::Buccal )
                    ? tooth->getMesialDirection()
                    : -tooth->getMesialDirection();

                const MR::Vector3f labelRegionCenter =
                    GeometryUtils::getMeshPartCenter( finalLabelRegionPart, GeometryUtils::MeshCenterType::Points );

                const MR::Plane3f plane = MR::Plane3f::fromDirAndPt( writingDir, labelRegionCenter );

                MR::Mesh labelRegionMesh;
                labelRegionMesh.addMeshPart( finalLabelRegionPart );

                const MR::EdgeLoops labelRegionEdgePaths = MR::findRightBoundary( labelRegionMesh.topology );
                if ( labelRegionEdgePaths.empty() )
                {
                    // weird
                    std::string localError =
                        fmt::format( "Empty label region boundary for {}.", magic_enum::enum_name( toothSide ) );
                    Logs::error( "{}", localError );
                    continue;
                }

                MR::SurfacePath outPathPlaneIntersections;
                const MR::EdgeLoop labelRegionEdgePath = labelRegionEdgePaths.front();
                const int intersectCount = MR::getPathPlaneIntersections(
                    labelRegionMesh, labelRegionEdgePath, plane, &outPathPlaneIntersections );

                if ( intersectCount < 2 )
                {
                    // weird
                    std::string localError = fmt::format(
                        "no plane and label region intersections for {}.", magic_enum::enum_name( toothSide ) );
                    Logs::error( "{}", localError );
                    continue;
                }

                std::vector<MR::Vector3f> points;
                points.reserve( intersectCount );
                for ( const MR::MeshEdgePoint mep : outPathPlaneIntersections )
                {
                    points.emplace_back( labelRegionMesh.edgePoint( mep ) );
                }

                const MR::Vector3f topPoint = VectorUtils::getTopPoint( points, toothOcclusal ).second;
                const MR::Vector3f bottomPoint = VectorUtils::getTopPoint( points, -toothOcclusal ).second;
                const float labelRegionHeight = ( topPoint - bottomPoint ).length();
                Logs::debug( "Calculated label region height: {}", labelRegionHeight );

                labelData.region = labelRegion;
                labelData.height = labelRegionHeight;
                labelsData.emplace_back( std::move( labelData ) );

                if ( labelOnToothParams.checkLingualSideFirst && ( toothSide == ToothSide::Lingual ) &&
                     labelOnToothParams.usePredefinedHeight &&
                     labelRegionHeight >= labelOnToothParams.predefinedHeight )
                {
                    // no need to check other ones, if lingual to check first and fits well for the predefined height
                    // value
                    break;
                }
            }
        }
    }

    if ( labelsData.empty() )
    {
        error += "Empty labels data.";
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    // --------------------------------------------------------------------------------------------

    const LabelData& labelData = *std::max_element(
        labelsData.begin(), labelsData.end(),
        []( const LabelData& a, const LabelData& b ) { return a.height < b.height; } );

    const auto& tooth = labelData.tooth;
    const MR::Mesh& toothMesh = *tooth->meshPtr();
    const MR::FaceBitSet& labelRegion = labelData.region;

    // height given is a most, as on gingiva: no taller than place found
    const float labelHeight = labelOnToothParams.usePredefinedHeight
        ? std::min( labelOnToothParams.predefinedHeight, labelData.height )
        : labelData.height;
    if ( labelOnToothParams.usePredefinedHeight && labelHeight < labelOnToothParams.predefinedHeight )
        Logs::info(
            "Label on tooth: place found is {:.2f} mm tall, not {:.2f} mm asked for", labelHeight,
            labelOnToothParams.predefinedHeight );

    Logs::info(
        "Selected tooth to place label: {}, side: {}, height: {}", toString( tooth->getToothID() ),
        magic_enum::enum_name( labelData.toothSide ), labelHeight );

    if ( labelHeight <= 0.1f )
    {
        error += "Label height is too small.";
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    const MR::MeshPart finalLabelRegionPart( toothMesh, &labelRegion );

    const auto placeholdersMap = DataModel::templatePlaceholders( stageAndJaw );

    MR::Mesh textMesh;
    {
        MR::SymbolMeshParams symbolParams;
        symbolParams.pathToFontFile = labelOnToothParams.fontFile;
        // symbols, not bytes: initials in Cyrillic are not cut in the middle of a letter
        symbolParams.text = Utils::Strings::utf8Head(
            Utils::Strings::replacePlaceholders( labelOnToothParams.text, placeholdersMap ),
            labelOnToothParams.maxSymbolsCount );

        auto maybeTextMesh = MR::createSymbolsMesh( symbolParams );
        if ( !maybeTextMesh )
        {
            error += maybeTextMesh.error();
            Logs::error( "{}", error );
            return MR::unexpected( error );
        }
        textMesh = std::move( *maybeTextMesh );
    }

    { // scale text
        const MR::Box3f textMeshBox = textMesh.computeBoundingBox();
        const MR::Vector3f textMeshSize = textMeshBox.size();

        const float cDefaultTextMeshLength = labelOnToothParams.symbolsMeshLength; // to provide decent penetration
        const float textMeshLength = cDefaultTextMeshLength + labelOnToothParams.extrusion;

        const float scaleY = labelHeight / textMeshSize.y;
        const float scaleXY = scaleY;
        const float scaleZ = textMeshLength / textMeshSize.z;

        textMesh.transform( MR::AffineXf3f::linear( MR::Matrix3f::scale( scaleXY, scaleXY, scaleZ ) ) );
    }

    const MR::Vector3f avgRegionNormal = GeometryUtils::getAverageSurfaceNormal( finalLabelRegionPart );
    const MR::Vector3f& writingDir =
        ( labelData.toothSide == ToothSide::Buccal ) ? tooth->getMesialDirection() : -tooth->getMesialDirection();

    { // label to tooth basis
        const MR::Vector3f& z = avgRegionNormal;
        const MR::Vector3f x = VectorUtils::normalComponentOfTo( writingDir, z );
        const MR::Vector3f y = MR::cross( z, x );

        const MR::Matrix3f labelRotMatrix = MR::Matrix3f::fromColumns( x, y, z );
        const MR::AffineXf3f labelRotXf = MR::AffineXf3f::linear( labelRotMatrix );
        textMesh.transform( labelRotXf );
    }

    MR::Vector3f labelRegionCenterProj;

    { // label to tooth translation
        const MR::Box3f textMeshBox = textMesh.computeBoundingBox();
        const MR::Vector3f labelRegionCenter =
            GeometryUtils::getMeshPartCenter( finalLabelRegionPart, GeometryUtils::MeshCenterType::Points );

        const MR::Line3f rayLine{ labelRegionCenter, avgRegionNormal };
        if ( auto rayRes = MR::rayMeshIntersect( finalLabelRegionPart, rayLine, -10.f ) )
        {
            labelRegionCenterProj = rayRes.proj.point;
            Logs::debug( "Valid makeTextMeshOnTooth::rayMeshIntersect" );
        }
        else if ( auto projRes = MR::findProjection( labelRegionCenter, finalLabelRegionPart ) )
        {
            labelRegionCenterProj = projRes.proj.point;
            Logs::warn( "Valid makeTextMeshOnTooth::findProjection" );
        }
        else // weird, fallback
        {
            labelRegionCenterProj = labelRegionCenter;
            Logs::error( "Neither rayMeshIntersect, nor findProjection worked for label on tooth" );
        }

        const MR::Vector3f labelCenterTranslationVec = labelRegionCenterProj - textMeshBox.center();
        const MR::AffineXf3f labelCenterTranslationXf = MR::AffineXf3f::translation( labelCenterTranslationVec );
        textMesh.transform( labelCenterTranslationXf );
    }

    MR::Mesh labelRegionMesh;
    labelRegionMesh.addMeshPart( finalLabelRegionPart );

    // label to region center bottom translation
    if ( labelOnToothParams.shiftToCrownBottom )
    {
        const MR::Plane3f plane = MR::Plane3f::fromDirAndPt( writingDir, labelRegionCenterProj );

        const MR::EdgeLoops labelRegionEdgePaths = MR::findRightBoundary( labelRegionMesh.topology );
        if ( labelRegionEdgePaths.empty() )
        {
            // weird
            error += "empty label region boundary.";
            Logs::error( "{}", error );
            return MR::unexpected( error );
        }

        MR::SurfacePath outPathPlaneIntersections;
        const MR::EdgeLoop labelRegionEdgePath = labelRegionEdgePaths.front();
        const int intersectCount =
            MR::getPathPlaneIntersections( labelRegionMesh, labelRegionEdgePath, plane, &outPathPlaneIntersections );

        if ( intersectCount < 2 )
        {
            // weird
            error += "no plane and label region intersections.";
            Logs::error( "{}", error );
            return MR::unexpected( error );
        }

        std::vector<MR::Vector3f> points;
        points.reserve( intersectCount );
        for ( const MR::MeshEdgePoint mep : outPathPlaneIntersections )
        {
            points.emplace_back( labelRegionMesh.edgePoint( mep ) );
        }

        const MR::Vector3f& toothOcclusal = tooth->getOcclusalDirection();
        const MR::Vector3f bottomPoint = VectorUtils::getTopPoint( points, -toothOcclusal ).second;
        const MR::Vector3f toBottomShiftVec = bottomPoint - textMesh.findCenterFromBBox();

        constexpr float eps = 0.1f; // tiny extra shift
        const MR::Vector3f upShiftVec = ( 0.5f * labelHeight + eps ) * toothOcclusal;
        const MR::AffineXf3f toBottomShiftXf = MR::AffineXf3f::translation( toBottomShiftVec + upShiftVec );
        textMesh.transform( toBottomShiftXf );
    }

    const MR::Vector3f& labelDirection = avgRegionNormal;

    { // translation to get valid extrusion
        MR::FaceBitSet intersectedRegion = MR::findCollidingTriangleBitsets( labelRegionMesh, textMesh ).first;
        GeometryUtils::expandShrinkWithIntermediateFloodFillHoles( labelRegionMesh, intersectedRegion, 3, 3 );

        const MR::Line3f labelDirLine( labelRegionCenterProj, labelDirection );
        const MR::Vector3f topTextMeshPoint = GeometryUtils::getTopPoint( labelDirection, textMesh );
        const MR::Vector3f topTextMeshPointProj = labelDirLine.project( topTextMeshPoint );

        const MR::Vector3f topLabelRegionPoint = GeometryUtils::getTopPoint( labelDirection, finalLabelRegionPart );
        const MR::Vector3f topLabelRegionPointProj = labelDirLine.project( topLabelRegionPoint );

        const MR::Vector3f shiftAlongLabelDirVec =
            ( topLabelRegionPointProj - topTextMeshPointProj ) + labelOnToothParams.extrusion * labelDirection;
        const MR::AffineXf3f shiftAlongLabelDirXf = MR::AffineXf3f::translation( shiftAlongLabelDirVec );
        textMesh.transform( shiftAlongLabelDirXf );
    }

    // label to model transformation
    // transform tooth mesh to model coordinate system (get tooth transform on stage in local coordinates - not
    // global !!!)
    const MR::AffineXf3f toothToJawXf =
        toMeshXf * DataModel::calcToothStageTransform( jawPair, tooth->getToothID(), stageAndJaw.stageIndex );
    textMesh.transform( toothToJawXf );

    LabelResult res;
    res.mesh = std::move( textMesh );
    res.normal = toothToJawXf.A * labelDirection;
    return res;
}

struct ThickenedMeshResult
{
    MR::Mesh mesh;
    MR::FaceBitSet inner;
    MR::FaceBitSet bottom;
};

// in grid periods; half a period along every axis gives the very same gyroid
constexpr std::array cGridPhaseShiftsInPeriods{ 0.f, 0.03f, 0.07f };

MR::Expected<MR::Mesh> fillWithGrid(
    const MR::Mesh& target, const CaseExport::HollowModelParams& hollowModelParams, const float phaseShift )
{
    MR::FillingSurface::TPMS::MeshParams tpmsParams;
    tpmsParams.type = MR::FillingSurface::TPMS::Type::ThickGyroid;
    // EK: recommended iso-values: [0.3, 0.7], larger -> faster, but more volume remains
    tpmsParams.iso = hollowModelParams.gridIso;
    tpmsParams.frequency = hollowModelParams.gridFrequency;
    tpmsParams.decimate = true; // EK: recommend, quite a smart decimation, mainly for the inside of these surfaces

    constexpr float resolutionMultiplier = 1.f; // EK: possible, but no need to increase the quality of this inner part
    const float calculatedMinResolution =
        MR::FillingSurface::TPMS::getMinimalResolution( tpmsParams.type, tpmsParams.iso ) * resolutionMultiplier;
    constexpr float defaultMinResolution = 20.f; // EK: let's keep it bigger than the MeshLib default value
    tpmsParams.resolution = std::max( defaultMinResolution, calculatedMinResolution );

    const auto start = std::chrono::steady_clock::now();
    auto maybeSurface = CaseExport::fillWithShiftedSponge( target, tpmsParams, phaseShift );
    const auto stop = std::chrono::steady_clock::now();
    const auto seconds = std::chrono::duration<double>( stop - start ).count();
    Logs::debug( "Grid fill time: {} s, the sponge shifted by {} mm", seconds, phaseShift );

    if ( maybeSurface )
    {
        const size_t numberOfVoxels =
            MR::FillingSurface::TPMS::getNumberOfVoxels( target, tpmsParams.frequency, tpmsParams.resolution );
        Logs::info(
            "TPMS filling surface will have approximately {} voxels; resolution {}; result points amount: {}; type: {}",
            numberOfVoxels, tpmsParams.resolution, maybeSurface->points.size(),
            magic_enum::enum_name( tpmsParams.type ) );

        return maybeSurface;
    }
    else
    {
        return MR::unexpected( fmt::format( "Failed to fill mesh with grid; error: {}", maybeSurface.error() ) );
    }
}

MR::FixMeshDegeneraciesParams innerSideDegeneracyParams()
{
    MR::FixMeshDegeneraciesParams params;
    params.maxDeviation = 1e-3f;
    params.tinyEdgeLength = 1e-4f;
    params.mode = MR::FixMeshDegeneraciesParams::Mode::Decimate; // Remesh would subdivide the whole mesh for one sliver
    return params;
}

MR::Expected<MR::Mesh> makeInnerOffset(
    const MR::Mesh& gingivaMesh, const CaseExport::HollowModelParams& hollowModelParams )
{
    MR::GeneralOffsetParameters offsetParams;
    offsetParams.voxelSize = hollowModelParams.voxelSize;
    offsetParams.signDetectionMode = MR::SignDetectionMode::OpenVDB;
    const float offset = -hollowModelParams.wallThickness;
    if ( offset >= 0 )
        return MR::unexpected( "Offset has to be negative" );

    auto maybeInnerMesh = MR::generalOffsetMesh( gingivaMesh, offset, offsetParams );
    if ( !maybeInnerMesh )
        return MR::unexpected( maybeInnerMesh.error() );

    MR::Mesh innerMesh = std::move( *maybeInnerMesh );
    MeshFixingUtils::removeComponentsExceptLargest( innerMesh ); // possible tiny components if selfis exist
    // marching cubes leaves zero-area faces and coincident vertices on the voxel grid; a boolean cut along them fails
    if ( auto degeneraciesFixed = MR::fixMeshDegeneracies( innerMesh, innerSideDegeneracyParams() );
         !degeneraciesFixed )
        Logs::warn( "Hollow printable model, degenerate faces of the inner side: {}", degeneraciesFixed.error() );
    innerMesh.topology.flipOrientation();
    return innerMesh;
}

MR::Expected<MR::Mesh> makeInnerSide(
    const MR::Mesh& innerOffset, const CaseExport::HollowModelParams& hollowModelParams, const float gridPhaseShift )
{
    auto maybeInnerMesh = hollowModelParams.filledWithGrid
        ? fillWithGrid( innerOffset, hollowModelParams, gridPhaseShift )
        : MR::Expected<MR::Mesh>( innerOffset );
    if ( !maybeInnerMesh )
        return MR::unexpected( maybeInnerMesh.error() );
    MR::Mesh innerMesh = std::move( *maybeInnerMesh );

    { // to get rid of defects on the inner part
        MR::DecimateSettings decimParams;
        decimParams.maxError = 0.5f * hollowModelParams.voxelSize;
        MR::decimateMesh( innerMesh, decimParams );
        innerMesh.invalidateCaches();
    }

    MR::SelfIntersections::Settings selfIntersectionsFixSettings;
    selfIntersectionsFixSettings.method = MR::SelfIntersections::Settings::Method::CutAndFill;
    selfIntersectionsFixSettings.touchIsIntersection = true;
    selfIntersectionsFixSettings.maxExpand = 3;
    selfIntersectionsFixSettings.relaxIterations = 5;

    if ( auto fixResult = MR::SelfIntersections::fix( innerMesh, selfIntersectionsFixSettings ); !fixResult )
        return MR::unexpected(
            fmt::format( "Failed to fix self-intersections of inner model part: {}", fixResult.error() ) );

    return innerMesh;
}

constexpr float cLoweredBandHeight = 2.f; // in lowering depths: the height above the base the lowering fades out at

// the ring pulled down alone tips the narrow wall faces on it over; a linear fade over the band turns none
MR::VertBitSet lowerBottomWithBand(
    MR::Mesh& mesh, const MR::FaceBitSet& bottom, const MR::FaceBitSet& keptFaces, const MR::Plane3f& bottomPlane,
    const float depth )
{
    if ( depth <= 0.f )
        return {};
    const float bandHeight = cLoweredBandHeight * depth;
    const MR::VertBitSet bottomVerts = MR::getIncidentVerts( mesh.topology, bottom );
    const MR::VertBitSet keptVerts = MR::getIncidentVerts( mesh.topology, keptFaces );
    MR::VertBitSet loweredVerts = bottomVerts;
    for ( const MR::VertId v : mesh.topology.getValidVerts() - keptVerts - bottomVerts )
        if ( -bottomPlane.distance( mesh.points[v] ) < bandHeight )
            loweredVerts.set( v );
    MR::BitSetParallelFor(
        loweredVerts,
        [&]( const MR::VertId v )
        {
            const float height = bottomVerts.test( v ) ? 0.f : std::max( -bottomPlane.distance( mesh.points[v] ), 0.f );
            mesh.points[v] += bottomPlane.n * ( depth * ( 1.f - height / bandHeight ) );
        } );
    mesh.invalidateCaches();
    return loweredVerts;
}

MR::FaceBitSet unionOfCrowns( const DataModel::PrintableModelRegions& regions )
{
    MR::FaceBitSet crowns;
    for ( const auto crown : regions.crowns )
        crowns |= *crown;
    for ( const auto attachment : regions.attachments )
        crowns |= *attachment;
    return crowns;
}

// a real gingiva's base ring may fold, and pulled down the band above it crosses itself where the plane cuts it
void coverLoweredBandCrossings( MR::Mesh& mesh, const MR::VertBitSet& loweredVerts )
{
    MR::FaceBitSet loweredBand = MR::getIncidentFaces( mesh.topology, loweredVerts );
    MR::expand( mesh.topology, loweredBand, 2 );
    const auto& coverParams = MLHelpers::getConfig<
        PartialOffsetHealing::Params,
        "technical.PrintableModelGenerator.DentalBooleanWithMeshHealingParams.meshHealing.partialOffsetParams">();
    auto healed = PartialOffsetHealing::healSelfIntersections( mesh, coverParams, nullptr, &loweredBand );
    if ( !healed )
        Logs::warn( "Hollow printable model, the lowered band: {}", healed.error() );
    else if ( *healed )
        mesh = std::move( ( *healed )->mesh );
}

MR::Expected<ThickenedMeshResult> addInnerSide(
    const MR::Mesh& outerMesh, const MR::FaceBitSet& outerBottom, const MR::Mesh& innerOffset,
    const MR::Plane3f& bottomPlane, const CaseExport::HollowModelParams& hollowModelParams, const float gridPhaseShift,
    const bool outerIsOneShell )
{
    auto maybeInnerMesh = makeInnerSide( innerOffset, hollowModelParams, gridPhaseShift );
    if ( !maybeInnerMesh )
        return MR::unexpected( maybeInnerMesh.error() );
    const MR::Mesh innerMesh = std::move( *maybeInnerMesh );

    ThickenedMeshResult res;
    res.mesh = outerMesh;
    MR::FaceMap fmap;
    res.mesh.addMesh( innerMesh, &fmap );
    MR::FaceBitSet innerFacesBeforeTrim = innerMesh.topology.getValidFaces().getMapping( fmap );
    if ( hollowModelParams.closed )
    {
        res.inner = std::move( innerFacesBeforeTrim );
        res.bottom = outerBottom;
        return res;
    }

    MR::TrimWithPlaneParams trimWithPlaneParams;
    trimWithPlaneParams.plane = -bottomPlane;
    MR::FaceHashMap new2Old;
    MR::TrimOptionalOutput trimWithPlaneOutput;
    std::vector<MR::EdgeLoop> outCutContours;
    trimWithPlaneOutput.new2Old = &new2Old;
    trimWithPlaneOutput.outCutContours = &outCutContours;

    MR::trimWithPlane( res.mesh, trimWithPlaneParams, trimWithPlaneOutput );

    const MR::FaceId firstNewFace = res.mesh.topology.lastValidFace() + 1;

    // the faces of the inner side the trim kept, and the pieces it cut from them; the fill only adds faces
    MR::FaceBitSet innerFaces( res.mesh.topology.faceSize() );
    for ( const MR::FaceId f : innerFacesBeforeTrim )
        if ( res.mesh.topology.hasFace( f ) )
            innerFaces.set( f );
    for ( const auto& [newFace, oldFace] : new2Old )
        if ( innerFacesBeforeTrim.test( oldFace ) && res.mesh.topology.hasFace( newFace ) )
            innerFaces.set( newFace );

    MR::ObjectMeshData fillPlanarHoleData;
    fillPlanarHoleData.mesh = std::make_shared<MR::Mesh>( std::move( res.mesh ) );

    auto fillRes = MR::fillPlanarHole( fillPlanarHoleData, outCutContours );
    if ( !fillRes &&
         PlanarContours::relaxCutContourCrossings(
             *fillPlanarHoleData.mesh, outCutContours, innerFaces, bottomPlane.n,
             hollowModelParams.filledWithGrid
                 ? std::min( hollowModelParams.wallThickness, 2.f * hollowModelParams.gridIso )
                 : hollowModelParams.wallThickness,
             MLHelpers::getConfig<PlanarContours::RelaxCrossingsParams, "technical.Export.CutContourRelax">() ) )
        fillRes = MR::fillPlanarHole( fillPlanarHoleData, outCutContours );
    if ( !fillRes )
        return MR::unexpected( fmt::format( "Failed to fill holes after trim with plane: {}", fillRes.error() ) );
    res.mesh = std::move( *fillPlanarHoleData.mesh );

    innerFaces.resize( res.mesh.topology.faceSize() );
    if ( hollowModelParams.filledWithGrid )
    {
        if ( outerIsOneShell )
            MeshFixingUtils::removeComponentsExceptLargest( res.mesh );
        else
            CaseExport::removeGridScraps( res.mesh, innerFaces, firstNewFace );
    }
    innerFaces &= res.mesh.topology.getValidFaces();
    if ( hollowModelParams.filledWithGrid && innerFaces.none() )
        return MR::unexpected( "No inner side is left after removing the grid scraps" );
    res.inner = std::move( innerFaces );

    const MR::MeshTopology& topology = res.mesh.topology;
    const MR::FaceBitSet& validFaces = topology.getValidFaces();
    MR::FaceBitSet newBottomFaces( validFaces.size(), false );
    MR::BitSetParallelFor(
        validFaces,
        [&]( const MR::FaceId f )
        {
            if ( f >= firstNewFace && topology.hasFace( f ) )
                newBottomFaces.set( f );
        } );

    res.bottom = std::move( newBottomFaces );
    return res;
}

// two components: outer (initial) part + inner part (negative offset of an outer one with flipped normals)
MR::Expected<ThickenedMeshResult> sGetThickenedPrintableModelMesh(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::PrintableModel>& initPrintableModel,
    const CaseExport::HollowModelParams& hollowModelParams )
{
    if ( hollowModelParams.filledWithGrid && !( hollowModelParams.gridFrequency > 0.f ) )
        return MR::unexpected(
            fmt::format( "Grid frequency has to be positive, got {}", hollowModelParams.gridFrequency ) );

    const MR::Mesh& initModelMesh = *initPrintableModel->meshPtr();
    const DataModel::PrintableModelRegions& initModelRegions = initPrintableModel->getRegions();
    const double solidModelVolume = initModelMesh.volume();
    Logs::info( "Solid printable model volume: {}", solidModelVolume );

    // EK: the issue is that MR::generateOffsetMesh may generate inverted triangles in the IPA,
    // so the best way is to use our gorgeous gingiva as the inner side of the hollow PM
    auto maybeRawExportGingivaRes = CaseExport::makeRawExportGingiva( jawPair, stageAndJaw );
    if ( !maybeRawExportGingivaRes )
    {
        const std::string& errorStr = maybeRawExportGingivaRes.error();
        Logs::error( "Failed to get gingiva for hollow printable model: {}, {}", toString( stageAndJaw ), errorStr );
        return MR::unexpected( errorStr ); // EK: bizarre
    }

    auto [gingivaMesh, gingivaRegions, _] = std::move( *maybeRawExportGingivaRes );

    MR::Mesh outerMesh = initModelMesh;
    MR::Plane3f bottomPlane;
    if ( !hollowModelParams.closed )
    {
        bottomPlane =
            CaseExport::getPrintableModelBottomPlane( outerMesh, initModelRegions.bottom ); // same as for gingiva

        const float loweringDepth = std::abs( hollowModelParams.wallThickness ) * 2.0f;
        lowerBottomWithBand( gingivaMesh, gingivaRegions.bottom, gingivaRegions.crown, bottomPlane, loweringDepth );
        const MR::VertBitSet loweredVerts = lowerBottomWithBand(
            outerMesh, initModelRegions.bottom, unionOfCrowns( initModelRegions ), bottomPlane, loweringDepth );
        coverLoweredBandCrossings( outerMesh, loweredVerts );
    }

    auto innerOffset = makeInnerOffset( gingivaMesh, hollowModelParams );
    if ( !innerOffset )
        return MR::unexpected( innerOffset.error() );

    const bool outerIsOneShell = !hollowModelParams.filledWithGrid || hollowModelParams.closed ||
        MR::MeshComponents::getNumComponents( outerMesh ) <= 1;
    const size_t attemptCount = hollowModelParams.filledWithGrid ? cGridPhaseShiftsInPeriods.size() : 1;
    MR::Expected<ThickenedMeshResult> thickened;
    for ( size_t attempt = 0; attempt < attemptCount; ++attempt )
    {
        const float gridPhaseShift = cGridPhaseShiftsInPeriods[attempt] / hollowModelParams.gridFrequency;
        thickened = addInnerSide(
            outerMesh, initModelRegions.bottom, *innerOffset, bottomPlane, hollowModelParams, gridPhaseShift,
            outerIsOneShell );
        if ( thickened || !hollowModelParams.filledWithGrid )
            break;
        Logs::warn(
            "Hollow printable model, {}, the grid with its sponge shifted by {} mm: {}", toString( stageAndJaw ),
            gridPhaseShift, thickened.error() );
    }
    if ( !thickened )
        return MR::unexpected(
            hollowModelParams.filledWithGrid
                ? fmt::format( "{} (the grid built {} times, its sponge shifted)", thickened.error(), attemptCount )
                : thickened.error() );

    const double hollowModelVolume = thickened->mesh.volume();
    Logs::info( "Hollow printable model volume: {}", hollowModelVolume );
    Logs::info( "Volume ratio: {}", hollowModelVolume / solidModelVolume );
    return thickened;
}

MR::Expected<PrintableModelResult> sGetHollowPrintableModelMesh(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::PrintableModel>& initPrintableModel,
    const CaseExport::HollowModelParams& hollowModelParams )
{
    const std::string errorInfo =
        fmt::format( "; case: {}, {}, error: ", DataModel::Case::instance().getCaseName(), toString( stageAndJaw ) );

    auto maybeThickenedModelRes =
        sGetThickenedPrintableModelMesh( jawPair, stageAndJaw, initPrintableModel, hollowModelParams );
    if ( !maybeThickenedModelRes )
    {
        std::string errorStr =
            fmt::format( "Failed to add thickness to mesh{}{}", errorInfo, maybeThickenedModelRes.error() );
        return MR::unexpected( errorStr );
    }

    auto [thickenedMesh, innerFaces, bottomFaces] = std::move( *maybeThickenedModelRes );

    if ( hollowModelParams.closed )
    {
        PrintableModelResult res;
        res.mesh = std::move( thickenedMesh );

        // Only fill the fields this function actually computes for the hollow operation. The rest
        // of PrintableModelRegions (crowns, attachments, fillers, ...) is remapped from the solid
        // PM by associateDataToNewMesh_ inside updateMeshWithNewGeometry; carrying solid-mesh
        // face IDs through here would overwrite that remap with stale indices.
        res.regions.inner = std::move( innerFaces );

        return res;
    }
    else
    {
        PrintableModelResult res;

        // See note above: deliberately leave crowns/attachments/etc. empty here; only inner and
        // bottom are produced by the hollow generator.
        res.regions.bottom = bottomFaces; // to be recalculated after stitch

        { // to avoid degenerate triangles on the stitched area
            MR::DecimateSettings decimParams;
            decimParams.maxError = 1.e-3f; // very small value, since the bottom has to be flat
            decimParams.region = &res.regions.bottom;
            decimParams.stabilizer = 1.e-6f; // very small value, since the bottom has to be flat

            MR::decimateMesh( thickenedMesh, decimParams );
            thickenedMesh.invalidateCaches();

            innerFaces &= thickenedMesh.topology.getValidFaces(); // EK: very important !!
        }

        {
            MR::SubdivideSettings subParams;
            subParams.maxDeviationAfterFlip = 1.e-5f; // very small value, since the bottom has to be flat
            subParams.region = &res.regions.bottom;
            subParams.maxEdgeSplits = 10'000;
            subParams.maxEdgeLen = 0.33f * hollowModelParams.wallThickness;
            subParams.onEdgeSplit = [&]( MR::EdgeId e1, MR::EdgeId e )
            {
                if ( innerFaces.test( thickenedMesh.topology.left( e ) ) )
                    innerFaces.autoResizeSet( thickenedMesh.topology.left( e1 ) );
                if ( innerFaces.test( thickenedMesh.topology.right( e ) ) )
                    innerFaces.autoResizeSet( thickenedMesh.topology.right( e1 ) );
            };

            MR::subdivideMesh( thickenedMesh, subParams );
            thickenedMesh.invalidateCaches();
        }

        res.regions.inner = std::move( innerFaces );

        res.mesh = std::move( thickenedMesh );
        return res;
    }
}

MR::Expected<LabelResult> makeTextMeshForLabelOnGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const MR::Mesh& modelMesh,
    const DataModel::PrintableModelRegions& modelRegions, const StageAndJaw& stageAndJaw,
    const MR::AffineXf3f& toModelMeshXf, const CaseExport::LabelOnGingivaParams& labelOnGingivaParams,
    const DataModel::GingivaBasis& gingivaBasis )
{
    // height asked for is checked once for both paths
    if ( const auto exactHeight = labelOnGingivaParams.exactHeight(); exactHeight && *exactHeight <= 0.f )
    {
        const std::string error = fmt::format(
            "Failed to create label for model; case: {}, stage: {}, jawType: {}, error: invalid PredefinedHeight in "
            "settings: {}",
            DataModel::Case::instance().getCaseName(), stageAndJaw.stageIndex, toString( stageAndJaw.jawType ),
            *exactHeight );
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }
    if ( labelOnGingivaParams.addBase )
    {
        return makeTextMeshOnBaseForLabelOnGingiva(
            jawPair, modelMesh, modelRegions.bottom, stageAndJaw, toModelMeshXf, labelOnGingivaParams, gingivaBasis );
    }
    else
    {
        return makeAlignedTextMeshForLabelOnGingiva(
            jawPair, modelMesh, modelRegions.bottom, stageAndJaw, toModelMeshXf, labelOnGingivaParams, gingivaBasis );
    }
}

static void cutTextMeshWithPrintableModelOuterPart(
    MR::Mesh& textMesh, const MR::Mesh& modelMesh, const MR::FaceBitSet& innerFaces,
    const MR::Vector3f& textMeshNormal )
{
    // Text mesh penetrates hollow model and is seen from inside: cut it by outer part until MeshLib handles it

    if ( innerFaces.none() )
        return;

    const MR::FaceBitSet outerFaces = modelMesh.topology.getValidFaces() - innerFaces;
    MR::FaceBitSet cutterRegion = MR::findCollidingTriangleBitsets( { modelMesh, &outerFaces }, textMesh ).first;
    MR::expand( modelMesh.topology, cutterRegion, 1 ); // EK: enough

    MR::Mesh cutterMesh;
    cutterMesh.addMeshPart( { modelMesh, &cutterRegion } );

    constexpr float shift = 50.e-3f; // 50 um
    const MR::Vector3f shiftDir = -textMeshNormal.normalized();
    const MR::Vector3f shiftVec = shift * shiftDir;
    const MR::AffineXf3f shiftXf = MR::AffineXf3f::translation( shiftVec );
    cutterMesh.transform( shiftXf );

    if ( auto extraBoolRes = MR::boolean( textMesh, cutterMesh, MR::BooleanOperation::DifferenceAB ) )
    {
        if ( !GeometryUtils::isEmpty( extraBoolRes.mesh ) )
        {
            textMesh = std::move( extraBoolRes.mesh );
        }
        else
        {
            Logs::error( "Weird empty result of a text-mesh cutting." );
        }
    }
    else
    {
        Logs::error( "Failed to cut text-mesh to avoid penetration of a hollow model: {}", extraBoolRes.errorString );
        // not critical
    }
}

MR::Expected<PrintableModelResult> getPrintableModelWithLabelOnGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const MR::Mesh& initModelMesh,
    const DataModel::PrintableModelRegions& initModelRegions, const StageAndJaw& stageAndJaw,
    const MR::AffineXf3f& toInitModelMeshXf, const CaseExport::LabelOnGingivaParams& labelOnGingivaParams,
    const DataModel::PrintableModelType modelType, const DataModel::GingivaBasis& gingivaBasis )
{
    const std::string errorInfo = fmt::format(
        "For case: {}, stage: {}, jawType: {}", DataModel::Case::instance().getCaseName(), stageAndJaw.stageIndex,
        toString( stageAndJaw.jawType ) );

    auto maybeLabelResult = makeTextMeshForLabelOnGingiva(
        jawPair, initModelMesh, initModelRegions, stageAndJaw, toInitModelMeshXf, labelOnGingivaParams, gingivaBasis );
    if ( !maybeLabelResult )
    {
        Logs::error( "Failed to create text mesh{}{}", errorInfo, maybeLabelResult.error() );
        return MR::unexpected( "Failed to add text to gingiva mesh" );
    }

    LabelResult labelRes = std::move( *maybeLabelResult );

    if ( modelType == DataModel::PrintableModelType::HollowOpen ||
         modelType == DataModel::PrintableModelType::HollowClosed )
    {
        cutTextMeshWithPrintableModelOuterPart( labelRes.mesh, initModelMesh, initModelRegions.inner, labelRes.normal );
    }

    // outside the boolean call, so the heal callback can carry them onto the healed A
    PrintableModelResult res;
    res.regions = initModelRegions;

    const DentalBoolean::MeshHealedCallback onPrintableModelMeshHealed = DentalBoolean::followHealing( res.regions );

    // Intentionally NOT tracking label-mesh (B) healing: heal-patches are artifacts to fix
    // self-intersections/holes in the generated text, not part of the label as designed.
    // Mapping the original valid-faces set keeps labelOnGingiva semantic: "result faces that came
    // from the designed label geometry", excluding heal artifacts.

    const auto dentalBooleanParams = MLHelpers::getConfig<
        DentalBoolean::DentalBooleanWithMeshHealingParams,
        "technical.PrintableModelGenerator.DentalBooleanWithMeshHealingParams">();

    MR::BooleanResultMapper mapper;
    if ( auto boolRes = DentalBoolean::dentalBooleanWithMeshHealing(
             initModelMesh, labelRes.mesh, MR::BooleanOperation::Union, {}, &mapper, {}, dentalBooleanParams, {},
             onPrintableModelMeshHealed, {}, &res.regions.bottom ) )
    {
        res.mesh = std::move( boolRes.mesh );

        res.regions.update( mapper, MR::BooleanResultMapper::MapObject::A );

        res.regions.labelOnGingiva |=
            mapper.map( labelRes.mesh.topology.getValidFaces(), MR::BooleanResultMapper::MapObject::B );

        Logs::debug( "Calculated labelOnGingiva region faces count: {}", res.regions.labelOnGingiva.count() );
        return res;
    }
    else
    {
        Logs::error( "Failed to add text to the printable model mesh{}{}.", errorInfo, boolRes.errorString );
    }

    return MR::unexpected( "Failed to add text to the printable model mesh" );
}

MR::Expected<PrintableModelResult> getPrintableModelWithLabelOnTooth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const MR::Mesh& initModelMesh,
    const DataModel::PrintableModelRegions& initModelRegions, const StageAndJaw& stageAndJaw,
    const MR::AffineXf3f& toModelMeshXf, const CaseExport::LabelOnToothParams& labelOnToothParams,
    const DataModel::PrintableModelType modelType )
{
    std::string errorInfo = fmt::format(
        "For case: {}, stage: {}, jawType: {}", DataModel::Case::instance().getCaseName(), stageAndJaw.stageIndex,
        toString( stageAndJaw.jawType ) );

    const auto teeth = CaseExport::getTeethPresentedForExport( jawPair, stageAndJaw.stageIndex, stageAndJaw.jawType );

    const std::vector<std::pair<bool, std::string>> checkToErrorStrings = {
        { ( labelOnToothParams.toothCountToCheck < 1 || labelOnToothParams.toothCountToCheck > 4 ),
          fmt::format(
              "invalid ToothCountToCheck in settings (must be 1-4): {}.", labelOnToothParams.toothCountToCheck ) },
        { ( !labelOnToothParams.allowLingualSide && !labelOnToothParams.allowBuccalSide ),
          "not allowed to check neither lingual side, nor buccal in settings." },
        { ( labelOnToothParams.extrusion <= 0 ),
          fmt::format( "invalid Extrusion in settings: {}.", labelOnToothParams.extrusion ) },
        { ( labelOnToothParams.usePredefinedHeight && labelOnToothParams.predefinedHeight <= 0 ),
          fmt::format( "invalid PredefinedHeight in settings: {}.", labelOnToothParams.predefinedHeight ) },
        { ( teeth.empty() ), "there is no teeth on jaw" } };

    for ( const auto& [check, error] : checkToErrorStrings )
    {
        if ( check )
        {
            errorInfo += error;
            Logs::error( "{}", errorInfo );
            return MR::unexpected( errorInfo );
        }
    }

    std::vector<std::shared_ptr<DataModel::Tooth>> teethToCheck;
    teethToCheck.reserve( labelOnToothParams.toothCountToCheck );

    size_t toothCount = 0;
    for ( const auto& toothIt : teeth.rangeReversed() ) // reversed, since we need the last molars
    {
        teethToCheck.emplace_back( toothIt.value() );

        if ( ++toothCount == labelOnToothParams.toothCountToCheck )
            break;
    }

    auto maybeLabelResult =
        makeTextMeshOnTooth( jawPair, stageAndJaw, toModelMeshXf, teethToCheck, labelOnToothParams );
    if ( !maybeLabelResult )
    {
        Logs::error( "Failed to create text mesh{}{}", errorInfo, maybeLabelResult.error() );
        return MR::unexpected( "Failed to add text to gingiva mesh" );
    }

    LabelResult labelRes = std::move( *maybeLabelResult ); // non-const, might be changed

    if ( modelType == DataModel::PrintableModelType::HollowOpen ||
         modelType == DataModel::PrintableModelType::HollowClosed )
    {
        cutTextMeshWithPrintableModelOuterPart( labelRes.mesh, initModelMesh, initModelRegions.inner, labelRes.normal );
    }

    // outside the boolean call, so the heal callback can carry them onto the healed A
    PrintableModelResult res;
    res.regions = initModelRegions;

    const DentalBoolean::MeshHealedCallback onPrintableModelMeshHealed = DentalBoolean::followHealing( res.regions );

    // Intentionally NOT tracking label-mesh (B) healing: heal-patches are artifacts to fix
    // self-intersections/holes in the generated text, not part of the label as designed.
    // Mapping the original valid-faces set keeps labelOnTooth semantic: "result faces that came
    // from the designed label geometry", excluding heal artifacts.

    const auto dentalBooleanParams = MLHelpers::getConfig<
        DentalBoolean::DentalBooleanWithMeshHealingParams,
        "technical.PrintableModelGenerator.DentalBooleanWithMeshHealingParams">();

    MR::BooleanResultMapper mapper;
    if ( auto boolRes = DentalBoolean::dentalBooleanWithMeshHealing(
             initModelMesh, labelRes.mesh, MR::BooleanOperation::Union, {}, &mapper, {}, dentalBooleanParams, {},
             onPrintableModelMeshHealed, {}, &res.regions.bottom ) )
    {
        res.mesh = std::move( boolRes.mesh );

        res.regions.update( mapper, MR::BooleanResultMapper::MapObject::A );

        res.regions.labelOnTooth |=
            mapper.map( labelRes.mesh.topology.getValidFaces(), MR::BooleanResultMapper::MapObject::B );

        Logs::debug( "Calculated labelOnTooth region faces count: {}", res.regions.labelOnTooth.count() );
        return res;
    }
    else
    {
        Logs::error( "Failed to add text to the printable model mesh{}{}.", errorInfo, boolRes.errorString );
    }

    return MR::unexpected( "Failed to add text to the printable model mesh" );
}

MR::Expected<PrintableModelResult> getPrintableModelWithFixtureBase(
    const DataModel::PrintableModel& model, const StageAndJaw& stageAndJaw,
    const DataModel::FixtureBase::Settings& fixtureBaseSettings,
    const DataModel::FixtureBase::AppConfigParams& fixtureBaseAppConfigParams )
{
    const std::string errorInfo =
        fmt::format( "For case: {}, {}", DataModel::Case::instance().getCaseName(), toString( stageAndJaw ) );

    const MR::Mesh* initModelMesh = model.meshPtr();
    const DataModel::PrintableModelRegions& initModelRegions = model.getRegions();

    // along occlusal direction, to minimize probability of boolean errors due to coincident surfaces
    const std::unordered_map<MergeType, float> extraShiftsMap = {
        { MergeType::Additive, fixtureBaseAppConfigParams.additiveFixtureBaseShiftEps },
        { MergeType::Subtractive, fixtureBaseAppConfigParams.subtractiveFixtureBaseShiftEps },
        { MergeType::None, 0.f } };

    // transform fixture base to printable model basis
    const MR::AffineXf3f worldToFixtureXf =
        XfUtils::worldToBasis( fixtureBaseSettings.facial, fixtureBaseSettings.occlusal, fixtureBaseSettings.origin );

    // we checked optional parameter in function from which call this function
    if ( !model.getBasis() )
        MLHelpers::fatalError( "Printable model has no basis." );

    const auto& modelBasis = *model.getBasis();
    // apply fixture base in XYBase regardless of model's current basis
    const auto& targetBasis = CaseExport::getPrintableModelTargetBasis();

    Logs::debug( "FixtureBase Apply - Jaw: {}", toString( stageAndJaw.jawType ) );
    Logs::debug(
        "modelBasis.occlusal: {}, {}, {}", modelBasis.occlusalDir.x, modelBasis.occlusalDir.y,
        modelBasis.occlusalDir.z );
    Logs::debug(
        "modelBasis.basePoint: {}, {}, {}", modelBasis.basePoint.x, modelBasis.basePoint.y, modelBasis.basePoint.z );
    // modelBasis.basePoint is accurately placed on the physical bottom plane by placeBasisOriginOnCuttingPlane,
    // so we use the basis directions and point directly without recomputing from bottomFaces.
    const MR::AffineXf3f worldToModelXf = CaseExport::getWorldToBasisXf( modelBasis );
    const MR::AffineXf3f worldToTargetXf =
        XfUtils::worldToBasis( targetBasis.facialDir, targetBasis.occlusalDir, targetBasis.basePoint );

    // to transform model to XYBase for boolean ops, then restore
    const MR::AffineXf3f modelToTargetXf = worldToTargetXf * worldToModelXf.inverse();
    const MR::AffineXf3f targetToModelXf = modelToTargetXf.inverse();

    const MR::AffineXf3f toTargetWithoutOffsetXf = worldToTargetXf * worldToFixtureXf.inverse();
    const MR::AffineXf3f toTargetXf = worldToTargetXf *
        CaseExport::getFixtureBasePlacementOffsetXf( fixtureBaseSettings, stageAndJaw.jawType ) *
        worldToFixtureXf.inverse();

    const MR::Vector3f targetOcclusal = toTargetXf.linearOnly( fixtureBaseSettings.occlusal );
    // the bottom text is flipped in fixture coordinates, before toTargetXf turns it by the offset
    const MR::Vector3f targetFacial = toTargetWithoutOffsetXf.linearOnly( fixtureBaseSettings.facial );

    MR::Mesh finalModelMesh = *initModelMesh; // copy
    finalModelMesh.transform( modelToTargetXf );
    DataModel::PrintableModelRegions finalModelRegions = initModelRegions; // copy

    const DentalBoolean::MeshHealedCallback onPrintableModelMeshHealed =
        DentalBoolean::followHealing( finalModelRegions );

    // Intentionally NOT tracking B (fixture STL / engraving text) healing: we assume the fixture archive
    // was validated upstream; if B is malformed the boolean is expected to fail and the user is expected
    // to upload a clean file. Mapping the original valid-faces set keeps fixtureBase/fixtureLabels
    // semantic: "result faces that came from the B geometry as supplied", excluding heal artifacts.

    const auto dentalBooleanParams = MLHelpers::getConfig<
        DentalBoolean::DentalBooleanWithMeshHealingParams,
        "technical.PrintableModelGenerator.DentalBooleanWithMeshHealingParams">();

    for ( const auto& operationData : fixtureBaseSettings.operations )
    {
        if ( operationData.mergeType == MergeType::None )
        {
            Logs::error( "Merge type is None for operation: {}", MR::utf8string( operationData.file ) );
            continue;
        }

        const MR::BooleanOperation booleanOperation = ( operationData.mergeType == MergeType::Additive )
            ? MR::BooleanOperation::Union
            : MR::BooleanOperation::DifferenceAB;
        Logs::debug( "Fixture base operation: {}", magic_enum::enum_name( operationData.mergeType ) );

        const MR::Vector3f extraShiftVec = extraShiftsMap.at( operationData.mergeType ) * targetOcclusal;
        const MR::AffineXf3f extraShiftXf = MR::AffineXf3f::translation( extraShiftVec );
        const MR::AffineXf3f finalToModelXf = extraShiftXf * toTargetXf;

        const MR::Mesh& fixtureMesh = operationData.mesh;

        MR::BooleanResultMapper mapper;
        if ( auto boolRes = DentalBoolean::dentalBooleanWithMeshHealing(
                 finalModelMesh, fixtureMesh, booleanOperation, &finalToModelXf, &mapper, {}, dentalBooleanParams, {},
                 onPrintableModelMeshHealed, {}, &finalModelRegions.bottom ) )
        {
            finalModelMesh = std::move( boolRes.mesh );

            finalModelRegions.update( mapper, MR::BooleanResultMapper::MapObject::A );

            finalModelRegions.fixtureBase |=
                mapper.map( fixtureMesh.topology.getValidFaces(), MR::BooleanResultMapper::MapObject::B );

            Logs::debug( "Calculated fixtureBase region faces count: {}", finalModelRegions.fixtureBase.count() );
        }
        else
        {
            std::string msg = fmt::format(
                "Boolean operation failed between printable model and fixture-mesh: {}, error: {}.",
                MR::utf8string( operationData.file ), boolRes.errorString );
            Logs::error( "{}", msg );
            continue;
        }
    }

    // --------------------------------------------------------------------------------------------

    auto placeholders = DataModel::templatePlaceholders( stageAndJaw );
    // the engraving of a fixture base always wrote the jaw as its letter
    placeholders["Jaw"] = ::toLetter( stageAndJaw.jawType );

    for ( const DataModel::FixtureBase::EngravingData& engraveData : fixtureBaseSettings.engravings )
    {
        if ( engraveData.lines.size() == 0 )
        {
            Logs::error( "Engraving data is empty." );
            continue;
        }

        if ( engraveData.mergeType == MergeType::None )
        {
            Logs::error( "Merge type is None for operation: {}", engraveData.lines.front() );
            continue;
        }
        Logs::debug( "Fixture base engraving operation: {}", magic_enum::enum_name( engraveData.mergeType ) );

        MR::Mesh textMesh;

        float lineShift = 0.f;
        for ( size_t i = 0; i < engraveData.lines.size(); ++i )
        {
            const std::string& line = engraveData.lines[i];
            if ( line.empty() )
                continue;

            MR::SymbolMeshParams symbolParams;
            symbolParams.text = Utils::Strings::replacePlaceholders( line, placeholders );
            symbolParams.pathToFontFile = fixtureBaseAppConfigParams.fontFile;
            // template in place of text that names patient: neither name nor external id reaches log
            const std::string textForLog = DataModel::templateTextForLog( line, symbolParams.text );
            Logs::debug( "Fixture base engraving text: '{}'", textForLog );

            auto maybeTextMesh = MR::createSymbolsMesh( symbolParams );
            if ( !maybeTextMesh )
            {
                std::string msg = fmt::format(
                    "Symbols mesh generation failed for engraving: '{}', error: {}.", textForLog,
                    maybeTextMesh.error() );
                Logs::error( "{}", msg );
                continue;
            }

            MR::Mesh textLineMesh = std::move( *maybeTextMesh );
            const MR::Box3f textLineBox = textLineMesh.getBoundingBox();
            if ( lineShift > 0.f )
            {
                // EK: minusY since the symbols mesh is written in +Y/+Z basis
                // and we want to shift the line below the previous one
                const MR::Vector3f lineShiftVec = lineShift * MR::Vector3f::minusY();
                const MR::AffineXf3f lineShiftXf = MR::AffineXf3f::translation( lineShiftVec );
                textLineMesh.transform( lineShiftXf );
            }

            textMesh.addMesh( textLineMesh );

            // update for next line
            lineShift += textLineBox.size().y;
            lineShift += fixtureBaseAppConfigParams.distanceBetweenLines;
        }

        // to avoid boolean issues
        const float eps = fixtureBaseAppConfigParams.engravingEps;

        { // scale text
            const MR::Box3f textMeshBox = textMesh.computeBoundingBox();
            const MR::Vector3f textMeshSize = textMeshBox.size();

            const float dx = std::abs( engraveData.bottomRight.x - engraveData.topLeft.x );
            const float dy = std::abs( engraveData.topLeft.y - engraveData.bottomRight.y );
            const float dz = engraveData.depth + eps;

            const float scaleX = dx / textMeshSize.x;

            const size_t linesCount = engraveData.lines.size();

            const float heightPerLines = ( linesCount == 1 )
                ? ( engraveData.height ? *engraveData.height : dy )
                : ( engraveData.height ? ( ( linesCount - 1 ) * fixtureBaseAppConfigParams.distanceBetweenLines +
                                           *engraveData.height * linesCount )
                                       : dy );

            const float scaleY = std::min( dy, heightPerLines ) / textMeshSize.y;
            const float scaleXY = std::min( scaleX, scaleY );
            const float scaleZ = dz / textMeshSize.z;

            textMesh.transform( MR::AffineXf3f::linear( MR::Matrix3f::scale( scaleXY, scaleXY, scaleZ ) ) );
        }

        { // align text
            MR::Vector3f centerFinal = 0.5f * MR::to3dim( engraveData.bottomRight + engraveData.topLeft );
            const MR::Vector3f centerShiftVec = centerFinal - textMesh.findCenterFromBBox();
            textMesh.transform( MR::AffineXf3f::translation( centerShiftVec ) );

            Logs::debug( "Fixture base engraving position: {}", magic_enum::enum_name( engraveData.position ) );
            if ( engraveData.position == DataModel::FixtureBase::EngravingPosition::Top )
            {
                // EK: toTargetXf is needed here since we apply it to mesh only during boolean
                const MR::Vector3f rayStartPoint = centerFinal.transformed( &toTargetXf ) + 10.f * targetOcclusal;
                const auto rayRes =
                    MR::rayMeshIntersect( finalModelMesh, MR::Line3f( rayStartPoint, -targetOcclusal ) );
                if ( !rayRes )
                {
                    std::string msg = fmt::format( "Invalid rayMeshIntersect for: {}.", engraveData.lines.front() );
                    Logs::error( "{}", msg );
                    continue;
                }

                const MR::Vector3f& rayResPoint = rayRes.proj.point;

                // EK: toTargetXf is needed here since we apply it to mesh only during boolean
                const MR::Vector3f textMeshBottomCenterPoint =
                    MR::Vector3f(
                        textMesh.findCenterFromBBox().x, textMesh.findCenterFromBBox().y,
                        textMesh.getBoundingBox().min.z )
                        .transformed( &toTargetXf );

                MR::Vector3f shiftVec;
                if ( engraveData.mergeType == MergeType::Additive )
                {
                    shiftVec = ( rayResPoint - textMeshBottomCenterPoint ) + ( eps * -targetOcclusal );
                }
                else if ( engraveData.mergeType == MergeType::Subtractive )
                {
                    shiftVec =
                        ( rayResPoint - textMeshBottomCenterPoint ) + ( engraveData.depth - eps ) * -targetOcclusal;
                }
                textMesh.transform( MR::AffineXf3f::translation( shiftVec ) );
            }
            else if ( engraveData.position == DataModel::FixtureBase::EngravingPosition::Bottom )
            {
                // around facial axis
                const MR::Matrix3f occlusalRotation = MR::Matrix3f::rotation( targetFacial, MR::PI_F );
                const MR::AffineXf3f occlusalXf =
                    MR::AffineXf3f::xfAround( occlusalRotation, textMesh.findCenterFromBBox() );
                textMesh.transform( occlusalXf );

                // EK: toTargetXf is needed here since we apply it to mesh only during boolean
                const MR::Vector3f textMeshBottomCenterPoint =
                    MR::Vector3f(
                        textMesh.findCenterFromBBox().x, textMesh.findCenterFromBBox().y,
                        textMesh.getBoundingBox().max.z )
                        .transformed( &toTargetXf );

                // have to be subtractive only, BUT JUST IN CASE handle additive-bottom here as well
                MR::Vector3f shiftVec;
                if ( engraveData.mergeType == MergeType::Additive )
                {
                    shiftVec = ( centerFinal.transformed( &toTargetXf ) - textMeshBottomCenterPoint ) +
                        ( eps * targetOcclusal );
                }
                else if ( engraveData.mergeType == MergeType::Subtractive )
                {
                    shiftVec = ( centerFinal.transformed( &toTargetXf ) - textMeshBottomCenterPoint ) +
                        ( engraveData.depth - eps ) * targetOcclusal;
                }
                textMesh.transform( MR::AffineXf3f::translation( shiftVec ) );
            }
        }

        const MR::BooleanOperation booleanOperation = ( engraveData.mergeType == MergeType::Additive )
            ? MR::BooleanOperation::Union
            : MR::BooleanOperation::DifferenceAB;

        MR::BooleanResultMapper mapper;
        if ( auto boolRes = DentalBoolean::dentalBooleanWithMeshHealing(
                 finalModelMesh, textMesh, booleanOperation, &toTargetXf, &mapper, {}, dentalBooleanParams, {},
                 onPrintableModelMeshHealed, {}, &finalModelRegions.bottom ) )
        {
            finalModelMesh = std::move( boolRes.mesh );

            finalModelRegions.update( mapper, MR::BooleanResultMapper::MapObject::A );

            const MR::FaceBitSet fixtureLabels =
                mapper.map( textMesh.topology.getValidFaces(), MR::BooleanResultMapper::MapObject::B );
            finalModelRegions.fixtureLabels |= fixtureLabels;

            Logs::debug( "Calculated fixtureLabels region faces count: {}", fixtureLabels.count() );
        }
        else
        {
            std::string msg = fmt::format(
                "Boolean operation failed between printable model and engraving text mesh: {}, error: {}.",
                MR::systemToUtf8( engraveData.lines.front() ), boolRes.errorString );
            Logs::error( "{}", msg );
            continue;
        }
    }

    finalModelMesh.transform( targetToModelXf );
    return PrintableModelResult{ std::move( finalModelMesh ), std::move( finalModelRegions ) };
}

static MR::Expected<bool> fixTeethProtrusionToGingivaBottom(
    MR::Mesh& toothMesh, const MR::Mesh& gingivaMesh, const MR::FaceBitSet& bottomFaces, const MR::Vector3f& occlusal,
    const ToothID& toothId )
{
    if ( GeometryUtils::isEmpty( toothMesh ) )
    {
        return MR::unexpected( "Empty tooth mesh to fix protrusion" );
    }

    const MR::Plane3f planeToCut = CaseExport::getExportObjectCuttingPlane( gingivaMesh, bottomFaces, occlusal );

    const MR::Vector3f toothBottomPoint = GeometryUtils::getTopPoint( -planeToCut.n, toothMesh );
    if ( const float signedDistance = planeToCut.distance( toothBottomPoint ); signedDistance < 0.f )
    {
        Logs::debug(
            "Cut tooth {} by plane to avoid protrusion with gingiva, distance: {} mm", toString( toothId ),
            std::abs( signedDistance ) );

        MR::Mesh initToothMesh = toothMesh; // backup copy

        MR::TrimWithPlaneParams trimParams;
        trimParams.plane = planeToCut;
        MR::trimWithPlane( toothMesh, trimParams );

        const std::vector<MR::EdgeId> holesEdges = toothMesh.topology.findHoleRepresentiveEdges();
        if ( auto maybeFillRes = MR::fillContours2D( toothMesh, holesEdges ); !maybeFillRes )
        {
            const std::string errorStr = fmt::format(
                "Failed to fill holes after trim tooth {} with plane: {}", toString( toothId ), maybeFillRes.error() );
            Logs::error( "{}", errorStr );
            toothMesh = std::move( initToothMesh ); // fallback
        }
    }

    return true;
}

// Fix teeth root protruding gingiva bottom and sticking out without changing topology, only by moving verts
MR::Expected<bool> fixTeethProtrusionToGingivaBottomKeepTopo(
    MR::Mesh& inputToothMesh, const float cBottomGingiva, const CaseExport::ToothGingivaProtrusionFixInput& params )
{
    if ( GeometryUtils::isEmpty( inputToothMesh ) )
    {
        return MR::unexpected( "Empty tooth mesh to fix protrusion" );
    }

    const float dcEps = MLHelpers::getConfig<float, "technical.Export.TeethHealer.ProtrusionFixMarginEps">();

    const float cNewBottomVert = cBottomGingiva + dcEps;
    const MR::Vector3f dirTopNorm = params.gingivaOcclusalDir.normalized();
    const MR::VertId toothBottomVert = MR::findDirMax( -dirTopNorm, inputToothMesh );
    const float cBottomVert = MR::dot( inputToothMesh.points[toothBottomVert], dirTopNorm );

    // No protrusion, nothing to fix
    if ( cBottomVert > cNewBottomVert )
    {
        return false;
    }

    // Find bottom from intersected
    const MR::FaceBitSet fbsGingivaNotBottom =
        params.gingivaMesh.topology.getValidFaces() - params.gingivaRegions.bottom;
    const auto intersectionBS =
        MR::findCollidingTriangleBitsets( { params.gingivaMesh, &fbsGingivaNotBottom }, inputToothMesh );
    if ( intersectionBS.first.none() || intersectionBS.second.none() )
    {
        return MR::unexpected( "Invalid intersectionBS" );
    }

    const MR::VertId vBottomTopIntersection = MR::findDirMax( -dirTopNorm, { inputToothMesh, &intersectionBS.second } );
    if ( !vBottomTopIntersection.valid() )
    {
        return MR::unexpected( "Invalid vBottomTopIntersection" );
    }

    const float cBottomDeformThreshold = MR::dot( dirTopNorm, inputToothMesh.points[vBottomTopIntersection] ) - dcEps;
    const float cScaling = ( cBottomDeformThreshold - cNewBottomVert ) / ( cBottomDeformThreshold - cBottomVert );

    // Gingiva is too thin and tooth root cannot be shrinked to be fully inside gingiva
    if ( cBottomDeformThreshold - cBottomGingiva < dcEps )
    {
        return MR::unexpected( "Gingiva is too thin" );
    }

    const MR::VertBitSet& allToothVerts = inputToothMesh.topology.getValidVerts();
    MR::VertBitSet fixedVerts( allToothVerts.size(), false );
    MR::BitSetParallelFor(
        allToothVerts,
        [&]( const MR::VertId v )
        {
            const float cv = MR::dot( dirTopNorm, inputToothMesh.points[v] );
            if ( cv > cBottomDeformThreshold )
                return;

            const float dc = cBottomDeformThreshold - cv;
            const float cvNew = cBottomDeformThreshold - dc * cScaling;

            const MR::Vector3f dr = ( cvNew - cv ) * dirTopNorm;
            inputToothMesh.points[v] += dr;

            fixedVerts.set( v );
        } );

    if ( fixedVerts.any() )
    {
        inputToothMesh.invalidateCaches();
        return true;
    }
    else
    {
        return false;
    }
}

MR::AffineXf3f getXfToConvertToXYBase(
    const MR::Mesh& meshInLocalCoords, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const std::optional<DataModel::GingivaBasis>& basis = {}, const bool doPlaceBasisOriginOnCuttingPlane = true )
{
    const DataModel::GingivaBasis& targetBasis = CaseExport::getPrintableModelTargetBasis();

    DataModel::GingivaBasis localBasis;
    if ( basis )
        localBasis = *basis;
    else
    {
        localBasis.occlusalDir = DataModel::getJawOcclusalDirectionLocal( jawPair, jawType );
        localBasis.facialDir = DataModel::getJawFacialDirectionLocal( jawPair, jawType );
        localBasis.basePoint = DataModel::getJawOriginLocal( jawPair, jawType );
    }

    if ( doPlaceBasisOriginOnCuttingPlane )
    {
        localBasis.basePoint = CaseExport::placeBasisOriginOnCuttingPlane( meshInLocalCoords, localBasis );
    }

    // rotation -- use getWorldToBasisXf so that the basis is orthogonalized; otherwise a tilted
    // gingiva basis (facialDir not perpendicular to occlusalDir) would yield a sheared transform
    // and the model bottom would not lie on the XY plane after export.
    if ( Logs::isLevelEnabled( spdlog::level::level_enum::debug ) )
    {
        const float facialOcclusalDot = MR::dot( localBasis.facialDir, localBasis.occlusalDir );
        Logs::debug(
            "getXfToConvertToXYBase: localBasis occlusalDir=({:.4f},{:.4f},{:.4f}) facialDir=({:.4f},{:.4f},{:.4f}) "
            "basePoint=({:.4f},{:.4f},{:.4f}) facial.occlusal={:.6f}",
            localBasis.occlusalDir.x, localBasis.occlusalDir.y, localBasis.occlusalDir.z, localBasis.facialDir.x,
            localBasis.facialDir.y, localBasis.facialDir.z, localBasis.basePoint.x, localBasis.basePoint.y,
            localBasis.basePoint.z, facialOcclusalDot );
    }

    const MR::AffineXf3f worldToLocalXf = CaseExport::getWorldToBasisXf( localBasis );
    const MR::AffineXf3f worldToTargetXf = CaseExport::getWorldToBasisXf( targetBasis );
    const MR::AffineXf3f localToTargetXf = worldToTargetXf * worldToLocalXf.inverse();
    return localToTargetXf;
}

MR::AffineXf3f getXfToConvertToXYBase(
    const std::shared_ptr<DataModel::DentalMeshObject>& model, const std::shared_ptr<DataModel::JawPair>& jawPair,
    const JawType jawType, const std::optional<DataModel::GingivaBasis>& basis = {},
    const bool doPlaceBasisOriginOnCuttingPlane = true )
{
    return getXfToConvertToXYBase( *model->meshPtr(), jawPair, jawType, basis, doPlaceBasisOriginOnCuttingPlane );
}

MR::AffineXf3f getXfToConvertToGlobalCoordinates(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    return DataModel::getJawLocalBasisToGlobalFacialOcclusalBasisTransform( jawPair, jawType );
}

} // namespace

namespace CaseExport
{

MR::Expected<MR::Mesh> fillWithShiftedSponge(
    const MR::Mesh& target, const MR::FillingSurface::TPMS::MeshParams& tpmsParams, const float phaseShift )
{
    // the arithmetic of getFillingSizeAndXf in MRFillingSurface.cpp, so that no shift builds exactly what fill does
    const MR::Box3f targetBox = target.getBoundingBox();
    const MR::Vector3f period = MR::Vector3f::diagonal( 1.f / tpmsParams.frequency );
    const MR::Vector3f shift = MR::Vector3f::diagonal( phaseShift );
    auto sponge = MR::FillingSurface::TPMS::build( targetBox.size() + 1.5f * period + 2.f * shift, tpmsParams );
    if ( !sponge )
        return MR::unexpected( sponge.error() );
    const MR::AffineXf3f spongeToTarget = MR::AffineXf3f::translation( targetBox.min - 0.5f * 1.5f * period - shift );
    const MR::BooleanOperation operation =
        target.volume() > 0 ? MR::BooleanOperation::Intersection : MR::BooleanOperation::Union;
    auto filled = MR::boolean( target, *sponge, operation, &spongeToTarget );
    if ( !filled )
        return MR::unexpected( filled.errorString );
    return std::move( filled.mesh );
}

// A fake boolean appends a tooth or fillers as shells of their own, which must outlive the cleanup of grid scraps.
// An air pocket a filler closed holds faces of the filler and of the crown too, so it is told by its orientation
// alone: a closed shell turned inwards has a negative volume.
void removeGridScraps( MR::Mesh& mesh, const MR::FaceBitSet& innerFaces, const MR::FaceId firstBottomFace )
{
    struct Component
    {
        size_t faces = 0;
        bool holdsOuter = false;
        bool holdsBottom = false;
        double volume = 0;
    };
    const auto [faceToComponent, componentCount] = MR::MeshComponents::getAllComponentsMap( mesh );
    std::vector<Component> components( componentCount );
    const MR::FaceBitSet& validFaces = mesh.topology.getValidFaces();
    for ( const MR::FaceId f : validFaces )
    {
        Component& c = components[size_t( faceToComponent[f] )];
        ++c.faces;
        if ( f >= firstBottomFace )
            c.holdsBottom = true;
        else if ( !innerFaces.test( f ) )
            c.holdsOuter = true;
        MR::Vector3f p0, p1, p2;
        mesh.getTriPoints( f, p0, p1, p2 );
        c.volume += MR::dot( MR::Vector3d( p0 ), MR::cross( MR::Vector3d( p1 ), MR::Vector3d( p2 ) ) ) / 6;
    }

    // the outer side, the grid and the bottom ring between them
    size_t main = 0;
    for ( size_t i = 1; i < components.size(); ++i )
        if ( std::pair( components[i].holdsBottom, components[i].faces ) >
             std::pair( components[main].holdsBottom, components[main].faces ) )
            main = i;

    std::vector<bool> dropped( components.size(), false );
    size_t appended = 0, scraps = 0, pockets = 0;
    double minPocketVolume = 0, maxPocketVolume = 0;
    for ( size_t i = 0; i < components.size(); ++i )
    {
        if ( i == main )
            continue;
        const Component& c = components[i];
        if ( !c.holdsOuter )
            ++scraps;
        else if ( c.volume <= 0 )
        {
            minPocketVolume = pockets == 0 ? c.volume : std::min( minPocketVolume, c.volume );
            maxPocketVolume = pockets == 0 ? c.volume : std::max( maxPocketVolume, c.volume );
            ++pockets;
        }
        else
        {
            ++appended;
            continue;
        }
        dropped[i] = true;
    }

    MR::FaceBitSet removed( validFaces.size() );
    for ( const MR::FaceId f : validFaces )
        if ( dropped[size_t( faceToComponent[f] )] )
            removed.set( f );
    mesh.deleteFaces( removed );
    Logs::info(
        "Hollow printable model with grid: kept {} shells appended to the model; dropped {} components with no face of "
        "the outer side and {} air pockets (volumes {:.4f}..{:.4f} mm3)",
        appended, scraps, pockets, minPocketVolume, maxPocketVolume );
}

MR::AffineXf3f getXfToConvert(
    const DataModel::PrintableModelCoordinateSystem systemType,
    const std::shared_ptr<DataModel::DentalMeshObject>& model, const std::shared_ptr<DataModel::JawPair>& jawPair,
    const JawType jawType, const std::optional<DataModel::GingivaBasis>& basis /* = {} */,
    const bool doPlaceBasisOriginOnCuttingPlane /*= true*/ )
{
    if ( systemType == DataModel::PrintableModelCoordinateSystem::XYBase )
    {
        return getXfToConvertToXYBase( model, jawPair, jawType, basis, doPlaceBasisOriginOnCuttingPlane );
    }
    else if ( systemType == DataModel::PrintableModelCoordinateSystem::Global )
    {
        return getXfToConvertToGlobalCoordinates( jawPair, jawType );
    }

    // keep in DataModel::PrintableModelCoordinateSystem::Local
    return {};
}

MR::AffineXf3f getXfToConvert(
    const DataModel::PrintableModelCoordinateSystem systemType, const std::shared_ptr<DataModel::JawPair>& jawPair,
    const JawType jawType, const MR::Mesh& meshInLocalCoords,
    const std::optional<DataModel::GingivaBasis>& basis /* = {} */,
    const bool doPlaceBasisOriginOnCuttingPlane /*= true*/ )
{
    if ( systemType == DataModel::PrintableModelCoordinateSystem::XYBase )
    {
        return getXfToConvertToXYBase( meshInLocalCoords, jawPair, jawType, basis, doPlaceBasisOriginOnCuttingPlane );
    }
    else if ( systemType == DataModel::PrintableModelCoordinateSystem::Global )
    {
        return getXfToConvertToGlobalCoordinates( jawPair, jawType );
    }

    // keep in DataModel::PrintableModelCoordinateSystem::Local
    return {};
}

void convertToXYBase(
    const std::shared_ptr<DataModel::DentalMeshObject>& object, const std::shared_ptr<DataModel::JawPair>& jawPair,
    const JawType jawType, const std::optional<DataModel::GingivaBasis>& basis /* = {} */,
    const bool doPlaceBasisOriginOnCuttingPlane /*= true*/ )
{
    Logs::debug( "Convert printable model for {} jaw to XY base.", toString( jawType ) );

    transformToXYBase(
        object, getXfToConvertToXYBase( object, jawPair, jawType, basis, doPlaceBasisOriginOnCuttingPlane ) );
}

void transformToXYBase(
    const std::shared_ptr<DataModel::DentalMeshObject>& object, const MR::AffineXf3f& localToTargetXf )
{
    MR::Mesh mesh = *object->meshPtr(); // copy
    mesh.transform( localToTargetXf );

    object->setMesh( std::make_shared<MR::Mesh>( std::move( mesh ) ) );
    object->setXf( object->xf() * localToTargetXf.inverse() );

    if ( const auto printableModel = object->asType<DataModel::PrintableModel>() )
    {
        if ( !printableModel->getTrimlinePoints().empty() )
        {
            auto pts = printableModel->getTrimlinePoints();
            for ( auto& p : pts )
                p = localToTargetXf( p );
            printableModel->setTrimlinePoints( pts );
        }
        printableModel->setBasis( getPrintableModelTargetBasis() );
    }
}

void convertToGlobalCoordinates(
    const std::shared_ptr<DataModel::DentalMeshObject>& object, const std::shared_ptr<DataModel::JawPair>& jawPair,
    const JawType jawType )
{
    const auto localToGlobal = getXfToConvertToGlobalCoordinates( jawPair, jawType );
    MR::Mesh mesh = *object->meshPtr(); // copy
    mesh.transform( localToGlobal );

    object->setMesh( std::make_shared<MR::Mesh>( std::move( mesh ) ) );
    object->setXf( object->xf() * localToGlobal.inverse() );

    if ( const auto printableModel = object->asType<DataModel::PrintableModel>() )
    {
        if ( !printableModel->getTrimlinePoints().empty() )
        {
            auto pts = printableModel->getTrimlinePoints();
            for ( auto& p : pts )
                p = localToGlobal( p );
            printableModel->setTrimlinePoints( pts );
        }

        DataModel::GingivaBasis localBasis;
        if ( printableModel->getBasis() )
            localBasis = *printableModel->getBasis();
        else
        {
            localBasis.occlusalDir = DataModel::getJawOcclusalDirectionLocal( jawPair, jawType );
            localBasis.facialDir = DataModel::getJawFacialDirectionLocal( jawPair, jawType );
            localBasis.basePoint = DataModel::getJawOriginLocal( jawPair, jawType );
        }

        DataModel::GingivaBasis targetBasis;
        targetBasis.occlusalDir = localToGlobal.linearOnly( localBasis.occlusalDir );
        targetBasis.facialDir = localToGlobal.linearOnly( localBasis.facialDir );
        targetBasis.basePoint = localToGlobal( localBasis.basePoint );
        printableModel->setBasis( targetBasis );
    }
}

MR::Plane3f getPrintableModelBottomPlane( const MR::Mesh& modelMesh, const MR::FaceBitSet& bottomFaces )
{
    MR::PointAccumulator acc;
    MR::Vector3f normalSum;
    for ( const auto bottomFace : bottomFaces )
    {
        acc.addPoint( modelMesh.triCenter( bottomFace ) );
        normalSum += modelMesh.normal( bottomFace );
    }

    const MR::Plane3f plane = acc.getBestPlanef();
    return MR::dot( plane.n, normalSum ) < 0 ? -plane : plane;
}

MR::Plane3f getExportObjectCuttingPlane(
    const MR::Mesh& baseMesh, const MR::FaceBitSet& bottomFaces, const MR::Vector3f& occlusalDir )
{
    const float planeShift = MLHelpers::getConfig<float, "technical.Export.CuttingPlaneShift">();
    const MR::Vector3f occlusal = occlusalDir.normalized();

    if ( !bottomFaces.any() )
    {
        const MR::Vector3f baseBottomPoint = GeometryUtils::getTopPoint( -occlusal, baseMesh );
        return MR::Plane3f::fromDirAndPt( occlusal, baseBottomPoint + planeShift * occlusal );
    }

    // getPrintableModelBottomPlane orients its normal outwards, i.e. anti-occlusally
    const MR::Plane3f fittedPlane = getPrintableModelBottomPlane( baseMesh, bottomFaces ).normalized();
    const MR::Plane3f basePlane = MR::dot( fittedPlane.n, occlusal ) > 0.f ? fittedPlane : -fittedPlane;
    return MR::Plane3f{ basePlane.n, basePlane.d + planeShift };
}

MR::Vector3f placeBasisOriginOnCuttingPlane(
    const std::shared_ptr<DataModel::DentalMeshObject>& object, const DataModel::GingivaBasis& basis )
{
    return placeBasisOriginOnCuttingPlane( *object->meshPtr(), basis );
}

MR::Vector3f placeBasisOriginOnCuttingPlane( const MR::Mesh& mesh, const DataModel::GingivaBasis& basis )
{
    // Use orthogonalized basis: when gingiva is tilted (bottomInclinationAngle != 0) facialDir and
    // occlusalDir are no longer orthogonal, and a raw XfUtils::worldToBasis would shear the bbox.
    // GingivaBasis is expected to arrive orthogonal (generateFakeGingivaMesh orthogonalizes facialDir
    // against the tilted occlusalDir). If we still see non-orthogonality, some other code path built
    // the basis without that invariant -- warn so it shows up in regression reports.
    const float facialOcclusalDot = MR::dot( basis.facialDir, basis.occlusalDir );
    if ( std::abs( facialOcclusalDot ) > kFacialOcclusalOrthogonalityTolerance )
    {
        Logs::warn(
            "placeBasisOriginOnCuttingPlane(mesh,basis): non-orthogonal GingivaBasis "
            "(facial.occlusal={:.6f}); orthogonalizing facialDir. Source likely bypassed generateFakeGingivaMesh.",
            facialOcclusalDot );
    }
    const MR::AffineXf3f worldToBasisXf = getWorldToBasisXf( basis );
    const MR::AffineXf3f toWorldXf = worldToBasisXf.inverse();

    const MR::Box3f bbox = mesh.computeBoundingBox( &toWorldXf );
    const MR::Vector3f bboxCenter = bbox.center();
    const MR::Vector3f basePoint = { bboxCenter.x, bboxCenter.y, bbox.min.z };
    return worldToBasisXf( basePoint );
}

MR::Vector3f placeBasisOriginOnCuttingPlane(
    const MR::Mesh& mesh, const DataModel::GingivaBasis& basis, const MR::FaceBitSet& bottomFaces )
{
    if ( !bottomFaces.any() )
        return placeBasisOriginOnCuttingPlane( mesh, basis );

    const MR::Plane3f bottomPlane = getPrintableModelBottomPlane( mesh, bottomFaces );

    // Same invariant as the (mesh,basis) overload: GingivaBasis is expected to be orthogonal here.
    const float facialOcclusalDot = MR::dot( basis.facialDir, basis.occlusalDir );
    if ( std::abs( facialOcclusalDot ) > kFacialOcclusalOrthogonalityTolerance )
    {
        Logs::warn(
            "placeBasisOriginOnCuttingPlane(mesh,basis,bottomFaces): non-orthogonal GingivaBasis "
            "(facial.occlusal={:.6f}); orthogonalizing facialDir. Source likely bypassed generateFakeGingivaMesh.",
            facialOcclusalDot );
    }
    const MR::AffineXf3f worldToBasisXf = getWorldToBasisXf( basis );
    const MR::AffineXf3f toWorldXf = worldToBasisXf.inverse();

    const MR::Box3f bbox = mesh.computeBoundingBox( &toWorldXf );
    const MR::Vector3f bboxCenter = bbox.center();
    const MR::Vector3f xyCenterWorld = worldToBasisXf( { bboxCenter.x, bboxCenter.y, 0.f } );

    return bottomPlane.project( xyCenterWorld );
}

MR::AffineXf3f getWorldToBasisXf( const DataModel::GingivaBasis& basis )
{
    const MR::Vector3f facial = VectorUtils::normalComponentOfTo( basis.facialDir, basis.occlusalDir ).normalized();
    return XfUtils::worldToBasis( facial, basis.occlusalDir, basis.basePoint );
}

MR::AffineXf3f getFixtureBasePlacementOffsetXf(
    const DataModel::FixtureBase::Settings& fixtureBaseSettings, const JawType jawType )
{
    const auto offsetIt = fixtureBaseSettings.placementOffsets.find( jawType );
    if ( offsetIt == fixtureBaseSettings.placementOffsets.end() )
        return {};

    const DataModel::FixtureBase::PlacementOffset& offset = offsetIt->second;
    const MR::Matrix3f rotation =
        MR::Matrix3f::rotation( MR::Vector3f::plusZ(), degToRad( offset.rotationAngleDegrees ) );
    return MR::AffineXf3f( rotation, { offset.shiftX, offset.shiftY, 0.f } );
}

std::map<JawType, DataModel::FixtureBase::PlacementOffset> getDefaultFixtureBasePlacementOffsets()
{
    using DataModel::FixtureBase::PlacementOffset;
    return {
        { JawType::Upper, MLHelpers::getConfig<PlacementOffset, "technical.Export.FixtureBaseDefaultOffsets.Upper">() },
        { JawType::Lower,
          MLHelpers::getConfig<PlacementOffset, "technical.Export.FixtureBaseDefaultOffsets.Lower">() } };
}

MR::Expected<DataModel::GingivaResult> makeRawExportGingiva(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const MR::AffineXf3f& toModelXf /*= {}*/ )
{
    // whichever model the jaw is set to: the export only needs the per-stage mesh and its regions
    const auto gingiva = DataModel::getGingiva( jawPair, stageAndJaw.jawType );
    if ( !gingiva )
        return MR::unexpected( fmt::format( "Gingiva is not found; jawType: {}", toString( stageAndJaw.jawType ) ) );

    // in local coordinates; a real gingiva goes through the deform plugin's builder, its deformers and tuning, if any
    auto maybeGingivaRes = gingiva->generatePerStageMesh( stageAndJaw.stageIndex );
    if ( !maybeGingivaRes && std::dynamic_pointer_cast<DataModel::RealGingiva>( gingiva ) )
    {
        // info, not a warning: the console has no deform plugin, and says so on every stage
        Logs::info(
            "Real gingiva of stage {} {}: {}; building it without the deform plugin", stageAndJaw.stageIndex,
            toString( stageAndJaw.jawType ), maybeGingivaRes.error() );
        maybeGingivaRes = buildStageGingiva(
            jawPair, stageAndJaw.jawType, DataModel::GingivaType::RealGingiva, stageAndJaw.stageIndex, false );
    }
    if ( !maybeGingivaRes )
        return maybeGingivaRes; // weird

    dropLooseGingivaPieces( *maybeGingivaRes, stageAndJaw );
    maybeGingivaRes->basis.basePoint = placeBasisOriginOnCuttingPlane( maybeGingivaRes->mesh, maybeGingivaRes->basis );

    if ( toModelXf != MR::AffineXf3f{} )
    {
        auto& gingivaMesh = maybeGingivaRes->mesh;
        gingivaMesh.transform( toModelXf );

        auto& basis = maybeGingivaRes->basis;
        basis.occlusalDir = toModelXf.linearOnly( basis.occlusalDir );
        basis.facialDir = toModelXf.linearOnly( basis.facialDir );
        basis.basePoint = toModelXf( basis.basePoint );
    }

    Logs::debug( "Created raw export gingiva for {} jaw.", toString( stageAndJaw.jawType ) );
    return maybeGingivaRes;
}

MR::Expected<RawExportTeethData> makeRawExportTeeth(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const MR::AffineXf3f& toModelXf /*= {}*/, const bool doCorrectAttachmentsFit /*= false*/ )
{
    RawExportTeethData out;
    out.toXf = toModelXf;

    const AttachmentFitCorrectionParams fitCorrectionParams = loadDefaultAttachmentFitCorrectionParams();

    for ( const auto& tooth :
          CaseExport::getTeethPresentedForExport( jawPair, stageAndJaw.stageIndex, stageAndJaw.jawType ) )
    {
        const auto toothMesh = ( *tooth )->meshPtr();
        if ( !toothMesh )
        {
            return MR::unexpected(
                fmt::format(
                    "Tooth mesh is not found; tooth: {}, jawType: {}, case: {}", toString( tooth.id() ),
                    toString( stageAndJaw.jawType ), DataModel::Case::instance().getCaseName() ) );
        }

        // transform tooth mesh to model coordinate system (get tooth transform on stage in local coordinates - not
        // global !!!)
        auto toothMeshCopy = std::make_shared<MR::Mesh>( *toothMesh );
        const auto toothXf = toModelXf * DataModel::calcToothStageTransform( tooth.value(), stageAndJaw.stageIndex );
        toothMeshCopy->transform( toothXf );

        if ( sAddAttachmentsToPrintableModel() )
        {
            const auto attachments = DataModel::getAttachments( tooth );
            for ( const auto& attachment : attachments )
            {
                if ( !attachment->isAvailableOnStage( stageAndJaw.stageIndex ) )
                    continue;

                if ( attachment->getVolumeModificationType() ==
                     DataModel::Attachment::VolumeModificationType::NO_VOLUME_MODIFICATION )
                    continue;

                if ( const auto mesh = attachment->meshPtr() )
                {
                    auto attCopy = std::make_shared<MR::Mesh>( *mesh );
                    const auto attXf = toothXf * attachment->getXfFromShape();

                    attCopy->transform( attXf );

                    if ( doCorrectAttachmentsFit &&
                         attachment->getVolumeModificationType() ==
                             DataModel::Attachment::VolumeModificationType::VOLUME_ADD )
                    {
                        correctAttachmentFitToTooth(
                            *attCopy, attXf( MR::Vector3f() ), attXf.A * DataModel::AttachmentDirs::toothDir,
                            *toothMeshCopy, fitCorrectionParams );
                    }

                    out.attachments[tooth.id()].push_back(
                        RawExportTeethData::RawAttachment{
                            attachment->getLibraryName(), attachment->getShapeName(), attCopy,
                            attachment->getVolumeModificationType() } );
                }
                else
                {
                    return MR::unexpected(
                        fmt::format(
                            "Attachment mesh is not found; attachment: {}, tooth: {}, case: {}",
                            attachment->getShapeName(), toString( tooth.id() ),
                            DataModel::Case::instance().getCaseName() ) );
                }
            }
        }

        ExportToothData data;
        data.mesh = toothMeshCopy;
        data.buccal = toothXf.linearOnly( ( *tooth )->getBuccalDirection() );
        data.mesial = toothXf.linearOnly( ( *tooth )->getMesialDirection() );
        data.occlusal = toothXf.linearOnly( ( *tooth )->getOcclusalDirection() );
        // crown faces are valid on the untransformed topology, which the copy above preserves
        data.crownFaces = ( *tooth )->getCrownFaces();
        out.teeth[tooth.id()] = data;
    }

    return out;
}

MR::Expected<DentalContainer<ExportToothData>> prepareExportTeethByCutting(
    RawExportTeethData&& raw, const ToothGingivaProtrusionFixInput& gingivaInputData,
    const bool doAddAttachmentsToTeeth )
{
    const auto& relaxParams = MLHelpers::getConfig<
        FixSelfIntersections::RelaxSelfIntersectionsParams,
        "technical.Export.TeethHealer.RelaxSelfIntersectionsParams">();

    DentalContainer<ExportToothData> out;

    for ( auto rawTooth : raw.teeth )
    {
        const ToothID toothId = rawTooth.id();
        ExportToothData& rawToothData = rawTooth.value();
        if ( !rawToothData.mesh )
        {
            continue;
        }

        MR::Mesh& toothMesh = *rawToothData.mesh; // to be changed

        // the bottom trim and the attachment booleans below reindex faces
        const CrownRegionSnapshot crownSnapshot( rawToothData.crownFaces, toothMesh );

        FixSelfIntersections::relaxSelfIntersections( toothMesh, relaxParams );

        const auto maybeMeshChanged = fixTeethProtrusionToGingivaBottom(
            toothMesh, gingivaInputData.gingivaMesh, gingivaInputData.gingivaRegions.bottom,
            gingivaInputData.gingivaOcclusalDir, toothId );
        if ( !maybeMeshChanged )
        {
            return MR::unexpected(
                fmt::format(
                    "Failed to fix tooth {} protrusion through gingiva bottom, reason: {}", toString( toothId ),
                    maybeMeshChanged.error() ) );
        }

        if ( doAddAttachmentsToTeeth )
        {
            const auto dentalBooleanParams = MLHelpers::getConfig<
                DentalBoolean::DentalBooleanWithMeshHealingParams,
                "technical.PrintableModelGenerator.DentalBooleanWithMeshHealingParams">();

            const auto& attachments = raw.attachments[toothId];
            for ( const auto& attachment : attachments )
            {
                // the subtractive ones are cut out of the whole model later, after the fillers are merged in
                if ( !attachment.mesh ||
                     attachment.volumeModificationType != DataModel::Attachment::VolumeModificationType::VOLUME_ADD )
                {
                    continue;
                }

                const MR::Mesh& attachmentMesh = *attachment.mesh;

                const DentalBoolean::MeshHealedCallback onToothMeshHealed =
                    DentalBoolean::followHealing( rawToothData.attachmentsFaces );

                // Intentionally NOT tracking attachment-mesh (B) healing: if B is healed, the new faces are
                // heal-patches to fix self-intersections/holes, not part of the attachment shape as designed.
                // Mapping the original valid-faces set keeps attachmentsFaces semantic: "result faces that came
                // from the library attachment geometry", excluding heal artifacts.

                MR::BooleanResultMapper mapper;
                if ( auto boolRes = DentalBoolean::dentalBooleanWithMeshHealing(
                         toothMesh, attachmentMesh, MR::BooleanOperation::Union, {}, &mapper, {}, dentalBooleanParams,
                         {}, onToothMeshHealed, {} ) )
                {
                    toothMesh = std::move( boolRes.mesh );

                    // Forward previously-accumulated attachment faces through A-side of THIS boolean;
                    // needed when a tooth has more than one attachment (otherwise bits from prior iterations
                    // remain in the previous toothMesh index space and become stale after toothMesh is replaced).
                    rawToothData.attachmentsFaces =
                        mapper.map( rawToothData.attachmentsFaces, MR::BooleanResultMapper::MapObject::A );
                    rawToothData.attachmentsFaces |=
                        mapper.map( attachmentMesh.topology.getValidFaces(), MR::BooleanResultMapper::MapObject::B );
                }
                else
                {
                    return MR::unexpected(
                        fmt::format(
                            "Failed to apply attachment '{}' to tooth {}. Case: {}. Error: {}", attachment.shapeName,
                            toString( toothId ), DataModel::Case::instance().getCaseName(), boolRes.errorString ) );
                }
            }
        }

        rawToothData.crownFaces = crownSnapshot.transferTo( toothMesh );

        out[toothId] = std::move( rawToothData );
    }

    return out;
}

// EK: TODO: get rid of it after improvement of the trimline generation algorithm
MR::Expected<DentalContainer<ExportToothData>> prepareExportTeeth(
    RawExportTeethData&& raw, const std::optional<ToothGingivaProtrusionFixInput>& params )
{
    const auto& relaxParams = MLHelpers::getConfig<
        FixSelfIntersections::RelaxSelfIntersectionsParams,
        "technical.Export.TeethHealer.RelaxSelfIntersectionsParams">();

    DentalContainer<ExportToothData> out;

    float gingivaBottomCoord{ 0.f };
    if ( params.has_value() )
    {
        MR::VertId gingivaBottomVert;
        std::tie( gingivaBottomVert, gingivaBottomCoord ) =
            GeometryUtils::findMinVertAndCoord( params->gingivaMesh, params->gingivaOcclusalDir );
    }

    for ( auto rawTooth : raw.teeth )
    {
        const ToothID toothId = rawTooth.id();
        ExportToothData& rawToothData = rawTooth.value();
        if ( !rawToothData.mesh )
        {
            continue;
        }

        MR::Mesh& toothMesh = *rawToothData.mesh; // to be changed

        // the attachment booleans below reindex faces
        const CrownRegionSnapshot crownSnapshot( rawToothData.crownFaces, toothMesh );

        FixSelfIntersections::relaxSelfIntersections( toothMesh, relaxParams );

        if ( params.has_value() )
        {
            const auto maybeMeshChanged =
                fixTeethProtrusionToGingivaBottomKeepTopo( toothMesh, gingivaBottomCoord, *params );
            if ( !maybeMeshChanged )
            {
                return MR::unexpected(
                    fmt::format(
                        "Failed to fix tooth {} protrusion through gingiva bottom, reason: {}", toString( toothId ),
                        maybeMeshChanged.error() ) );
            }
        }

        if ( sAddAttachmentsToPrintableModel() )
        {
            const auto dentalBooleanParams = MLHelpers::getConfig<
                DentalBoolean::DentalBooleanWithMeshHealingParams,
                "technical.PrintableModelGenerator.DentalBooleanWithMeshHealingParams">();

            const auto& attachments = raw.attachments[toothId];
            for ( const auto& attachment : attachments )
            {
                // matches prepareExportTeethByCutting(): the subtractive ones do not reach the teeth at all
                if ( !attachment.mesh ||
                     attachment.volumeModificationType != DataModel::Attachment::VolumeModificationType::VOLUME_ADD )
                {
                    continue;
                }

                const MR::Mesh& attachmentMesh = *attachment.mesh;

                const DentalBoolean::MeshHealedCallback onToothMeshHealed =
                    DentalBoolean::followHealing( rawToothData.attachmentsFaces );

                // Intentionally NOT tracking attachment-mesh (B) healing: if B is healed, the new faces are
                // heal-patches to fix self-intersections/holes, not part of the attachment shape as designed.
                // Mapping the original valid-faces set keeps attachmentsFaces semantic: "result faces that came
                // from the library attachment geometry", excluding heal artifacts.

                MR::BooleanResultMapper mapper;
                if ( auto boolRes = DentalBoolean::dentalBooleanWithMeshHealing(
                         toothMesh, attachmentMesh, MR::BooleanOperation::Union, {}, &mapper, {}, dentalBooleanParams,
                         {}, onToothMeshHealed, {} ) )
                {
                    toothMesh = std::move( boolRes.mesh );

                    // Forward previously-accumulated attachment faces through A-side of THIS boolean;
                    // needed when a tooth has more than one attachment (otherwise bits from prior iterations
                    // remain in the previous toothMesh index space and become stale after toothMesh is replaced).
                    rawToothData.attachmentsFaces =
                        mapper.map( rawToothData.attachmentsFaces, MR::BooleanResultMapper::MapObject::A );
                    rawToothData.attachmentsFaces |=
                        mapper.map( attachmentMesh.topology.getValidFaces(), MR::BooleanResultMapper::MapObject::B );
                }
                else
                {
                    return MR::unexpected(
                        fmt::format(
                            "Failed to apply attachment '{}' to tooth {}. Case: {}. Error: {}", attachment.shapeName,
                            toString( toothId ), DataModel::Case::instance().getCaseName(), boolRes.errorString ) );
                }
            }
        }

        rawToothData.crownFaces = crownSnapshot.transferTo( toothMesh );

        out[toothId] = std::move( rawToothData );
    }

    return out;
}

std::optional<DataModel::PrintableModelGeometry> generatePrintableModel(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const MR::ProgressCallback progressCallback, const bool doCorrectAttachmentsFit /*= false*/ )
{
    const std::string errorInfo = fmt::format(
        "; case: {}, stage: {}, jawType: {}, error: ", DataModel::Case::instance().getCaseName(),
        stageAndJaw.stageIndex, toString( stageAndJaw.jawType ) );

    auto maybeRawExportGingivaRes = makeRawExportGingiva( jawPair, stageAndJaw );
    if ( !maybeRawExportGingivaRes )
    {
        Logs::error( "Failed to get gingiva for printable model{}{}", errorInfo, maybeRawExportGingivaRes.error() );
        return std::nullopt;
    }

    auto [gingivaMesh, gingivaRegions, gingivaBasis] = std::move( *maybeRawExportGingivaRes );

    auto maybeRawExportTeeth = makeRawExportTeeth( jawPair, stageAndJaw, {}, doCorrectAttachmentsFit );
    if ( !maybeRawExportTeeth )
    {
        Logs::error( "Failed to get teeth for printable model{}{}", errorInfo, maybeRawExportTeeth.error() );
        return std::nullopt;
    }

    ToothGingivaProtrusionFixInput gingivaInputData;
    gingivaInputData.gingivaMesh = gingivaMesh;
    gingivaInputData.gingivaRegions = gingivaRegions;
    gingivaInputData.gingivaOcclusalDir = gingivaBasis.occlusalDir;

    const auto maybeFinalExportTeeth = prepareExportTeethByCutting(
        std::move( *maybeRawExportTeeth ), gingivaInputData, sAddAttachmentsToPrintableModel() );

    if ( !maybeFinalExportTeeth )
    {
        Logs::error( "Failed to prepare teeth for printable model{}{}", errorInfo, maybeFinalExportTeeth.error() );
        return std::nullopt;
    }

    const auto& exportTeethData = *maybeFinalExportTeeth;

    // result mesh: gingiva with teeth with attachments
    MR::Mesh printableModelMesh = std::move( gingivaMesh );

    // result regions
    DataModel::PrintableModelRegions modelRegions;

    const DentalBoolean::MeshHealedCallback updatePrintableModelRegionsAfterHealing =
        DentalBoolean::followHealing( modelRegions );

    modelRegions.bottom = std::move( gingivaRegions.bottom );
    modelRegions.interproximal = std::move( gingivaRegions.interproximal );

    // add tooth-by-tooth sequentially to control all the crowns' bitsets
    int processed = 0;
    for ( const auto& exportToothData : exportTeethData )
    {
        const ToothID tid = exportToothData.id();
        const MR::Mesh& toothMesh = *exportToothData->mesh;

        MR::BooleanResultMapper mapper;
        auto dentalBooleanParams = MLHelpers::getConfig<
            DentalBoolean::DentalBooleanWithMeshHealingParams,
            "technical.PrintableModelGenerator.DentalBooleanWithMeshHealingParams">();

        if ( auto boolRes = DentalBoolean::dentalBooleanWithMeshHealing(
                 printableModelMesh, toothMesh, MR::BooleanOperation::Union, {}, &mapper, {}, dentalBooleanParams, {},
                 updatePrintableModelRegionsAfterHealing, {}, &modelRegions.bottom ) )
        {
            printableModelMesh = std::move( boolRes.mesh );

            modelRegions.update( mapper, MR::BooleanResultMapper::MapObject::A );

            const MR::FaceBitSet& wholeToothFaces = toothMesh.topology.getValidFaces();
            if ( exportToothData->crownFaces && exportToothData->crownFaces->any() )
            {
                MR::FaceBitSet grownCrownFaces = *exportToothData->crownFaces;
                // the crown is bounded by the margin line only, so the dilation walks the neck down
                MR::dilateRegion( toothMesh, grownCrownFaces, sCrownRegionApicalExpansion() );
                modelRegions.crowns[tid] = mapper.map( grownCrownFaces, MR::BooleanResultMapper::MapObject::B );

                if ( modelRegions.crowns[tid].none() )
                    Logs::warn(
                        "generatePrintableModel: crown region of tooth {} did not survive the boolean, falling back to the whole tooth",
                        tid.fdi() );
            }

            // a tooth without an explicit crown region is marked as a crown as a whole, as it was before
            if ( modelRegions.crowns[tid].none() )
                modelRegions.crowns[tid] = mapper.map( wholeToothFaces, MR::BooleanResultMapper::MapObject::B );

            int extraComponents = 0;
            MR::FaceBitSet toothRegionOnModel = MR::MeshComponents::getLargestComponent(
                { printableModelMesh, &modelRegions.crowns[tid] }, MR::MeshComponents::FaceIncidence::PerEdge, nullptr,
                0.f, &extraComponents );
            if ( extraComponents > 0 )
            {
                Logs::warn(
                    "generatePrintableModel: region of tooth {} came out in {} pieces, kept the largest by area ({} of {} faces)",
                    tid.fdi(), extraComponents + 1, toothRegionOnModel.count(), modelRegions.crowns[tid].count() );
                modelRegions.crowns[tid] = std::move( toothRegionOnModel );
            }

            if ( exportToothData->attachmentsFaces.any() )
            {
                // emplace a new region, from the B-mesh
                modelRegions.attachments[tid] =
                    mapper.map( exportToothData->attachmentsFaces, MR::BooleanResultMapper::MapObject::B );

                modelRegions.crowns[tid] -= modelRegions.attachments[tid];
            }

            {
                const auto [_, numComps] = MR::MeshComponents::getAllComponentsMap( printableModelMesh );
                Logs::info(
                    "generatePrintableModel: after tooth {} merge; faces={}, components={}, crowns[{}]={}", tid.fdi(),
                    printableModelMesh.topology.getValidFaces().count(), numComps, tid.fdi(),
                    modelRegions.crowns[tid].count() );
            }

            progressCallback( float( ++processed ) / exportTeethData.count() );
        }
        else
        {
            Logs::error(
                "Error during boolean union of an intermediate printableModelMesh and tooth {}: {}", tid.fdi(),
                boolRes.errorString );
            return std::nullopt;
        }
    }

    dropDebris( printableModelMesh, modelRegions );

    // place origin to cutting plane (accurate: projects onto the actual physical bottom plane)
    gingivaBasis.basePoint = placeBasisOriginOnCuttingPlane( printableModelMesh, gingivaBasis, modelRegions.bottom );

    {
        const auto [_, numComps] = MR::MeshComponents::getAllComponentsMap( printableModelMesh );
        Logs::info(
            "generatePrintableModel: final printable model for {}; faces={}, components={}", toString( stageAndJaw ),
            printableModelMesh.topology.getValidFaces().count(), numComps );
    }

    return DataModel::PrintableModelGeometry{
        .mesh = std::move( printableModelMesh ), .basis = gingivaBasis, .regions = std::move( modelRegions ) };
}

DentalContainer<MR::FaceBitSet> makeCrownsWithAttachments( const DataModel::PrintableModelRegions& regions )
{
    auto result = regions.crowns;
    for ( const auto& it : regions.attachments )
        result[it.id()] |= *it;
    return result;
}

// Only the trimline types that follow the gingiva build it, so the others never fail on it.
static MR::Expected<MR::Mesh> sMakeTrimlineGingivaMesh(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const MR::AffineXf3f& toModelMeshXf )
{
    auto gingivaExp = makeRawExportGingiva( jawPair, stageAndJaw, toModelMeshXf );
    if ( !gingivaExp.has_value() )
    {
        Logs::error(
            "Trimline cannot be calculated since export-gingiva-mesh cannot be prepared for jaw: {}, stage: {}. Error: {}",
            toString( stageAndJaw.jawType ), stageAndJaw.stageIndex, gingivaExp.error() );
        return MR::unexpected( std::move( gingivaExp.error() ) );
    }
    return std::move( gingivaExp->mesh );
}

bool computeAndSetPrintableModelTrimline(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::PrintableModel>& initPrintableModel, const TRIMLINE_USER_POINTS_TYPE trimlineType,
    const DataModel::ScallopedTrimlineParams& trimlineParams )
{
    const MR::AffineXf3f toModelMeshXf = initPrintableModel->xf().inverse();

    auto rawTeethExp = makeRawExportTeeth( jawPair, stageAndJaw, toModelMeshXf );
    if ( !rawTeethExp.has_value() )
    {
        Logs::error(
            "Trimline cannot be calculated since export teeth cannot be prepared for jaw: {}, stage: {}. Error: {}",
            toString( stageAndJaw.jawType ), stageAndJaw.stageIndex, rawTeethExp.error() );
        return false;
    }

    const auto teethExp = prepareExportTeeth( std::move( rawTeethExp.value() ), {} );
    if ( !teethExp )
    {
        Logs::error(
            "Trimline cannot be calculated since export teeth cannot be prepared for jaw: {}, stage: {}. Error: {}",
            toString( stageAndJaw.jawType ), stageAndJaw.stageIndex, teethExp.error() );
        return false;
    }
    const auto& teeth = teethExp.value();

    DentalContainer<std::shared_ptr<MR::Mesh>> teethMeshes;
    DentalContainer<MR::Matrix3f> teethBases;
    // crown regions come from the prepared teeth: on the raw ones they do not match the reindexed topology
    DentalContainer<std::optional<MR::FaceBitSet>> crownParts;

    for ( const auto& meshIt : teeth )
    {
        teethBases[meshIt.id()] = { meshIt->mesial, meshIt->buccal, meshIt->occlusal };
        teethMeshes[meshIt.id()] = meshIt->mesh;
        crownParts[meshIt.id()] = meshIt->crownFaces;
    }

    const float pointVerticalShift = sGetTrimlineBackSidePointVerticalShift();
    const MR::Mesh& initModelMesh = *initPrintableModel->meshPtr();
    const DataModel::PrintableModelRegions& initModelRegions = initPrintableModel->getRegions();
    const DentalContainer<MR::FaceBitSet> crownsWithAttachments = makeCrownsWithAttachments( initModelRegions );
    const MR::FaceBitSet& trimlineAllowedRegionOnPM =
        TrimlineExportUtils::getPrintableModelAllowedRegionForTrimline( initPrintableModel );

    MR::Expected<std::vector<MR::MeshTriPoint>> trimline;

    Logs::debug( "Computing trimline: {}", magic_enum::enum_name( trimlineType ) );

    switch ( trimlineType )
    {
    case TRIMLINE_USER_POINTS_TYPE::BASIC:
        {
            const auto gingivaMesh = sMakeTrimlineGingivaMesh( jawPair, stageAndJaw, toModelMeshXf );
            if ( !gingivaMesh )
                return false;
            trimline = TrimlineExportUtils::makeMinimalTrimline(
                teethMeshes, teethBases, *gingivaMesh, initModelMesh, pointVerticalShift, trimlineAllowedRegionOnPM );
            break;
        }
    case TRIMLINE_USER_POINTS_TYPE::SCALLOPED:
        {
            trimline = TrimlineExportUtils::makeMinimalTrimlineFeaturedByGingivaTeethBoundary(
                teethMeshes, teethBases, initModelMesh, pointVerticalShift,
                TrimlineExportUtils::POINT_COMPUTE_METHOD::BLACK_TRIANGLES, crownParts, trimlineAllowedRegionOnPM,
                crownsWithAttachments );
            break;
        }
    case TRIMLINE_USER_POINTS_TYPE::SCALLOPED_BY_DIRS:
        {
            trimline = TrimlineExportUtils::makeMinimalTrimlineFeaturedByGingivaTeethBoundary(
                teethMeshes, teethBases, initModelMesh, pointVerticalShift,
                TrimlineExportUtils::POINT_COMPUTE_METHOD::DIRECTIONS, crownParts, trimlineAllowedRegionOnPM,
                crownsWithAttachments );
            break;
        }
    case TRIMLINE_USER_POINTS_TYPE::SCALLOPED_BY_TEETH:
        {
            const auto gingivaMesh = sMakeTrimlineGingivaMesh( jawPair, stageAndJaw, toModelMeshXf );
            if ( !gingivaMesh )
                return false;
            trimline = TrimlineExportUtils::makeMinimalTrimlineFeaturedByTeeth(
                teethMeshes, teethBases, *gingivaMesh, initModelMesh, pointVerticalShift, crownParts,
                trimlineAllowedRegionOnPM );
            break;
        }
    case TRIMLINE_USER_POINTS_TYPE::SCALLOPED_BY_MARKED_PRINTABLE_MODEL:
        {
            trimline = TrimlineExportUtils::makeMinimalTrimlineFeaturedByMarkedPrintableModel(
                initModelMesh, pointVerticalShift, crownsWithAttachments, initModelRegions.fillers, teethBases,
                trimlineAllowedRegionOnPM );
            break;
        }
    case TRIMLINE_USER_POINTS_TYPE::SCALLOPED_PARAMETRISED:
        {
            trimline = TrimlineExportUtils::makeParametrisedScallopedTrimline(
                initModelMesh, pointVerticalShift, crownsWithAttachments, initModelRegions.fillers, teethBases,
                trimlineParams, trimlineAllowedRegionOnPM );
            break;
        }
    default:
        Logs::error( "generatePrintableModelTrimline: trimline type not implemented: {}", (int)trimlineType );
        break;
    }

    if ( trimline )
    {
        initPrintableModel->setTrimline( *trimline );
        initPrintableModel->setTrimlineType( trimlineType );
    }
    else
    {
        Logs::error( "generatePrintableModelTrimline: failed to build trimline" );
    }

    return bool( trimline );
}

// Walks the same teeth as makeRawExportTeeth(), so that a true answer really means there is something to cut
static bool sHasPressurePointOnStage(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw )
{
    for ( const auto& tooth :
          CaseExport::getTeethPresentedForExport( jawPair, stageAndJaw.stageIndex, stageAndJaw.jawType ) )
    {
        for ( const auto& attachment : DataModel::getAttachments( tooth ) )
        {
            if ( attachment->getVolumeModificationType() ==
                     DataModel::Attachment::VolumeModificationType::VOLUME_SUBTRACT &&
                 attachment->isAvailableOnStage( stageAndJaw.stageIndex ) )
                return true;
        }
    }
    return false;
}

MR::Expected<std::optional<DataModel::PrintableModelExtension>> computePrintableModelWithSubtractedAttachments(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::PrintableModel>& initPrintableModel, const MR::ProgressCallback progressCallback )
{
    if ( !initPrintableModel || !initPrintableModel->meshPtr() )
    {
        const std::string error =
            fmt::format( "No printable model found to subtract the pressure points for {}.", toString( stageAndJaw ) );
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    // checked before makeRawExportTeeth(), which copies the mesh of every tooth of the jaw
    if ( !sAddAttachmentsToPrintableModel() || !sHasPressurePointOnStage( jawPair, stageAndJaw ) )
        return std::nullopt;

    const MR::AffineXf3f toModelMeshXf = initPrintableModel->xf().inverse();

    auto maybeRawExportTeeth = makeRawExportTeeth( jawPair, stageAndJaw, toModelMeshXf );
    if ( !maybeRawExportTeeth )
    {
        const std::string error = fmt::format(
            "Failed to collect the pressure points for {}; error: {}", toString( stageAndJaw ),
            maybeRawExportTeeth.error() );
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    std::vector<std::pair<ToothID, std::shared_ptr<MR::Mesh>>> pressurePoints;
    for ( const auto& toothAttachments : maybeRawExportTeeth->attachments )
    {
        for ( const auto& attachment : *toothAttachments )
        {
            if ( attachment.mesh &&
                 attachment.volumeModificationType == DataModel::Attachment::VolumeModificationType::VOLUME_SUBTRACT )
                pressurePoints.emplace_back( toothAttachments.id(), attachment.mesh );
        }
    }

    if ( pressurePoints.empty() )
        return std::nullopt;

    MR::Mesh modelMesh = *initPrintableModel->meshPtr(); // to be changed
    DataModel::PrintableModelRegions modelRegions = initPrintableModel->getRegions();

    const DentalBoolean::MeshHealedCallback updateModelRegionsAfterHealing =
        DentalBoolean::followHealing( modelRegions );

    const auto dentalBooleanParams = MLHelpers::getConfig<
        DentalBoolean::DentalBooleanWithMeshHealingParams,
        "technical.PrintableModelGenerator.DentalBooleanWithMeshHealingParams">();

    int processed = 0;
    for ( const auto& [toothId, pressurePointMesh] : pressurePoints )
    {
        MR::BooleanResultMapper mapper;
        auto boolRes = DentalBoolean::dentalBooleanWithMeshHealing(
            modelMesh, *pressurePointMesh, MR::BooleanOperation::DifferenceAB, {}, &mapper, {}, dentalBooleanParams, {},
            updateModelRegionsAfterHealing, {}, &modelRegions.bottom );
        if ( !boolRes )
        {
            const std::string error = fmt::format(
                "Failed to subtract a pressure point of tooth {} from printable model for {}; error: {}",
                toString( toothId ), toString( stageAndJaw ), boolRes.errorString );
            Logs::error( "{}", error );
            return MR::unexpected( error );
        }

        modelMesh = std::move( boolRes.mesh );

        // the cut-away crown faces drop out through the A-map, the recess walls come in from the B-side
        modelRegions.update( mapper, MR::BooleanResultMapper::MapObject::A );
        modelRegions.attachments[toothId] |=
            mapper.map( pressurePointMesh->topology.getValidFaces(), MR::BooleanResultMapper::MapObject::B );

        progressCallback( float( ++processed ) / float( pressurePoints.size() ) );
    }

    Logs::info(
        "Subtracted {} pressure point(s) from the printable model for {}", pressurePoints.size(),
        toString( stageAndJaw ) );

    // the regions mapped through the booleans are exact, no carrying by proximity is needed
    return DataModel::PrintableModelExtension{ .mesh = std::move( modelMesh ), .regions = std::move( modelRegions ) };
}

std::optional<DataModel::PrintableModelExtension> computeHollowPrintableModel(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const std::shared_ptr<DataModel::PrintableModel>& initPrintableModel, const HollowModelParams& hollowModelParams,
    const MR::ProgressCallback /*progressCallback*/ )
{
    const std::string stageAndJawStr = toString( stageAndJaw );

    if ( !initPrintableModel )
    {
        Logs::error( "No printable model found for {}.", stageAndJawStr );
        return std::nullopt;
    }

    const DataModel::PrintableModelType initModelType = initPrintableModel->getModelType();
    if ( initModelType == DataModel::PrintableModelType::HollowOpen ||
         initModelType == DataModel::PrintableModelType::HollowClosed )
    {
        Logs::warn( "Printable model is already hollow for {}.", stageAndJawStr );
        return DataModel::PrintableModelExtension{
            .mesh = *initPrintableModel->meshPtr(), .regions = initPrintableModel->getRegions() };
    }

    auto maybeModelRes = sGetHollowPrintableModelMesh( jawPair, stageAndJaw, initPrintableModel, hollowModelParams );
    if ( !maybeModelRes )
    {
        Logs::error(
            "Failed hollow printable model generation for {}. Error: {}", stageAndJawStr, maybeModelRes.error() );
        return std::nullopt;
    }

    const DataModel::PrintableModelType modelType = hollowModelParams.closed
        ? DataModel::PrintableModelType::HollowClosed
        : DataModel::PrintableModelType::HollowOpen;

    // the solid model's regions carried onto the hollow topology, and only the inner/bottom the generator made merged
    // in: closed hollow emits no bottom, so overwriting would wipe the carried one
    DataModel::PrintableModelRegions mergedRegions = DataModel::remapPrintableModelRegions(
        initPrintableModel->getRegions(), *initPrintableModel->meshPtr(), maybeModelRes->mesh, initModelType );
    if ( maybeModelRes->regions.inner.any() )
        mergedRegions.inner = std::move( maybeModelRes->regions.inner );
    if ( maybeModelRes->regions.bottom.any() )
        mergedRegions.bottom = std::move( maybeModelRes->regions.bottom );
    // Defensive: the carrying matches by spatial proximity, so it can leak inner-shell
    // faces into crown/attachment regions. Bottom has priority over inner there (inner -= bottom);
    // mirror the same ordering here.
    for ( auto a : mergedRegions.attachments )
        *a -= mergedRegions.inner;
    for ( auto c : mergedRegions.crowns )
        *c -= mergedRegions.inner;
    mergedRegions.fillers -= mergedRegions.inner;
    mergedRegions.interproximal -= mergedRegions.inner;
    mergedRegions.inner -= mergedRegions.bottom;

    return DataModel::PrintableModelExtension{
        .mesh = std::move( maybeModelRes->mesh ), .regions = std::move( mergedRegions ), .type = modelType };
}

std::optional<DataModel::PrintableModelExtension> computeExpandShrinkOnPrintableModel(
    const std::shared_ptr<DataModel::PrintableModel> initPrintableModel, const StageAndJaw& stageAndJaw,
    const MR::ProgressCallback progressCallback, const ExpandShrinkParams& expandShrinkParams,
    const HollowModelParams& hollowModelParams )
{
    const MR::Mesh& initModelMesh = *initPrintableModel->meshPtr();

    const std::string stageAndJawStr = toString( stageAndJaw );
    const DataModel::PrintableModelType modelType = initPrintableModel->getModelType();

    float voxelSize = expandShrinkParams.voxelSize;
    if ( modelType == DataModel::PrintableModelType::HollowClosed ||
         modelType == DataModel::PrintableModelType::HollowOpen )
    {
        // to avoid some voxel-size-related issues
        voxelSize = std::min( hollowModelParams.voxelSize, voxelSize );
    }

    Logs::debug( "Voxel size for expand-shrink operation: {}", voxelSize );
    const size_t initVertsCount = initModelMesh.topology.getValidVerts().count();
    const size_t initFacesCount = initModelMesh.topology.getValidFaces().count();
    Logs::debug(
        "Printable model before expand/shrink: {}, vertices {}, faces {}", stageAndJawStr, initVertsCount,
        initFacesCount );

    MR::GeneralOffsetParameters shellParams;
    shellParams.voxelSize = voxelSize;
    shellParams.callBack = progressCallback;

    MR::Expected<MR::Mesh> maybeOffsetMesh;
    if ( modelType == DataModel::PrintableModelType::HollowClosed )
    {
        // EK: to preserve the inner component of a HollowClosed model
        shellParams.signDetectionMode = MR::SignDetectionMode::OddCrossings;
        shellParams.mode = MR::OffsetMode::Standard;

        // EK: forbidden to use MR::doubleOffsetMesh() because of OpenVDB limitations
        maybeOffsetMesh = MR::generalOffsetMesh( initModelMesh, expandShrinkParams.offset, { shellParams } );
        if ( maybeOffsetMesh )
            maybeOffsetMesh = MR::generalOffsetMesh( *maybeOffsetMesh, -expandShrinkParams.offset, { shellParams } );
    }
    else
    {
        maybeOffsetMesh = MR::doubleOffsetMesh(
            initModelMesh, expandShrinkParams.offset, -expandShrinkParams.offset, { shellParams } );
    }

    if ( !maybeOffsetMesh )
    {
        Logs::error(
            "Failed expand-shrink of printable model for {}. Error: {}", stageAndJawStr, maybeOffsetMesh.error() );
        return std::nullopt;
    }

    MR::Mesh updatedModelMesh = std::move( *maybeOffsetMesh );
    MeshFixingUtils::removeSmallComponentsByArea( updatedModelMesh, 10.f ); // 10 mm^2, important after voxel operations

    {
        MR::DecimateSettings decimParams;
        decimParams.maxDeletedFaces =
            static_cast<int>( updatedModelMesh.topology.getValidFaces().count() - initFacesCount );
        decimParams.maxTriangleAspectRatio = 5.f;
        decimParams.progressCallback = MR::subprogress( progressCallback, 0.5f, 1.0f );
        MR::decimateMesh( updatedModelMesh, decimParams );
        updatedModelMesh.pack(); // important !!
    }

    Logs::debug(
        "Printable model after expand/shrink: {}, vertices {}, faces {}", toString( stageAndJaw ),
        updatedModelMesh.topology.getValidVerts().count(), updatedModelMesh.topology.getValidFaces().count() );

    constexpr float associationDist = 0.01f; // 0 + 10 um
    auto regions = DataModel::remapPrintableModelRegions(
        initPrintableModel->getRegions(), initModelMesh, updatedModelMesh, modelType, associationDist );
    auto trimlinePoints = DataModel::projectTrimlinePoints( initPrintableModel->getTrimlinePoints(), updatedModelMesh );

    // the regions carried by proximity, a little further than the offset moved the surface, and the trimline with them
    return DataModel::PrintableModelExtension{
        .mesh = std::move( updatedModelMesh ),
        .regions = std::move( regions ),
        .trimlinePoints = std::move( trimlinePoints ) };
}

std::optional<DataModel::PrintableModelExtension> computeExpandOnPrintableModel(
    const std::shared_ptr<DataModel::PrintableModel> initPrintableModel, const StageAndJaw& stageAndJaw,
    const MR::ProgressCallback progressCallback, const ExpandParams& expandParams,
    const HollowModelParams& hollowModelParams )
{
    const MR::Mesh& initModelMesh = *initPrintableModel->meshPtr();

    const std::string stageAndJawStr = toString( stageAndJaw );
    const DataModel::PrintableModelType modelType = initPrintableModel->getModelType();

    float voxelSize = expandParams.voxelSize;
    if ( modelType == DataModel::PrintableModelType::HollowClosed ||
         modelType == DataModel::PrintableModelType::HollowOpen )
    {
        // to avoid some voxel-size-related issues
        voxelSize = std::min( hollowModelParams.voxelSize, voxelSize );
    }

    Logs::debug( "Voxel size for expand operation: {}", voxelSize );
    const size_t initVertsCount = initModelMesh.topology.getValidVerts().count();
    const size_t initFacesCount = initModelMesh.topology.getValidFaces().count();
    Logs::debug(
        "Printable model before expand: {}, vertices {}, faces {}", stageAndJawStr, initVertsCount, initFacesCount );

    MR::GeneralOffsetParameters shellParams;
    shellParams.voxelSize = voxelSize;
    shellParams.callBack = MR::subprogress( progressCallback, 0.0f, 0.5f );

    MR::Expected<MR::Mesh> maybeOffsetMesh;
    if ( modelType == DataModel::PrintableModelType::HollowClosed )
    {
        // EK: to preserve the inner component of a HollowClosed model
        shellParams.signDetectionMode = MR::SignDetectionMode::OddCrossings;
        shellParams.mode = MR::OffsetMode::Standard;
    }

    maybeOffsetMesh = MR::generalOffsetMesh( initModelMesh, expandParams.offset, { shellParams } );

    if ( !maybeOffsetMesh )
    {
        Logs::error( "Failed expand of printable model for {}. Error: {}", stageAndJawStr, maybeOffsetMesh.error() );
        return std::nullopt;
    }

    MR::Mesh updatedModelMesh = std::move( *maybeOffsetMesh );
    MeshFixingUtils::removeSmallComponentsByArea( updatedModelMesh, 10.f ); // 10 mm^2, important after voxel operations

    {
        MR::DecimateSettings decimParams;
        decimParams.maxDeletedFaces =
            static_cast<int>( updatedModelMesh.topology.getValidFaces().count() - initFacesCount );
        decimParams.maxTriangleAspectRatio = 5.f;
        decimParams.progressCallback = MR::subprogress( progressCallback, 0.5f, 1.0f );
        MR::decimateMesh( updatedModelMesh, decimParams );
        updatedModelMesh.pack(); // important !!
    }

    Logs::debug(
        "Printable model after expand: {}, vertices {}, faces {}", toString( stageAndJaw ),
        updatedModelMesh.topology.getValidVerts().count(), updatedModelMesh.topology.getValidFaces().count() );

    const float associationDist = expandParams.offset + 0.01f; // + 10 um
    auto regions = DataModel::remapPrintableModelRegions(
        initPrintableModel->getRegions(), initModelMesh, updatedModelMesh, modelType, associationDist );
    auto trimlinePoints = DataModel::projectTrimlinePoints( initPrintableModel->getTrimlinePoints(), updatedModelMesh );

    // the regions carried by proximity, a little further than the offset moved the surface, and the trimline with them
    return DataModel::PrintableModelExtension{
        .mesh = std::move( updatedModelMesh ),
        .regions = std::move( regions ),
        .trimlinePoints = std::move( trimlinePoints ) };
}

MR::Expected<std::optional<DataModel::PrintableModelExtension>> computePrintableModelWithLabelOnGingiva(
    const std::shared_ptr<DataModel::PrintableModel> initPrintableModel,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const LabelOnGingivaParams& labelOnGingivaParams, const MR::ProgressCallback /*progressCallback*/ )
{
    const std::string stageAndJawStr = toString( stageAndJaw );

    if ( !initPrintableModel )
    {
        const std::string error = fmt::format( "No printable model found for {}.", stageAndJawStr );
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    if ( initPrintableModel->hasLabelOnGingiva() )
    {
        Logs::warn( "Printable model has already been labeled on gingiva for {}.", stageAndJawStr );
        return std::nullopt;
    }

    if ( !initPrintableModel->getBasis() )
    {
        const std::string error = fmt::format( "Printable model has no basis for {}.", stageAndJawStr );
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    const DataModel::PrintableModelType modelType = initPrintableModel->getModelType();

    auto maybeModelRes = getPrintableModelWithLabelOnGingiva(
        jawPair, *initPrintableModel->meshPtr(), initPrintableModel->getRegions(), stageAndJaw,
        initPrintableModel->xf().inverse(), labelOnGingivaParams, modelType, *initPrintableModel->getBasis() );

    if ( !maybeModelRes )
    {
        const std::string error =
            fmt::format( "Failed to add label to printable model on gingiva for {}", stageAndJawStr );
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    return DataModel::PrintableModelExtension{
        .mesh = std::move( maybeModelRes->mesh ),
        .regions = std::move( maybeModelRes->regions ),
        .addsLabelOnGingiva = true };
}

MR::Expected<std::optional<DataModel::PrintableModelExtension>> computePrintableModelWithLabelOnTooth(
    const std::shared_ptr<DataModel::PrintableModel> initPrintableModel,
    const std::shared_ptr<DataModel::JawPair>& jawPair, const StageAndJaw& stageAndJaw,
    const LabelOnToothParams& labelOnToothParams, const MR::ProgressCallback /*progressCallback*/ )
{
    const std::string stageAndJawStr = toString( stageAndJaw );

    if ( !initPrintableModel )
    {
        const std::string error = fmt::format( "No printable model found for {}.", stageAndJawStr );
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    if ( initPrintableModel->hasLabelOnTooth() )
    {
        Logs::warn( "Printable model has already been labeled on tooth for {}.", stageAndJawStr );
        return std::nullopt;
    }

    const DataModel::PrintableModelType modelType = initPrintableModel->getModelType();
    auto maybeModelRes = getPrintableModelWithLabelOnTooth(
        jawPair, *initPrintableModel->meshPtr(), initPrintableModel->getRegions(), stageAndJaw,
        initPrintableModel->xf().inverse(), labelOnToothParams, modelType );

    if ( !maybeModelRes )
    {
        const std::string error =
            fmt::format( "Failed to add label to printable model on tooth for {}", stageAndJawStr );
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    return DataModel::PrintableModelExtension{
        .mesh = std::move( maybeModelRes->mesh ),
        .regions = std::move( maybeModelRes->regions ),
        .addsLabelOnTooth = true };
}

MR::Expected<std::optional<DataModel::PrintableModelExtension>> computePrintableModelWithFixtureBase(
    const std::shared_ptr<DataModel::PrintableModel> initPrintableModel, const StageAndJaw& stageAndJaw,
    const std::optional<DataModel::FixtureBase::Settings>& fixtureBaseSettings,
    const DataModel::FixtureBase::AppConfigParams& fixtureBaseAppConfigParams,
    const MR::ProgressCallback /*progressCallback*/ )
{
    const std::string stageAndJawStr = toString( stageAndJaw );

    if ( !initPrintableModel )
    {
        const std::string error = fmt::format( "No printable model found for {}.", stageAndJawStr );
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    if ( initPrintableModel->hasFixtureBase() )
    {
        Logs::warn( "Printable model already has a fixture base for {}.", stageAndJawStr );
        return std::nullopt;
    }

    if ( !initPrintableModel->getBasis() )
    {
        Logs::warn( "Printable model has no basis for {}.", stageAndJawStr );
        return std::nullopt;
    }

    if ( !fixtureBaseSettings )
    {
        const std::string error = fmt::format( "No fixture base settings found for {}.", stageAndJawStr );
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    auto maybeModelRes = getPrintableModelWithFixtureBase(
        *initPrintableModel, stageAndJaw, *fixtureBaseSettings, fixtureBaseAppConfigParams );

    if ( !maybeModelRes )
    {
        const std::string error = fmt::format( "Failed to add fixture base to printable model for {}", stageAndJawStr );
        Logs::error( "{}", error );
        return MR::unexpected( error );
    }

    return DataModel::PrintableModelExtension{
        .mesh = std::move( maybeModelRes->mesh ),
        .regions = std::move( maybeModelRes->regions ),
        .addsFixtureBase = true };
}

} // namespace CaseExport
