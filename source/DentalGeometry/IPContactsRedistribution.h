#pragma once

#include "exports.h"

#include "TeethContacts.h"

#include "DataModel/DentalBitset.h"
#include "DataModel/DentalContainer.h"
#include "DataModel/Jaw.h"
#include "DataModel/TeethContact.h"
#include "DataModel/Tooth.h"
#include "DataModel/ToothId.h"

#include "Geometry/ArchFormApproximation.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRVector3.h"

#include <memory>
#include <utility>
#include <vector>

namespace IPContactsRedistribution
{
enum class DirectionType
{
    BetweenCenters,
    MesialDirection
};

DENTALGEOMETRY_API DentalContainer<MR::Vector3f> calculateDirectionsByCenters(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& transforms );
DENTALGEOMETRY_API DentalContainer<MR::Vector3f> mesialDirections(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& transforms );
// The directions of the given type
DENTALGEOMETRY_API DentalContainer<MR::Vector3f> directions(
    DirectionType directionType, const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& transforms );

// Evens out the contacts of the movable teeth, as @p measureContact has them
DENTALGEOMETRY_API void redistribute(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalBitset& movable,
    DentalContainer<MR::AffineXf3f>& transforms, const DentalContainer<MR::Vector3f>& directions,
    const TeethContacts::ContactMeasurer& measureContact, const bool parallel = true );

// Intervals for redistribute: a movable run with its bounding tooth at each end; contacts needs an entry per tooth
DENTALGEOMETRY_API std::vector<DentalContainer<std::shared_ptr<DataModel::Tooth>>> splitTeethContainer(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalBitset& movable,
    const DentalContainer<std::shared_ptr<DataModel::TeethContact>>& contacts );

struct CloseDiastemaParams
{
    std::shared_ptr<DataModel::Tooth> tooth; // first central tooth (the earlier one in the arch order)
    std::shared_ptr<DataModel::Tooth> nextTooth; // second central tooth
    bool toothMovable = true; // first tooth may be moved
    bool nextToothMovable = true; // second tooth may be moved
    MR::Vector3f occlusalDir; // movement is kept orthogonal to it; zero vector disables the projection
    TeethContacts::ContactMeasurer measureContact; // measures the contact of the pair
    int maxIterations = 10; // max calculation iterations
    float precision = 0.005f; // precision of the resulting contact
};

DENTALGEOMETRY_API bool closeDiastema( const CloseDiastemaParams& params, DentalContainer<MR::AffineXf3f>& transforms );

// params for redistribution function
struct RedistributeByArchParams
{
    DentalBitset presented; // presented teeth
    DentalContainer<std::shared_ptr<DataModel::Tooth>> teeth; // teeth objects
    DentalContainer<MR::Vector3f> points; // transforms
    DentalContainer<std::pair<float, float>> gaps; // presetted gaps
    std::shared_ptr<DataModel::Jaw> jaw; // jaw object
    int maxIterations; // max calculation iterations
    float precision; // precision of calculation
    float missedToothThreshold; // threshold for missed tooth
    TeethContacts::ContactMeasurer measureContact; // measures the contacts the gaps are compared with
    bool recheckFixed = true; // recheck distances near fixed teeth
    bool recheck = false; // recheck distances near all teeth
    bool mayPassArchEnd = false; // nothing fixed beyond the teeth: they may go on past the end of the arch
};

struct RedistributeResult
{
    enum class Status
    {
        Success = 0,
        Error,
        NotEnoughSpace,
        TooMuchSpace
    };

    Status status = Status::Success; // status of redistribution, if not success threre some error happen
    ToothID fixedToothId; // fixed tooth
    DentalContainer<MR::AffineXf3f> transforms; // result transforms
};

// redistribute teeth using arch form to move teeth
// params - params for redistribution
// movable - movable teeth
// transforms - current transforms of the teeth
// archForm - current arch form
// direct - redistriute in direct order
// result - result of redistribution
DENTALGEOMETRY_API bool redistributeByArch(
    const ToothID& startId, const RedistributeByArchParams params, const DentalBitset& movable,
    const DentalContainer<MR::AffineXf3f>& transforms, const std::shared_ptr<IArchForm>& archForm, bool direct,
    RedistributeResult& result );
} // namespace IPContactsRedistribution
