#include "VirtualBiteJump.h"

#include "DataModel/ToothStagesUtils.h"

#include "Geometry/MechanicalArticulator/MechanicalArticulator.h"
#include "Geometry/VectorUtils.h"

#include "MRMesh/MRMeshMeshDistance.h"

#include "tbb/parallel_for.h"

namespace
{

// Teeth of the jaw on the stage, merged into one mesh, placed by jawXf
MR::Mesh sBuildPseudoScan(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const int stage,
    const MR::AffineXf3f& jawXf )
{
    MR::Mesh pseudoScan;

    for ( const std::shared_ptr<DataModel::Tooth>& tooth : DataModel::getTeethPresented( jawPair, INT_MAX, jawType ) )
    {
        MR::Mesh toothMesh = *tooth->meshPtr();
        toothMesh.transform( jawXf * DataModel::calcToothStageTransform( tooth, stage ) );
        pseudoScan.addMesh( toothMesh );
    }

    return pseudoScan;
}

// Rigid xf bringing upper pseudo-scan into bite with lower one, in frame of the scans;
// articulator drops upper scan along -Z, so occlusal of the frame must be +Z
MR::AffineXf3f sCalcBiteJumpXf(
    const MR::Mesh& lowerPseudoScan, const MR::Mesh& upperPseudoScan, const MR::Vector3f& occlusalDirUpper )
{
    MechanicalArticulator::Input mai;
    mai.lowerJaw = lowerPseudoScan;
    mai.upperJaw = upperPseudoScan;

    // Make initial move:
    // 1. measure distance between upper and lower pseudoscans
    const auto distRes = MR::findSignedDistance( upperPseudoScan, lowerPseudoScan );
    const MR::Vector3f pointOnUpper = distRes.a.proj.point;
    const MR::Vector3f pointOnLower = distRes.b.proj.point;

    // 2. move along occlusal to cover it
    MR::Vector3f closestDirAlongOcclusal =
        VectorUtils::alongComponentOfTo( pointOnLower - pointOnUpper, occlusalDirUpper );
    MR::AffineXf3f shiftAlongOcclusal = MR::AffineXf3f::translation( closestDirAlongOcclusal );
    mai.upperJaw.transform( shiftAlongOcclusal );

    auto articulator = std::make_shared<MechanicalArticulator>( std::move( mai ) );

    MR::AffineXf3f biteJumpXf;
    for ( size_t i = 0; i < 100; i++ )
    {
        biteJumpXf = articulator->run( true, 10 );
    }

    return biteJumpXf * shiftAlongOcclusal;
}

} // namespace

namespace VirtualBiteJump
{

MR::AffineXf3f calcBiteJumpXf( const std::shared_ptr<DataModel::JawPair>& jawPair, const int stage )
{
    // World basis: occlusal is +Z there, as articulator needs
    const MR::AffineXf3f globalToWorld = DataModel::getGlobalFacialOcclusalBasisToWorldBasisTransform();
    const MR::Mesh upperPseudoScan = sBuildPseudoScan(
        jawPair, JawType::Upper, stage, DataModel::getJawWorldTransform( jawPair, JawType::Upper, 0, false ) );
    const MR::Mesh lowerPseudoScan = sBuildPseudoScan(
        jawPair, JawType::Lower, stage, DataModel::getJawWorldTransform( jawPair, JawType::Lower, 0, false ) );
    // Articulated upper jaw looks down along -Z in world basis by definition of the basis
    const MR::AffineXf3f worldXf = sCalcBiteJumpXf( lowerPseudoScan, upperPseudoScan, -MR::Vector3f::plusZ() );

    // Same move in jaw pair frame, where articulation lives: left of it, it gives worldXf left of jaw world xf
    const MR::AffineXf3f toWorld = globalToWorld * jawPair->xf();
    return toWorld.inverse() * worldXf * toWorld;
}

DataModel::VirtualBiteXfs calcVirtualBite( const std::shared_ptr<DataModel::JawPair>& jawPair, const Params& params )
{
    const int finalStage = DataModel::getTeethFinalStageIndex( jawPair, JawType::Unknown );
    if ( finalStage < 1 )
        return {};

    DataModel::VirtualBiteXfs res;
    res.mode = params.mode;
    if ( !DataModel::hasVirtualBiteStages( params.mode ) )
    {
        res.final = calcBiteJumpXf( jawPair, finalStage );
        return res;
    }

    const bool withFinal = params.mode == DataModel::VirtualBiteMode::PerStage;
    // Stages the jump is read on and checked stale against, see isVirtualBiteStagesStale
    const int lastStage = DataModel::StageController::instance().count() - 1;
    // every stage writes its own element, no locking needed
    std::vector<MR::AffineXf3f> biteXfs( std::max( lastStage, finalStage ) + 1 );
    tbb::parallel_for(
        1, lastStage + 1,
        [&]( const int stage )
        {
            if ( stage != finalStage || withFinal )
                biteXfs[stage] = calcBiteJumpXf( jawPair, stage );
        } );

    // Initial entry puts map in effect, see getJawVirtualBiteXf()
    res.stages[0] = MR::AffineXf3f();
    res.numStages = lastStage + 1;
    for ( int stage = 1; stage <= lastStage; ++stage )
    {
        if ( stage != finalStage )
            res.stages[stage] = biteXfs[stage];
    }
    if ( withFinal )
        res.final = biteXfs[finalStage];

    return res;
}

DataModel::VirtualBiteXfs changeVirtualBiteMode(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::VirtualBiteMode mode )
{
    DataModel::VirtualBiteXfs res;
    if ( DataModel::hasVirtualBiteStages( mode ) )
    {
        // Intermediate stages are reused while they fit staging, otherwise computed anew
        if ( !DataModel::isVirtualBiteStagesStale( jawPair ) && jawPair->getVirtualBite().contains( 0 ) )
        {
            const int finalStage = DataModel::getTeethFinalStageIndex( jawPair, JawType::Unknown );
            res.stages = jawPair->getVirtualBite();
            res.stages.erase( finalStage ); // copy of final, see JawPair::serializeFields_
            res.numStages = jawPair->getVirtualBiteNumStages();
        }
        else
        {
            res = calcVirtualBite( jawPair, { .mode = DataModel::VirtualBiteMode::PerStageWithoutFinal } );
        }
    }

    if ( mode != DataModel::VirtualBiteMode::PerStageWithoutFinal )
    {
        if ( const auto& final = jawPair->getVirtualBiteFinal() )
            res.final = final;
        else
            res.final = calcBiteJumpXf( jawPair, DataModel::getTeethFinalStageIndex( jawPair, JawType::Unknown ) );
    }
    res.mode = mode;
    return res;
}

} // namespace VirtualBiteJump
