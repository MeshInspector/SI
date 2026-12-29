#pragma once

#include "exports.h"

#include <json/value.h>

#include <array>
#include <string_view>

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

// The checks one attachment, or one shape of a library, takes no part in. Empty: it takes part in every check.
class AttachmentCheckExceptions
{
public:
    /// Whether the attachment takes part in `check`: not switched off, and checks not off as a whole.
    [[nodiscard]] bool takesPartIn( const AttachmentCheck check ) const
    {
        return !noChecks_ && !isSwitchedOff( check );
    }

    /// Whether `check` is switched off by itself, whatever noChecks() says.
    [[nodiscard]] bool isSwitchedOff( const AttachmentCheck check ) const { return switchedOff_[size_t( check )]; }
    void setSwitchedOff( const AttachmentCheck check, const bool off ) { switchedOff_[size_t( check )] = off; }

    /// No check at all; the checks switched off by themselves are kept for when this is cleared.
    [[nodiscard]] bool noChecks() const { return noChecks_; }
    void setNoChecks( const bool noChecks ) { noChecks_ = noChecks; }

    /// Whether any check is left out, by itself or with all of them.
    [[nodiscard]] DATAMODEL_API bool any() const;

    bool operator==( const AttachmentCheckExceptions& ) const = default;

    /// {"NoChecks": true, "DisabledChecks": ["CloseToGum"]}, each key written only when it says something.
    [[nodiscard]] DATAMODEL_API Json::Value toJson() const;
    /// Puts what toJson writes into `root`, dropping the keys of earlier exceptions and keeping every other key.
    DATAMODEL_API void writeInto( Json::Value& root ) const;

    /// Reads what toJson writes; either key may be absent. A check name it does not know is logged with `source`
    /// and skipped: a library may be written for a newer build.
    [[nodiscard]] DATAMODEL_API static AttachmentCheckExceptions fromJson(
        const Json::Value& json, const std::string_view source );
private:
    bool noChecks_ = false;
    std::array<bool, cAttachmentChecks.size()> switchedOff_{};
};

} // namespace DataModel
