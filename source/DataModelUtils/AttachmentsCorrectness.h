#pragma once
#include "exports.h"

#include "DataModel/Attachment.h"
#include "DataModel/AttachmentCheck.h"
#include "DataModel/ToothId.h"

namespace DataModel
{
class JawPair;
}

// Validation of placed attachments over all treatment stages, including the ones hidden on the
// currently shown stage. Which checks run is decided by technical.Attachments.check* in the config,
// or by the session settings the attachments dialog edits over it.
namespace AttachmentsCorrectness
{

struct CheckSettings
{
    // in the order of DataModel::cAttachmentChecks: all on but the gingiva collision, which is slow
    std::array<bool, DataModel::cAttachmentChecks.size()> checksOn = { true, true, true, true, false, true, true };
    float closeToGumDistance = 1.0f; // mm
    float closeToNeighborDistance = 1.7f; // mm
    bool checkAllStages = true; // false: only the current stage is checked, the gingiva is checked on it always
    bool checkAllProblems = false; // false: an attachment is not checked any further once it has a problem

    [[nodiscard]] bool isOn( const DataModel::AttachmentCheck check ) const { return checksOn[size_t( check )]; }
    void setOn( const DataModel::AttachmentCheck check, const bool on ) { checksOn[size_t( check )] = on; }

    bool operator==( const CheckSettings& ) const = default;
};

/// The checks as technical.Attachments.check* sets them.
[[nodiscard]] DATAMODELUTILS_API CheckSettings checkSettingsFromConfig();

/// The checks of this session, main thread only: the config's, with what setSessionCheckSettings changed
/// kept until the config itself changes that value.
[[nodiscard]] DATAMODELUTILS_API CheckSettings sessionCheckSettings();

/// Puts `settings` over the config for this session and sends Event::Type::AttachmentChecksChanged.
DATAMODELUTILS_API void setSessionCheckSettings( const CheckSettings& settings );

enum class ProblemType
{
    DegenerateRange,
    // The three collisions below are surface intersections: a body fully sunk into another one is
    // not reported by them. Being sunk into the own tooth is a separate problem, see SunkIntoTooth.
    OppositeJawCollision,
    AttachmentCollision,
    GingivaCollision,
    NoToothContact,
    SunkIntoTooth,
    CloseToGum,
    // one problem per attachment and neighboring tooth: the tooth itself, or failing that one of its attachments
    CloseToNeighborTooth,
    CloseToNeighborAttachment,
};

struct Problem
{
    ProblemType type = ProblemType::DegenerateRange;
    ToothID tid;
    std::weak_ptr<DataModel::Attachment> attachment;
    std::weak_ptr<DataModel::Attachment> otherAttachment; // AttachmentCollision, CloseToNeighborAttachment
    ToothID otherTid; // the tooth of the opposite jaw, or the neighboring tooth
    int stageIndex = -1; // first stage the problem shows up on; -1 if not bound to a stage
    std::string text; // localized one-liner, ready to be shown
};

enum class RangeVerdict
{
    Ok,
    Empty, // negative start, or end before start
    StartsAfterLastStage, // never produced
    InitialModelOnly, // [0..0]
};

enum class ToothContactVerdict
{
    Ok, // the surfaces touch, so the boolean with the tooth changes its shape
    NoContact,
    SunkIntoTooth,
};

// Whether `lastStage` leaves anything for the per-stage checks: 0 is no final position, 1 is the final one.
[[nodiscard]] DATAMODELUTILS_API bool hasStagesToCheck( int lastStage );

// Verdict on an availability range for a jaw whose last stage index is `lastStage`.
DATAMODELUTILS_API RangeVerdict classifyRange( const DataModel::Attachment::AvailabilityRange& range, int lastStage );

// Verdict on how an attachment sits on its tooth; `attachmentToTooth` is the attachment transform.
DATAMODELUTILS_API ToothContactVerdict classifyToothContact(
    const MR::Mesh& attachmentMesh, const MR::Mesh& toothMesh, const MR::AffineXf3f& attachmentToTooth );

enum class CheckLog
{
    Problems, // a summary and every problem
    TraceSummary // a summary at the trace level only: a check repeated in the background
};

// All problems of `jawPair`, each (attachment, counterpart, type) reported once.
DATAMODELUTILS_API std::vector<Problem> check(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const CheckSettings& settings = checkSettingsFromConfig(),
    CheckLog log = CheckLog::Problems );

// Only the problems `attachment` is a part of.
DATAMODELUTILS_API std::vector<Problem> checkAttachment(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::shared_ptr<DataModel::Attachment>& attachment,
    const CheckSettings& settings = checkSettingsFromConfig() );

/// Problems of the attachments as they are shown in the scene now: positions from the scene objects
/// (attachments, teeth, the displayed gingiva); `stage` only selects who takes part. Without the
/// stage-independent checks (see checkStageIndependent).
DATAMODELUTILS_API std::vector<Problem> checkShown(
    const std::shared_ptr<DataModel::JawPair>& jawPair, int stage,
    const CheckSettings& settings = checkSettingsFromConfig() );

/// Problems that do not depend on positions: tooth contact and degenerate availability ranges.
DATAMODELUTILS_API std::vector<Problem> checkStageIndependent(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const CheckSettings& settings = checkSettingsFromConfig() );

// One line per problem, ending with a line telling how many were left out when there are too many.
DATAMODELUTILS_API std::vector<std::string> problemLines( const std::vector<Problem>& problems );

// Text for the "Problem" column; empty when the attachment is fine.
DATAMODELUTILS_API std::string shortProblemText(
    const std::shared_ptr<DataModel::Attachment>& attachment, const std::vector<Problem>& problems );

} // namespace AttachmentsCorrectness
