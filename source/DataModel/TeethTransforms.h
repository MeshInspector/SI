#pragma once
#include "exports.h"

#include "DentalBitset.h"
#include "DentalContainer.h"
#include "ToothStages.h"
#include "TreatmentPlanStrategy.h"
#include "XfExtractor.h"

#include <memory>
#include <string>
#include <vector>

namespace DataModel
{
class JawPair;
class Tooth;
} // namespace DataModel

namespace TeethTransforms
{
// Encodes stage delta mode
enum ToothTransformDeltaMode : size_t
{
    InitialToActive = 0,
    InitialToFinal,
    PreviousToActive
};

// Encodes elementary movement type (eg per-axis rotation and translation)
enum ElementaryMovementType : size_t
{
    OcclusalTranslation,
    MesialTranslation,
    BuccalTranslation,
    OwnRotation,
    InclinationRotation,
    AngulationRotation
};

// Gives string representation for given ToothTransformDeltaMode
DATAMODEL_API const std::string& modeToText( const ToothTransformDeltaMode mode );

// Axes of a tooth that movement is shown and read in: control on tooth stands along them, table of movements
// reads in them while it shows Current, not Real
enum class ToothMovementBasis
{
    Current, // dental axes of tooth as it stands now
    Initial, // dental axes of tooth at initial stage
    Absolute, // dental axes of tooth turned so their occlusal is that of whole jaw; do not turn with tooth
};

// Where those axes start
enum class ToothMovementBasisOrigin
{
    Center, // origin of tooth
    Root, // bottom of root: RAP landmark, else centre of root bottom laid onto its surface
    Crown, // top of crown: IPT landmark, else centre of crown top laid onto its surface
    Mesial,
    Distal,
};

// Which axes the user works in is the plugins' to say (ToothAxes); what is below them takes axes it is handed,
// and by default - a preset, an export, a clinical limit - axes its numbers were set down in
struct ToothMovementAxes
{
    ToothMovementBasis basis = ToothMovementBasis::Current;
    ToothMovementBasisOrigin origin = ToothMovementBasisOrigin::Center;
    // Current only: translation along axes of tooth where movement leaves it, as compass turned with it
    bool translationInTargetBasis = false;
};

// Current axes turn with tooth as it moves, the others keep their directions
[[nodiscard]] DATAMODEL_API bool axesTurnWithTooth( const ToothMovementAxes& axes );

// Point the axes start at, in coordinates of tooth mesh
[[nodiscard]] DATAMODEL_API MR::Vector3f getToothBasisOriginLocal(
    const DataModel::Tooth& tooth, const ToothMovementBasisOrigin origin );

// Axes in frame stage transforms of tooth work in: table of movements decomposes movement in them.
// Absolute needs jaw pair for occlusal of jaw, and without it gives dental axes of tooth as they are
[[nodiscard]] DATAMODEL_API MR::AffineXf3f getToothReferenceBasis(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::Tooth& tooth, const ToothMovementAxes& axes );

// Same axes where tooth stands now, in global basis: compass is put along them
[[nodiscard]] DATAMODEL_API MR::AffineXf3f getToothCompassXf(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::Tooth& tooth, const ToothMovementAxes& axes );

// Calculates delta transform of a tooth between two stages encoded by ToothTransformDeltaMode mode
// jawPair, tooth - denotes tooth which delta transform will be evaluated
// mode - denotes stages
// axes - read the movement in these axes of the tooth
// Returns TransformValues - decomposed delta Xf
DATAMODEL_API XfUtils::TransformValues getToothDeltaTransform(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID toothId, const ToothTransformDeltaMode mode,
    const ToothMovementAxes& axes = {} );

// Calculates delta transform of a tooth between two keypoints
// stage - delta is calculated between two closest keypoints to it
// Returns TransformValues - decomposed delta Xf
DATAMODEL_API XfUtils::TransformValues getToothDeltaTransformBetweenKeypoints(
    std::shared_ptr<DataModel::Tooth> tooth, const int stage1, const int stage2 );

// Calculates delta transform of a tooth from closest keypoint before stage
// up to final position
// jawPair, tooth - denotes tooth which delta transform will be evaluated
// Returns TransformValues - decomposed delta Xf
DATAMODEL_API XfUtils::TransformValues getToothDeltaTransformFromKeypointToFinal(
    std::shared_ptr<DataModel::Tooth> tooth, const int stage );

// Set tooth delta transform between two keypoints
// jawPair, tooth - denotes tooth which delta transform will be changed
// stage - delta is changed between two closest keypoints to it
// deltaXfValuesInReferenceBasis - delta transform to be added
DATAMODEL_API void setToothDeltaTransformBetweenKeypoints(
    std::shared_ptr<DataModel::Tooth> tooth, const int stage1, const int stage2,
    const XfUtils::TransformValues& deltaXfValuesInReferenceBasis );

// Adds some delta transform to a tooth transform between two stages encoded by ToothTransformDeltaMode mode
// jawPair, tooth - denotes tooth which delta transform will be evaluated
// mode - denotes stages
// deltaXfValuesInReferenceBasis - delta transform to be added
// Returns new Xf
// axes - the values were read in these axes of the tooth, so the new xf is worked out the same way
DATAMODEL_API MR::AffineXf3f addToothDeltaTransform(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const ToothID toothId, const ToothTransformDeltaMode mode,
    const XfUtils::TransformValues& deltaXfValuesInReferenceBasis, const ToothMovementAxes& axes = {} );

// Compares decomposed tooth transform within a given restrictions and returns a list of elementary movements which are
// not meeting accordingly restriction. extractedTransforms - decomposed tooth transform restrictions - clinical
// restrictions Returns vector of movement types, exceeding restrictions
DATAMODEL_API std::vector<ElementaryMovementType> checkTreatmentRestrictions(
    const XfUtils::TransformValues& extractedTransforms, const DataModel::ClinicalRestriction& restrictions );

// Recalculates per stage restrictions extending it for given number of stages
DATAMODEL_API DataModel::ClinicalRestriction calcRestrictionsForRange(
    const DataModel::ClinicalRestriction& restrictions, int stagesCount );

// Fixes given existing tooth transform within a given restrictions (using simple logic - exceeding values are trimmed
// by a restriction). extractedTransforms - decomposed existing tooth transform restrictions - clinical restrictions
// Returns fixed transform
DATAMODEL_API XfUtils::TransformValues fixupTransform(
    const XfUtils::TransformValues& existingTransform, const DataModel::ClinicalRestriction& restrictions );

// Applies movement filter to a transform, zeroing values for filtered parameters
DATAMODEL_API XfUtils::TransformValues applyMovementFilter(
    const XfUtils::TransformValues& transformValues, const DataModel::MovementFilter& filter );

// Computes delta between targetXf and sourceXf, then filters delta leaving only specified motionType,
// adds it back to sourceXf and returns the new resulting xf
DATAMODEL_API MR::AffineXf3f filterMotionFromTransform(
    const MR::AffineXf3f& targetXf, const MR::AffineXf3f& sourceXf, std::shared_ptr<DataModel::Tooth> tooth,
    DataModel::ToothMotionType motionType );

// Sets the final transforms of the teeth of jawPair that may move in the final position,
// and sends TeethStagingChanged for those that changed.
DATAMODEL_API void updateTeethFinalTransformsInDataModel(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalContainer<MR::AffineXf3f>& transforms );

// The same, with each tooth's current transform as its final one.
DATAMODEL_API void updateTeethFinalTransformsInDataModelFromCurrentXf(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DentalBitset& teeth );

} // namespace TeethTransforms
