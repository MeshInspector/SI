#include "SkullBoneDecimation.h"

#include "CaseObjects.h"
#include "ToothStagesUtils.h"

#include "Geometry/DecimateBone.h"

#include "Settings/global_config.h"
#include "Utils/Logs.h"

#include "MRMesh/MRMesh.h"

#include <chrono>

namespace DataModel
{

std::optional<MR::Box3f> teethBoxInBoneMesh(
    const std::shared_ptr<JawPair>& jawPair, const JawType jawType, const MR::AffineXf3f& jawToBoneMesh )
{
    MR::Box3f teethBox;
    for ( const auto& toothEntry : getTeeth( jawPair, jawType ) )
    {
        const auto& tooth = **toothEntry;
        const auto toothMeshPtr = tooth.meshPtr();
        if ( !toothMeshPtr )
            continue;
        // the tooth's own final stage: the active setup's one would place the teeth of another setup midway
        for ( const int stage : { 0, tooth.getStages().getFinalStageIndex() } )
        {
            const MR::AffineXf3f toothToBoneMesh =
                jawToBoneMesh * calcToothStageTransform( jawPair, tooth.getToothID(), stage );
            teethBox.include( toothMeshPtr->computeBoundingBox( &toothToBoneMesh ) );
        }
    }
    if ( !teethBox.valid() )
        return std::nullopt;
    return teethBox;
}

SkullBoneDecimationSettings loadSkullBoneDecimationSettings()
{
    return MLHelpers::getConfig<SkullBoneDecimationSettings, "technical.SkullBones.Decimation">();
}

bool skullBoneNeedsDecimation( const MR::Mesh& boneMesh, const SkullBoneDecimationSettings& settings )
{
    const float keptVertCount = float( settings.VertsNearTeeth + settings.VertsElsewhere );
    return float( boneMesh.topology.numValidVerts() ) > keptVertCount * settings.TriggerRatio;
}

std::shared_ptr<MR::Mesh> decimateSkullBoneMesh(
    const MR::Mesh& boneMesh, const JawType jawType, const MR::Box3f& teethBox,
    const SkullBoneDecimationSettings& settings, const MR::ProgressCallback& progress )
{
    const auto startTime = std::chrono::steady_clock::now();
    auto decimatedMesh = std::make_shared<MR::Mesh>( boneMesh );
    const auto vertCounts = CBCT::decimateBone(
        *decimatedMesh,
        { .teethBox = teethBox,
          .importantMargin = settings.TeethBoxMargin,
          .importantVertCount = settings.VertsNearTeeth,
          .unimportantVertCount = settings.VertsElsewhere,
          .progress = progress } );
    if ( vertCounts.cancelled )
    {
        Logs::info( "Bone decimation jaw {}: cancelled", int( jawType ) );
        return nullptr;
    }
    Logs::info(
        "Bone decimation jaw {}: near teeth {} -> {} verts, rest {} -> {} verts, total {} verts / {} faces, {} ms",
        int( jawType ), vertCounts.importantVertsBefore, vertCounts.importantVertsAfter,
        vertCounts.unimportantVertsBefore, vertCounts.unimportantVertsAfter, decimatedMesh->topology.numValidVerts(),
        decimatedMesh->topology.numValidFaces(),
        std::chrono::duration_cast<std::chrono::milliseconds>( std::chrono::steady_clock::now() - startTime ).count() );
    return decimatedMesh;
}

} // namespace DataModel
