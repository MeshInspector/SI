#pragma once
#include "exports.h"

#include "AttachmentPositioning.h"

#include "DataModel/Attachment.h"
#include "DataModel/AttachmentPresets.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRMeshFwd.h"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace DataModel
{
class AttachmentsLibrary;
class JawPair;
class Tooth;
} // namespace DataModel

// Puts an automatically chosen activator on the crown. What decides which activator it is lives in
// AttachmentPresets; this is only about where on the tooth it goes.
namespace AttachmentPlacement
{

// How a shape stands where it is put: the normal of the face, averaged over its neighbours, points out
// of the tooth, and the occlusal direction taken across it says which way is up. A click and an
// automatic placement build the frame alike, which is why it is here rather than in either of them.
[[nodiscard]] DENTALGEOMETRY_API MR::AffineXf3f frameFromSurface(
    const MR::Mesh& mesh, const MR::FaceId face, const MR::Vector3f& point, const MR::Vector3f& occlusalDir );

// The transform onto the buccal surface at the height the activator asks for - what a mouse click gives,
// so the caller still runs it through snappedXf. Nothing when the tooth has no mesh or the ray misses.
[[nodiscard]] DENTALGEOMETRY_API std::optional<MR::AffineXf3f> placementXf(
    const DataModel::Tooth& tooth, const AttachmentPresets::Activator& activator );

// Which shape of library activator asks for, once movement of @p tooth is known: mirrored pair is picked between by
// direction of movement along axis it names, everything else is the one shape it holds. @p movement is signed, as
// table of movements shows it; direction is that of physical movement in axes of tooth itself, the same on every
// tooth and under either rotation sign convention. For rotation `positive` is clockwise seen from occlusal side
// (SI-4586)
[[nodiscard]] DENTALGEOMETRY_API const std::string& shapeOf(
    const AttachmentPresets::Activator& activator, const XfUtils::TransformValues& movement, const ToothID tooth );

// What automatic placement does with one tooth
enum class Outcome
{
    Place,
    NotNeeded, // preset asks nothing for it
    UnknownActivator, // preset chose activator it does not define
    AlreadyThere, // tooth carries this activator from earlier run
    CarryingOther, // tooth carries another attachment, and such teeth are skipped
    StaleActivator, // tooth keeps activator preset no longer names
    NoShape, // no library holds shape activator asks for
    NoPlaceOnCrown // ray found nowhere on crown
};

struct ToothPlan
{
    ToothID tooth;
    Outcome outcome = Outcome::NotNeeded;
    std::string activator; // chosen by preset; empty for NotNeeded
    std::string staleActivator; // StaleActivator: one tooth keeps
    std::string library; // NoShape: library and shape asked for
    std::string shapeName;
    DataModel::AttachmentGeometry geometry; // Place: seated on crown
};

// Per tooth of @p jawPair presented on any stage: attachment @p preset puts on it, seated on crown, or why none.
// Creates no object - caller makes them with makeAttachment
[[nodiscard]] DENTALGEOMETRY_API std::vector<ToothPlan> planByPreset(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const AttachmentPresets::Preset& preset,
    const std::vector<std::shared_ptr<DataModel::AttachmentsLibrary>>& libraries, const bool skipTeethWithAnyAttachment,
    const SnappingSettings& snappingSettings );

} // namespace AttachmentPlacement
