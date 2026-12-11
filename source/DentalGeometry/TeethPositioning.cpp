#include "TeethPositioning.h"

#include "Geometry/DentalMeshGeometryUtils.h"
#include "Geometry/MeshGeometryUtils.h"

#include <tbb/parallel_for_each.h>

#include <cmath>
#include <limits>

namespace
{

ToothID mesialMostTooth( const DentalBitset& sideTeeth )
{
    ToothID mesialMost;
    for ( const ToothID id : sideTeeth )
    {
        if ( !mesialMost.isValid() || mesialMost.fdi() > id.fdi() )
            mesialMost = id;
    }
    return mesialMost;
}

float topLevel( const DataModel::Tooth& tooth, const MR::AffineXf3f& transform, const MR::Vector3f& occlusalDir )
{
    return GeometryUtils::getTopLevel( occlusalDir, *tooth.meshPtr(), transform );
}

std::map<ToothID, float> readConfiguredTeethLevels()
{
    std::map<ToothID, float> teethLevels;
    for ( const auto& [fdi, level] :
          MLHelpers::getConfig<std::map<std::string, float>, "clinical.automationTools.leveling.teethLevels">() )
    {
        teethLevels[ToothID::fromFdi( std::stoi( fdi ) )] = level;
    }
    return teethLevels;
}

// below it a tooth barely moves the value along the direction, and the value puts no bound on the step
constexpr float cMinValueChangePerMm = 1e-4f;

float stepToLimit(
    const float currentValue, const float valueChangePerMm, const float negativeLimit, const float positiveLimit )
{
    if ( std::abs( valueChangePerMm ) < cMinValueChangePerMm )
        return std::numeric_limits<float>::infinity();
    const float limit = valueChangePerMm > 0.f ? positiveLimit : negativeLimit;
    return std::max( ( limit - currentValue ) / valueChangePerMm, 0.f );
}

float smartDistance( const float distance, const float allowance, const float roomiestAllowance )
{
    if ( roomiestAllowance <= 0.f )
        return 0.f;
    return std::copysign( std::min( std::abs( distance ) * allowance / roomiestAllowance, allowance ), distance );
}

} // namespace

namespace TeethPositioning
{

std::pair<ToothID, ToothID> midlineTeeth( const DentalBitset& presented )
{
    const ToothID left = mesialMostTooth( presented & DentalBitset::Presets::leftTeeth() );
    const ToothID right = mesialMostTooth( presented & DentalBitset::Presets::rightTeeth() );
    if ( !left.isValid() || !right.isValid() )
        return { left, right };

    return ( left.index() < right.index() ) ? std::pair{ left, right } : std::pair{ right, left };
}

DentalBitset withoutMidlineTeeth( const DentalBitset& presented )
{
    const auto [id, nextId] = midlineTeeth( presented );
    DentalBitset kept = presented;
    if ( id.isValid() )
        kept.remove( id );
    if ( nextId.isValid() )
        kept.remove( nextId );
    return kept;
}

const std::map<ToothID, float>& configuredTeethLevels()
{
    static const std::map<ToothID, float> teethLevels = readConfiguredTeethLevels();
    return teethLevels;
}

void placeOnArch(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalBitset& movable,
    DentalContainer<MR::AffineXf3f>& transforms, const std::shared_ptr<IArchForm>& archForm,
    const ArchUtils::MovementType movementType )
{
    // the container grows on a write to a missing entry, which the parallel loop below must never do
    assert( ( movable - transforms.index() ).empty() );
    tbb::parallel_for_each(
        movable.begin(), movable.end(),
        [&]( const ToothID id )
        {
            const std::shared_ptr<DataModel::Tooth>& tooth = teeth[id];
            assert( tooth );
            const MR::AffineXf3f transform = transforms[id];

            // the arch runs through the most buccal points, so translation aims that point and rotation the origin
            const MR::Vector3f pointOnTooth = transform(
                DentalGeometryUtils::findMostBuccalToothPoint(
                    *tooth->meshPtr(), *tooth->getCrownFaces(), tooth->getOcclusalDirection(),
                    tooth->getBuccalDirection() ) );
            const MR::Vector3f center = transform( tooth->getOrigin() );
            const MR::Vector3f buccalDir = transform.linearOnly( tooth->getBuccalDirection() ).normalized();
            const MR::Vector3f occlusalDir = transform.linearOnly( tooth->getOcclusalDirection() ).normalized();
            transforms[id] = ArchUtils::moveToothToArch(
                archForm, movementType, transform, occlusalDir, buccalDir, pointOnTooth, &center );
        } );
}

MR::Vector3f archExpansionDirection(
    const DataModel::Tooth& tooth, const MR::AffineXf3f& transform, const MR::Vector3f& occlusalDir )
{
    const MR::Vector3f occlusalUnitDir = occlusalDir.normalized();
    const MR::Vector3f buccalDir = transform.A * tooth.getBuccalDirection();
    const MR::Vector3f buccalDirInPlane = buccalDir - MR::dot( buccalDir, occlusalUnitDir ) * occlusalUnitDir;
    constexpr float cMinDirectionLengthSq = 1e-8f;
    return buccalDirInPlane.lengthSq() < cMinDirectionLengthSq ? MR::Vector3f{} : buccalDirInPlane.normalized();
}

float allowedTranslation(
    const DataModel::Tooth& tooth, const MR::AffineXf3f& transform, const MR::Vector3f& direction,
    const DataModel::ClinicalRestriction& restriction )
{
    const ToothID id = tooth.getToothID();
    const MR::AffineXf3f basis = tooth.getBasis();
    // the value the table of movements shows, TeethTransforms::getToothDeltaTransform being this call on the final xf
    const float buccalMovement =
        XfUtils::getDeltaXfValuesInReferenceBasis( basis, transform, tooth.getStages().getInitialXf(), id ).buccal;
    const float buccalChangePerMm =
        XfUtils::getDeltaXfValuesInReferenceBasis(
            basis, MR::AffineXf3f::translation( direction.normalized() ) * transform, transform, id )
            .buccal;
    // only the buccal limit: a move in the occlusal plane shows as an occlusal one on an inclined tooth, too
    return stepToLimit(
        buccalMovement, buccalChangePerMm, restriction.negativeLimits.buccal, restriction.positiveLimits.buccal );
}

DentalContainer<float> archExpansionDistances(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalBitset& movable,
    const DentalContainer<MR::AffineXf3f>& transforms, const MR::Vector3f& occlusalDir, const float distance,
    const ArchExpansionMode mode, const DentalContainer<DataModel::ClinicalRestriction>& restrictions )
{
    DentalContainer<float> distances;
    DentalContainer<float> allowances;
    float roomiestAllowance = 0.f;
    const DentalBitset placedMovableTeeth = movable & teeth.index() & transforms.index();
    for ( const ToothID id : placedMovableTeeth )
    {
        const MR::Vector3f direction = archExpansionDirection( *teeth[id], transforms[id], occlusalDir );
        if ( direction == MR::Vector3f{} )
            continue;
        distances[id] = distance;
        if ( mode != ArchExpansionMode::Smart || !restrictions.index()[id] )
            continue;

        // a tooth whose restriction does not bound this movement moves the whole distance, as in the Simple mode
        const float allowance = allowedTranslation(
            *teeth[id], transforms[id], std::copysign( 1.f, distance ) * direction, restrictions[id] );
        if ( std::isinf( allowance ) )
            continue;
        allowances[id] = allowance;
        roomiestAllowance = std::max( roomiestAllowance, allowance );
    }

    DentalBitset stuckTeeth;
    for ( const auto& allowanceIt : allowances )
    {
        const float toothDistance = smartDistance( distance, *allowanceIt, roomiestAllowance );
        if ( toothDistance == 0.f )
            stuckTeeth.insert( allowanceIt.id() );
        else
            distances[allowanceIt.id()] = toothDistance;
    }
    distances.remove( stuckTeeth );
    return distances;
}

void expandArch(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalContainer<float>& distances,
    DentalContainer<MR::AffineXf3f>& transforms, const MR::Vector3f& occlusalDir )
{
    assert( ( distances.index() - transforms.index() ).empty() );
    for ( const auto& distanceIt : distances )
    {
        const ToothID id = distanceIt.id();
        const MR::Vector3f direction = archExpansionDirection( *teeth[id], transforms[id], occlusalDir );
        transforms[id] = MR::AffineXf3f::translation( *distanceIt * direction ) * transforms[id];
    }
}

DentalContainer<MR::AffineXf3f> level(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalBitset& movable,
    const DentalContainer<MR::AffineXf3f>& transforms, const ToothID referenceTooth,
    const std::map<ToothID, float>& teethLevels, const MR::Vector3f& occlusalDir )
{
    DentalContainer<MR::AffineXf3f> liftedTransforms;
    const auto referenceLevelIt = teethLevels.find( referenceTooth );
    if ( referenceLevelIt == teethLevels.end() || !teeth.index()[referenceTooth] ||
         !transforms.index()[referenceTooth] )
        return liftedTransforms;

    const float referenceTopLevel = topLevel( *teeth[referenceTooth], transforms[referenceTooth], occlusalDir );
    for ( const auto& toothIt : teeth )
    {
        const ToothID id = toothIt.id();
        const auto toothLevelIt = teethLevels.find( id );
        if ( id == referenceTooth || !movable[id] || !transforms.index()[id] || toothLevelIt == teethLevels.end() )
            continue;

        const float requiredDifference = toothLevelIt->second - referenceLevelIt->second;
        const float currentDifference = topLevel( **toothIt, transforms[id], occlusalDir ) - referenceTopLevel;
        const float shift = requiredDifference - currentDifference;
        liftedTransforms[id] = MR::AffineXf3f::translation( shift * occlusalDir ) * transforms[id];
    }
    return liftedTransforms;
}

} // namespace TeethPositioning
