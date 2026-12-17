#include "AutoIPR.h"

#include "TeethContacts.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/JawPair.h"
#include "DataModel/TeethContact.h"
#include "DataModel/TeethIPRUtils.h"

#include <tbb/parallel_for.h>

#include <algorithm>
#include <cmath>
#include <optional>

namespace AutoIPR
{

namespace
{

// A float sum lands a hair either side of a grid multiple, which ceil or floor would turn into a whole step.
constexpr float cStepGridTolerance = 1e-4f;

float ceilToStep( const float value, const float step )
{
    return step > 0.f ? std::ceil( value / step - cStepGridTolerance ) * step : value;
}

float floorToStep( const float value, const float step )
{
    return step > 0.f ? std::floor( value / step + cStepGridTolerance ) * step : value;
}

float neededIPR( const MeasuredContact& contact, const Limits& limits, const float step )
{
    const float compensatingIPR = ceilToStep( limits.maxUncompensatedOverlap - contact.distance, step );
    const float minimumTopUp = ceilToStep( limits.minIprPerContact - contact.plannedIPR, step );
    return std::max( compensatingIPR, minimumTopUp );
}

// The first portion a contact gets brings it up to the minimum per contact, every later one is a step
float nextPortion( const MeasuredContact& contact, const float addedSoFar, const Limits& limits, const float step )
{
    if ( addedSoFar > 0.f )
        return step;
    return std::max( step, ceilToStep( limits.minIprPerContact - contact.plannedIPR, step ) );
}

ShortReason shortReason( const bool accepted, const float iprAllowed, const bool contactLimitBinds )
{
    if ( !accepted && iprAllowed > 0.f )
        return ShortReason::MinimumAboveRoom;
    return contactLimitBinds ? ShortReason::ContactLimit : ShortReason::JawLimit;
}

std::vector<const MeasuredContact*> overlapsDeepestFirst(
    const std::vector<MeasuredContact>& contacts, const float maxUncompensatedOverlap )
{
    std::vector<const MeasuredContact*> overlaps;
    for ( const MeasuredContact& contact : contacts )
    {
        if ( contact.distance < maxUncompensatedOverlap )
            overlaps.push_back( &contact );
    }
    std::ranges::sort( overlaps, std::less{}, &MeasuredContact::distance );
    return overlaps;
}

bool pairMayCarryIPR( const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID tid, const ToothID nextTid )
{
    if ( tid.isPontic() || nextTid.isPontic() )
        return false;
    return !DataModel::getToothExtractionStage( jawPair, tid ) &&
        !DataModel::getToothExtractionStage( jawPair, nextTid );
}

// extracted teeth stay in: a pair an extraction brings together later stands apart on stage 0, where the IPR goes
std::vector<DataModel::ToothPairId> pairsThatMayCarryIPR(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    const DentalBitset teethIds = DataModel::getTeethIds( jawPair, jawType, DataModel::ExactToothType::Any );
    std::vector<DataModel::ToothPairId> pairs;
    for ( const ToothID tid : teethIds )
    {
        const ToothID nextTid = DataModel::getNextToothId( tid, teethIds );
        if ( nextTid.isValid() && nextTid.jawType() == tid.jawType() && pairMayCarryIPR( jawPair, tid, nextTid ) )
            pairs.push_back( { tid, nextTid } );
    }
    return pairs;
}

std::optional<MeasuredContact> measurePair(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::ToothPairId& toothPair,
    const TeethContacts::ContactMeasurer& measureContact )
{
    const auto tooth = DataModel::getTooth( jawPair, toothPair.toothId );
    const auto nextTooth = DataModel::getTooth( jawPair, toothPair.nextToothId );
    if ( !tooth || !nextTooth )
        return std::nullopt;
    const auto contact =
        measureContact( tooth, nextTooth, tooth->getStages().getFinalXf(), nextTooth->getStages().getFinalXf() );
    if ( !contact )
        return std::nullopt;
    return MeasuredContact{
        toothPair, contact->distance,
        TeethContacts::plannedIPRBetween( *jawPair, toothPair.toothId, toothPair.nextToothId ) };
}

Proposal proposePerContact(
    const std::vector<MeasuredContact>& contacts, const float plannedOnJaw, const Limits& limits, const float step )
{
    Proposal proposal;
    float jawRoomLeft = limits.maxIprPerJaw - plannedOnJaw;
    for ( const MeasuredContact* contact : overlapsDeepestFirst( contacts, limits.maxUncompensatedOverlap ) )
    {
        const float iprNeeded = neededIPR( *contact, limits, step );
        const float contactRoom = limits.maxIprPerContact - contact->plannedIPR;
        const bool contactLimitBinds = contactRoom <= jawRoomLeft;
        const float iprAllowed = floorToStep( std::min( contactRoom, jawRoomLeft ), step );
        const float iprToAdd = std::min( iprNeeded, iprAllowed );
        const float leastAccepted = limits.minIprPerContact - contact->plannedIPR;
        const bool accepted = iprToAdd > 0.f && iprToAdd >= leastAccepted - cStepGridTolerance;
        if ( accepted )
        {
            proposal.additions.push_back( { contact->toothPair, iprToAdd } );
            proposal.addedTotal += iprToAdd;
            jawRoomLeft -= iprToAdd;
        }
        if ( iprToAdd < iprNeeded )
        {
            proposal.shortContacts.push_back(
                { *contact, iprNeeded, accepted ? iprToAdd : 0.f,
                  shortReason( accepted, iprAllowed, contactLimitBinds ), std::max( iprAllowed, 0.f ) } );
        }
    }
    return proposal;
}

Proposal proposeJawOverlapTotal(
    const std::vector<MeasuredContact>& contacts, const float plannedOnJaw, const Limits& limits, const float step )
{
    const auto overlaps = overlapsDeepestFirst( contacts, limits.maxUncompensatedOverlap );
    float overlapTotal = 0.f;
    for ( const MeasuredContact* contact : overlaps )
        overlapTotal += limits.maxUncompensatedOverlap - contact->distance;

    const float tolerance = cStepGridTolerance * step;
    float budget = ceilToStep( overlapTotal, step );
    float jawRoomLeft = limits.maxIprPerJaw - plannedOnJaw;
    std::vector<float> addedByContact( overlaps.size(), 0.f );
    bool gaveInThisRound = true;
    while ( budget > tolerance && gaveInThisRound )
    {
        gaveInThisRound = false;
        for ( size_t i = 0; i < overlaps.size() && budget > tolerance; ++i )
        {
            const float portion = nextPortion( *overlaps[i], addedByContact[i], limits, step );
            const float contactRoom = limits.maxIprPerContact - overlaps[i]->plannedIPR - addedByContact[i];
            if ( portion > std::min( contactRoom, jawRoomLeft ) + tolerance )
                continue;
            addedByContact[i] += portion;
            budget -= portion;
            jawRoomLeft -= portion;
            gaveInThisRound = true;
        }
    }

    Proposal proposal;
    for ( size_t i = 0; i < overlaps.size(); ++i )
    {
        if ( addedByContact[i] <= 0.f )
            continue;
        proposal.additions.push_back( { overlaps[i]->toothPair, addedByContact[i] } );
        proposal.addedTotal += addedByContact[i];
    }
    return proposal;
}

} // namespace

Limits configuredLimits()
{
    return {
        .minIprPerContact = MLHelpers::getConfig<float, "clinical.automationTools.autoIPR.minIprPerContact">(),
        .maxIprPerContact = MLHelpers::getConfig<float, "clinical.automationTools.autoIPR.maxIprPerContact">(),
        .maxIprPerJaw = MLHelpers::getConfig<float, "clinical.automationTools.autoIPR.maxIprPerJaw">(),
        .maxUncompensatedOverlap =
            MLHelpers::getConfig<float, "clinical.automationTools.autoIPR.maxUncompensatedOverlap">(),
    };
}

float iprStep()
{
    return MLHelpers::getConfig<float, "technical.Plugins.IPRValuesPlugin.IPRValuesPluginParams.incrementStep">();
}

Proposal propose(
    const std::vector<MeasuredContact>& contacts, const float plannedOnJaw, const Limits& limits, const float step,
    const Allocation allocation )
{
    if ( allocation == Allocation::JawOverlapTotal )
        return proposeJawOverlapTotal( contacts, plannedOnJaw, limits, step );
    return proposePerContact( contacts, plannedOnJaw, limits, step );
}

bool pairInRegion( const DataModel::ToothPairId& toothPair, const std::optional<DentalBitset>& teethRegion )
{
    return !teethRegion || ( *teethRegion )[toothPair.toothId] || ( *teethRegion )[toothPair.nextToothId];
}

std::vector<MeasuredContact> measureFinalContacts(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const std::optional<DentalBitset>& teethRegion )
{
    std::vector<DataModel::ToothPairId> pairs = pairsThatMayCarryIPR( jawPair, jawType );
    std::erase_if(
        pairs,
        [&teethRegion]( const DataModel::ToothPairId& toothPair ) { return !pairInRegion( toothPair, teethRegion ); } );
    const auto measureContact = TeethContacts::ContactMeasurer::atTreatmentEnd( *jawPair );

    std::vector<std::optional<MeasuredContact>> measuredByPair( pairs.size() );
    tbb::parallel_for(
        size_t( 0 ), pairs.size(), [&]( const size_t pairIndex )
        { measuredByPair[pairIndex] = measurePair( jawPair, pairs[pairIndex], measureContact ); } );

    std::vector<MeasuredContact> measured;
    for ( const auto& contact : measuredByPair )
    {
        if ( contact )
            measured.push_back( *contact );
    }
    return measured;
}

float plannedIPROnJaw( const DataModel::JawPair& jawPair, const JawType jawType )
{
    float planned = 0.f;
    for ( const auto& [toothPair, iprByStage] : TeethIPRUtils::getIPRForJaw( jawPair, jawType ) )
    {
        for ( const auto& [stage, value] : iprByStage )
            planned += value;
    }
    return planned;
}

void apply( DataModel::JawPair& jawPair, const Proposal& proposal )
{
    for ( const AddedIPR& addition : proposal.additions )
        TeethIPRUtils::addTeethIPR( addition.value, FLT_MAX, jawPair, addition.toothPair, 0 );
}

} // namespace AutoIPR
