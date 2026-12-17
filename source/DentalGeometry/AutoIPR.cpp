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

float compensatingIPR(
    const MeasuredContact& contact, const Limits& limits, const float step, const NeedRounding rounding )
{
    const float overlapToCompensate = limits.maxUncompensatedOverlap - contact.distance;
    return rounding == NeedRounding::UpToStep ? ceilToStep( overlapToCompensate, step )
                                              : floorToStep( overlapToCompensate, step );
}

float neededIPR( const float compensating, const MeasuredContact& contact, const Limits& limits, const float step )
{
    const float minimumTopUp = ceilToStep( limits.minIprPerContact - contact.plannedIPR, step );
    return std::max( compensating, minimumTopUp );
}

ShortReason shortReason( const bool accepted, const float allowed, const bool contactLimitBinds )
{
    if ( !accepted && allowed > 0.f )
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
    const NeedRounding rounding )
{
    Proposal proposal;
    float jawRoomLeft = limits.maxIprPerJaw - plannedOnJaw;
    for ( const MeasuredContact* contact : overlapsDeepestFirst( contacts, limits.maxUncompensatedOverlap ) )
    {
        const float compensating = compensatingIPR( *contact, limits, step, rounding );
        // rounded down, an overlap under one step is left for the redistribution to spread
        if ( compensating <= 0.f )
            continue;
        const float needed = neededIPR( compensating, *contact, limits, step );
        const float contactRoom = limits.maxIprPerContact - contact->plannedIPR;
        const bool contactLimitBinds = contactRoom <= jawRoomLeft;
        const float allowed = floorToStep( std::min( contactRoom, jawRoomLeft ), step );
        const float value = std::min( needed, allowed );
        const float leastAccepted = limits.minIprPerContact - contact->plannedIPR;
        const bool accepted = value > 0.f && value >= leastAccepted - cStepGridTolerance;
        if ( accepted )
        {
            proposal.additions.push_back( { contact->toothPair, value } );
            proposal.addedTotal += value;
            jawRoomLeft -= value;
        }
        if ( value < needed )
        {
            proposal.shortContacts.push_back(
                { *contact, needed, accepted ? value : 0.f, shortReason( accepted, allowed, contactLimitBinds ),
                  std::max( allowed, 0.f ) } );
        }
    }
    return proposal;
}

std::vector<MeasuredContact> measureFinalContacts(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType )
{
    const std::vector<DataModel::ToothPairId> pairs = pairsThatMayCarryIPR( jawPair, jawType );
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
