#pragma once

#include "exports.h"

#include "IPContactsRedistribution.h"

#include "DataModel/JawPair.h"

#include <memory>
#include <utility>

class IArchForm;

namespace RedesignArch
{
// Teeth of the interval around a contact and the bounds it is laid out from: teeth that may not move, else its ends
DENTALGEOMETRY_API DentalBitset getMovableTeeth(
    const ToothID& toothId, const ToothID& nextToothId, const DentalBitset& movable, const DentalBitset& present,
    ToothID& fixedFront, ToothID& fixedBack );

// Teeth of the intervals the gaps could not be laid in, moved at best approximately, by the reason
struct UnfittedTeeth
{
    DentalBitset withoutRoom; // the arch is too short for them
    DentalBitset withRoomToSpare; // the arch is too long for them
    DentalBitset failed; // the layout failed otherwise

    bool empty() const { return withoutRoom.empty() && withRoomToSpare.empty() && failed.empty(); }

    UnfittedTeeth& operator|=( const UnfittedTeeth& other )
    {
        withoutRoom = withoutRoom | other.withoutRoom;
        withRoomToSpare = withRoomToSpare | other.withRoomToSpare;
        failed = failed | other.failed;
        return *this;
    }
};

struct RedesignedTeeth
{
    DentalContainer<MR::AffineXf3f> transforms; // new teeth transforms
    UnfittedTeeth unfittedTeeth;
};

/*
 * modify arch and redistrbute with presetted distances
 *   jaw - jaw to modify
 *   maxIterations - maximum of iterations in redistributing algorithm
 *   gaps - presetted gaps for each teeth (distance from the next tooth pairs (min, max) )
 *   precision - precision of algorithm
 *   missedToothThreshold - threshold for missed tooth gap
 * Returns new teeth transforms and the teeth the gaps could not be laid for
 */
DENTALGEOMETRY_API RedesignedTeeth buildNewArch(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const IPContactsRedistribution::RedistributeByArchParams& params,
    const DentalContainer<MR::AffineXf3f>& transformsInit, const DentalBitset& movableTeethIds );

// pos on arch: {[-1, 1], [-length, length]}
DENTALGEOMETRY_API DentalContainer<std::pair<float, float>> findTeethArchCoords(
    const std::shared_ptr<IArchForm>& arch, const DentalContainer<float>& teethPos );

// pos on arch: {[-1, 1], [-length, length]}
DENTALGEOMETRY_API DentalContainer<std::pair<float, float>> findTeethArchCoords(
    const std::shared_ptr<IArchForm>& arch, const DentalContainer<MR::AffineXf3f>& teethXf,
    const DentalContainer<MR::Vector3f>& teethCenters );

// pos on arch: [-1, 1]
DENTALGEOMETRY_API DentalContainer<float> findTeethArchPos(
    const std::shared_ptr<IArchForm>& arch, const DentalContainer<MR::AffineXf3f>& teethXf,
    const DentalContainer<MR::Vector3f>& teethCenters );

DENTALGEOMETRY_API std::pair<float, float> findLengthRange( const DentalContainer<std::pair<float, float>>& values );

// teeth coords and positions on TO arch
DENTALGEOMETRY_API std::pair<DentalContainer<MR::AffineXf3f>, DentalContainer<float>> moveTeethFromArchToArch(
    const std::shared_ptr<IArchForm>& fromArch, const DentalContainer<std::pair<float, float>>& fromArchTeethCoords,
    const DentalContainer<MR::AffineXf3f>& fromArchTeethXf, const std::shared_ptr<IArchForm>& toArch );

DENTALGEOMETRY_API std::pair<DentalContainer<MR::AffineXf3f>, DentalContainer<float>>
moveTeethFromArchToArchWithExpanding(
    const std::shared_ptr<IArchForm>& fromArch, const DentalContainer<std::pair<float, float>>& fromArchTeethCoords,
    const DentalContainer<MR::AffineXf3f>& fromArchTeethXf, const std::shared_ptr<IArchForm>& toArch );

} // namespace RedesignArch
