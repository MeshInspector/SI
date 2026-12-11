#include "AttachmentFitCorrection.h"

#include "DataModel/AttachmentShape.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MREdgePaths.h"
#include "MRMesh/MRMeshComponents.h"
#include "MRMesh/MRMeshDecimate.h"
#include "MRMesh/MRMeshExtrude.h"
#include "MRMesh/MRMeshIntersect.h"
#include "MRMesh/MRRegionBoundary.h"

namespace
{

struct BottomVertProbe
{
    enum class Placement
    {
        UnderSurface, // already inside the tooth
        Protruding, // hangs above the tooth surface and has to be moved
        ProjectedToTooth, // no tooth along the direction, but close enough to one aside to follow the bottom
        TooFarFromTooth, // hangs farther than the correction is meant to reach
        NoToothAhead, // the tooth is neither in front of the vertex nor near it
        Count
    };

    Placement placement = Placement::NoToothAhead;
    // Only a protrusion measured along the direction deepens the extrusion of the whole bottom
    float protrusion = 0.f;

    // Moving a vertex with no tooth near it would sweep material through free space
    bool mayBeMoved() const
    {
        return placement == Placement::UnderSurface || placement == Placement::Protruding ||
            placement == Placement::ProjectedToTooth;
    }
};

MR::FaceBitSet sFindBottomFaces(
    const MR::Mesh& attachmentMesh, const MR::Vector3f& bottomPlanePoint, const MR::Vector3f& toothDir,
    const AttachmentFitCorrectionParams& params )
{
    const MR::FaceBitSet& validFaces = attachmentMesh.topology.getValidFaces();
    MR::FaceBitSet bottomFaces( validFaces.size(), false );

    MR::BitSetParallelFor(
        validFaces,
        [&]( const MR::FaceId f )
        {
            if ( MR::dot( attachmentMesh.normal( f ), toothDir ) < params.bottomNormalMinDot )
                return;

            for ( const MR::VertId v : attachmentMesh.topology.getTriVerts( f ) )
            {
                if ( std::abs( MR::dot( attachmentMesh.points[v] - bottomPlanePoint, toothDir ) ) >
                     params.bottomPlaneTolerance )
                    return;
            }

            bottomFaces.set( f, true );
        } );

    return bottomFaces;
}

// Fallback for a vertex the ray missed: the tooth may still be right beside it, e.g. where the bottom
// overhangs the crown edge. Such a vertex follows the bottom instead of being left behind and notching it.
BottomVertProbe sProbeByProjection(
    const MR::Mesh& toothMesh, const MR::Vector3f& bottomVertPos, const MR::Vector3f& toothDir, const float maxDistance,
    const BottomVertProbe::Placement rayPlacement )
{
    const MR::MeshProjectionResult projection = toothMesh.projectPoint( bottomVertPos, MR::sqr( maxDistance ) );
    if ( !projection.valid() )
        return { rayPlacement, 0.f };

    // Behind the vertex the tooth gives it nowhere to sink to
    if ( MR::dot( projection.proj.point - bottomVertPos, toothDir ) <= 0.f )
        return { rayPlacement, 0.f };

    return { BottomVertProbe::Placement::ProjectedToTooth, 0.f };
}

BottomVertProbe sProbeBottomVert(
    const MR::Mesh& toothMesh, const MR::Vector3f& bottomVertPos, const MR::Vector3f& toothDir,
    const AttachmentFitCorrectionParams& params )
{
    const auto rayFallback = [&]( const BottomVertProbe::Placement rayPlacement )
    {
        if ( !params.useProjectionFallback )
            return BottomVertProbe{ rayPlacement, 0.f };

        return sProbeByProjection( toothMesh, bottomVertPos, toothDir, params.maxBottomProtrusion, rayPlacement );
    };

    const auto intersection = MR::rayMeshIntersect( toothMesh, MR::Line3f( bottomVertPos, toothDir ) );
    if ( !intersection )
        return rayFallback( BottomVertProbe::Placement::NoToothAhead );

    // A back-facing hit means the ray leaves the tooth, so the vertex is already under the surface
    if ( MR::dot( toothMesh.normal( intersection.proj.face ), toothDir ) >= 0.f )
        return { BottomVertProbe::Placement::UnderSurface, 0.f };

    if ( intersection.distanceAlongLine > params.maxBottomProtrusion )
        return rayFallback( BottomVertProbe::Placement::TooFarFromTooth );

    return { BottomVertProbe::Placement::Protruding, intersection.distanceAlongLine };
}

float sShiftKeepingVertInsideTooth(
    const MR::Mesh& toothMesh, const MR::Vector3f& bottomVertPos, const MR::Vector3f& toothDir, const float shift,
    const float keepInsideMargin )
{
    float lastCrossingDistance = 0.f;
    bool leavesTooth = false;

    MR::rayMeshIntersectAll(
        toothMesh, MR::Line3f( bottomVertPos, toothDir ),
        [&]( const MR::MeshIntersectionResult& intersection )
        {
            if ( intersection.distanceAlongLine >= lastCrossingDistance )
            {
                lastCrossingDistance = intersection.distanceAlongLine;
                leavesTooth = MR::dot( toothMesh.normal( intersection.proj.face ), toothDir ) > 0.f;
            }
            return true;
        },
        0.f, shift );

    if ( !leavesTooth )
        return shift;

    return std::max( 0.f, lastCrossingDistance - keepInsideMargin );
}

// makeDegenerateBandAroundRegion() needs every boundary of the region to be a closed loop; given anything
// else it corrupts the topology instead of refusing, which shows up as vertices thrown to infinity
bool sIsBoundedByClosedLoops( const MR::Mesh& mesh, const MR::FaceBitSet& region )
{
    const std::vector<MR::EdgeLoop> boundary = MR::findLeftBoundary( mesh.topology, region );
    if ( boundary.empty() )
        return false;

    return std::ranges::all_of(
        boundary, [&mesh]( const MR::EdgeLoop& contour ) { return MR::isEdgeLoop( mesh.topology, contour ); } );
}

// A bottom vertex that stays put leaves its piece of the band zero-area; such faces are valid but are a
// known hazard for the boolean that merges the attachment, so they are collapsed away.
// Only exactly degenerate collapses pass: both the permitted deviation and the edge length are microns.
void sCollapseDegenerateExtrusion( MR::Mesh& mesh, MR::FaceBitSet extrudedFaces, const float degenerateEdgeLength )
{
    MR::ResolveMeshDegenSettings settings;
    settings.maxDeviation = degenerateEdgeLength;
    settings.tinyEdgeLength = degenerateEdgeLength;
    settings.region = &extrudedFaces;

    if ( MR::resolveMeshDegenerations( mesh, settings ) )
        Logs::info( "Attachment fit correction: degenerate faces of the extrusion collapsed." );
}

// True when box fits into initBox swept by shift, the widest the extrusion is allowed to make the mesh
bool sIsWithinSweptBox( const MR::Box3f& box, const MR::Box3f& initBox, const MR::Vector3f& shift )
{
    constexpr float cTolerance = 1e-3f; // mm, for the rounding of the shift itself

    MR::Box3f sweptBox = initBox;
    sweptBox.include( initBox.min + shift );
    sweptBox.include( initBox.max + shift );
    sweptBox.include( sweptBox.min - MR::Vector3f::diagonal( cTolerance ) );
    sweptBox.include( sweptBox.max + MR::Vector3f::diagonal( cTolerance ) );

    return sweptBox.contains( box.min ) && sweptBox.contains( box.max );
}

// Recomputed from the position instead of being cached per vertex: the extrusion band renumbers the
// bottom vertices, and the duplicates it makes sit exactly on the vertices they came from
float sBottomVertShift(
    const MR::Mesh& toothMesh, const MR::Vector3f& bottomVertPos, const MR::Vector3f& toothDir,
    const float requiredShift, const AttachmentFitCorrectionParams& params )
{
    const BottomVertProbe probe = sProbeBottomVert( toothMesh, bottomVertPos, toothDir, params );
    if ( !probe.mayBeMoved() )
        return 0.f;

    const float trimmedShift =
        sShiftKeepingVertInsideTooth( toothMesh, bottomVertPos, toothDir, requiredShift, params.keepInsideToothMargin );

    // Where the tooth is thinner than the margin the trim would leave the vertex above the surface again
    return std::max( probe.protrusion, trimmedShift );
}

} // namespace

AttachmentFitCorrectionParams loadDefaultAttachmentFitCorrectionParams()
{
    return MLHelpers::getConfig<AttachmentFitCorrectionParams, "technical.Attachments.FitCorrection">();
}

bool correctAttachmentFitToTooth(
    MR::Mesh& attachmentMesh, const MR::Vector3f& bottomPlanePoint, const MR::Vector3f& toothDirNotNormalized,
    const MR::Mesh& toothMesh, const AttachmentFitCorrectionParams& params )
{
    const MR::Vector3f toothDir = toothDirNotNormalized.normalized();

    const MR::FaceBitSet bottomFaces = sFindBottomFaces( attachmentMesh, bottomPlanePoint, toothDir, params );
    if ( bottomFaces.none() )
    {
        Logs::warn( "Attachment fit correction: no bottom faces found, nothing to correct." );
        return false;
    }

    const MR::VertBitSet bottomVerts = MR::getIncidentVerts( attachmentMesh.topology, bottomFaces );

    float maxProtrusion = 0.f;
    std::array<int, (size_t)BottomVertProbe::Placement::Count> vertsByPlacement{};
    for ( const MR::VertId v : bottomVerts )
    {
        const BottomVertProbe probe = sProbeBottomVert( toothMesh, attachmentMesh.points[v], toothDir, params );
        ++vertsByPlacement[(size_t)probe.placement];
        maxProtrusion = std::max( maxProtrusion, probe.protrusion );
    }

    Logs::info(
        "Attachment fit correction: bottom of {} faces in {} patches, {} verts: {} under the surface, {} protruding, "
        "{} projected to the tooth aside, {} too far, {} with no tooth near; max protrusion {} mm",
        bottomFaces.count(), MR::MeshComponents::getAllComponents( { attachmentMesh, &bottomFaces } ).size(),
        bottomVerts.count(), vertsByPlacement[(size_t)BottomVertProbe::Placement::UnderSurface],
        vertsByPlacement[(size_t)BottomVertProbe::Placement::Protruding],
        vertsByPlacement[(size_t)BottomVertProbe::Placement::ProjectedToTooth],
        vertsByPlacement[(size_t)BottomVertProbe::Placement::TooFarFromTooth],
        vertsByPlacement[(size_t)BottomVertProbe::Placement::NoToothAhead], maxProtrusion );

    if ( maxProtrusion < params.minCorrectionToApply )
        return false;

    // An exactly tangent bottom leaves coincident geometry for the boolean that merges the attachment
    const float requiredShift = maxProtrusion + params.extraSinkDepth;

    float maxShiftToApply = 0.f;
    for ( const MR::VertId v : bottomVerts )
    {
        maxShiftToApply = std::max(
            maxShiftToApply, sBottomVertShift( toothMesh, attachmentMesh.points[v], toothDir, requiredShift, params ) );
    }

    if ( maxShiftToApply < params.minCorrectionToApply )
    {
        Logs::info( "Attachment fit correction: the whole extrusion got trimmed away, the bottom is left as it is." );
        return false;
    }

    if ( !sIsBoundedByClosedLoops( attachmentMesh, bottomFaces ) )
    {
        Logs::error(
            "Attachment fit correction: the bottom is not bounded by closed loops, the shape is likely not "
            "watertight; the attachment is left as it is." );
        return false;
    }

    const MR::Mesh meshBeforeExtrusion = attachmentMesh;
    const MR::Box3f boxBeforeExtrusion = attachmentMesh.getBoundingBox();

    MR::FaceBitSet bandFaces;
    MR::makeDegenerateBandAroundRegion( attachmentMesh, bottomFaces, { .outNewFaces = &bandFaces } );

    // The band renumbered the boundary of the region, so its vertices have to be collected anew
    const MR::VertBitSet extrudedVerts = MR::getIncidentVerts( attachmentMesh.topology, bottomFaces );

    int clampedVertCount = 0;
    for ( const MR::VertId v : extrudedVerts )
    {
        float vertShift = sBottomVertShift( toothMesh, attachmentMesh.points[v], toothDir, requiredShift, params );

        // Also catches a NaN, which would send the vertex to infinity and spike the mesh
        if ( !( vertShift >= 0.f && vertShift <= requiredShift ) )
        {
            vertShift = 0.f;
            ++clampedVertCount;
        }

        attachmentMesh.points[v] += vertShift * toothDir;
    }

    attachmentMesh.invalidateCaches();

    if ( clampedVertCount > 0 )
    {
        Logs::error(
            "Attachment fit correction: {} of {} bottom verts got a shift out of [0, {}] and were left in place",
            clampedVertCount, extrudedVerts.count(), requiredShift );
    }

    sCollapseDegenerateExtrusion( attachmentMesh, bottomFaces | bandFaces, params.degenerateEdgeLength );

    if ( !sIsWithinSweptBox( attachmentMesh.getBoundingBox(), boxBeforeExtrusion, requiredShift * toothDir ) )
    {
        Logs::error(
            "Attachment fit correction: the extruded bottom left the bounds the shift allows; the attachment is left "
            "as it is. Box before ({}, {}, {})-({}, {}, {}), after ({}, {}, {})-({}, {}, {}), shift {} mm",
            boxBeforeExtrusion.min.x, boxBeforeExtrusion.min.y, boxBeforeExtrusion.min.z, boxBeforeExtrusion.max.x,
            boxBeforeExtrusion.max.y, boxBeforeExtrusion.max.z, attachmentMesh.getBoundingBox().min.x,
            attachmentMesh.getBoundingBox().min.y, attachmentMesh.getBoundingBox().min.z,
            attachmentMesh.getBoundingBox().max.x, attachmentMesh.getBoundingBox().max.y,
            attachmentMesh.getBoundingBox().max.z, requiredShift );

        attachmentMesh = meshBeforeExtrusion;
        return false;
    }

    Logs::info(
        "Attachment fit correction: {} bottom verts extruded by up to {} mm of the required {} mm",
        extrudedVerts.count(), maxShiftToApply, requiredShift );
    return true;
}

std::optional<MR::Mesh> correctedAttachmentMesh(
    const DataModel::Attachment& attachment, const DataModel::DentalMeshObject& glueToObject,
    const AttachmentFitCorrectionParams& params )
{
    if ( !attachment.meshPtr() || !glueToObject.meshPtr() )
        return {};

    const MR::AffineXf3f& xfFromShape = attachment.getXfFromShape();

    MR::Mesh attachmentMesh = *attachment.meshPtr();
    attachmentMesh.transform( xfFromShape );

    if ( !correctAttachmentFitToTooth(
             attachmentMesh, xfFromShape( MR::Vector3f() ), xfFromShape.A * DataModel::AttachmentDirs::toothDir,
             *glueToObject.meshPtr(), params ) )
        return {};

    return attachmentMesh;
}
