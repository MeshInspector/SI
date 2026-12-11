#include "RedesignArchForm.h"

#include "IPContactsRedistribution.h"
#include "TeethContacts.h"

#include "DataModel/Arch.h"
#include "DataModel/TeethContact.h"

#include "Geometry/ArchFormOffset.h"
#include "Geometry/Interpolation.h"

namespace RedesignArch
{

using RedistributeStatus = IPContactsRedistribution::RedistributeResult::Status;

// A depth scale this close is already finer than the precision of the gaps
constexpr float cScaleTolerance = 1e-4f;

// previouus tooth id in range
ToothID getPrev( const ToothID& toothId, const DentalBitset& range )
{
    auto it = range.begin();
    while ( it != range.end() && *it != toothId )
        ++it;

    if ( it == range.begin() )
        return {};

    return *std::prev( it );
}

// next tooth id in range
ToothID getNext( const ToothID& toothId, const DentalBitset& range )
{
    auto it = range.begin();
    while ( it != range.end() && *it != toothId )
        ++it;

    if ( std::next( it ) == range.end() )
        return {};

    return *std::next( it );
}

// An interval nothing bounds is laid out from its own ends: both across the midline, one within a quadrant
void pinEndsOfUnboundedInterval( DentalBitset& movable, ToothID& fixedFront, ToothID& fixedBack )
{
    const ToothID first = movable.firstId();
    const ToothID last = movable.lastId();
    if ( first.quadrant() != last.quadrant() )
    {
        fixedFront = first;
        fixedBack = last;
        movable.set( first, false );
        movable.set( last, false );
    }
    else if ( first.quadrant() == JawQuadrant::UpperRight || first.quadrant() == JawQuadrant::LowerLeft )
    {
        fixedFront = first;
        movable.set( first, false );
    }
    else
    {
        fixedBack = last;
        movable.set( last, false );
    }
}

// get movable range near contact betwwen toothId and nextToothId
// movable - movable teeth
// presented - presented teeth
// fixedFront - fixed tooth in the front of the interval
// fixedBack - fixed tooth on the back of the interval
DentalBitset getMovableTeeth(
    const ToothID& toothId, const ToothID& nextToothId, const DentalBitset& movable, const DentalBitset& present,
    ToothID& fixedFront, ToothID& fixedBack )
{
    if ( !movable[toothId] && !movable[nextToothId] )
        return {};

    DentalBitset res;
    // if all presented are movable - just include them all into the interval
    if ( movable == present )
    {
        res = movable;
        pinEndsOfUnboundedInterval( res, fixedFront, fixedBack );
    }
    else
    { // if not all teeth are movable find movable interval that includes our teeth
        DentalBitset movableFrontPart;
        DentalBitset movableBackPart;
        // find front and back parts separately
        for ( auto frontPart : { true, false } )
        {
            ToothID nextId = frontPart ? toothId : nextToothId;
            // while tooth id is valid check if it movable and include it in our interval
            while ( nextId.isValid() )
            {
                if ( !movable[nextId] )
                {
                    // if tooth are not movable update fixed tooth id
                    if ( frontPart )
                    {
                        fixedFront = nextId;
                    }
                    else
                    {
                        fixedBack = nextId;
                    }
                    break;
                }

                if ( frontPart )
                {
                    movableFrontPart.insert( nextId );
                    nextId = getPrev( nextId, present );
                }
                else
                {
                    movableBackPart.insert( nextId );
                    nextId = getNext( nextId, present );
                }
            }
        }

        res = movableFrontPart | movableBackPart;
        // running out of teeth is not a bound: nothing stands beyond the last tooth of the row to hold it
        if ( !fixedFront.isValid() && !fixedBack.isValid() )
            pinEndsOfUnboundedInterval( res, fixedFront, fixedBack );
    }

    return res;
}

// get symmetric interval of movable teeth
// fron, back - front and back teeth of the interval
// movable - movable interval
// presented - presented teeth
DentalBitset getMovableTeethSymmetic(
    const ToothID& front, const ToothID& back, const DentalBitset& movable, const DentalBitset& presented )
{
    // check if we have teeth in direct order and select tooth to start
    const bool directOrder = front.quadrant() == JawQuadrant::UpperRight || front.quadrant() == JawQuadrant::LowerLeft;
    const auto toothId = directOrder ? front : back;

    // minimal range from center
    constexpr int minTeethCountFromCenter = 4; // minimal range count

    // find movable teeth in two quadrants separately
    DentalBitset firstQuadrant;
    DentalBitset secondQuanrant;

    // if first tooth is movable add it to movable part
    if ( movable[toothId] )
        firstQuadrant.insert( toothId );

    // get next tooth accordig to order
    ToothID nextId = directOrder ? getNext( toothId, presented ) : getPrev( toothId, presented );
    while ( nextId.isValid() ) // go through all valid ids
    {
        // stop if the next tooth isn't movable
        if ( !movable[nextId] )
            break;

        // if quadrant changed set teeth to the second quadrant overwise set tooth to the first quadrant
        if ( toothId.quadrant() != nextId.quadrant() )
        {
            // stop if we match with the limit of the teeth
            const int limit =
                firstQuadrant.count() < minTeethCountFromCenter ? minTeethCountFromCenter : firstQuadrant.count();
            secondQuanrant.insert( nextId );
            if ( secondQuanrant.count() == limit )
                break;
        }
        else
        {
            firstQuadrant.insert( nextId );
        }

        nextId = directOrder ? getNext( nextId, presented ) : getPrev( nextId, presented );
    }

    // fill first part if there are not enough teeth
    if ( movable[toothId] && firstQuadrant.count() < minTeethCountFromCenter )
    {
        nextId = directOrder ? getPrev( toothId, presented ) : getNext( toothId, presented );
        while ( nextId.isValid() )
        {
            if ( !movable[nextId] )
                break;

            firstQuadrant.insert( nextId );
            if ( firstQuadrant.count() == minTeethCountFromCenter )
                break;

            nextId = directOrder ? getPrev( nextId, presented ) : getNext( nextId, presented );
        }
    }

    return firstQuadrant | secondQuanrant;
}

/*
 * Set gaps between teeth with arch modification
 */
RedistributeStatus setGapsForced(
    const DentalBitset& symmetricRange, const DentalBitset& movable, const DentalContainer<MR::AffineXf3f>& transforms,
    const std::shared_ptr<IArchForm>& archForm, const IPContactsRedistribution::RedistributeByArchParams& params,
    DentalContainer<MR::AffineXf3f>& transformsOut, JawType jawType )
{
    // fix first tooth (when we modifying intervals with arch we need symmetric range that has teeth in two quadrants
    // here we made an assumption that it was shecked
    const auto frontFixed = getPrev( *symmetricRange.begin(), params.presented );
    // the arch shape widget may hold an offset arch here, the teeth stand on its base
    const auto workingArchForm = baseArchOf( archForm );
    const auto bezierArchForm = std::dynamic_pointer_cast<ArchFormBezier3>( workingArchForm );
    // arch that will be modified if needed
    std::shared_ptr<IArchForm> newArch = workingArchForm;

    std::optional<float> scaleTooBig; // need make arch smaller
    std::optional<float> scaleTooSmall; // need make arch bigger
    // A layout with room to spare has every tooth placed, one without room may have stopped halfway along the arch
    DentalContainer<MR::AffineXf3f> transformsWithRoomToSpare;
    std::shared_ptr<IArchForm> archWithRoomToSpare;
    const float minScale = MLHelpers::getConfig<float, "technical.ArchDesign.minScaleY">();
    const float maxScale = MLHelpers::getConfig<float, "technical.ArchDesign.maxScaleY">();
    float currentScale = 1.0f;
    float prevScale = -1.0f;
    bool updateArch = false;

    const int maxScaleIterations = MLHelpers::getConfig<int, "technical.ArchDesign.maxScaleIterations">();
    for ( int i = 0; i < maxScaleIterations; ++i )
    {
        auto initialTransforms = transforms;
        if ( updateArch ) // update if we have updated arch
        {
            for ( auto id : symmetricRange )
            {
                const auto pointOnArch = workingArchForm->getClosestPoint( params.points[id] );
                initialTransforms[id] = ArchUtils::moveFromArchToArch(
                    workingArchForm, newArch, initialTransforms[id], pointOnArch, pointOnArch );
            }
        }
        // make redistribution by arch and modify arch if needed
        IPContactsRedistribution::RedistributeResult result;
        if ( !IPContactsRedistribution::redistributeByArch(
                 frontFixed, params, movable, initialTransforms, newArch, true, result ) )
        {
            if ( result.status == RedistributeStatus::TooMuchSpace )
            {
                scaleTooBig = currentScale;
                transformsWithRoomToSpare = result.transforms;
                archWithRoomToSpare = newArch;
            }
            else if ( result.status == RedistributeStatus::NotEnoughSpace )
            {
                scaleTooSmall = currentScale;
            }
            else
            {
                return result.status;
            }

            const bool bothBoundsFound = scaleTooBig && scaleTooSmall;
            const bool converged = bothBoundsFound && std::abs( *scaleTooBig - *scaleTooSmall ) < cScaleTolerance;
            if ( converged || currentScale == prevScale || i == maxScaleIterations - 1 )
            {
                if ( converged )
                    Logs::info( "setGapsForced: the arch scale converged to {} on iteration {}", *scaleTooBig, i );
                else
                    Logs::warn(
                        "setGapsForced: the arch scale stopped at {} on iteration {}; scaleTooBig = {}, "
                        "scaleTooSmall = {}",
                        currentScale, i, scaleTooBig.value_or( -1.0f ), scaleTooSmall.value_or( -1.0f ) );

                // A layout with room to spare beats one that may have stopped halfway, even when the scale is off
                transformsOut =
                    bothBoundsFound ? std::move( transformsWithRoomToSpare ) : std::move( result.transforms );
                if ( bothBoundsFound )
                    newArch = archWithRoomToSpare;
                if ( updateArch )
                {
                    auto archObj = DataModel::getArch( DataModel::getActiveJawPair(), jawType );
                    archObj->setArchForm( replaceBaseArch( archForm, newArch ) );
                }
                if ( converged )
                    return RedistributeStatus::Success;
                return bothBoundsFound ? RedistributeStatus::TooMuchSpace : result.status;
            }
            if ( !bezierArchForm )
            {
                Logs::warn( "setGapsForced: only a Bezier3 arch can be rescaled, the gaps are left as they are" );
                return result.status;
            }
            prevScale = currentScale;
            if ( !scaleTooBig )
            {
                currentScale += ( i + 1 ) * 0.005f;
            }
            else if ( !scaleTooSmall )
            {
                currentScale -= ( i + 1 ) * 0.005f;
            }
            else
            {
                currentScale = ( *scaleTooBig + *scaleTooSmall ) * 0.5f;
            }
            // Unbounded, twenty misses in a row flatten the arch to nothing, and that arch is what gets saved
            currentScale = std::clamp( currentScale, minScale, maxScale );

            updateArch = true;
            auto rescaledArch = std::make_shared<ArchFormBezier3>( *bezierArchForm );
            rescaledArch->setScaleY( currentScale );
            newArch = rescaledArch;
        }
        else
        {
            // here we get the right arch size and required gaps between teeth
            transformsOut = std::move( result.transforms );
            if ( updateArch ) // if the arch was updated update data model
            {
                auto archObj = DataModel::getArch( DataModel::getActiveJawPair(), jawType );
                archObj->setArchForm( replaceBaseArch( archForm, newArch ) );
            }
            return result.status;
        }
    }

    return RedistributeStatus::Error;
}

/*
 * Set gaps between teeth without arch modification
 * it could by failed if there are not enough space
 * fixedFront - first fixed tooth
 * fixedBack - last fixed tooth
 * movable - movable range
 * params - params that provided teeth data, gaps, precision, etc
 * transformsOut - new transform for teeth that implements required gaps
 */
RedistributeStatus setGaps(
    const ToothID& fixedFront, const ToothID& fixedBack, const DentalBitset& movable,
    const DentalContainer<MR::AffineXf3f>& transforms, const std::shared_ptr<IArchForm>& archForm,
    const IPContactsRedistribution::RedistributeByArchParams& params, DentalContainer<MR::AffineXf3f>& transformsOut )
{
    // get fixed tooth and direction
    const auto fixedFdi = fixedFront.isValid() ? fixedFront : fixedBack;
    bool direct = fixedFront.isValid();

    // With an end free the interval runs to the last tooth of the jaw, so its teeth may be pushed past the arch end
    auto openEndParams = params;
    openEndParams.mayPassArchEnd = !fixedFront.isValid() || !fixedBack.isValid();

    // call redistribute function and set new transforms if successful
    IPContactsRedistribution::RedistributeResult result;
    if ( IPContactsRedistribution::redistributeByArch(
             fixedFdi, openEndParams, movable, transforms, archForm, direct, result ) )
        transformsOut = std::move( result.transforms );

    return result.status;
}

// Interval that we are going to update
struct IntervalToUpdate
{
    ToothID frontFixedToothId;
    ToothID backFixedToothId;
    DentalBitset symmetricRange;
    DentalBitset movableRange;
};

// modify interval by changing distance between teeth and arch modification
RedistributeStatus modifyInterval(
    const IntervalToUpdate& interval, DentalContainer<MR::AffineXf3f>& transforms,
    const std::shared_ptr<IArchForm>& archForm, const IPContactsRedistribution::RedistributeByArchParams& params )
{
    DentalContainer<MR::AffineXf3f> newTransforms;
    RedistributeStatus status;
    // if we have symmetric range modify range forced with arch modification
    if ( !interval.symmetricRange.empty() )
    {
        status = setGapsForced(
            interval.symmetricRange, interval.movableRange, transforms, archForm, params, newTransforms,
            params.jaw->getJawType() );
    }
    else
    {
        status = setGaps(
            interval.frontFixedToothId, interval.backFixedToothId, interval.movableRange, transforms, archForm, params,
            newTransforms );
    }

    for ( const auto& item : newTransforms )
    {
        transforms[item.id()] = *item;
    }
    return status;
}

void addUnfittedTeeth( RedistributeStatus status, const DentalBitset& intervalTeeth, UnfittedTeeth& unfittedTeeth )
{
    switch ( status )
    {
    case RedistributeStatus::Success:
        break;
    case RedistributeStatus::NotEnoughSpace:
        unfittedTeeth.withoutRoom = unfittedTeeth.withoutRoom | intervalTeeth;
        break;
    case RedistributeStatus::TooMuchSpace:
        unfittedTeeth.withRoomToSpare = unfittedTeeth.withRoomToSpare | intervalTeeth;
        break;
    case RedistributeStatus::Error:
        unfittedTeeth.failed = unfittedTeeth.failed | intervalTeeth;
        break;
    }
}

// collect movable intervals that can be updated
void collectIntervalsToUpdate(
    const DentalContainer<std::shared_ptr<DataModel::TeethContact>>& teethContacts, const DentalBitset& movableRange,
    const DentalBitset& presented, std::vector<IntervalToUpdate>& intervals )
{
    DentalBitset rangeToUpdate;
    DentalBitset symmetricRange;
    ToothID fixedFrontCurrent;
    ToothID fixedBackCurrent;
    ToothID prevToothId;

    // go through all contacts and collect intervals with movable teeth and symmetric intervals where we can modify the
    // teeth arch
    for ( auto it = teethContacts.begin(); it != teethContacts.end(); ++it )
    {
        const auto toothId = ( *it )->get()->toothPair.toothId;
        const auto nextToothId = ( *it )->get()->toothPair.nextToothId;

        ToothID fixedFront;
        ToothID fixedBack;
        // get movable teeth near current teeth contact, also set fixed teeth at begin and end of the interval
        const auto movableTeeth =
            getMovableTeeth( toothId, nextToothId, movableRange, presented, fixedFront, fixedBack );

        // check if interval was changed
        if ( it == teethContacts.begin() || rangeToUpdate != movableTeeth || fixedFront != fixedFrontCurrent ||
             fixedBack != fixedBackCurrent )
        {
            // add previous interval if we have it to updating intervals
            if ( !rangeToUpdate.empty() )
            {
                intervals.push_back( { fixedFrontCurrent, fixedBackCurrent, symmetricRange, rangeToUpdate } );
            }

            // save current interval params
            prevToothId = toothId;
            rangeToUpdate = movableTeeth;
            fixedFrontCurrent = fixedFront;
            fixedBackCurrent = fixedBack;

            // update symmetric interval (for modifying arch)
            symmetricRange.clear();
            if ( fixedFront.isValid() && fixedBack.isValid() && fixedFront.quadrant() != fixedBack.quadrant() )
            {
                symmetricRange = getMovableTeethSymmetic( toothId, nextToothId, movableTeeth, presented );
            }
        }
        else
        {
            // update symmetric interval
            if ( fixedFront.isValid() && fixedBack.isValid() && fixedFront.quadrant() != fixedBack.quadrant() )
            {
                symmetricRange =
                    symmetricRange | getMovableTeethSymmetic( toothId, nextToothId, movableTeeth, presented );
            }
        }
    }

    // add last interval for updating
    if ( !rangeToUpdate.empty() )
    {
        intervals.push_back( { fixedFrontCurrent, fixedBackCurrent, symmetricRange, rangeToUpdate } );
    }
}

/*
 * update arch by gaps and update teeth transforms
 */
UnfittedTeeth fitArchByGaps(
    const IPContactsRedistribution::RedistributeByArchParams& params, const DentalBitset& movable,
    DentalContainer<MR::AffineXf3f>& transforms, const std::shared_ptr<IArchForm>& archForm )
{
    // collect teeth contacts and modify movable range to exclude teeth near hole that we don't want to modify
    DentalBitset movableRange = movable;
    DentalContainer<std::shared_ptr<DataModel::TeethContact>> teethContacts;
    for ( auto it = params.presented.begin(); it != std::prev( params.presented.end() ); ++it )
    {
        auto next = std::next( it );
        if ( const auto contact =
                 params.measureContact( params.teeth[*it], params.teeth[*next], transforms[*it], transforms[*next] ) )
        {
            teethContacts[*it] = contact;
            if ( contact->distance > params.missedToothThreshold &&
                 contact->toothPair.toothId.toothIndex() + 1 != contact->toothPair.nextToothId.toothIndex() )
            {
                movableRange.set( contact->toothPair.toothId, false );
                movableRange.set( contact->toothPair.nextToothId, false );
            }
        }
    }

    // collect intervals to update
    std::vector<IntervalToUpdate> intervals;
    collectIntervalsToUpdate( teethContacts, movableRange, params.presented, intervals );

    // modify intervals to make needed gaps between teeth
    UnfittedTeeth unfittedTeeth;
    for ( const auto& interval : intervals )
    {
        const auto status = modifyInterval( interval, transforms, archForm, params );
        addUnfittedTeeth( status, interval.movableRange, unfittedTeeth );
    }
    return unfittedTeeth;
}

RedesignedTeeth buildNewArch(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const IPContactsRedistribution::RedistributeByArchParams& params,
    const DentalContainer<MR::AffineXf3f>& transformsInit, const DentalBitset& movableTeethIds )
{
    RedesignedTeeth redesignedTeeth;
    // check if arch created
    if ( const auto archObj = DataModel::getArch( jawPair, jawType ) )
    {
        if ( const auto archForm = archObj->getArchForm() )
        {
            redesignedTeeth.transforms = transformsInit;
            redesignedTeeth.unfittedTeeth =
                fitArchByGaps( params, movableTeethIds, redesignedTeeth.transforms, archForm );
        }
    }
    return redesignedTeeth;
}

std::tuple<float, float, float> calcArchMapOptions( const float start, const float stop )
{
    const float extra = ( stop - start ) * 0.1f;
    return { start - extra, stop + extra, MLHelpers::getConfig<float, "technical.ArchDesign.lengthMapStep">() };
}

DentalContainer<std::pair<float, float>> findTeethArchCoords(
    const std::shared_ptr<IArchForm>& arch, const DentalContainer<float>& teethPos )
{
    float tMin = 0.0f;
    float tMax = 0.0f;
    for ( const auto& toothPosIt : teethPos )
    {
        tMin = std::min( toothPosIt.value(), tMin );
        tMax = std::max( toothPosIt.value(), tMax );
    }
    const auto [start, stop, step] = calcArchMapOptions( tMin, tMax );
    const auto archMap = arch->buildLengthMap( step, false, start, stop );
    DentalContainer<std::pair<float, float>> out;
    for ( const auto& toothPosIt : teethPos )
    {
        out[toothPosIt.id()] = {
            toothPosIt.value(), GeometryUtils::findCubicInterpolatedValue( toothPosIt.value(), archMap ) };
    }
    return out;
}

DentalContainer<std::pair<float, float>> findTeethArchCoords(
    const std::shared_ptr<IArchForm>& arch, const DentalContainer<MR::AffineXf3f>& teethXf,
    const DentalContainer<MR::Vector3f>& teethCenters )
{
    return findTeethArchCoords( arch, findTeethArchPos( arch, teethXf, teethCenters ) );
}

DentalContainer<float> findTeethArchPos(
    const std::shared_ptr<IArchForm>& arch, const DentalContainer<MR::AffineXf3f>& teethXf,
    const DentalContainer<MR::Vector3f>& teethCenters )
{
    assert( ( teethXf.index() & teethCenters.index() ) == teethXf.index() );
    DentalContainer<float> out;
    for ( const auto& xfIt : teethXf )
    {
        const auto tid = xfIt.id();
        if ( !teethCenters.index()[tid] )
        {
            Logs::error( "Failed to find tooth center; tid: {}", toString( tid ) );
            continue;
        }
        out[tid] = arch->getClosestPoint( xfIt.value()( teethCenters[tid] ) );
    }
    return out;
}

std::pair<float, float> findLengthRange( const DentalContainer<std::pair<float, float>>& values )
{
    float lengthMin = 0.0f;
    float lengthMax = 0.0f;
    for ( const auto& it : values )
    {
        lengthMin = std::min( it.value().second, lengthMin );
        lengthMax = std::max( it.value().second, lengthMax );
    }
    return { lengthMin, lengthMax };
}

std::pair<DentalContainer<MR::AffineXf3f>, DentalContainer<float>> moveTeethFromArchToArch(
    const std::shared_ptr<IArchForm>& fromArch, const DentalContainer<std::pair<float, float>>& fromArchTeethCoords,
    const DentalContainer<MR::AffineXf3f>& fromArchTeethXf, const std::shared_ptr<IArchForm>& toArch )
{
    DentalContainer<float> outArchPos;
    DentalContainer<MR::AffineXf3f> outXf;

    const auto [negativeMaxLength, positiveMaxLength] = findLengthRange( fromArchTeethCoords );
    const auto [start, stop, step] = calcArchMapOptions( negativeMaxLength, positiveMaxLength );
    const std::map<float, float> actualReversedLengthMap = toArch->buildLengthMap( step, true, start, stop );

    for ( const auto& xfIt : fromArchTeethXf )
    {
        const auto tid = xfIt.id();
        const auto [initialArchPos, initialArchLength] = fromArchTeethCoords[tid];
        const float actualArchPos =
            GeometryUtils::findCubicInterpolatedValue( initialArchLength, actualReversedLengthMap );
        const MR::AffineXf3f nexToothXf =
            ArchUtils::moveFromArchToArch( fromArch, toArch, *xfIt, initialArchPos, actualArchPos );
        outXf[tid] = nexToothXf;
        outArchPos[tid] = actualArchPos;
    }

    return std::make_pair( outXf, outArchPos );
}

std::pair<DentalContainer<MR::AffineXf3f>, DentalContainer<float>> moveTeethFromArchToArchWithExpanding(
    const std::shared_ptr<IArchForm>& fromArch, const DentalContainer<std::pair<float, float>>& fromArchTeethCoords,
    const DentalContainer<MR::AffineXf3f>& fromArchTeethXf, const std::shared_ptr<IArchForm>& toArch )
{
    DentalContainer<float> outArchPos;
    DentalContainer<MR::AffineXf3f> outXf;

    for ( const auto& xfIt : fromArchTeethXf )
    {
        const auto tid = xfIt.id();
        const auto initialArchPos = fromArchTeethCoords[tid].first;
        const MR::AffineXf3f nexToothXf =
            ArchUtils::moveFromArchToArch( fromArch, toArch, *xfIt, initialArchPos, initialArchPos );
        outXf[tid] = nexToothXf;
        outArchPos[tid] = initialArchPos;
    }

    return std::make_pair( outXf, outArchPos );
}

} // namespace RedesignArch
