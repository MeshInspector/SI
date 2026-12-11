#pragma once

#include "exports.h"

#include "DataModel/Attachment.h"

// Correction of the gap between an attachment and the tooth it is glued to.
// An attachment is positioned by its bottom - the flat surface it adheres to the tooth with - so on a
// curved tooth a part of the bottom stays above the surface and leaves an undercut, which breaks both
// printing and thermoforming. The correction extrudes the bottom into the tooth until it is fully
// covered by the tooth surface.
struct AttachmentFitCorrectionParams
{
    float maxBottomProtrusion = FLT_MAX; // mm, a bottom vertex hanging farther than this is ignored
    float bottomPlaneTolerance = FLT_MAX; // mm, how far a face may lie from the bottom plane to be a part of it
    float bottomNormalMinDot = FLT_MAX; // how codirectional with the tooth direction a bottom face normal has to be
    float minCorrectionToApply = FLT_MAX; // mm, a smaller extrusion is not worth changing the mesh for
    float extraSinkDepth = FLT_MAX; // mm, how deep past the touched surface the bottom is sunk
    float keepInsideToothMargin = FLT_MAX; // mm, how deep under the opposite tooth surface the extruded bottom stays
    float degenerateEdgeLength = FLT_MAX; // mm, extrusion edges not longer than this are collapsed afterwards
    // A bottom vertex the ray missed still follows the bottom when the tooth is within
    // maxBottomProtrusion of it aside, instead of staying behind and notching the extrusion.
    bool useProjectionFallback = false;

    MLHELPERS_REFLECTED(("MaxBottomProtrusion", maxBottomProtrusion)
        ("BottomPlaneTolerance", bottomPlaneTolerance)
        ("BottomNormalMinDot", bottomNormalMinDot)
        ("MinCorrectionToApply", minCorrectionToApply)
        ("ExtraSinkDepth", extraSinkDepth)
        ("KeepInsideToothMargin", keepInsideToothMargin)
        ("DegenerateEdgeLength", degenerateEdgeLength)
        ("UseProjectionFallback", useProjectionFallback)
    )
};

DENTALGEOMETRY_API AttachmentFitCorrectionParams loadDefaultAttachmentFitCorrectionParams();

// Extrudes the bottom of attachmentMesh along toothDir until every bottom vertex is under the surface of
// toothMesh, trimming the extrusion back where it would come out through the far side of the tooth.
// Both meshes must be in the same coordinate system; bottomPlanePoint and toothDir define the bottom
// plane there. Returns true when attachmentMesh was changed.
DENTALGEOMETRY_API bool correctAttachmentFitToTooth(
    MR::Mesh& attachmentMesh, const MR::Vector3f& bottomPlanePoint, const MR::Vector3f& toothDir,
    const MR::Mesh& toothMesh, const AttachmentFitCorrectionParams& params );

// Corrected copy of the attachment mesh in the coordinates of the object it is glued to.
// Empty when the attachment already adheres with its whole bottom and needs no correction.
DENTALGEOMETRY_API std::optional<MR::Mesh> correctedAttachmentMesh(
    const DataModel::Attachment& attachment, const DataModel::DentalMeshObject& glueToObject,
    const AttachmentFitCorrectionParams& params );
