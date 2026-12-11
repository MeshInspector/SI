#include "GingivaGeneration.h"

#include "CreateArch.h"

#include "Geometry/ContourUtils.h"
#include "Geometry/GeometryDumper.h"
#include "Geometry/MeshFixingUtils.h"
#include "Geometry/MeshGeometryUtils.h"
#include "Geometry/VectorUtils.h"

#include "Utils/FloatUtils.h"

#include "MRMesh/MRExpandShrink.h"
#include "MRMesh/MRMatrix3.h"
#include "MRMesh/MRMeshFillHole.h"
#include "MRMesh/MRMeshRelax.h"
#include "MRMesh/MRMeshSubdivide.h"
#include "MRMesh/MRParallelFor.h"
#include "MRMesh/MRRegionBoundary.h"

namespace
{

// Below this squared length the projection of the raw facial direction onto the plane perpendicular
// to occlusalDir is considered degenerate (facialDirection is essentially parallel to occlusalDir).
constexpr float kMinimumOrthogonalFacialSquaredLength = 1e-12f;

struct MarginRanges
{
    // invalid data by default
    float min = std::numeric_limits<float>::max();
    float max = -std::numeric_limits<float>::max();
};

struct FakeGingivaPreGenerationCheckParams
{
    float limitEpsTooClose{ 1.f };
    float aspectRatioMin{ 0.3f };
    float aspectRatioMax{ 5.f };
    MLHELPERS_REFLECTED((limitEpsTooClose)(aspectRatioMin)(aspectRatioMax))
};

// Arch coordinates of one margin, and the range they span. The coordinates are kept because the
// filtering pass needs the very same numbers -- computing them twice was the single most
// expensive thing about preparing the margins.
struct MarginArchCoords
{
    std::vector<float> perPoint;
    MarginRanges range;
};

DentalContainer<MarginArchCoords> sCalculateMarginArchCoords(
    const std::shared_ptr<IArchForm>& archForm, const DentalContainer<MR::Contour3f>& margins )
{
    // First pass. Go around all contours, project it into archCurve and calculate scalar. Then calculate min and
    // max scalars for given tooth

    const MR::Plane3f archBasePlane = archForm->getBasePlane();

    // Computed per tooth in parallel: getClosestPoint scans the spline in refinement passes, so
    // a full margin costs a few hundred spline evaluations and there are a couple of thousand
    // points per jaw. DentalContainer cannot be written to from several threads, so the results
    // land in a plain vector first.
    std::vector<ToothID> teethOrder;
    std::vector<const MR::Contour3f*> contours;
    for ( const auto& margin : margins )
    {
        if ( margin.value().empty() )
        {
            Logs::error( "calculateMarginArchCoords: empty contour for: {}", toString( margin.id() ) );
            continue;
        }
        teethOrder.push_back( margin.id() );
        contours.push_back( &margin.value() );
    }

    std::vector<MarginArchCoords> coords( teethOrder.size() );
    MR::ParallelFor(
        coords,
        [&]( size_t i )
        {
            const MR::Contour3f& contour = *contours[i];
            MarginArchCoords& out = coords[i];
            out.perPoint.resize( contour.size() );
            for ( size_t k = 0; k < contour.size(); ++k )
            {
                // Since coordinate on arch is not completely precise, projecting improves its calculation accuracy
                const MR::Vector3f ptProj = archBasePlane.project( contour[k] );
                const float scalar = archForm->getClosestPoint( ptProj );

                out.perPoint[k] = scalar;
                out.range.min = std::min( out.range.min, scalar );
                out.range.max = std::max( out.range.max, scalar );
            }
        } );

    DentalContainer<MarginArchCoords> result;
    for ( size_t i = 0; i < teethOrder.size(); ++i )
        result[teethOrder[i]] = std::move( coords[i] );

    return result;
}

// The calculateMarginRanges function calculates the minimum and maximum values. Ideally, these ranges should not
// intersect. Accordingly, currentTooth.max should be LESS than nextTooth.min Let's make another function
// updateMarginRangesForIntersections that will make sure that the ranges do not intersect. Accordingly, if the
// currentTooth.max value for the current tooth is greater than the nextTooth.min value for the neighboring tooth,
// then let's update them like this.
void sUpdateMarginRangesForIntersections( DentalContainer<MarginArchCoords>& coords )
{
    std::optional<ToothID> prevId = std::nullopt;

    for ( const auto& coord : coords )
    {
        ToothID id = coord.id();
        if ( prevId )
        {
            MarginRanges& prevStored = coords[*prevId].range;
            MarginRanges& currStored = coords[id].range;
            auto& prevRange =
                ( ( prevStored.min + prevStored.max ) > ( currStored.min + currStored.max ) ) ? currStored : prevStored;

            auto& currRange =
                ( ( prevStored.min + prevStored.max ) > ( currStored.min + currStored.max ) ) ? prevStored : currStored;

            if ( prevRange.max > currRange.min )
            {
                float val = 0.5f * ( prevRange.max + currRange.min );

                Logs::trace(
                    "Fix range fake gingiva for: prev: {}; curr: {}; val: {}; prevPange: ({} {}); currRange: ({} {})",
                    prevId->fdi(), id.fdi(), val, prevRange.min, prevRange.max, currRange.min, currRange.max );

                prevRange.max = val;
                currRange.min = val;
            }
        }
        prevId = id;
    }

    for ( const auto& coord : coords )
    {
        Logs::trace(
            "Final fake gingiva ranges for: {}; min:{}; max:{}.", coord.id().fdi(), coord->range.min,
            coord->range.max );
    }
}

struct ArchPointExtent
{
    float halfWidth = 0.f;
    float depth = 0.f;
};

ArchPointExtent sMeasureArchPoint( const IArchForm& archForm, const float coord )
{
    const MR::Vector3f archOrigin = archForm( 0.f );
    const MR::Line3f archMidLine( archOrigin, archForm.getBasis().y );
    const MR::Vector3f archPoint = archForm( coord );
    const MR::Vector3f midLineProj = archMidLine.project( archPoint );

    const ArchPointExtent extent{ ( midLineProj - archPoint ).length(), ( midLineProj - archOrigin ).length() };
    Logs::debug( "Arch coord: {}, archHalfWidth: {}, archDepth: {}", coord, extent.halfWidth, extent.depth );
    return extent;
}

// Both predicates are written as failures so that a NaN extent passes, as it always has.
bool sArchSidesTooClose(
    const ArchPointExtent& extent, const float coord, const FakeGingivaPreGenerationCheckParams& checkerParams )
{
    const bool tooClose = extent.halfWidth < checkerParams.limitEpsTooClose ||
        extent.halfWidth < checkerParams.aspectRatioMin * extent.depth;
    if ( tooClose )
        Logs::error(
            "Fail. arch coord: {}, sides too close: archHalfWidth: {}, archDepth: {}", coord, extent.halfWidth,
            extent.depth );
    return tooClose;
}

bool sArchEndTooFlat(
    const ArchPointExtent& extent, const float coord, const FakeGingivaPreGenerationCheckParams& checkerParams )
{
    const bool tooFlat =
        extent.depth < checkerParams.limitEpsTooClose || extent.halfWidth > checkerParams.aspectRatioMax * extent.depth;
    if ( tooFlat )
        Logs::error(
            "Fail. arch coord: {}, arch end too flat: archHalfWidth: {}, archDepth: {}", coord, extent.halfWidth,
            extent.depth );
    return tooFlat;
}

// Check teeth configuration to be correct so gingiva creation not crashes inside MR
bool sCheckGingivaCanBeBuilt(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, const std::shared_ptr<IArchForm>& archForm )
{
    // Arch form criteria
    {
        const FakeGingivaPreGenerationCheckParams checkerParams = MLHelpers::getConfig<
            FakeGingivaPreGenerationCheckParams, "technical.Gingiva.FakeGingivaPreGenerationCheckParams">();

        float minArchCoord = std::numeric_limits<float>::max();
        float maxArchCoord = -std::numeric_limits<float>::max();

        {
            for ( const auto& tooth : teeth )
            {
                const auto& xf = teethTransforms[tooth.id()];
                const MR::Vector3f org = ( *tooth )->getOrigin();
                const MR::Vector3f orgCurrent = xf( org );
                const float archCoord = archForm->getClosestPoint( orgCurrent );
                minArchCoord = std::fminf( minArchCoord, archCoord );
                maxArchCoord = std::fmaxf( maxArchCoord, archCoord );
            }
        }

        Logs::debug(
            "Reference values from config: limitEpsTooClose: {}, aspectRatioMin: {}, aspectRatioMax: {}",
            checkerParams.limitEpsTooClose, checkerParams.aspectRatioMin, checkerParams.aspectRatioMax );

        const float step = 0.1f * ( maxArchCoord - minArchCoord );
        const float archEndCoords[] = { maxArchCoord, minArchCoord };
        const float innerCoords[] = { maxArchCoord - step, maxArchCoord - step * 2, maxArchCoord - step * 3,
                                      minArchCoord + step, minArchCoord + step * 2, minArchCoord + step * 3 };

        // A straight incisor segment is flat near the origin, so flatness is judged at the arch ends only.
        for ( const float coord : archEndCoords )
        {
            const ArchPointExtent extent = sMeasureArchPoint( *archForm, coord );
            if ( sArchSidesTooClose( extent, coord, checkerParams ) || sArchEndTooFlat( extent, coord, checkerParams ) )
                return false;
        }
        for ( const float coord : innerCoords )
        {
            if ( sArchSidesTooClose( sMeasureArchPoint( *archForm, coord ), coord, checkerParams ) )
                return false;
        }
    }

    return true;
}

// The arch coordinates come from sCalculateMarginArchCoords rather than being recomputed here.
// They are the projected ones, which the range was derived from as well -- this used to compare
// unprojected coordinates against a projected range.
MR::Contour3f sFilterOutOfRangeMarginPoints(
    const MR::Contour3f& contour, const MarginArchCoords& coords, MarginRanges* realRange = nullptr )
{
    MR::Contour3f result;
    if ( coords.perPoint.size() != contour.size() )
    {
        Logs::error(
            "sFilterOutOfRangeMarginPoints: {} arch coords against {} contour points", coords.perPoint.size(),
            contour.size() );
        return contour;
    }

    for ( size_t k = 0; k < contour.size(); ++k )
    {
        const float scalar = coords.perPoint[k];
        if ( scalar >= coords.range.min && scalar <= coords.range.max )
            result.push_back( contour[k] );
        if ( realRange )
        {
            if ( realRange->min > scalar )
                realRange->min = scalar;
            if ( realRange->max < scalar )
                realRange->max = scalar;
        }
    }

    if ( result.size() && result[0] != result[result.size() - 1] )
    {
        result.push_back( result[0] );
    }

    return result;
}

void sLogBitSetsInfo( const DentalUtils::GingivaGeneratorParams& mrParams )
{
    if ( mrParams.optOutCrownsAreaFaces )
        Logs::debug( "Gingiva crowns' faces count: {}", mrParams.optOutCrownsAreaFaces->count() );
    else
        Logs::error( "Gingiva has no optOutCrownsAreaFaces bitset defined directly from the gingiva generator." );

    if ( mrParams.optOutInterproximalAreaFaces )
        Logs::debug( "Gingiva interproximal areas' faces count: {}", mrParams.optOutInterproximalAreaFaces->count() );
    else
        Logs::error(
            "Gingiva has no optOutInterproximalAreaFaces bitset defined directly from the gingiva generator." );

    if ( mrParams.optOutWallsFaces )
        Logs::debug( "Gingiva walls' faces count: {}", mrParams.optOutWallsFaces->count() );
    else
        Logs::error( "Gingiva has no optOutWallsFaces bitset defined directly from the gingiva generator." );

    if ( mrParams.optOutBottomFaces )
        Logs::debug( "Gingiva bottom faces count: {}", mrParams.optOutBottomFaces->count() );
    else
        Logs::error( "Gingiva has no optOutBottomFaces bitset defined directly from the gingiva generator." );

    if ( mrParams.optOutBottomEdges )
        Logs::debug( "Gingiva bottom boundary edges count: {}", mrParams.optOutBottomEdges->count() );
    else
        Logs::error( "Gingiva has no optOutBottomEdges bitset defined directly from the gingiva generator." );
}

} // namespace

namespace SI
{

// The case keeps the generator settings in DataModel terms; the generator takes its own struct.
DentalUtils::GingivaGeneratorParams toGingivaGeneratorParams(
    const FakeGingivaGeneratorParams& from, const DataModel::GingivaBaseSettings& base )
{
    DentalUtils::GingivaGeneratorParams params;

    // base params
    params.occlusalDirection = tiltedOcclusalDirection( base );
    params.occlusalPlanePoint = base.occlusalPlanePoint;

    // post process params
    params.closeBottom = from.closeBottom;

    // shape params
    params.baseOcclusalShift = base.baseOcclusalShift;
    params.baseWidth = base.baseWidth;
    params.baseLingualShift = base.baseLingualShift;

    // detalization params
    params.marginGridResolution = from.marginGridResolution;
    params.teethGapGridXResolution = from.teethGapGridXResolution;
    params.gingivaGridZResolution = from.gingivaGridZResolution;

    // debug params
    params.bezier1ZRatio_ = from.bezier1ZRatio_;
    params.bezier1OffsetRatio_ = from.bezier1OffsetRatio_;
    params.bezier2ZRatio_ = from.bezier2ZRatio_;
    params.bezier2OffsetRatio_ = from.bezier2OffsetRatio_;
    params.gapSmoothingRate_ = from.gapSmoothingRate_;
    params.heuristics = from.heuristics;
    params.crowdingDetection = from.crowdingDetection;
    params.crowdingGingiva = from.crowdingGingiva;

    return params;
}

void setJawBasis(
    DataModel::GingivaBaseSettings& base, const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    base.occlusalDirection = DataModel::getJawOcclusalDirectionLocal( jawPair, jawType );
    base.facialDirection = DataModel::getJawFacialDirectionLocal( jawPair, jawType );
    base.occlusalPlanePoint = DataModel::getJawOriginLocal( jawPair, jawType );
}

bool hasValidBasis( const DataModel::GingivaBaseSettings& base )
{
    const MR::Vector3f tiltAxis = MR::cross( base.facialDirection, base.occlusalDirection ).normalized();
    return Utils::Float::isSameFloat( 1.f, tiltAxis.lengthSq() );
}

DataModel::GingivaBaseSettings getGingivaBaseOfJaw(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    std::optional<DataModel::GingivaBaseSettings> foundBase;
    if ( const auto jaw = DataModel::getJaw( jawPair, jawType ) )
        foundBase = jaw->getGingivaBase();
    if ( !foundBase )
        if ( const auto fakeGingiva = DataModel::getFakeGingiva( jawPair, jawType ) )
            foundBase = fakeGingiva->getGeneratorParams().deprecatedGingivaBase();
    if ( !foundBase )
        foundBase = getDefaultFakeGingivaParams( jawType ).deprecatedGingivaBase();
    DataModel::GingivaBaseSettings base = foundBase.value_or( DataModel::GingivaBaseSettings{} );
    if ( !hasValidBasis( base ) )
        setJawBasis( base, jawPair, jawType );
    return base;
}

MR::Vector3f tiltedOcclusalDirection( const DataModel::GingivaBaseSettings& base )
{
    if ( !hasValidBasis( base ) )
        return base.occlusalDirection;
    const MR::Vector3f tiltAxis = MR::cross( base.facialDirection, base.occlusalDirection ).normalized();
    return MR::Matrix3f::rotation( tiltAxis, base.bottomInclinationAngle ) * base.occlusalDirection;
}

DataModel::GingivaBasis makeGingivaBasis( const DataModel::GingivaBaseSettings& base )
{
    DataModel::GingivaBasis basis;
    basis.occlusalDir = tiltedOcclusalDirection( base ).normalized();
    // the facial is the jaw's, untilted: projected off the tilted occlusal, so that the export gets no sheared frame
    const MR::Vector3f rawFacial = base.facialDirection.normalized();
    const MR::Vector3f orthoFacial = VectorUtils::normalComponentOfTo( rawFacial, basis.occlusalDir );
    basis.facialDir =
        orthoFacial.lengthSq() > kMinimumOrthogonalFacialSquaredLength ? orthoFacial.normalized() : rawFacial;
    basis.basePoint = base.occlusalPlanePoint;
    if ( Logs::isLevelEnabled( spdlog::level::level_enum::debug ) )
        Logs::debug(
            "GingivaBasis built: occlusalDir=({:.4f},{:.4f},{:.4f}), facialDir(raw)=({:.4f},{:.4f},{:.4f}), "
            "facialDir(ortho)=({:.4f},{:.4f},{:.4f}), facial.occlusal(raw)={:.6f}, facial.occlusal(ortho)={:.6f}, "
            "bottomInclinationAngle={:.6f}",
            basis.occlusalDir.x, basis.occlusalDir.y, basis.occlusalDir.z, rawFacial.x, rawFacial.y, rawFacial.z,
            basis.facialDir.x, basis.facialDir.y, basis.facialDir.z, MR::dot( rawFacial, basis.occlusalDir ),
            MR::dot( basis.facialDir, basis.occlusalDir ), base.bottomInclinationAngle );
    return basis;
}

FakeGingivaGeneratorParams getFakeGingivaParamsOfJaw(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    const auto fakeGingiva = DataModel::getFakeGingiva( jawPair, jawType );
    return fakeGingiva ? fakeGingiva->getGeneratorParams() : getDefaultFakeGingivaParams( jawType );
}

MR::Expected<MR::Mesh> generateGingivaMeshAndPostprocess(
    const MR::Contours3f& margins, const DentalUtils::GingivaGeneratorParams& mrParams,
    const FakeGingivaGeneratorParams& params, const DataModel::GingivaBaseSettings& base, const bool isRealTime,
    const std::shared_ptr<IArchForm>& archForm /*= nullptr*/ )
{
    const auto time0 = std::chrono::system_clock::now();

    auto maybeGingivaMesh = DentalUtils::generateGingivaMesh( margins, mrParams, archForm );

    if ( !maybeGingivaMesh )
        return MR::unexpected( maybeGingivaMesh.error() );

    Logs::debug( "Gingiva created correctly, start final surface improvements." );
    sLogBitSetsInfo( mrParams );

    MR::Mesh gingivaMesh = std::move( *maybeGingivaMesh );

    const auto time1 = std::chrono::system_clock::now();
    const auto dt1 = std::chrono::duration_cast<std::chrono::milliseconds>( time1 - time0 );

    if ( isRealTime )
    {
        Logs::debug( "Total gingiva mesh generation time in real-time: {}", dt1 );
        return gingivaMesh;
    }

    const FakeGingivaPostProcessParams& postProcessParams = params.postProcessParams;

    const MR::FaceBitSet& bottomFaces =
        ( mrParams.closeBottom && mrParams.optOutBottomFaces ) ? *mrParams.optOutBottomFaces : MR::FaceBitSet{};

    // some post-process smoothing actions
    MR::VertBitSet wallsVertsToPreserve;
    if ( mrParams.optOutWallsFaces && mrParams.optOutWallsFaces->any() )
    {
        wallsVertsToPreserve = MR::getBoundaryVerts( gingivaMesh.topology, &bottomFaces );

        MR::VertBitSet regionToRelaxKeepVolume =
            MR::getIncidentVerts( gingivaMesh.topology, *mrParams.optOutWallsFaces );
        regionToRelaxKeepVolume |= MR::getIncidentVerts( gingivaMesh.topology, *mrParams.optOutInterproximalAreaFaces );

        regionToRelaxKeepVolume -= wallsVertsToPreserve;
        for ( const MR::VertId v : regionToRelaxKeepVolume )
        {
            const MR::Vector3f& p = gingivaMesh.points[v];
            const MR::Vector3f dirToP = p - base.occlusalPlanePoint;
            if ( MR::dot( dirToP, base.facialDirection ) < 0.f )
            {
                const MR::Vector3f n = gingivaMesh.normal( v );
                if ( MR::dot( n, -base.facialDirection ) > .5f )
                {
                    wallsVertsToPreserve.set( v );
                }
            }
        }

        regionToRelaxKeepVolume -= wallsVertsToPreserve;

        // default smoothing
        if ( postProcessParams.initialRelaxIters > 0 )
        {
            MR::relaxKeepVolume(
                gingivaMesh,
                { { .iterations = postProcessParams.initialRelaxIters, .region = &regionToRelaxKeepVolume } } );
        }

        if ( postProcessParams.selfisCheckIters > 0 && postProcessParams.selfisRelaxIters > 0 )
        {
            // fix self-intersections only on the walls region
            const MR::MeshPart wallsPart{ gingivaMesh, mrParams.optOutWallsFaces };
            MR::FaceBitSet selfis = MeshFixingUtils::findSelfIntersections( wallsPart );
            size_t oldSelfisCount = selfis.count();
            if ( selfis.any() )
            {
                for ( int i = 0; i < postProcessParams.selfisCheckIters; ++i )
                {
                    if ( selfis.none() )
                        break;

                    Logs::warn(
                        "Self-intersections on gingiva walls count: {}. Smoothing iteration {}/{}.", selfis.count(),
                        i + 1, postProcessParams.selfisCheckIters );

                    MR::FaceBitSet facesToSmooth = selfis;
                    if ( bottomFaces.any() )
                    {
                        // to avoid expansion to the opposite side of the walls, one ring at a time
                        for ( int j = 0; j < postProcessParams.selfisExpandHops; ++j )
                        {
                            MR::expand( gingivaMesh.topology, facesToSmooth, 1 );
                            facesToSmooth -= bottomFaces;
                        }
                    }
                    else
                    {
                        MR::expand( gingivaMesh.topology, facesToSmooth, postProcessParams.selfisExpandHops );
                    }

                    if ( postProcessParams.doExcludeCrownsRegion && mrParams.optOutCrownsAreaFaces )
                        facesToSmooth -= *mrParams.optOutCrownsAreaFaces;
                    if ( postProcessParams.doExcludeInterproximalRegion && mrParams.optOutInterproximalAreaFaces )
                        facesToSmooth -= *mrParams.optOutInterproximalAreaFaces;

                    const MR::VertBitSet vertsToSmooth =
                        MR::getIncidentVerts( gingivaMesh.topology, facesToSmooth ) - wallsVertsToPreserve;
                    if ( vertsToSmooth.none() )
                    {
                        Logs::error(
                            "Failed to fix all self-intersections on gingiva walls, since vertsToSmooth region is empty." );
                        break;
                    }

                    MR::MeshRelaxParams relaxParams;
                    relaxParams.iterations = postProcessParams.selfisRelaxIters;
                    relaxParams.region = &vertsToSmooth;
                    MR::relax( gingivaMesh, relaxParams );

                    selfis = MeshFixingUtils::findSelfIntersections( wallsPart ); // update
                    const size_t newSelfisCount = selfis.count();
                    if ( newSelfisCount < oldSelfisCount ) [[likely]]
                    {
                        oldSelfisCount = newSelfisCount; // minor success, update
                    }
                    else
                    {
                        Logs::warn(
                            "Relax didn't help to decrease the amount of selfis, old: {}, new: {}.", oldSelfisCount,
                            newSelfisCount );
                        break;
                    }
                }

                if ( selfis.none() ) [[likely]]
                {
                    Logs::debug( "All self-intersections on gingiva walls have been fixed." );
                }
                else // any
                {
                    Logs::warn( "Let's try to fix the remaining selfis by deletion + hole filling." );

                    MR::expand( gingivaMesh.topology, selfis, 1 ); // EK: 1 is enough here
                    selfis -= bottomFaces;

                    // if gingiva has no bottom and selfi-faces are adjacent to bottom border,
                    // we don't want to occasionally fill the bottom
                    MR::UndirectedEdgeBitSet edgesToPreserve;
                    if ( bottomFaces.none() )
                    {
                        if ( mrParams.optOutBottomEdges && mrParams.optOutBottomEdges->any() )
                            edgesToPreserve = *mrParams.optOutBottomEdges;
                        else
                            edgesToPreserve = MR::getIncidentEdges( gingivaMesh.topology, *wallsPart.region );
                    }

                    const MR::EdgeLoops boundaries = MR::findLeftBoundary( gingivaMesh.topology, selfis );
                    gingivaMesh.deleteFaces( selfis, &edgesToPreserve );

                    for ( const MR::EdgeLoop& boundary : boundaries )
                    {
                        MR::EdgeId edgeToFill;
                        if ( edgesToPreserve.none() ) [[likely]]
                        {
                            edgeToFill = boundary.front();
                        }
                        else // any
                        {
                            for ( const MR::EdgeId e : boundary )
                            {
                                if ( edgesToPreserve.test( e.undirected() ) )
                                    continue;
                                edgeToFill = e;
                                break;
                            }
                        }

                        if ( !edgeToFill.valid() )
                        {
                            Logs::error( "Invalid edge defined to fill the hole on the gingiva." );
                            continue; // weird
                        }

                        MR::FaceBitSet newFaces;
                        MR::FillHoleParams fillParams;
                        fillParams.outNewFaces = &newFaces;
                        // plane metric looks best here, since we expect the normals of all new faces
                        // to point in almost the same direction (let's avoid new triangles with bottom-like normals)
                        fillParams.metric = MR::getPlaneFillMetric( gingivaMesh, edgeToFill );
                        MR::fillHole( gingivaMesh, edgeToFill, fillParams );
                        *mrParams.optOutWallsFaces |= newFaces;
                        *mrParams.optOutWallsFaces &= gingivaMesh.topology.getValidFaces(); // important !!
                    }
                }
            }
            else
            {
                Logs::debug( "No self-intersections on gingiva walls found." );
            }
        }
    }

    const auto time2 = std::chrono::system_clock::now();
    const auto dt2 = std::chrono::duration_cast<std::chrono::milliseconds>( time2 - time1 );

    // bottom verts, even if non-closed
    MR::VertBitSet vertsToPreserve( gingivaMesh.topology.lastValidVert() + 1, false );

    if ( mrParams.closeBottom )
    {
        Logs::trace( "It's expected that the gingiva has a bottom." );

        if ( mrParams.optOutBottomFaces && mrParams.optOutBottomFaces->any() )
        {
            vertsToPreserve = MR::getIncidentVerts( gingivaMesh.topology, *mrParams.optOutBottomFaces );
        }
        else // weird branch but let's handle, since we never want the bottom to be changed somehow
        {
            const MR::FaceBitSet bottomFacesV =
                GeometryUtils::getFacesWithNormalAlongDir( gingivaMesh, -mrParams.occlusalDirection, 0.9f, true );
            vertsToPreserve = MR::getIncidentVerts( gingivaMesh.topology, bottomFacesV );
        }
    }
    else // no bottom
    {
        // warn, since it's not the 1st option for now
        Logs::warn( "It's expected that the gingiva doesn't have a bottom." );

        if ( mrParams.optOutBottomEdges && mrParams.optOutBottomEdges->any() )
        {
            Logs::info( "Gingiva has info about bottom boundary edges." );
            vertsToPreserve = MR::getIncidentVerts( gingivaMesh.topology, *mrParams.optOutBottomEdges );
        }
        else
        {
            const MR::EdgeLoops holes = GeometryUtils::getAllRightBoundaries( gingivaMesh );
            const size_t holesCount = holes.size();
            if ( holesCount > 0 )
            {
                if ( holesCount > 1 )
                    // weird but try to continue
                    Logs::error( "Gingiva has more than one hole for some reason: {}.", holesCount );

                // in general it seems better not to touch all boundary vertices
                for ( const MR::EdgeLoop& hole : holes )
                    for ( const MR::EdgeId e : hole )
                        vertsToPreserve.set( gingivaMesh.topology.org( e ), true );
            }
            else // holesCount == 0
            {
                Logs::error( "Gingiva is expected to have at least one hole." );
            }
        }
    }

    const auto time3 = std::chrono::system_clock::now();
    const auto dt3 = std::chrono::duration_cast<std::chrono::milliseconds>( time3 - time2 );

    if ( vertsToPreserve.any() )
    {
        vertsToPreserve |= wallsVertsToPreserve;
        struct RegionRelaxParams
        {
            const MR::FaceBitSet region;
            const int expand = 0;
            const int iterations = 0;
        };

        auto applySmooth = [&gingivaMesh, &vertsToPreserve]( const RegionRelaxParams& regionRelaxParams )
        {
            if ( regionRelaxParams.region.none() || regionRelaxParams.iterations <= 0 )
                return;

            MR::VertBitSet vertsToSmooth = MR::getIncidentVerts( gingivaMesh.topology, regionRelaxParams.region );
            if ( regionRelaxParams.expand > 0 )
                MR::expand( gingivaMesh.topology, vertsToSmooth, regionRelaxParams.expand );
            vertsToSmooth -= vertsToPreserve;

            if ( vertsToSmooth.none() )
                return;

            MR::MeshRelaxParams relaxParams;
            relaxParams.iterations = regionRelaxParams.iterations;
            relaxParams.region = &vertsToSmooth;
            MR::relaxKeepVolume( gingivaMesh, relaxParams );
            gingivaMesh.invalidateCaches();
        };

        // strictly in that order
        std::vector<RegionRelaxParams> regionsRelaxParams;
        if ( mrParams.optOutInterproximalAreaFaces )
            regionsRelaxParams.emplace_back( *mrParams.optOutInterproximalAreaFaces, 1, 5 );
        if ( mrParams.optOutCrownsAreaFaces && mrParams.optOutInterproximalAreaFaces )
            regionsRelaxParams.emplace_back(
                *mrParams.optOutCrownsAreaFaces | *mrParams.optOutInterproximalAreaFaces, 1, 3 );
        if ( mrParams.optOutWallsFaces )
            regionsRelaxParams.emplace_back( *mrParams.optOutWallsFaces, 1, 5 );

        for ( const RegionRelaxParams& regionParams : regionsRelaxParams )
            applySmooth( regionParams );
    }
    else // none
    {
        Logs::error( "No vertices to preserve from post-process manipulations defined." );
    }

    const auto time4 = std::chrono::system_clock::now();
    const auto dt4 = std::chrono::duration_cast<std::chrono::milliseconds>( time4 - time3 );

    if ( mrParams.closeBottom && mrParams.optOutBottomFaces && mrParams.optOutBottomFaces->any() )
    {
        Logs::info( "Subdivide the gingiva's bottom to avoid narrow triangles, for consistency." );

        MR::SubdivideSettings subdivideParams;
        subdivideParams.maxDeviationAfterFlip = 1.e-5f; // very small value, since the bottom has to be flat
        subdivideParams.maxEdgeSplits = 100'000;
        subdivideParams.region = mrParams.optOutBottomFaces;

        const MR::FaceBitSet nonBottomRegion = gingivaMesh.topology.getValidFaces() - *mrParams.optOutBottomFaces;
        const MR::MeshPart nonBottomPart{ gingivaMesh, &nonBottomRegion };
        constexpr float coef = 2.0f; // it's fine to have larger triangles, we just want to have a more consistent grid
        subdivideParams.maxEdgeLen = coef * GeometryUtils::getAverageEdgeLength( nonBottomPart );

        MR::subdivideMesh( gingivaMesh, subdivideParams );
        gingivaMesh.invalidateCaches();

        // update bottom border bitset as well
        if ( mrParams.optOutBottomEdges )
            *mrParams.optOutBottomEdges =
                MR::findRegionBoundaryUndirectedEdgesInsideMesh( gingivaMesh.topology, *mrParams.optOutBottomFaces );
    }

    const auto time5 = std::chrono::system_clock::now();
    const auto dt5 = std::chrono::duration_cast<std::chrono::milliseconds>( time5 - time4 );
    Logs::debug( "dt1: {}; dt2: {}; dt3: {}; dt4: {}; dt5: {}", dt1, dt2, dt3, dt4, dt5 );

    const auto total = std::chrono::duration_cast<std::chrono::milliseconds>( time5 - time0 );
    Logs::debug( "Total gingiva generation time: {}", total );
    return gingivaMesh;
}

// One tooth's margin: the crown border, relaxed and put back onto the tooth surface. Split out of
// calculateMargins so the teeth can be walked in parallel.
static MR::Contour3f sCalculateToothMargin( const DataModel::Tooth& tooth )
{
    MR::Contour3f newContour;
    {
        const ToothID tid = tooth.getToothID();

        const auto& maybeCrownFaces = tooth.getCrownFaces();
        if ( !maybeCrownFaces )
        {
            Logs::error( "No crown defined for the tooth {}.", toString( tid ) );
            return {}; // no reason to do any calculations
        }

        const MR::FaceBitSet& crownFaces = *maybeCrownFaces;
        const MR::Mesh& toothMesh = *tooth.meshPtr();
        const MR::EdgeLoops borders = MR::findRightBoundary( toothMesh.topology, crownFaces );

        // we have to make sure that there is a single contour for each tooth
        if ( borders.empty() )
        {
            Logs::error( "No crown border contour defined for the crown {}.", toString( tid ) );
            return {}; // no reason to do any calculations
        }
        else if ( borders.size() > 1 )
        {
            // the reason might be that there are some holes on the initial scan,
            // or that there was some errors in calculation of the crown-related region (expand-shrink worked poorly)
            Logs::error(
                "More than one border contours defined for the crown {}: {}", toString( tid ), borders.size() );
        }

        // force to get the largest contour
        const MR::EdgeLoop& border = *std::ranges::max_element( borders, {}, &MR::EdgeLoop::size );
        if ( border.empty() )
        {
            Logs::error( "No border points for the crown {}.", toString( tid ) );
            return {};
        }

        newContour.reserve( border.size() + 1 ); // + 1, since we have to make the last point equal to the first one

        for ( const MR::EdgeId e : border )
            newContour.emplace_back( toothMesh.orgPnt( e ) );

        Logs::debug( "Number of margin points for tooth {} is {}.", toString( tid ), border.size() );

        constexpr int relaxInfluence = 10; // on average from 100 to 250 margin points per tooth
        ContourUtils::relaxContour( newContour, relaxInfluence ); // EK: I think it's enough to apply a single iteration
        ContourUtils::projectContourOnMesh( newContour, toothMesh );

        // the last point has to be the same as the first one ("closed" contour)
        // intentionally update after smoothing
        newContour.emplace_back( newContour[0] );
    }
    return newContour;
}

DentalContainer<MR::Contour3f> calculateMargins( const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth )
{
    // Per tooth this walks the crown border, relaxes it and projects it back onto the tooth, which
    // is an AABB query per point -- the dominant cost of preparing the margins. The teeth are
    // independent, and DentalContainer cannot be written to from several threads, so the contours
    // are collected in a plain vector first.
    std::vector<ToothID> teethOrder;
    std::vector<const DataModel::Tooth*> presentTeeth;
    for ( const std::shared_ptr<DataModel::Tooth>& tooth : teeth )
    {
        if ( !tooth || !tooth->meshPtr() )
            continue; // weird
        teethOrder.push_back( tooth->getToothID() );
        presentTeeth.push_back( tooth.get() );
    }

    std::vector<MR::Contour3f> contours( teethOrder.size() );
    MR::ParallelFor( contours, [&]( size_t i ) { contours[i] = sCalculateToothMargin( *presentTeeth[i] ); } );

    DentalContainer<MR::Contour3f> margins;
    for ( size_t i = 0; i < teethOrder.size(); ++i )
    {
        if ( contours[i].empty() )
            continue;
        margins[teethOrder[i]] = std::move( contours[i] );
    }
    return margins;
}

MR::Expected<DataModel::GingivaResult> generateFakeGingivaMesh(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<MR::Contour3f>& initMargins, const FakeGingivaGeneratorParams& params,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, const bool isRealTime )
{
    const DataModel::GingivaBaseSettings base = getGingivaBaseOfJaw( jawPair, jawType );

    DentalContainer<std::shared_ptr<DataModel::Tooth>> jawTeeth;
    DentalContainer<MR::Contour3f> xfedInitMargins;
    for ( const auto& margin : initMargins )
    {
        const ToothID tid = margin.id();
        if ( jawType == tid.jawType() && teeth.index()[tid] )
        {
            xfedInitMargins[tid] = initMargins[tid];
            jawTeeth[tid] = teeth[tid];

            const MR::AffineXf3f& xf = teethTransforms[tid];
            MR::Contour3f& contour = xfedInitMargins[tid];
            for ( MR::Vector3f& p : contour )
                p = xf( p );
        }
    }

    if ( jawTeeth.empty() )
        return MR::unexpected(
            fmt::format( "Fake gingiva cannot be created because no presented teeth on {} jaw", toString( jawType ) ) );

    // Nothing else is logged until the margin ranges are in, and SI-4255 hung in that silence
    Logs::trace( "generateFakeGingivaMesh: {} jaw, computing arch form", ::toString( jawType ) );
    const auto archForm = TeethArch::computeTeethArchForm( jawPair, jawType, jawTeeth, teethTransforms );
    if ( !archForm )
    {
        const std::string errMsg = fmt::format(
            "Fake gingiva cannot be created because arch form calculation failed; jaw {}", toString( jawType ) );
        return MR::unexpected( errMsg );
    }

    const auto marginPrepStart = std::chrono::system_clock::now();

    auto marginCoords = sCalculateMarginArchCoords( archForm, xfedInitMargins );
    sUpdateMarginRangesForIntersections( marginCoords );

    Logs::debug( "Start checking whether it is possible to create gingiva. Jaw: {}", ::toString( jawType ) );

    if ( !sCheckGingivaCanBeBuilt( jawTeeth, teethTransforms, archForm ) )
    {
        return MR::unexpected( "Fake gingiva cannot be created because of incorrect teeth positions" );
    }

    // Pointers are resolved here rather than inside the parallel section below:
    // DentalContainer's non-const operator[] inserts into its index, so reaching it from several
    // threads at once for an id it does not hold yet would race on that insert.
    std::vector<ToothID> teethOrder;
    std::vector<const MR::Contour3f*> contoursToFilter;
    std::vector<const MarginArchCoords*> coordsToFilter;
    for ( const auto& margin : xfedInitMargins )
    {
        const ToothID tid = margin.id();
        if ( jawType != tid.jawType() )
            continue;
        if ( !marginCoords.index()[tid] )
        {
            Logs::error( "generateFakeGingivaMesh: no arch coords for {}, margin dropped", toString( tid ) );
            continue;
        }
        teethOrder.push_back( tid );
        contoursToFilter.push_back( &margin.value() );
        coordsToFilter.push_back( &marginCoords[tid] );
    }

    // Filtering costs another getClosestPoint per margin point, so it runs per tooth in parallel.
    // The logging is left for afterwards to keep the lines in arch order.
    MR::Contours3f marginContours( teethOrder.size() );
    std::vector<MarginRanges> realRanges( teethOrder.size() );
    MR::ParallelFor(
        marginContours,
        [&]( size_t i )
        {
            marginContours[i] =
                sFilterOutOfRangeMarginPoints( *contoursToFilter[i], *coordsToFilter[i], &realRanges[i] );
        } );

    if ( Logs::isLevelEnabled( spdlog::level::level_enum::trace ) )
    {
        for ( size_t i = 0; i < teethOrder.size(); ++i )
        {
            const MarginRanges& range = coordsToFilter[i]->range;
            Logs::trace(
                "Margin contours for tid: {} (marginIdx: {}) consists {} points from original: {} points, requested range: {} {}, real range: {} {}.",
                teethOrder[i].fdi(), i, marginContours[i].size(), contoursToFilter[i]->size(), range.min, range.max,
                realRanges[i].min, realRanges[i].max );
        }
    }

    DentalUtils::GingivaGeneratorParams mrParams = toGingivaGeneratorParams( params, base );

    const bool doUniformizeContours = !isRealTime && params.doUniformizeContours;
    const auto marginOrdering = MLHelpers::getConfig<ArchPointOrdering, "technical.Gingiva.marginOrdering">();
    const float marginPivotSoftness = params.marginPivotSoftness.value_or( 0.f );
    const auto maybeMargins = DentalUtils::prepareMarginGrids(
        marginContours, mrParams.marginGridResolution, mrParams.occlusalDirection, doUniformizeContours, archForm,
        marginOrdering, marginPivotSoftness );

    // Measured separately because the timings inside generateGingivaMeshAndPostprocess start
    // after this point, which hid the cost of the arch-coordinate work entirely.
    Logs::debug(
        "Margin preparation time: {}",
        std::chrono::duration_cast<std::chrono::milliseconds>( std::chrono::system_clock::now() - marginPrepStart ) );

    if ( !maybeMargins )
    {
        Logs::error(
            "Fail to create fake gingiva (MarginGrids) for jaw: {}, error: {}", ::toString( jawType ),
            maybeMargins.error() );
        return MR::unexpected( "Fail to create fake gingiva (MarginGrids)" );
    }

    DataModel::GingivaRegions outGingivaRegions;
    {
        mrParams.optOutCrownsAreaFaces = &outGingivaRegions.crown;
        mrParams.optOutInterproximalAreaFaces = &outGingivaRegions.interproximal;
        mrParams.optOutWallsFaces = &outGingivaRegions.wall;
        if ( mrParams.closeBottom )
            mrParams.optOutBottomFaces = &outGingivaRegions.bottom;
        mrParams.optOutBottomEdges = &outGingivaRegions.bottomBoundary;
    }

    auto maybeGingivaMesh =
        SI::generateGingivaMeshAndPostprocess( *maybeMargins, mrParams, params, base, isRealTime, archForm );
    if ( !maybeGingivaMesh )
    {
        Logs::error(
            "Fail to generate fake gingiva for jaw: {}, error: {}", ::toString( jawType ), maybeGingivaMesh.error() );
        return MR::unexpected( "Fail to generate fake gingiva" );
    }

    return DataModel::GingivaResult{
        std::move( *maybeGingivaMesh ), std::move( outGingivaRegions ), makeGingivaBasis( base ) };
}

} // namespace SI
