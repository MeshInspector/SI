#include "TeethContacts.h"

#include "DataModel/DentalContainerThreadSafe.h"
#include "DataModel/TeethContact.h"

#include "Geometry/ArchFormApproximation.h"

#include "MRMesh/MRMeshMeshDistance.h"

#include <tbb/parallel_for_each.h>

namespace
{

DentalContainer<std::shared_ptr<DataModel::Tooth>>::ConstIterator nextTooth(
    const ToothID toothId, const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth )
{
    for ( auto it = teeth.begin(); it != teeth.end(); it++ )
    {
        if ( ( *it ).id() == toothId )
        {
            return std::next( it );
        }
    }

    return teeth.end();
}

struct IP_CalculationsParams
{
    bool crownOnly = false;
    float limitDistance = 2.5f; // Generally, contact distance is less than 5.f, so use this limit. Only if failed to
                                // compute with this limit, use infinite limit
    MLHELPERS_REFLECTED((crownOnly)(limitDistance))
};

bool useCrown()
{
    return MLHelpers::getConfig<IP_CalculationsParams, "technical.TeethIP_DistanceCalculation">().crownOnly;
}

template <typename ContactOf>
DentalContainer<std::shared_ptr<DataModel::TeethContact>> contactsOfNeighbors(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, bool parallel, const ContactOf& contactOf )
{
    DentalContainer<std::shared_ptr<DataModel::TeethContact>> contacts;
    DentalContainerThreadSafe<std::shared_ptr<DataModel::TeethContact>> contactsThreadSafe( contacts );

    auto calcContactsFunc = [&contactsThreadSafe, &teeth, &contactOf]( const std::shared_ptr<DataModel::Tooth>& tooth )
    {
        const auto next = nextTooth( tooth->getToothID(), teeth );

        if ( next != teeth.end() && tooth->getToothID().jawType() == ( *next ).id().jawType() )
        {
            contactsThreadSafe.set( tooth->getToothID(), contactOf( tooth, **next ) );
        }
        else
        {
            contactsThreadSafe.set( tooth->getToothID(), {} );
        }
    };

    if ( parallel )
    {
        tbb::parallel_for_each( teeth.begin(), teeth.end(), calcContactsFunc );
    }
    else
    {
        std::for_each( teeth.begin(), teeth.end(), calcContactsFunc );
    }

    return contacts;
}

} // namespace

namespace TeethContacts
{

float plannedIPRBetween(
    const DataModel::JawPair& jawPair, const ToothID& tooth, const ToothID& nextTooth,
    std::optional<int> stage /* = std::nullopt */ )
{
    // the pair is keyed by the arch order, which a caller measuring a contact backwards does not have to know
    if ( const auto ipr = totalStageIPR( jawPair, { tooth, nextTooth }, stage ) )
        return *ipr;
    return totalStageIPR( jawPair, { nextTooth, tooth }, stage ).value_or( 0.f );
}

ContactMeasurer ContactMeasurer::onStage( const DataModel::JawPair& jawPair, const int stage )
{
    ContactMeasurer measurer;
    measurer.jawPair_ = &jawPair;
    measurer.stage_ = stage;
    return measurer;
}

ContactMeasurer ContactMeasurer::atTreatmentEnd( const DataModel::JawPair& jawPair )
{
    ContactMeasurer measurer;
    measurer.jawPair_ = &jawPair;
    return measurer;
}

DentalContainer<std::shared_ptr<DataModel::TeethContact>> calculateTeethContacts(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalContainer<MR::AffineXf3f>& transforms,
    const ContactMeasurer& measureContact, bool parallel /*=true*/ )
{
    return contactsOfNeighbors(
        teeth, parallel,
        [&transforms, &measureContact](
            const std::shared_ptr<DataModel::Tooth>& tooth, const std::shared_ptr<DataModel::Tooth>& nextTooth )
        { return measureContact( tooth, nextTooth, transforms ); } );
}

namespace
{

std::shared_ptr<DataModel::TeethContact> contactWithAdditionalDistance(
    const std::shared_ptr<const DataModel::Tooth>& tooth, const std::shared_ptr<const DataModel::Tooth>& nextTooth,
    const MR::AffineXf3f& toothXf, const MR::AffineXf3f& nextToothXf, float iprAdditionalDistance,
    std::optional<float> upperDistanceLimit )
{
    assert( tooth );
    assert( nextTooth );

    const auto& params = MLHelpers::getConfig<IP_CalculationsParams, "technical.TeethIP_DistanceCalculation">();

    // In case of crown part of tooth are presented and calculated use only it by request;
    const auto& toothPart = getToothIPMeasurablePart( *tooth, params.crownOnly );
    const auto& nextToothPart = getToothIPMeasurablePart( *nextTooth, params.crownOnly );

    if ( tooth->getToothID().jawType() != nextTooth->getToothID().jawType() )
    {
        MLHelpers::fatalError(
            fmt::format(
                "CachedContactsCalculator::updateSingleContact_: requested for teeth on different jaws: id.fdi = {}, nextId.fdi = {}",
                tooth->getToothID().fdi(), nextTooth->getToothID().fdi() ) );
    }

    const MR::AffineXf3f rigidB2A = toothXf.inverse() * nextToothXf;

    if ( upperDistanceLimit )
    {
        // Looking no further than the caller does spares both the long search and the bounding boxes below, each of
        // which walks every vertex of its mesh - and this path runs once per iteration of an arch search.
        const float geometryLimit = std::max( *upperDistanceLimit - iprAdditionalDistance, 0.f );
        const MR::MeshMeshSignedDistanceResult msdr =
            MR::findSignedDistance( toothPart, nextToothPart, &rigidB2A, MR::sqr( geometryLimit ) );
        const bool withinTheLimit = msdr.a.proj.face.valid() && msdr.b.proj.face.valid();
        return std::make_shared<DataModel::TeethContact>( DataModel::TeethContact{
            DataModel::ToothPairId{ tooth->getToothID(), nextTooth->getToothID() }, false, false, msdr.a.proj,
            msdr.b.proj, withinTheLimit ? msdr.signedDist + iprAdditionalDistance : *upperDistanceLimit } );
    }

    std::shared_ptr<DataModel::TeethContact> contact;

    const auto bbox = tooth->meshPtr()->computeBoundingBox( &toothXf );
    const auto nextBbox = nextTooth->meshPtr()->computeBoundingBox( &nextToothXf );
    const auto bboxesIntersect = bbox.intersects( nextBbox ) || nextBbox.intersects( bbox );

    if ( !bboxesIntersect )
    {
        const auto distRes = MR::findDistance( toothPart, nextToothPart, &rigidB2A );

        assert( distRes.a.proj.face.valid() && distRes.b.proj.face.valid() );
        contact = std::make_shared<DataModel::TeethContact>( DataModel::TeethContact{
            DataModel::ToothPairId{ tooth->getToothID(), nextTooth->getToothID() }, false, false, distRes.a.proj,
            distRes.b.proj, sqrt( distRes.distSq ) + iprAdditionalDistance } );
    }
    else
    {
        // Generally, contact distance is less than 5.f, so use this limit. Only if failed to compute with this
        // limit, use infinite limit
        const MR::MeshMeshSignedDistanceResult msdr =
            MR::findSignedDistance( toothPart, nextToothPart, &rigidB2A, MR::sqr( params.limitDistance ) );
        if ( msdr.a.proj.face.valid() && msdr.b.proj.face.valid() )
        {
            contact = std::make_shared<DataModel::TeethContact>( DataModel::TeethContact{
                DataModel::ToothPairId{ tooth->getToothID(), nextTooth->getToothID() }, false, false, msdr.a.proj,
                msdr.b.proj, msdr.signedDist + iprAdditionalDistance } );
        }
        else // teeth are too far from each other
        {
            const MR::MeshMeshSignedDistanceResult msdrMore =
                MR::findSignedDistance( toothPart, nextToothPart, &rigidB2A );
            assert( msdrMore.a.proj.face.valid() && msdrMore.b.proj.face.valid() );
            {
                contact = std::make_shared<DataModel::TeethContact>( DataModel::TeethContact{
                    DataModel::ToothPairId{ tooth->getToothID(), nextTooth->getToothID() }, false, false,
                    msdrMore.a.proj, msdrMore.b.proj, msdrMore.signedDist + iprAdditionalDistance } );
            }
        }
    }

    return contact;
}

} // namespace

float ContactMeasurer::strippedEnamel_( const ToothID& tooth, const ToothID& nextTooth ) const
{
    return jawPair_ ? plannedIPRBetween( *jawPair_, tooth, nextTooth, stage_ ) : 0.f;
}

std::shared_ptr<DataModel::TeethContact> ContactMeasurer::operator()(
    const std::shared_ptr<const DataModel::Tooth>& tooth, const std::shared_ptr<const DataModel::Tooth>& nextTooth,
    const MR::AffineXf3f& toothXf, const MR::AffineXf3f& nextToothXf ) const
{
    assert( tooth );
    assert( nextTooth );

    return contactWithAdditionalDistance(
        tooth, nextTooth, toothXf, nextToothXf, strippedEnamel_( tooth->getToothID(), nextTooth->getToothID() ),
        std::nullopt );
}

std::shared_ptr<DataModel::TeethContact> ContactMeasurer::operator()(
    const std::shared_ptr<const DataModel::Tooth>& tooth, const std::shared_ptr<const DataModel::Tooth>& nextTooth,
    const DentalContainer<MR::AffineXf3f>& transforms ) const
{
    return ( *this )( tooth, nextTooth, transforms[tooth->getToothID()], transforms[nextTooth->getToothID()] );
}

std::shared_ptr<DataModel::TeethContact> ContactMeasurer::operator()(
    const std::shared_ptr<const DataModel::Tooth>& tooth, const std::shared_ptr<const DataModel::Tooth>& nextTooth,
    const MR::AffineXf3f& toothXf, const MR::AffineXf3f& nextToothXf, const float upperDistanceLimit ) const
{
    assert( tooth );
    assert( nextTooth );

    return contactWithAdditionalDistance(
        tooth, nextTooth, toothXf, nextToothXf, strippedEnamel_( tooth->getToothID(), nextTooth->getToothID() ),
        upperDistanceLimit );
}

ContactMeasurer::Probe ContactMeasurer::probe(
    const std::shared_ptr<const DataModel::Tooth>& tooth, const std::shared_ptr<const DataModel::Tooth>& nextTooth,
    const MR::AffineXf3f& toothXf, const MR::AffineXf3f& nextToothXf, const float targetDistance,
    const float precision ) const
{
    assert( tooth );
    assert( nextTooth );

    const auto& config = MLHelpers::getConfig<IP_CalculationsParams, "technical.TeethIP_DistanceCalculation">();
    const auto& toothPart = getToothIPMeasurablePart( *tooth, config.crownOnly );
    const auto& nextToothPart = getToothIPMeasurablePart( *nextTooth, config.crownOnly );
    const MR::AffineXf3f rigidB2A = toothXf.inverse() * nextToothXf;

    const float strippedEnamel = strippedEnamel_( tooth->getToothID(), nextTooth->getToothID() );
    const float geometryTarget = targetDistance - strippedEnamel;
    const float geometryLimit = std::max( geometryTarget + precision, 0.f );
    const float tooFar = geometryLimit + strippedEnamel;

    if ( geometryTarget >= 0.f )
    {
        const auto distRes = MR::findDistance( toothPart, nextToothPart, &rigidB2A, MR::sqr( geometryLimit ) );
        if ( !distRes.a.proj.face.valid() || !distRes.b.proj.face.valid() )
            return { Probe::Verdict::TooFar, tooFar };
        if ( distRes.distSq == 0.f )
            return { Probe::Verdict::TooClose, strippedEnamel };
        return { Probe::Verdict::Measured, std::sqrt( distRes.distSq ) + strippedEnamel };
    }

    const MR::MeshMeshSignedDistanceResult msdr =
        MR::findSignedDistance( toothPart, nextToothPart, &rigidB2A, MR::sqr( geometryLimit ) );
    if ( !msdr.a.proj.face.valid() || !msdr.b.proj.face.valid() )
        return { Probe::Verdict::TooFar, tooFar };
    return { Probe::Verdict::Measured, msdr.signedDist + strippedEnamel };
}

bool checkContacts(
    const CheckContactParams& params, float& contactDistance, std::optional<DataModel::TeethContact>& contact,
    bool& minDistance )
{
    // get teeth centers
    const auto center = params.transform( params.tooth->getOrigin() );
    const auto centerNext = params.nextTransform( params.nextTooth->getOrigin() );

    // check if distance between tooth centers is less than average halftooth
    const float averageDistanceBetweenCentersByArch = 1.f / 16.f; // average half of tooth
    const float currentDistance =
        std::fabs( params.arch->getClosestPoint( center ) - params.arch->getClosestPoint( centerNext ) );
    if ( currentDistance < averageDistanceBetweenCentersByArch )
    {
        minDistance = true;
        contactDistance = roundByPrecision( params.minMaxDistances.first, params.precision );
        return false;
    }

    // the gap asked for plus a margin is as far as this has to look; past it the pair is simply too far apart
    float distanceLimit = 0.f;
    if ( params.minMaxDistances.second + 0.5f > 0.f )
        distanceLimit = params.minMaxDistances.second + 0.5f;

    const auto measured =
        params.measureContact( params.tooth, params.nextTooth, params.transform, params.nextTransform, distanceLimit );
    // nothing was found within the limit, so the distance is too big
    if ( !measured || measured->distance == distanceLimit )
    {
        minDistance = false;
        contactDistance = roundByPrecision( params.minMaxDistances.second, params.precision );
        return false;
    }

    // compare distance with our required values and set the contact if it is out of interval
    const float dist = roundByPrecision( measured->distance, params.precision );
    if ( measured->distance > params.minMaxDistances.second || measured->distance < params.minMaxDistances.first )
    {
        minDistance = dist < roundByPrecision( params.minMaxDistances.first, params.precision );
        contactDistance = roundByPrecision(
            minDistance ? params.minMaxDistances.first : params.minMaxDistances.second, params.precision );
        contact.emplace( *measured );
        return false;
    }
    return true;
}

std::optional<float> totalStageIPR(
    const DataModel::JawPair& jawPair, const DataModel::ToothPairId& toothPairId,
    std::optional<int> stageNumber /* = std::nullopt */ )
{
    const auto& iprData = jawPair.getIPR();
    auto tpIt = iprData.find( toothPairId );
    if ( tpIt == iprData.end() )
        return std::nullopt;

    const std::map<int, float>& iprByStage = tpIt->second;

    auto itEnd = iprByStage.end();
    if ( stageNumber.has_value() )
    {
        itEnd = iprByStage.upper_bound( stageNumber.value() );
    }

    if ( itEnd == iprByStage.begin() )
        return std::nullopt;

    float totalIPR = 0.f;

    for ( auto it = iprByStage.begin(); it != itEnd; ++it )
    {
        const auto& iprValue = it->second;
        totalIPR += iprValue;
    }

    return totalIPR;
}

float roundByPrecision( float value, float precision )
{
    if ( std::fabs( value ) < precision )
        return 0.f;

    return std::round( value / precision ) * precision;
}

MR::MeshPart getToothIPMeasurablePart( const DataModel::Tooth& t )
{
    return getToothIPMeasurablePart( t, useCrown() );
}

MR::MeshPart getToothIPMeasurablePart( const DataModel::Tooth& t, bool useCrown )
{
    const auto& maybeCrownFaces = t.getCrownFaces();
    return ( ( useCrown ) && ( maybeCrownFaces ) ) ? MR::MeshPart( *t.meshPtr(), &( *maybeCrownFaces ) )
                                                   : MR::MeshPart( *t.meshPtr(), nullptr );
}

} // namespace TeethContacts
