#include "PonticPositioner.h"

#include "DataModel/Arch.h"
#include "DataModel/Pontic.h"
#include "DataModel/ToothStagesUtils.h"

#include "Geometry/MeshGeometryUtils.h"

#include "MRMesh/MRMeshMeshDistance.h"

// #pragma optimize( "", off )

namespace
{
const float cMinimumDistanceToEstimateScaling = 1.f;

std::string toothIdToString( std::shared_ptr<DataModel::Tooth> tooth )
{
    std::string res = "unknown";
    if ( tooth )
    {
        res = std::to_string( tooth->getToothID().fdi() );
    }
    return res;
}
bool settingGlobalOnArch = true;
bool settingGlobalPreserveInclination = true;

bool validStage(
    std::shared_ptr<DataModel::Tooth> mesialNeighbor, std::shared_ptr<DataModel::Tooth> distalNeighbor, int stage )
{
    auto jawPair = DataModel::getActiveJawPair();
    // SP:: this works also for stage = -1, because all teeth are present at -1
    bool hasMesial = mesialNeighbor && DataModel::isToothPresented( jawPair, mesialNeighbor->getToothID(), stage );
    bool hasDistal = distalNeighbor && DataModel::isToothPresented( jawPair, distalNeighbor->getToothID(), stage );
    if ( !hasMesial && !hasDistal )
        return false;

    if ( hasMesial && hasDistal )
    {
        const MR::AffineXf3f trOne = DataModel::calcToothStageTransform( jawPair, mesialNeighbor->getToothID(), stage );
        const MR::AffineXf3f trTwo = DataModel::calcToothStageTransform( jawPair, distalNeighbor->getToothID(), stage );
        const MR::Mesh& meshOne = *mesialNeighbor->meshPtr();
        const MR::Mesh& meshTwo = *distalNeighbor->meshPtr();
        const MR::AffineXf3f tr = trOne.inverse() * trTwo;
        auto meshMeshDistRes = MR::findSignedDistance( meshOne, meshTwo, &tr );
        if ( meshMeshDistRes.a && meshMeshDistRes.b )
        {
            if ( meshMeshDistRes.signedDist < cMinimumDistanceToEstimateScaling )
                return false;
        }
    }
    // exactly one neighbor present, or both present with enough distance to estimate scaling
    return true;
}

int sJawStagesCount( const JawType jawType )
{
    return DataModel::getTeethFinalStageIndex( DataModel::getActiveJawPair(), jawType ) + 1;
}

void sClarifyKeyFramesToCalculate(
    const std::shared_ptr<DataModel::Pontic>& pontic, const std::shared_ptr<DataModel::Tooth>& mesialNeighbor,
    const std::shared_ptr<DataModel::Tooth>& distalNeighbor, MR::BitSet& keyFramesToUpdate )
{
    const auto jawType = pontic->getJawType();
    const int stagesCount = sJawStagesCount( jawType );

    MR::BitSet validKeyFrames( stagesCount + 1 );

    for ( int i = 0; i < stagesCount; i++ )
        validKeyFrames.set( i, validStage( mesialNeighbor, distalNeighbor, i ) );

    for ( int i = 0; i < stagesCount; i++ )
    {
        // SP:: add one additional keyFrame on each switch between valid-non-valid, both directions
        if ( validKeyFrames.test( i ) != validKeyFrames.test( i + 1 ) )
        {
            keyFramesToUpdate.autoResizeSet( i, validKeyFrames.test( i ) );
            keyFramesToUpdate.autoResizeSet( i + 1, validKeyFrames.test( i + 1 ) );
        }
    }
    keyFramesToUpdate &= validKeyFrames;
    const auto lastValid = validKeyFrames.find_last();
    if ( lastValid == MR::BitSet::npos )
        return;
    const int finalStageIndex = pontic->getStages().getFinalStageIndex();
    if ( finalStageIndex > int( lastValid ) && int( lastValid ) > pontic->getStages().getInitialStageIndex() )
    {
        pontic->getStages().moveKeyPoint( finalStageIndex, int( lastValid ) );
    }
}

} // namespace

namespace PonticPositioner
{
namespace Setup
{
bool* getOnArch()
{
    return &settingGlobalOnArch;
}
bool* getPreserveInclination()
{
    return &settingGlobalPreserveInclination;
}
} // namespace Setup

MR::Vector3f adjustByArch( const std::shared_ptr<const DataModel::Pontic>& pontic, MR::AffineXf3f& tr )
{
    auto jawPair = DataModel::getActiveJawPair();
    ToothID tid = pontic->getToothID();

    auto ponticOrigin = tr( pontic->getOrigin() );
    auto archObject = DataModel::getArch( jawPair, tid.jawType() );
    auto& arch = *archObject->getArchForm();
    float t = arch.getClosestPoint( ponticOrigin );
    auto onArch = arch( t );

    MR::Plane3f plane = arch.getBasePlane();
    auto occlusal = plane.n.normalized();

    auto ponticBuccalDirection = tr.linearOnly( pontic->getBuccalDirection() );
    if ( settingGlobalPreserveInclination )
    {
        // SP:: adjust target occlusal direction
        // to maintain pontic inclination obtained from slerp
        const MR::Vector3f x = MR::cross( ponticBuccalDirection, occlusal );
        occlusal = MR::cross( x, ponticBuccalDirection ).normalized();
    }

    const MR::Vector3f archDir = arch.tangentNorm( t ).normalized();
    const MR::Vector3f archBuccal = cross( occlusal, archDir );

    const auto fromWorldToToothXf =
        XfUtils::worldToBasis( ponticBuccalDirection, tr.linearOnly( pontic->getOcclusalDirection() ), ponticOrigin );
    const auto fromWorldToArchXf = XfUtils::worldToBasis( archBuccal, occlusal, onArch );
    const auto fromToothToArchXf = fromWorldToArchXf * fromWorldToToothXf.inverse();
    if ( settingGlobalOnArch )
        tr = fromToothToArchXf * tr;

    return archDir;
}

void positionAndStaging(
    std::shared_ptr<DataModel::Pontic> pontic, std::shared_ptr<DataModel::Tooth> nextTooth,
    std::shared_ptr<DataModel::Tooth> prevTooth )
{
    auto jawPair = DataModel::getActiveJawPair();

    if ( !nextTooth && pontic->getNextNeighborId().isValid() )
    {
        nextTooth = DataModel::getTooth( jawPair, pontic->getNextNeighborId() );
    }
    if ( !prevTooth && pontic->getPrevNeighborId().isValid() )
    {
        prevTooth = DataModel::getTooth( jawPair, pontic->getPrevNeighborId() );
    }

    MR::AffineXf3f tr;
    MR::AffineXf3f ponticBasis = pontic->getBasis();
    if ( nextTooth && prevTooth )
    {
        auto nextTr = nextTooth->getBasis();
        auto prevTr = prevTooth->getBasis();
        float neighborMixCoefficient = .5f;
        MR::AffineXf3f refBasis = MR::Quaternionf::slerp( nextTr, prevTr, neighborMixCoefficient );
        tr = refBasis * ponticBasis.inverse();
    }
    else if ( bool( nextTooth ) || bool( prevTooth ) )
    {
        auto tooth = nextTooth ? nextTooth : prevTooth;
        MR::AffineXf3f refBasis = tooth->getBasis();
        tr = refBasis * ponticBasis.inverse();
        // adjustSize( tooth, pontic, tr );
        auto pushDir = adjustByArch( pontic, tr );
        if ( bool( nextTooth ) )
        {
            pushDir = -pushDir;
        }
        auto tCrown = tooth->getCrownFaces();
        auto toothPoint = GeometryUtils::getTopPoint( pushDir, { *tooth->meshPtr(), tCrown ? &*tCrown : nullptr } );

        auto pCrown = pontic->getCrownFaces();
        auto ponticPoint =
            tr( GeometryUtils::getTopPoint(
                tr.inverse().linearOnly( -pushDir ), { *pontic->meshPtr(), pCrown ? &*pCrown : nullptr } ) );

        auto diff = toothPoint - ponticPoint;
        auto quantity = MR::dot( diff, pushDir );
        auto movement = quantity * pushDir;
        MR::AffineXf3f movementXf = MR::AffineXf3f::translation( movement );
        tr = movementXf * tr;
    }
    else
    {
        Logs::warn( "Simple Pontic Positioning: No Neighbor" );
        return;
    }
    adjustByArch( pontic, tr );

    pontic->updateAnatomicalBasis( tr );
    pontic->varMesh()->transform( tr );
    pontic->setDirtyFlags( MR::DIRTY_ALL );
    calculateStaging( pontic, nextTooth, prevTooth );
}

std::pair<std::shared_ptr<DataModel::Tooth>, std::shared_ptr<DataModel::Tooth>> initPositionAndStaging(
    std::shared_ptr<DataModel::Pontic> pontic )
{
    ToothID tid = pontic->getToothID();

    auto neighbours = PonticHelpful::getNeighbourCandidates( pontic, DataModel::ExactToothType::Any );
    auto nextToothId = neighbours.recomended.second;
    auto prevToothId = neighbours.recomended.first;
    auto nextTooth = DataModel::getTooth( DataModel::getActiveJawPair(), nextToothId );
    auto prevTooth = DataModel::getTooth( DataModel::getActiveJawPair(), prevToothId );
    Logs::info(
        "For pontic({}) found FDI::next = {}, FDI::prev = {}", tid.fdi(), toothIdToString( nextTooth ),
        toothIdToString( prevTooth ) );
    positionAndStaging( pontic, nextTooth, prevTooth );

    if ( nextTooth && nextTooth->getToothID().isValid() && !nextTooth->getToothID().isPontic() )
        pontic->setNextNeighborId( nextTooth->getToothID() );
    else
        pontic->setNextNeighborId( ToothID() );

    if ( prevTooth && prevTooth->getToothID().isValid() && !prevTooth->getToothID().isPontic() )
        pontic->setPrevNeighborId( prevTooth->getToothID() );
    else
        pontic->setPrevNeighborId( ToothID() );
    return { prevTooth, nextTooth };
}

MR::AffineXf3f scaleAndRotateA2BAround( const MR::Vector3f& around, const MR::Vector3f& a, const MR::Vector3f& b )
{
    MR::AffineXf3f trRotate = MR::AffineXf3f::xfAround(
        MR::Matrix3f::rotation( ( a - around ).normalized(), ( b - around ).normalized() ), around );
    auto aRot = trRotate( a );
    float coeff = ( b - around ).length() / ( aRot - around ).length();
    MR::AffineXf3f trScale = MR::AffineXf3f::xfAround( MR::Matrix3f::scale( coeff ), around );
    return trScale * trRotate;
}

MR::AffineXf3f shiftAndScale(
    std::shared_ptr<DataModel::Tooth> pontic, std::shared_ptr<DataModel::Tooth> neighborOne,
    std::shared_ptr<DataModel::Tooth> neighborTwo, int stage )
{
    const MR::Mesh& ponticMesh = *pontic->meshPtr();
    auto jawPair = DataModel::getActiveJawPair();
    MR::AffineXf3f result;
    MR::AffineXf3f preScaleTr;
    if ( neighborOne && neighborTwo )
    {
        // SP:: First check if there is enought space to setup pontic
        const MR::AffineXf3f trOne = DataModel::calcToothStageTransform( jawPair, neighborOne->getToothID(), stage );
        const MR::AffineXf3f trTwo = DataModel::calcToothStageTransform( jawPair, neighborTwo->getToothID(), stage );
        const MR::Mesh& meshOne = *neighborOne->meshPtr();
        const MR::Mesh& meshTwo = *neighborTwo->meshPtr();
        const MR::AffineXf3f tr = trOne.inverse() * trTwo;
        auto meshMeshDistRes = MR::findSignedDistance( meshOne, meshTwo, &tr );
        if ( meshMeshDistRes.a && meshMeshDistRes.b )
        {
            if ( meshMeshDistRes.signedDist < cMinimumDistanceToEstimateScaling )
                return preScaleTr;
            auto mesialDir =
                ( trOne( meshMeshDistRes.a.proj.point ) - trTwo( meshMeshDistRes.b.proj.point ) ).normalized();

            auto crownOpt = pontic->getCrownFaces();
            MR::FaceBitSet* pCrown = crownOpt ? &*crownOpt : nullptr;
            auto ponticPoint0 = GeometryUtils::getTopPoint( mesialDir, { ponticMesh, pCrown } );
            auto ponticPoint1 = GeometryUtils::getTopPoint( -mesialDir, { ponticMesh, pCrown } );
            auto mdWidth = ( ponticPoint0 - ponticPoint1 ).length();
            float scale = meshMeshDistRes.signedDist / mdWidth;

            auto box = ponticMesh.computeBoundingBox( pCrown );
            auto center = box.center();
            auto around = .5f * ( trOne( meshMeshDistRes.a.proj.point ) + trTwo( meshMeshDistRes.b.proj.point ) );
            auto shift = around - center;

            auto occlusal = pontic->getOcclusalDirection();
            auto x = MR::dot( shift, occlusal );
            shift -= x * occlusal;

            MR::AffineXf3f trScale = MR::AffineXf3f::xfAround( MR::Matrix3f::scale( scale ), around );
            preScaleTr = trScale * MR::AffineXf3f::translation( shift );
        }
    }

    if ( neighborOne )
    {
        const MR::Mesh& mesh = *neighborOne->meshPtr();

        MR::Mesh scaledPontic = ponticMesh; // temporary mesh
        scaledPontic.transform( preScaleTr );

        const MR::AffineXf3f tr = DataModel::calcToothStageTransform( jawPair, neighborOne->getToothID(), stage );

        auto meshMeshDistRes = MR::findSignedDistance( scaledPontic, mesh, &tr );

        if ( meshMeshDistRes.a && meshMeshDistRes.b )
        {
            auto meshAPoint = meshMeshDistRes.a.proj.point; // on the already-scaled pontic
            auto meshBPoint = tr( meshMeshDistRes.b.proj.point );

            const MR::AffineXf3f rigidShift = MR::AffineXf3f::translation( meshBPoint - meshAPoint );
            result = rigidShift * preScaleTr;
            if ( neighborTwo )
            {
                const MR::Mesh& meshScale = *neighborTwo->meshPtr();

                const MR::AffineXf3f trScale = rigidShift.inverse() *
                    DataModel::calcToothStageTransform( jawPair, neighborTwo->getToothID(), stage );

                meshMeshDistRes = MR::findSignedDistance( scaledPontic, meshScale, &trScale );

                if ( meshMeshDistRes.a && meshMeshDistRes.b )
                {
                    auto a = rigidShift( meshMeshDistRes.a.proj.point );
                    auto b = rigidShift( trScale( meshMeshDistRes.b.proj.point ) );
                    auto xfSR = scaleAndRotateA2BAround( meshBPoint, a, b );
                    result = xfSR * result;
                }
            }
        }
    }

    return result;
}

MR::BitSet findKeyFramesToUpdate(
    std::shared_ptr<DataModel::Pontic>, std::shared_ptr<DataModel::Tooth> mesialNeighbor,
    std::shared_ptr<DataModel::Tooth> distalNeighbor )
{
    auto processNeighbour = []( std::shared_ptr<DataModel::Tooth> neighbor, MR::BitSet& result )
    {
        if ( neighbor )
        {
            for ( const auto& stage : neighbor->getStages() )
            {
                result.autoResizeSet( stage.first, true );
            }
        }
    };

    MR::BitSet result;
    processNeighbour( mesialNeighbor, result );
    processNeighbour( distalNeighbor, result );

    return result;
}

void cleanPonticKeyFrames( std::shared_ptr<DataModel::Pontic> pontic )
{
    auto finalStageIndex = pontic->getStages().getFinalStageIndex();
    pontic->getStages().initStages();
    pontic->getStages().moveKeyPoint( pontic->getStages().getFinalStageIndex(), finalStageIndex, false );
}

void calculateStage(
    std::shared_ptr<DataModel::Pontic> pontic, std::shared_ptr<DataModel::Tooth> mesialNeighbor,
    std::shared_ptr<DataModel::Tooth> distalNeighbor, int stage )
{
    auto jawPair = DataModel::getActiveJawPair();
    // SP:: this works also for stage = -1, because all teeth are present at -1
    bool hasMesial = mesialNeighbor && DataModel::isToothPresented( jawPair, mesialNeighbor->getToothID(), stage );
    bool hasDistal = distalNeighbor && DataModel::isToothPresented( jawPair, distalNeighbor->getToothID(), stage );
    if ( !hasMesial && !hasDistal )
    {
        return;
    }
    MR::AffineXf3f xf = shiftAndScale(
        pontic, hasMesial ? mesialNeighbor : distalNeighbor, hasMesial ? distalNeighbor : nullptr, stage );
    if ( stage == pontic->getStages().getInitialStageIndex() )
    {
        pontic->getStages().setInitialXf( xf );
    }
    else if ( stage == pontic->getStages().getFinalStageIndex() )
    {
        pontic->getStages().setFinalXf( xf );
    }
    else
    {
        DataModel::StagingKeyPoint stagingKeyPoint =
            DataModel::StagingKeyPoint::withOrigin( xf, DataModel::StagingKeyPointOrigin::Strategy );
        pontic->getStages().setKeyPoint( stage, stagingKeyPoint );
    }
}

void calculateStaging(
    std::shared_ptr<DataModel::Pontic> pontic, std::shared_ptr<DataModel::Tooth> mesialNeighbor,
    std::shared_ptr<DataModel::Tooth> distalNeighbor, bool preserveInitialAndFinal )
{
    auto jawPair = DataModel::getActiveJawPair();
    if ( !mesialNeighbor && !distalNeighbor )
    {
        return;
    }
    cleanPonticKeyFrames( pontic );

    MR::BitSet keyFramesToUpdate = findKeyFramesToUpdate( pontic, mesialNeighbor, distalNeighbor );

    // SP:: do not use keyFramesToUpdate.find_last(); to find further final pos
    // because of overcorrection
    int mesialFinal = mesialNeighbor ? mesialNeighbor->getStages().getFinalStageIndex() : -1;
    int distalFinal = distalNeighbor ? distalNeighbor->getStages().getFinalStageIndex() : -1;
    int newFinal = std::max( mesialFinal, distalFinal );
    newFinal = std::max( newFinal, 1 );
    if ( int oldFinal = pontic->getStages().getFinalStageIndex(); oldFinal > 0 )
        pontic->getStages().moveKeyPoint( oldFinal, newFinal, false );

    int initalStageIndex = std::max( pontic->getStages().getInitialStageIndex(), 0 );
    keyFramesToUpdate.autoResizeSet( initalStageIndex, !preserveInitialAndFinal );
    keyFramesToUpdate.autoResizeSet( newFinal, !preserveInitialAndFinal );

    sClarifyKeyFramesToCalculate( pontic, mesialNeighbor, distalNeighbor, keyFramesToUpdate );
    for ( int i = initalStageIndex; i <= newFinal; i++ )
    {
        if ( keyFramesToUpdate.test( i ) )
            calculateStage( pontic, mesialNeighbor, distalNeighbor, i );
    }
}

void resetOrphanedPontics( const DentalBitset& ponticIds )
{
    for ( auto id : ponticIds )
    {
        if ( auto tooth = DataModel::getTooth( DataModel::getActiveJawPair(), id ) )
            if ( auto pontic = std::dynamic_pointer_cast<DataModel::Pontic>( tooth ) )
            {
                if ( !pontic->getNextNeighborId().isValid() && !pontic->getPrevNeighborId().isValid() )
                {
                    auto jawType = pontic->getJawType();

                    auto stagesCount = DataModel::StageController::instance().count( jawType );
                    // a jaw without a final position has the single stage 0, there is no final stage to move to
                    if ( stagesCount < 2 )
                        continue;

                    pontic->getStages().initStages();
                    pontic->getStages().moveKeyPoint(
                        pontic->getStages().getFinalStageIndex(), stagesCount - 1, false );
                }
            }
    }
}

} // namespace PonticPositioner

namespace PonticHelpful
{

NeighbourSet getNeighbourCandidates(
    const std::shared_ptr<DataModel::Pontic>& pontic, const DataModel::ExactToothType type )
{
    const ToothID tid = pontic->getToothID();
    auto [stageStart, stageEnd] = pontic->getPresenceStages();

    // presence loop below excludes stageEnd, so stage 0 is checked even for jaw without teeth
    const int lastStage = std::max( sJawStagesCount( tid.jawType() ) - 1, 1 );
    stageStart = std::clamp( stageStart, 0, lastStage );
    stageEnd = std::clamp( stageEnd, 0, lastStage );

    if ( !tid.isValid() )
    {
        Logs::error( "getNeighbourCandidates:: Unexpected invalid tooth id" );
        return {};
    }
    const auto jawPair = DataModel::getActiveJawPair();
    auto teethOrPonticIDs = DataModel::getTeethIds( jawPair, tid.jawType(), type );
    teethOrPonticIDs.set( tid, true );

    std::pair<DentalBitset, DentalBitset> candidates;
    std::pair<ToothID, ToothID> recomended;
    DentalBitset* fillBitset = &candidates.first;
    bool switched = false;
    for ( auto id : teethOrPonticIDs )
    {
        if ( id == tid )
        {
            fillBitset = &candidates.second;
            switched = true;
            continue;
        }

        bool correspondsByLifetime = true;
        for ( int i = stageStart; i < stageEnd; i++ )
        {
            if ( !DataModel::isToothPresented( jawPair, id, i ) )
            {
                correspondsByLifetime = false;
                break;
            }
        }
        if ( correspondsByLifetime )
        {
            fillBitset->set( id, true );
            if ( switched )
            {
                if ( !recomended.second.isValid() )
                {
                    recomended.second = id;
                }
            }
            else
                recomended.first = id;
        }
    }
    return { candidates, recomended };
}

void checkStagesVerifyNeighboursAndUpdateStaging( std::shared_ptr<DataModel::Pontic> pontic )
{
    ToothID prevId = pontic->getPrevNeighborId();
    ToothID nextId = pontic->getNextNeighborId();
    std::pair<DentalBitset, DentalBitset> neighbourCandidates = getNeighbourCandidates( pontic ).candidates;
    bool needUpdateStaging = false;
    if ( prevId.isValid() && !neighbourCandidates.first[prevId] )
    {
        pontic->setPrevNeighborId( {} );
        needUpdateStaging = true;
    }

    if ( nextId.isValid() && !neighbourCandidates.second[nextId] )
    {
        pontic->setNextNeighborId( {} );
        needUpdateStaging = true;
    }
    if ( needUpdateStaging )
        PonticPositioner::positionAndStaging( pontic );
}

} // namespace PonticHelpful
