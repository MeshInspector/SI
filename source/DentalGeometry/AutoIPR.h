#pragma once

#include "exports.h"

#include "DataModel/ToothPairId.h"

#include <memory>
#include <optional>
#include <vector>

namespace DataModel
{
class JawPair;
}

// Turns the overlaps the final position leaves between neighbouring teeth into planned IPR
namespace AutoIPR
{

// All in mm
struct Limits
{
    float minIprPerContact = FLT_MAX; // the least IPR a contact is given
    float maxIprPerContact = FLT_MAX; // the most IPR a contact carries in all, what was planned before included
    float maxIprPerJaw = FLT_MAX; // the most IPR a jaw carries in all, what was planned before included
    float maxUncompensatedOverlap = FLT_MAX; // signed: an overlap no deeper than this is left without IPR
};

// How the IPR is shared out over the overlapping contacts of a jaw
enum class Allocation
{
    PerContact, // each contact gets what leaves it no deeper than maxUncompensatedOverlap
    // the sum of the overlaps, rounded up to the step, a step at a time to the deepest contacts in turn:
    // a redistribution after it shares the IPR out between the neighbours
    JawOverlapTotal,
};

// The limits of the config
DENTALGEOMETRY_API Limits configuredLimits();

// The step of the IPR editor, which every value Auto IPR adds is a multiple of
DENTALGEOMETRY_API float iprStep();

// A pair of neighbours as the treatment leaves them, every planned IPR done
struct MeasuredContact
{
    DataModel::ToothPairId toothPair;
    float distance = 0.f; // signed; an overlap is negative
    float plannedIPR = 0.f; // planned on the pair over the whole plan
};

struct AddedIPR
{
    DataModel::ToothPairId toothPair;
    float value = 0.f;
};

// Which limit kept a contact from the IPR it needs
enum class ShortReason
{
    ContactLimit, // maxIprPerContact, with the IPR planned on the contact before
    JawLimit, // maxIprPerJaw, with the IPR planned on the jaw before and added to deeper overlaps
    MinimumAboveRoom, // what the limits left is less than minIprPerContact, so nothing was added
};

// A contact the limits leave overlapping deeper than maxUncompensatedOverlap
struct ShortContact
{
    MeasuredContact contact;
    float needed = 0.f;
    float added = 0.f;
    ShortReason reason = ShortReason::ContactLimit;
    float roomLeft = 0.f; // what the binding limit still allowed on this contact, mm
};

struct Proposal
{
    std::vector<AddedIPR> additions;
    float addedTotal = 0.f;
    std::vector<ShortContact> shortContacts;
};

// The IPR that compensates the overlaps of one jaw's @p contacts; when the jaw limit runs out the deepest go first
DENTALGEOMETRY_API Proposal propose(
    const std::vector<MeasuredContact>& contacts, float plannedOnJaw, const Limits& limits, float step,
    Allocation allocation = Allocation::PerContact );

// The final contacts of the jaw that may carry IPR on stage 0: no pontic, no extracted tooth, a tooth in the region
DENTALGEOMETRY_API std::vector<MeasuredContact> measureFinalContacts(
    const std::shared_ptr<DataModel::JawPair>& jawPair, JawType jawType,
    const std::optional<DentalBitset>& teethRegion = std::nullopt );

// Whether a tool working on @p teethRegion may give the pair IPR: no region, or one of its teeth in it
DENTALGEOMETRY_API bool pairInRegion(
    const DataModel::ToothPairId& toothPair, const std::optional<DentalBitset>& teethRegion );

// The IPR the jaw carries over the whole plan
DENTALGEOMETRY_API float plannedIPROnJaw( const DataModel::JawPair& jawPair, JawType jawType );

// Adds the proposal on the first stage, on top of whatever that stage already carries
DENTALGEOMETRY_API void apply( DataModel::JawPair& jawPair, const Proposal& proposal );

} // namespace AutoIPR
