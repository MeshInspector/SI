#pragma once
#include "exports.h"

#include "DataModel/JawPair.h"

#include <string>
#include <string_view>

namespace ExportApproval
{

enum class Cause
{
    FeatureOff,
    Approved,
    UnlockPermission,
    NotApproved,
};

struct Decision
{
    bool allowed;
    Cause cause;
    bool operator==( const Decision& ) const = default;
};

DATAMODELUTILS_API Decision decide( bool featureOn, DataModel::RevisionStatus status, bool hasUnlockPermission );
DATAMODELUTILS_API std::string getDisableReason();
DATAMODELUTILS_API std::string getUnapprovedWarning();
DATAMODELUTILS_API bool onExportEntered( std::string_view exportName );

} // namespace ExportApproval
