#include "IPContactsRedistribution.h"

#include "TeethContacts.h"

#include "DataModel/TeethContact.h"

#include "MRMesh/MRMeshMeshDistance.h"
#include "MRMesh/MRRegionBoundary.h"

#include <tbb/parallel_for.h>
#include <tbb/parallel_for_each.h>

namespace
{

std::pair<MR::Vector3f, size_t> crownCenterOfMass( const DataModel::Tooth& tooth )
{
    const auto& mesh = *tooth.meshPtr();
    MR::VertBitSet verts;
    if ( const auto& maybeCrownFaces = tooth.getCrownFaces() )
    {
        const MR::FaceBitSet crownFaces = *maybeCrownFaces & mesh.topology.getValidFaces();
        if ( crownFaces.any() )
            verts = MR::getIncidentVerts( mesh.topology, crownFaces );
        else
            Logs::warn( "closeDiastema: empty crown of the tooth {}", tooth.getToothID().fdi() );
    }
    else
    {
        Logs::warn( "closeDiastema: no crown of the tooth {}", tooth.getToothID().fdi() );
    }

    size_t count = verts.count();
    if ( !count )
    {
        verts = mesh.topology.getValidVerts();
        count = verts.count();
        if ( !count )
            return { MR::Vector3f(), 0 };
    }

    MR::Vector3f sum;
    for ( const MR::VertId v : verts )
        sum += mesh.points[v];

    return { sum / float( count ), count };
}

} // namespace

namespace IPContactsRedistribution
{

std::vector<DentalContainer<std::shared_ptr<DataModel::Tooth>>> splitTeethContainer(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalBitset& movable,
    const DentalContainer<std::shared_ptr<DataModel::TeethContact>>& contacts )
{
    DentalContainer<std::shared_ptr<DataModel::Tooth>> container;
    std::vector<DentalContainer<std::shared_ptr<DataModel::Tooth>>> containers;
    float ipThreshold =
        MLHelpers::getConfig<float, "clinical.TreatmentPlanStrategy.RedistributeMissedToothAvoidTreshold">();
    for ( const auto& tooth : teeth )
    {
        bool notAvoidMissed = false;
        if ( auto contact = contacts[tooth.id()] )
        {
            if ( contact->distance > ipThreshold )
            {
                if ( contact->toothPair.nextToothId.toothIndex() != contact->toothPair.toothId.toothIndex() + 1 )
                {
                    notAvoidMissed = true;
                }
            }
        }

        container[tooth.id()] = *tooth;
        if ( !movable[tooth.id()] || notAvoidMissed )
        {
            if ( container.count() > 1 )
            {
                containers.push_back( std::move( container ) );
            }

            container = {};
            if ( !notAvoidMissed )
                container[tooth.id()] = *tooth;
        }
    }

    if ( container.count() > 1 )
        containers.push_back( std::move( container ) );

    return containers;
}

float calculateMeanContact(
    const DentalContainer<std::shared_ptr<DataModel::TeethContact>>& contacts,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>::ConstIterator& begin,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>::ConstIterator& end )
{
    float mean = 0;
    int count = 0;
    for ( auto it = begin; it != end; ++it )
    {
        if ( auto contact = contacts[( *it ).id()] )
        {
            mean += contact->distance;
            ++count;
        }
    }

    return mean / count;
}

float calculateError(
    const DentalContainer<std::shared_ptr<DataModel::TeethContact>>& contacts,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>::ConstIterator& begin,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>::ConstIterator& end, float mean )
{
    float error = 0;
    for ( auto it = begin; it != end; ++it )
    {
        if ( auto contact = contacts[( *it ).id()] )
        {
            error += std::fabs( contact->distance - mean );
        }
    }

    return error;
}

DentalContainer<MR::Vector3f> calculateDirectionsByCenters(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalContainer<MR::AffineXf3f>& transforms )
{
    DentalContainer<MR::Vector3f> directions;
    if ( teeth.count() > 2 )
    {
        for ( auto it = std::next( teeth.begin() ); it != std::prev( teeth.end() ); ++it )
        {
            auto next = std::next( it );
            auto prev = std::prev( it );
            directions[( *it ).id()] = ( transforms[( *next ).id()]( ( *next )->get()->getOrigin() ) -
                                         transforms[( *prev ).id()]( ( *prev )->get()->getOrigin() ) )
                                           .normalized();
        }
    }
    return directions;
}

DentalContainer<MR::Vector3f> mesialDirections(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalContainer<MR::AffineXf3f>& transforms )
{
    DentalContainer<MR::Vector3f> directions;
    if ( teeth.count() > 2 )
    {
        for ( auto it = std::next( teeth.begin() ); it != std::prev( teeth.end() ); ++it )
        {
            if ( ( *it ).id().quadrant() == JawQuadrant::UpperRight ||
                 ( *it ).id().quadrant() == JawQuadrant::LowerLeft )
                directions[( *it ).id()] = transforms[( *it ).id()]( ( *it )->get()->getMesialDirection() );
            else
                directions[( *it ).id()] = transforms[( *it ).id()]( -( *it )->get()->getMesialDirection() );
        }
    }
    return directions;
}

void moveTooth(
    const std::shared_ptr<const DataModel::Tooth>& tooth, const std::shared_ptr<const DataModel::Tooth>& prevTooth,
    const std::shared_ptr<const DataModel::Tooth>& nextTooth,
    DentalContainer<std::shared_ptr<DataModel::TeethContact>>& teethContacts,
    DentalContainer<MR::AffineXf3f>& transforms, const TeethContacts::ContactMeasurer& measureContact, float targetDist,
    const MR::Vector3f& moveDir, bool moveForward, int maxAttempts, float precision )
{
    const auto& [first, second] = moveForward ? std::tie( prevTooth, tooth ) : std::tie( tooth, nextTooth );
    auto contact = teethContacts[first->getToothID()];
    if ( !contact )
    {
        Logs::warn(
            "Redistribute: no contact between {} and {}, the tooth stays where it is", first->getToothID().fdi(),
            second->getToothID().fdi() );
        return;
    }
    float moveValue = moveForward ? targetDist - contact->distance : contact->distance - targetDist;

    Logs::trace( "Move dir is {} {} {}", moveDir.x, moveDir.y, moveDir.z );
    Logs::trace(
        "Value next {} - {} contact is {}", contact->toothPair.toothId.fdi(), contact->toothPair.nextToothId.fdi(),
        contact->distance );

    for ( int i = 0; std::fabs( moveValue ) > precision && i < maxAttempts; ++i )
    {
        Logs::trace( "Move value contact is {}", moveValue );

        transforms[tooth->getToothID()] =
            MR::AffineXf3f::translation( moveDir * moveValue ) * transforms[tooth->getToothID()];

        auto measured = measureContact( first, second, transforms );
        if ( !measured )
            break;
        contact = measured;

        float oldMoveValue = moveValue;
        moveValue = moveForward ? targetDist - contact->distance : contact->distance - targetDist;

        if ( std::fabs( moveValue ) > std::fabs( oldMoveValue ) )
        {
            transforms[tooth->getToothID()] =
                MR::AffineXf3f::translation( moveDir * -oldMoveValue ) * transforms[tooth->getToothID()];
            measured = measureContact( first, second, transforms );
            if ( !measured )
                break;
            contact = measured;
            moveValue = 0.9f * oldMoveValue; // reduce move value
        }
    }

    teethContacts[prevTooth->getToothID()] = moveForward ? contact : measureContact( prevTooth, tooth, transforms );
    teethContacts[tooth->getToothID()] = moveForward ? measureContact( tooth, nextTooth, transforms ) : contact;
}

void redistributeTeeth(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, DentalContainer<MR::AffineXf3f>& transforms,
    const DentalContainer<MR::Vector3f>& directions, const TeethContacts::ContactMeasurer& measureContact,
    int maxAttempts, float precision, DentalContainer<std::shared_ptr<DataModel::TeethContact>>& teethContacts,
    bool parallel )
{
    if ( teeth.count() < 3 )
        return;

    for ( int i = 0; i < maxAttempts; ++i )
    {
        auto itBegin = std::next( teeth.begin() );
        auto itEnd = std::prev( teeth.end() );

        bool begin = true;
        auto it = itBegin;

        float mean = calculateMeanContact( teethContacts, std::prev( itBegin ), itEnd );
        Logs::trace( "Mean contact is {}", mean );

        float error = calculateError( teethContacts, std::prev( itBegin ), itEnd, mean );
        Logs::trace( "Error is {}", error );

        if ( error < precision )
            break;

        if ( parallel )
        {
            // make two halves of teeth range for parallel distributing each half
            std::vector<DentalContainer<std::shared_ptr<DataModel::Tooth>>::ConstIterator> forward;
            std::vector<DentalContainer<std::shared_ptr<DataModel::Tooth>>::ConstIterator> backward;
            forward.reserve( teeth.count() / 2 );
            backward.reserve( teeth.count() / 2 );

            while ( itBegin != itEnd )
            {
                const auto& prev = std::prev( it );
                const auto& next = std::next( it );

                if ( begin )
                {
                    if ( std::prev( std::prev( itEnd ) ) != next )
                        forward.push_back( it );
                    else
                        break;
                    it = std::prev( itEnd );
                    itBegin++;
                    begin = false;
                }
                else
                {
                    if ( std::next( itBegin ) != prev )
                        backward.push_back( it );
                    else
                        break;

                    it = itBegin;
                    itEnd--;
                    begin = true;
                }
            }

            std::vector<std::vector<DentalContainer<std::shared_ptr<DataModel::Tooth>>::ConstIterator>*> halves{
                &forward, &backward };
            tbb::parallel_for_each(
                halves.begin(), halves.end(),
                [&forward, &teethContacts, &transforms, &measureContact, &mean, &directions, &maxAttempts,
                 &precision]( std::vector<DentalContainer<std::shared_ptr<DataModel::Tooth>>::ConstIterator>* half )
                {
                    for ( const auto& iter : *half )
                    {
                        const auto& prev = std::prev( iter );
                        const auto& next = std::next( iter );

                        moveTooth(
                            **iter, **prev, **next, teethContacts, transforms, measureContact, mean,
                            directions[( *iter ).id()], half == &forward, maxAttempts, precision );
                    }
                } );

            mean = calculateMeanContact( teethContacts, std::prev( itBegin ), itEnd );
            Logs::trace( "Mean contact is {}", mean );

            error = calculateError( teethContacts, std::prev( itBegin ), itEnd, mean );
            Logs::trace( "Error is {}", error );

            if ( error < precision )
                break;
        }

        while ( itBegin != itEnd )
        {
            const auto& prev = std::prev( it );
            const auto& next = std::next( it );

            moveTooth(
                **it, **prev, **next, teethContacts, transforms, measureContact, mean, directions[( *it ).id()], begin,
                maxAttempts, precision );

            if ( begin )
            {
                it = std::prev( itEnd );
                itBegin++;
                begin = false;
            }
            else
            {
                it = itBegin;
                itEnd--;
                begin = true;
            }

            mean = calculateMeanContact( teethContacts, std::prev( itBegin ), itEnd );
            Logs::trace( "Mean contact is {}", mean );

            error = calculateError( teethContacts, std::prev( itBegin ), itEnd, mean );
            Logs::trace( "Error is {}", error );

            if ( error < precision )
                break;
        }
    }
}

void redistribute(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalBitset& movable,
    DentalContainer<MR::AffineXf3f>& transforms, const DentalContainer<MR::Vector3f>& directions,
    const TeethContacts::ContactMeasurer& measureContact, const bool parallel /*= true*/ )
{
    auto teethContacts = TeethContacts::calculateTeethContacts( teeth, transforms, measureContact, parallel );
    auto teethIntervals = splitTeethContainer( teeth, movable, teethContacts );

    float precision = MLHelpers::getConfig<float, "technical.IPContactsRedistribution.precision">();
    int maxTries = MLHelpers::getConfig<int, "technical.IPContactsRedistribution.maxTries">();
    if ( parallel )
    {
        tbb::parallel_for(
            (size_t)0, teethIntervals.size(),
            [&]( size_t index )
            {
                redistributeTeeth(
                    teethIntervals[index], transforms, directions, measureContact, maxTries, precision, teethContacts,
                    parallel );
            } );
    }
    else
    {
        for ( size_t index = 0; index < teethIntervals.size(); ++index )
        {
            redistributeTeeth(
                teethIntervals[index], transforms, directions, measureContact, maxTries, precision, teethContacts,
                parallel );
        }
    }
}

bool closeDiastema( const CloseDiastemaParams& params, DentalContainer<MR::AffineXf3f>& transforms )
{
    if ( !params.tooth || !params.nextTooth )
        return false;

    if ( !params.toothMovable && !params.nextToothMovable )
    {
        Logs::info( "Close diastema: both central teeth are fixed, nothing to move" );
        return false;
    }

    const auto id = params.tooth->getToothID();
    const auto nextId = params.nextTooth->getToothID();

    const auto [center, mass] = crownCenterOfMass( *params.tooth );
    const auto [nextCenter, nextMass] = crownCenterOfMass( *params.nextTooth );
    if ( mass == 0 || nextMass == 0 )
    {
        Logs::error( "Close diastema: cannot calculate center of mass of {} or {}", id.fdi(), nextId.fdi() );
        return false;
    }

    // direction from the first tooth to the second one, kept in the occlusal plane to avoid vertical movement
    MR::Vector3f dir = transforms[nextId]( nextCenter ) - transforms[id]( center );
    if ( params.occlusalDir.lengthSq() > 0.f )
    {
        const auto occlusalDir = params.occlusalDir.normalized();
        dir -= occlusalDir * MR::dot( dir, occlusalDir );
    }
    if ( dir.lengthSq() <= std::numeric_limits<float>::min() )
    {
        Logs::error( "Close diastema: centers of mass of {} and {} coincide", id.fdi(), nextId.fdi() );
        return false;
    }
    dir = dir.normalized();

    // split the shift between the teeth to keep the common center of mass of the pair in place
    float part = float( nextMass ) / float( mass + nextMass );
    float nextPart = float( mass ) / float( mass + nextMass );
    if ( !params.toothMovable )
    {
        part = 0.f;
        nextPart = 1.f;
    }
    else if ( !params.nextToothMovable )
    {
        part = 1.f;
        nextPart = 0.f;
    }

    auto contact = params.measureContact( params.tooth, params.nextTooth, transforms[id], transforms[nextId] );
    if ( !contact )
    {
        Logs::error( "Close diastema: cannot calculate contact between {} and {}", id.fdi(), nextId.fdi() );
        return false;
    }

    float moveValue = contact->distance;
    const float startDistance = moveValue;
    Logs::info( "Close diastema: contact between {} and {} is {}", id.fdi(), nextId.fdi(), startDistance );
    if ( std::fabs( moveValue ) <= params.precision )
        return false;

    float totalMove = 0.f;
    for ( int i = 0; i < params.maxIterations && std::fabs( moveValue ) > params.precision; ++i )
    {
        transforms[id] = MR::AffineXf3f::translation( dir * ( part * moveValue ) ) * transforms[id];
        transforms[nextId] = MR::AffineXf3f::translation( dir * ( -nextPart * moveValue ) ) * transforms[nextId];
        totalMove += moveValue;

        contact = params.measureContact( params.tooth, params.nextTooth, transforms[id], transforms[nextId] );
        if ( !contact )
            break;

        const float oldMoveValue = moveValue;
        moveValue = contact->distance;
        if ( std::fabs( moveValue ) > std::fabs( oldMoveValue ) )
        {
            transforms[id] = MR::AffineXf3f::translation( dir * ( -part * oldMoveValue ) ) * transforms[id];
            transforms[nextId] = MR::AffineXf3f::translation( dir * ( nextPart * oldMoveValue ) ) * transforms[nextId];
            totalMove -= oldMoveValue;
            moveValue = 0.9f * oldMoveValue;
        }
    }

    if ( totalMove == 0.f )
        return false;

    Logs::info(
        "Close diastema: {} moved by {}, {} moved by {}, rest contact is {}", id.fdi(), part * totalMove, nextId.fdi(),
        nextPart * totalMove, contact ? contact->distance : startDistance );

    return true;
}

// params for calculationg current position
struct CurrentPointParams
{
    float toPos; // target point
    float fromPos; // current point
    float startPos; // start point
    std::optional<float> endPos; // end point
    std::optional<float> prevPos; // previous position
    std::optional<float> prevDist; // previous distance
    bool reverseOrder; // is reverse order
};

// calcualate point on arch to make better distance between teeth
// currentPos - current position
// params - paarms for calculation
// minCoord - minimal limit
// maxCoord - maximum limit
// distance - current distance
float calcCurrentPoint(
    const float currentPos, CurrentPointParams& params, const float step, const float targetDist, const float minCoord,
    const float maxCoord, const std::optional<float> distance = {} )
{
    // check if we have calculated distances and calculate position to go to target distance
    if ( distance && params.prevDist && *distance != *params.prevDist )
    {
        assert( params.prevPos );
        const auto pos = currentPos +
            ( params.reverseOrder ? -1.f : 1.f ) * ( targetDist - *distance ) * fabs( currentPos - *params.prevPos ) /
                fabs( *distance - *params.prevDist );
        // check the point with limits
        const float limitMin = params.reverseOrder ? ( params.endPos ? *params.endPos : minCoord ) : params.startPos;
        const float limitMax = params.reverseOrder ? params.startPos : ( params.endPos ? *params.endPos : maxCoord );
        if ( pos > limitMin && pos < limitMax )
            return pos;
    }

    // if we dont have end point just add step value and check it in the arch interval
    if ( !params.endPos )
    {
        auto pos = params.reverseOrder ? params.startPos - step : params.startPos + step;
        if ( params.reverseOrder ? pos <= minCoord : pos >= maxCoord )
        {
            // if value overlimited add end position and recalculate
            params.endPos = params.reverseOrder ? minCoord : maxCoord;
            pos = ( params.startPos + *params.endPos ) * 0.5f;
        }
        return pos;
    }

    // return the middle position
    return ( params.startPos + *params.endPos ) * 0.5f;
}

bool equalWithPrecision( float val1, float val2, float precision )
{
    return TeethContacts::roundByPrecision( val1 - val2, precision ) == 0.f;
}

// params for move tooth function
struct MoveToothParams
{
    std::shared_ptr<IArchForm> arch; // arch form for moving
    std::shared_ptr<DataModel::Tooth> tooth; // tooth object that will be moved
    std::shared_ptr<DataModel::Tooth> targetTooth; // tooth to which distance we will set
    MR::Vector3f point; // point on tooth by which we control movement
    MR::Vector3f pointTarget; // same point on other tooth
    MR::AffineXf3f transform; // current transform of the tooth
    MR::AffineXf3f transformTarget; // transform of the other tooth
    float distance; // distance that will be set
    std::optional<DataModel::TeethContact> contact; // current contact between teeth
    int maxIterations; // maximum iterations of the algorithm
    float precision; // precision of the algorithm
    bool direct; // move in direct order
    TeethContacts::ContactMeasurer measureContact; // measures the distance to the target tooth
    float archEnd; // how far along the arch the tooth may go, either way
};

// Past the end the arch goes on straight; BSpline finds a closest point no further than 1.3 there
constexpr float cOpenArchEnd = 1.25f;

bool moveToothByArch( const MoveToothParams& params, MR::AffineXf3f& resultTransform )
{
    const auto& toothPart = TeethContacts::getToothIPMeasurablePart( *params.tooth );
    const auto& targetToothPart = TeethContacts::getToothIPMeasurablePart( *params.targetTooth );

    // limit
    float distLimit = 0.f;
    if ( params.distance + params.precision >= 0.f )
        distLimit = params.distance + params.precision;

    const auto probeAt = [&params]( const MR::AffineXf3f& toothXf )
    {
        return params.measureContact.probe(
            params.targetTooth, params.tooth, params.transformTarget, toothXf, params.distance, params.precision );
    };

    CurrentPointParams curPoint;

    // get points on the arch
    int fdi = params.tooth->getToothID().fdi();
    curPoint.toPos = params.arch->getClosestPoint( params.transformTarget( params.pointTarget ) );
    curPoint.fromPos = params.arch->getClosestPoint( params.transform( params.point ) );

    // start from point on other tooth
    curPoint.startPos = curPoint.toPos;

    // support indirect order for locked tooth in (11-17) (41-47) intervals and not locked last
    // overwise it move teeth in wrong order
    curPoint.reverseOrder = !params.direct;

    const float delta = 1.f / 8.f; // average length per tooth

    auto contact = params.contact;
    if ( params.distance <
         0.f ) // this code made to avoid error by nstable MR::findSignedDistance on intersecting meshes
    {
        contact.reset(); // it could be worng because distance returned by MR::findSignedDistance could be calculated
                         // from opposite walls
    }

    // if we have calculated contact chech if we have target distance overwise update params for position calculation
    if ( contact )
    {
        if ( equalWithPrecision( params.distance, contact->distance, params.precision ) )
        {
            resultTransform = params.transform;
            return true;
        }
        else
        {
            if ( contact->distance < params.distance )
                curPoint.startPos = curPoint.fromPos;
            else
                curPoint.endPos = curPoint.fromPos;

            curPoint.prevDist = contact->distance;
            curPoint.prevPos = curPoint.fromPos;
        }
    }

    // initial current point
    float currentPos = calcCurrentPoint( 0.f, curPoint, delta, params.distance, -params.archEnd, params.archEnd );

    // search point on arch that makes target distance between teeth
    int i = 0;
    float currentDist;
    bool notEnougthPrecision = false;
    for ( ; i < params.maxIterations; ++i )
    {
        // move tooth in target pos
        resultTransform =
            ArchUtils::moveFromArchToArch( params.arch, params.arch, params.transform, curPoint.fromPos, currentPos );

        const auto probed = probeAt( resultTransform );
        currentDist = probed.distance;

        std::optional<float> calculatedDistance;
        if ( probed.verdict == TeethContacts::ContactMeasurer::Probe::Verdict::TooFar )
        {
            curPoint.endPos = currentPos; // if we matched limit move end point
        }
        else if ( probed.verdict == TeethContacts::ContactMeasurer::Probe::Verdict::TooClose )
        {
            curPoint.startPos = currentPos; // overlapping where the teeth are to end up apart: just move away
        }
        else
        {
            if ( equalWithPrecision( params.distance, currentDist, params.precision ) )
            {
                return true; // point with target distance found
            }

            calculatedDistance = currentDist;
            // reduce search interval depending of current distance
            if ( TeethContacts::roundByPrecision( currentDist, params.precision ) < params.distance )
            {
                curPoint.startPos = currentPos;
            }
            else
            {
                curPoint.endPos = currentPos;
            }
        }
        // calculate new position
        const auto nextPos = calcCurrentPoint(
            currentPos, curPoint, delta * .5f, params.distance, -params.archEnd, params.archEnd, calculatedDistance );
        if ( calculatedDistance ) // if we calculated distance update previous position and distance
        {
            curPoint.prevPos = currentPos;
            curPoint.prevDist = currentDist;
        }
        if ( currentPos == nextPos )
        {
            // The best res found
            // Not enougth float precision to meet IP distance precision

            auto calcDist = [&]( float pos )
            {
                auto tr =
                    ArchUtils::moveFromArchToArch( params.arch, params.arch, params.transform, curPoint.fromPos, pos );
                return probeAt( tr ).distance;
            };

            constexpr bool debugOutput = false; // SP:: leave it for future improvements and development
            if ( debugOutput )
            {
                if ( !notEnougthPrecision )
                    Logs::error( "***TOOTH {}; iter = {}", params.tooth->getToothID().fdi(), i );

                Logs::trace(
                    "Not enougth precision: abs(diff) = {}, currentPos = {}, nextPos = {}, currentDist = {}",
                    std::fabs( currentPos - nextPos ), currentPos, nextPos, currentDist );

                Logs::trace(
                    "||startPos dist = {}, currentDist = {}, endPos dist = {}. Expect = {}",
                    calcDist( curPoint.startPos ), currentDist, calcDist( *curPoint.endPos ), params.distance );
                float x0 = curPoint.startPos;
                {
                    int* intX = (int*)&x0;
                    int& intXRef = ( *intX );
                    ++intXRef;
                }
                Logs::trace(
                    "|XXX|x0 = {}, ++x0= {}, x1= {}. Equal = {}", curPoint.startPos, x0, *curPoint.endPos,
                    x0 == *curPoint.endPos );
                auto pos = ( curPoint.startPos + *curPoint.endPos ) * 0.5f;
                Logs::trace(
                    "==startPos = {}, currentPos = {}, endPos = {}; HalfSumm = {}", curPoint.startPos, currentPos,
                    *curPoint.endPos, pos );
            }

            notEnougthPrecision = true;
            constexpr bool tryToFixWithSimpleMovement = false;
            if ( tryToFixWithSimpleMovement )
            {
                // SP::TODO This code could help, but do not. The reason is in the unexpected findSignedDistance result
                // Distance diff is ~20 times larger then correction movement
                // teeth meshes have no SI, but one hs sharp edge in the region of interest.
                // But now better solution is to fight with sharp edges on teeth
                auto resTrCopy = resultTransform;
                MR::Vector3f fromCenter =
                    toothPart.mesh.computeBoundingBox( toothPart.region, &params.transform ).center();
                MR::Vector3f toCenter =
                    targetToothPart.mesh.computeBoundingBox( targetToothPart.region, &params.transformTarget ).center();

                MR::Vector3f dirToReduceDistance = ( toCenter - fromCenter ).normalized();
                float moveDist = currentDist - params.distance;

                MR::AffineXf3f shift = MR::AffineXf3f::translation( moveDist * dirToReduceDistance );
                resultTransform = shift * resultTransform;

                const MR::AffineXf3f tr = params.transformTarget.inverse() * resultTransform;

                auto distRes = MR::findSignedDistance( targetToothPart, toothPart, &tr, distLimit * distLimit );

                Logs::info( "Distance after correction ({}) {}", moveDist, distRes.signedDist );
                Logs::info( "==========TABLE===========" );
                for ( size_t j = 0; j < 11; j++ )
                {
                    float val = float( j ) / 10.f;

                    shift = MR::AffineXf3f::translation( val * moveDist * dirToReduceDistance );
                    auto c = shift * resTrCopy;

                    const MR::AffineXf3f trr = params.transformTarget.inverse() * c;

                    distRes = MR::findSignedDistance( targetToothPart, toothPart, &trr, 1.f );

                    Logs::info(
                        "{}. Distance for {} movement correction is {}", j, val * moveDist, distRes.signedDist );
                }
            }
            break;
        }
        currentPos = nextPos; // set current position

        // A tooth already standing past the limit may still come back towards its neighbour
        const float archLimit = params.archEnd - 0.001f;
        if ( curPoint.reverseOrder ? currentPos < std::min( -archLimit, curPoint.fromPos )
                                   : currentPos > std::max( archLimit, curPoint.fromPos ) )
        {
            Logs::warn(
                "Arch limit exceeded: FDI {} moving to target {} reached arch position {} (from {})", fdi,
                params.targetTooth->getToothID().fdi(), currentPos, curPoint.fromPos );
            break;
        }
    }
    if ( notEnougthPrecision )
    {
        Logs::info(
            "FDI {} <-> Move to target {} contact: {}", fdi, params.targetTooth->getToothID().fdi(), currentDist );
        Logs::warn( "moveToothByArch: Precision limit exceeded at {} iteration. FDI = {}", i, fdi );
        return true;
    }
    else if ( i == params.maxIterations )
    {
        // SP:: As far as this is the best we can with current conditions.
        Logs::warn( "moveToothByArch: Iterations limit exceeded at {} iteration. FDI = {}", i, fdi );
        return true;
    }
    return false;
}

bool redistributeByArch(
    const ToothID& startId, const RedistributeByArchParams params, const DentalBitset& movable,
    const DentalContainer<MR::AffineXf3f>& transforms, const std::shared_ptr<IArchForm>& archForm, bool direct,
    RedistributeResult& result )
{
    auto currentId = startId;
    // find iterator in presented teeth range that pointed on first tooth
    auto it = params.presented.begin();
    while ( it != params.presented.end() && *it != currentId )
        ++it;

    auto currentTransforms = transforms;

    // go by the interval using right direction
    for ( it = ( direct ) ? std::next( it ) : std::prev( it ); it != params.presented.end();
          ( direct ) ? ++it : ( it != params.presented.begin() ? --it : it = params.presented.end() ) )
    {
        const ToothID nextId = *it;
        const auto currentTransform = currentTransforms[currentId];
        const auto nextTransform = currentTransforms[nextId];

        float distanceNeeded;
        std::optional<DataModel::TeethContact> contact;
        bool minDistance;

        // check if we have right distance beetwen teeth
        if ( TeethContacts::checkContacts(
                 { params.teeth[currentId], params.teeth[nextId], currentTransform, nextTransform,
                   ( direct ) ? params.gaps[currentId] : params.gaps[nextId], archForm, params.precision,
                   params.measureContact },
                 distanceNeeded, contact, minDistance ) )
        {
            // check if tooth fixed when needed
            if ( params.recheckFixed )
            {
                if ( !movable[nextId] )
                    break;

                currentId = nextId;
                continue;
            }
            break;
        }

        // if tooth is not movable and distance are not equal to required we have wrong redistribution
        if ( !movable[nextId] )
        {
            if ( contact && TeethContacts::roundByPrecision( contact->distance, params.precision ) == distanceNeeded )
            {
                if ( params.recheck )
                {
                    currentId = nextId;
                    continue;
                }
                break;
            }

            result.fixedToothId = nextId;
            if ( minDistance )
                result.status = RedistributeResult::Status::NotEnoughSpace;
            else
                result.status = RedistributeResult::Status::TooMuchSpace;
            break;
        }

        // move tooth to have needed distance
        MR::AffineXf3f resultTransform;
        if ( !moveToothByArch(
                 { archForm, params.teeth[nextId], params.teeth[currentId], params.points[nextId],
                   params.points[currentId], currentTransforms[nextId], currentTransforms[currentId], distanceNeeded,
                   contact, params.maxIterations, params.precision, direct, params.measureContact,
                   params.mayPassArchEnd ? cOpenArchEnd : 1.f },
                 resultTransform ) )
        {
            // The only way the move fails is the tooth running off the end of the arch: the teeth do not fit on it
            result.fixedToothId = nextId;
            result.status = RedistributeResult::Status::NotEnoughSpace;
            break;
        }

        currentTransforms[nextId] = resultTransform;
        currentId = nextId;
    }

    result.transforms = std::move( currentTransforms );
    return result.status == RedistributeResult::Status::Success;
}

DentalContainer<MR::Vector3f> directions(
    const DirectionType directionType, const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& transforms )
{
    switch ( directionType )
    {
    case DirectionType::BetweenCenters:
        return calculateDirectionsByCenters( teeth, transforms );
    case DirectionType::MesialDirection:
        return mesialDirections( teeth, transforms );
    }
    assert( false );
    return {};
}

} // namespace IPContactsRedistribution
