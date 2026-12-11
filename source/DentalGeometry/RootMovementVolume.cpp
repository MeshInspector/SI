
#include "RootMovementVolume.h"

#include "MRMesh/MRMeshFillHole.h"
#include "MRMesh/MRMeshBoolean.h"

#ifndef VIEWER_ONLY
#include "MRVoxels/MRBoolean.h"
#endif

float calculateRootMovementVolume( const DataModel::Tooth& tooth )
{
    if ( const auto& maybeCrownFaces = tooth.getCrownFaces() )
    {
        const auto rootFaces = tooth.meshPtr()->topology.getValidFaces() - *maybeCrownFaces;
        MR::Mesh rootMesh = tooth.meshPtr()->cloneRegion( rootFaces );

        const MR::EdgeBitSet bdEdges = rootMesh.topology.findLeftBdEdges();
        MR::EdgeId eFirst = bdEdges.find_first();
        MR::fillHole( rootMesh, eFirst );

        const auto& stages = tooth.getStages();
        const auto& initialXf = stages.getInitialXf();

        MR::Mesh movementMesh = rootMesh;
        movementMesh.transform( initialXf );
        auto prevXf = initialXf;
        [[maybe_unused]] bool changed = false; // read only where voxels are built, not in the viewer
        for ( const auto& stage : stages )
        {
            const auto& currentXf = stage.second.xf;
            if ( currentXf != prevXf )
            {
                MR::Mesh currentRoot = rootMesh;
                currentRoot.transform( currentXf );
                movementMesh.addMesh( currentRoot );
                changed = true;
            }
            prevXf = currentXf;
        }

        const auto finalXf = stages.getFinalXf();
        if ( finalXf != prevXf )
        {
            MR::Mesh currentRoot = rootMesh;
            currentRoot.transform( finalXf );
            movementMesh.addMesh( currentRoot );
            changed = true;
        }
#ifndef VIEWER_ONLY
        if ( changed )
        {
            MR::MeshVoxelsConverter converter;
            converter.voxelSize = MLHelpers::getConfig<float, "technical.MovementVolumeCalculation.voxelSize">();
            const auto voxels = converter( movementMesh );
            movementMesh = converter( voxels );
            return (float)( movementMesh.volume() - rootMesh.volume() );
        }
#endif
        return 0.0f;
    }
    Logs::error( "Root is not marked on tooth {}", tooth.getToothID().fdi() );
    return 0.0f;
}
