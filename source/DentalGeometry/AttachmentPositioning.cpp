#include "AttachmentPositioning.h"
#include "DataModel/AttachmentShape.h"
#include "MRMesh/MRMeshIntersect.h"
#include "MRMesh/MRMeshBoolean.h"

#ifndef VIEWER_ONLY
#include "MRVoxels/MRVoxelsFwd.h"
#include "MRVoxels/MRBoolean.h"
#include "MRVoxels/MRVDBConversions.h"
#include "MRVoxels/MRVDBFloatGrid.h"
#endif

namespace
{

static const float& getDiveQuotient(
    const DataModel::Attachment::VolumeModificationType& type, const SnappingSettings& settings )
{
    switch ( type )
    {
    case DataModel::Attachment::VolumeModificationType::VOLUME_ADD:
        return settings.additiveVolumeDiveInQuotient;
    case DataModel::Attachment::VolumeModificationType::VOLUME_SUBTRACT:
        return settings.subtractiveVolumeDiveInQuotient;
    default:
        return settings.otherVolumeDiveInQuotient;
    }
}

static float sVolumeOfIntersection(
    const MR::Mesh& attachmentShape, const MR::AffineXf3f& xfFromShape, const MR::Mesh& objMesh
#ifndef VIEWER_ONLY
    ,
    const MR::MeshVoxelsConverter& converter, MR::FloatGrid& objGrid
#endif
)
{
    MR::Mesh attachmentMesh = attachmentShape;
    attachmentMesh.transform( xfFromShape );

    float volume = 0.f;

    if ( auto mayBeIntersection = MR::boolean( objMesh, attachmentMesh, MR::BooleanOperation::Intersection ) )
    {
        volume = (float)mayBeIntersection.mesh.volume();
    }
    else
    {
#ifndef VIEWER_ONLY
        Logs::info( "Fallback to voxel boolean" );
        if ( !objGrid ) // shared between calls
        {
            objGrid = converter( objMesh );
        }

        MR::FloatGrid intersectionGrid = converter( attachmentMesh );
        intersectionGrid *= MR::FloatGrid::deepCopy( objGrid ); // intersection

        MR::Mesh intersectionMesh = converter( intersectionGrid );
        volume = (float)intersectionMesh.volume();
#else
        Logs::error( "Boolean failed when calculation intersection of attachment and parent." );
#endif
    }

    return volume;
}

} // namespace

MR::AffineXf3f snappedXf(
    const DataModel::Attachment& attachment, const DataModel::DentalMeshObject& snapToObject,
    const SnappingSettings& snappingSettings )
{
    return snappedXf(
        { .shape = attachment.meshPtr(),
          .xf = attachment.getXfFromShape(),
          .volumeModificationType = attachment.getVolumeModificationType(),
          .snapTo = snapToObject.meshPtr() },
        snappingSettings );
}

MR::AffineXf3f snappedXf( const ShapeToSnap& toSnap, const SnappingSettings& snappingSettings )
{
    MR::AffineXf3f xfFromShape = toSnap.xf;
    if ( !toSnap.shape || !toSnap.snapTo )
        return xfFromShape;
    const MR::Mesh& shape = *toSnap.shape;
    const MR::Mesh& snapTo = *toSnap.snapTo;
    const auto volumeModificationType = toSnap.volumeModificationType;

    // all done in tooth local coordinates
    MR::Vector3f p = xfFromShape( MR::Vector3f() );
    MR::Vector3f dir = xfFromShape.A * DataModel::AttachmentDirs::toothDir;

    bool moved = false;
    constexpr float cBackOffset = -100.f; // That is more than enough for all reasonable positions.
    if ( auto mayBeIntersect = MR::rayMeshIntersect( snapTo, MR::Line3f( p, dir ), cBackOffset ) )
    {
        MR::Vector3f move = mayBeIntersect.proj.point - p;
        xfFromShape = MR::AffineXf3f::translation( move ) * xfFromShape;
        moved = true;
    }
    else if ( snappingSettings.forceNearestPointIfNoDirectionRayIntersection )
    {
        if ( auto prj = snapTo.projectPoint( p ) )
        {
            // move somewhere to see that attachment jumped
            MR::Vector3f move = prj.proj.point - p;
            xfFromShape = MR::AffineXf3f::translation( move ) * xfFromShape;
            moved = true;
        }
    }

    if ( moved )
    {
        if ( snappingSettings.useVolumeDiveIn )
        {
            auto time0 = std::chrono::system_clock::now();
            const float volumeDiveInQuotient = getDiveQuotient( volumeModificationType, snappingSettings );

            const MR::Mesh& objMesh = snapTo;
            const MR::Mesh& attachmentShapeMesh = shape;
            const float attachVolume = (float)attachmentShapeMesh.volume();

            // Some attachments may be very thin and small.
            // We need to be more accurate with them and make smaller voxel size.
            // but it must not be too small anyway.
            // We assume shapes are quite oriented and we do not need sense box.
            const MR::Box3f attachmentShapeBox = attachmentShapeMesh.getBoundingBox();
            const MR::Vector3f boxSize = attachmentShapeBox.size();
            const float toToothDimension = std::abs( MR::dot( boxSize, DataModel::AttachmentDirs::toothDir ) );

#ifndef VIEWER_ONLY
            const float minDimension = std::min( boxSize.x, std::min( boxSize.y, boxSize.z ) );
            const float cVoxelSizeBase = snappingSettings.voxelSizeBase; // 0.2f; // mm
            const float cMinimalVoxelSize =
                snappingSettings.voxelSizeMinimal; // 0.025f;//Otherwise it may be too long or even crash due to memory
            const float cVoxelSize =
                std::max( cMinimalVoxelSize, std::min( 0.2f * minDimension, cVoxelSizeBase ) ); // mm
            MR::MeshVoxelsConverter converter;
            converter.voxelSize = cVoxelSize;

            MR::FloatGrid objGrid; // Calculated in callee if failec regular MR::boolean
#endif
            float currentVolume = sVolumeOfIntersection(
                attachmentShapeMesh, xfFromShape, objMesh
#ifndef VIEWER_ONLY
                ,
                converter, objGrid
#endif
            );

            const float initialStep = std::min(
                snappingSettings.startingStepBase /*0.5f*/, 0.9f * volumeDiveInQuotient * toToothDimension ); // mm
            // may be smaller than base for thin models
            const float minimalStep = std::min(
                snappingSettings.minimalStepBase /*0.02f*/, 0.1f * volumeDiveInQuotient * toToothDimension ); // mm
            float step = initialStep; // mm

            int candidatesCount = 0;
            do
            {
                MR::AffineXf3f xfCandidate = MR::AffineXf3f::translation( step * dir ) * xfFromShape;
                float candidateIntersectionVolume = sVolumeOfIntersection(
                    attachmentShapeMesh, xfCandidate, objMesh
#ifndef VIEWER_ONLY
                    ,
                    converter, objGrid
#endif
                );

                ++candidatesCount;

                if ( candidateIntersectionVolume < currentVolume )
                {
                    step /= 2.f;
                    continue;
                }
                if ( candidateIntersectionVolume > volumeDiveInQuotient * attachVolume )
                {
                    step /= 2.f;
                    continue;
                }

                currentVolume = candidateIntersectionVolume;
                xfFromShape = xfCandidate;
            }
            while ( step > minimalStep );

            auto time1 = std::chrono::system_clock::now();
            auto diffTime = std::chrono::duration_cast<std::chrono::milliseconds>( time1 - time0 );
            Logs::trace(
                "Current quotient = {}%  candidatesCount={}  dt={}ms", 100.f * currentVolume / attachVolume,
                candidatesCount, diffTime.count() );
        }
    }

    return xfFromShape;
}

MR::AffineXf3f snappedXf( const DataModel::Attachment& attachment, const SnappingSettings& snappingSettings )
{
    MR::AffineXf3f xfFromShape = attachment.getXfFromShape();

    if ( auto snapToObj = dynamic_cast<const DataModel::DentalMeshObject*>( attachment.parent() ) )
    {
        xfFromShape = snappedXf( attachment, *snapToObj, snappingSettings );
    }

    return xfFromShape;
}
