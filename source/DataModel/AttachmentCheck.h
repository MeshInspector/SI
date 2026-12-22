#pragma once

#include <array>

namespace DataModel
{

// The checks of a placed attachment, in the order they are shown and run. A library and a case name them by these
// identifiers, so a value is never renamed.
enum class AttachmentCheck
{
    ToothContact,
    StageRange,
    OppositeJawTeeth,
    OtherAttachments,
    GingivaCollision,
    CloseToGum,
    CloseToNeighbor,
};

inline constexpr std::array cAttachmentChecks = {
    AttachmentCheck::ToothContact,     AttachmentCheck::StageRange,       AttachmentCheck::OppositeJawTeeth,
    AttachmentCheck::OtherAttachments, AttachmentCheck::GingivaCollision, AttachmentCheck::CloseToGum,
    AttachmentCheck::CloseToNeighbor,
};

} // namespace DataModel
