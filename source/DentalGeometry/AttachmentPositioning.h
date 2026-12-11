#pragma once

#include "exports.h"

#include "DataModel/Attachment.h"

namespace DataModel
{
class Attachment;
}

struct SnappingSettings
{
    bool forceNearestPointIfNoDirectionRayIntersection = false;
    bool useVolumeDiveIn = false;

    float subtractiveVolumeDiveInQuotient = FLT_MAX;
    float additiveVolumeDiveInQuotient = FLT_MAX;
    float otherVolumeDiveInQuotient = FLT_MAX;
    // the deepest quotient a user is let to ask for: the limit of the depth sliders, not used by the snap itself
    float maxVolumeDiveInQuotient = 0.5f;
    float voxelSizeBase = FLT_MAX;
    float voxelSizeMinimal = FLT_MAX; // used for small or thin attachments

    float startingStepBase = FLT_MAX;
    float minimalStepBase = FLT_MAX;

    MLHELPERS_REFLECTED(("forceNearestPointIfNoDirectionRayIntersection", forceNearestPointIfNoDirectionRayIntersection)
        ("useVolumeDiveIn", useVolumeDiveIn)
        ("subtractiveVolumeDiveInQuotient", subtractiveVolumeDiveInQuotient)
        ("additiveVolumeDiveInQuotient", additiveVolumeDiveInQuotient)
        ("otherVolumeDiveInQuotient", otherVolumeDiveInQuotient)
        ("maxVolumeDiveInQuotient", maxVolumeDiveInQuotient)
        ("voxelSizeBase", voxelSizeBase)
        ("voxelSizeMinimal", voxelSizeMinimal)
        ("startingStepBase", startingStepBase)
        ("minimalStepBase", minimalStepBase)
    )
};

// Shape to seat and mesh it goes on; meshes only, so object needs not exist yet
struct ShapeToSnap
{
    const MR::Mesh* shape = nullptr;
    // where shape stands before it is seated
    MR::AffineXf3f xf;
    DataModel::Attachment::VolumeModificationType volumeModificationType =
        DataModel::Attachment::VolumeModificationType::VOLUME_ADD;
    const MR::Mesh* snapTo = nullptr;
};

// Where shape lands: moved along tooth direction onto surface, then dived in as settings ask for its volume
// modification type
DENTALGEOMETRY_API MR::AffineXf3f snappedXf( const ShapeToSnap& shape, const SnappingSettings& snappingSettings );

// Default snap to tooth. No rotation.
// Intended use is to snap to tooth after changing position with mrs.
// Returns required new proposed transform from shape.
DENTALGEOMETRY_API MR::AffineXf3f snappedXf(
    const DataModel::Attachment& attachment, const SnappingSettings& snappingSettings );

// Version for not attachment not yet in the scene.
DENTALGEOMETRY_API MR::AffineXf3f snappedXf(
    const DataModel::Attachment& attachment, const DataModel::DentalMeshObject& snapToObject,
    const SnappingSettings& snappingSettings );
