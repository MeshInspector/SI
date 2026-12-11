#pragma once
#include "exports.h"

#include "DataModel/DentalContainer.h"

// AffineXf3f is used complete below, so not MRAffineXf.h, which forward-declares the matrix and the vector
#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRMeshPart.h"

#include <memory>
#include <optional>
#include <utility>

namespace DataModel
{
struct TeethContact;
struct ToothPairId;
class JawPair;
class Tooth;
} // namespace DataModel
class IArchForm;

namespace TeethContacts
{

// The IPR planned on the pair of neighbours up to @p stage, or over the whole plan when it is nullopt. The pair may
// be named in either order. 0 when no IPR is planned on it.
DENTALGEOMETRY_API float plannedIPRBetween(
    const DataModel::JawPair& jawPair, const ToothID& tooth, const ToothID& nextTooth,
    std::optional<int> stage = std::nullopt );

// Measures the contact of two neighbouring teeth. How much enamel has been stripped by then is part of that
// measurement - a pair that is to be stripped stands that much closer than its meshes alone allow - so it is settled
// here, once, by naming a moment of the treatment. Whoever needs an interproximal distance asks this and never has
// to know that IPR exists.
class ContactMeasurer
{
public:
    // the meshes as they are, with nothing stripped
    static ContactMeasurer ofGeometry() { return {}; }

    // the teeth as they stand on @p stage: the IPR planned up to and including it has been done
    DENTALGEOMETRY_API static ContactMeasurer onStage( const DataModel::JawPair& jawPair, int stage );

    // the teeth as they stand once the treatment is over: every planned IPR has been done
    DENTALGEOMETRY_API static ContactMeasurer atTreatmentEnd( const DataModel::JawPair& jawPair );

    // empty when the distance between the two could not be measured
    DENTALGEOMETRY_API std::shared_ptr<DataModel::TeethContact> operator()(
        const std::shared_ptr<const DataModel::Tooth>& tooth, const std::shared_ptr<const DataModel::Tooth>& nextTooth,
        const MR::AffineXf3f& toothXf, const MR::AffineXf3f& nextToothXf ) const;

    // same, with the pose of each tooth taken from @p transforms
    DENTALGEOMETRY_API std::shared_ptr<DataModel::TeethContact> operator()(
        const std::shared_ptr<const DataModel::Tooth>& tooth, const std::shared_ptr<const DataModel::Tooth>& nextTooth,
        const DentalContainer<MR::AffineXf3f>& transforms ) const;

    // The same, looking no further than @p upperDistanceLimit: a search that only needs to know whether the teeth
    // are nearer or further than the distance it aims at passes that distance and gets the limit itself back for
    // everything beyond. Measuring the whole way costs a pass over every vertex of both meshes, so a search that
    // measures the same pair hundreds of times should not ask for it. The limit is on the distance as the caller
    // reads it, with the stripped enamel already counted in.
    DENTALGEOMETRY_API std::shared_ptr<DataModel::TeethContact> operator()(
        const std::shared_ptr<const DataModel::Tooth>& tooth, const std::shared_ptr<const DataModel::Tooth>& nextTooth,
        const MR::AffineXf3f& toothXf, const MR::AffineXf3f& nextToothXf, float upperDistanceLimit ) const;

    // What one probe of a search learns: the pair is further than the search still looks, nearer than it needs to
    // know exactly, or at a distance it can steer by
    struct Probe
    {
        enum class Verdict
        {
            TooFar,
            TooClose,
            Measured
        };
        Verdict verdict;
        float distance; // exact for Measured, otherwise the bound that was crossed
    };

    // Measures only as much as a search driving the pair to @p targetDistance needs: no further than the target
    // plus @p precision, and no deeper into an overlap than the target asks for. Teeth meant to end up apart make
    // an overlap a plain "too close", which the cheap unsigned distance tells; teeth meant to end up overlapping -
    // a pair that is to be stripped - need the depth, and the signed distance pays for it.
    DENTALGEOMETRY_API Probe probe(
        const std::shared_ptr<const DataModel::Tooth>& tooth, const std::shared_ptr<const DataModel::Tooth>& nextTooth,
        const MR::AffineXf3f& toothXf, const MR::AffineXf3f& nextToothXf, float targetDistance, float precision ) const;
private:
    // only the three above name a measurement, so a field holding one cannot be left unsaid
    ContactMeasurer() = default;

    float strippedEnamel_( const ToothID& tooth, const ToothID& nextTooth ) const;

    const DataModel::JawPair* jawPair_ = nullptr; // no jaw pair - nothing stripped
    std::optional<int> stage_; // with a jaw pair, nullopt means the whole plan
};

DENTALGEOMETRY_API DentalContainer<std::shared_ptr<DataModel::TeethContact>> calculateTeethContacts(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalContainer<MR::AffineXf3f>& transforms,
    const ContactMeasurer& measureContact, bool parallel = true );

// check contact beetween teeth for required distance and set the contact, it's distance and true if it is less than
// minimal distance return true if the distance in min max interval
// params for check contact function
struct CheckContactParams
{
    std::shared_ptr<const DataModel::Tooth> tooth; // first tooth in contact
    std::shared_ptr<const DataModel::Tooth> nextTooth; // next tooth in contact
    MR::AffineXf3f transform; // transfom for first tooth
    MR::AffineXf3f nextTransform; // transform for next tooth
    std::pair<float, float> minMaxDistances; // required distances
    std::shared_ptr<IArchForm> arch; // arch form
    float precision; // precision
    ContactMeasurer measureContact; // measures the distance between the two
};

DENTALGEOMETRY_API bool checkContacts(
    const CheckContactParams& params, float& contactDistance, std::optional<DataModel::TeethContact>& contact,
    bool& minDistance );

DENTALGEOMETRY_API std::optional<float> totalStageIPR(
    const DataModel::JawPair& jawPair, const DataModel::ToothPairId& toothPairId,
    std::optional<int> stageNumber = std::nullopt );

DENTALGEOMETRY_API float roundByPrecision( float value, float precision );
DENTALGEOMETRY_API MR::MeshPart getToothIPMeasurablePart( const DataModel::Tooth& t );
// returns tooth crown if it present and usage setup throw config
// crown comes from library and matching. So it is just failsave to check crown
DENTALGEOMETRY_API MR::MeshPart getToothIPMeasurablePart( const DataModel::Tooth& t, bool useCrown );

} // namespace TeethContacts
