#pragma once
#include "exports.h"

namespace Permissions
{

DATAMODELUTILS_API bool isPermissionAvailable( const std::string& permissionCode );
DATAMODELUTILS_API MR::Expected<void> checkPermission( const std::string& permissionCode );

class PermissionChecker
{
public:
    PermissionChecker( const std::string& permissionCode ) : permissionCode_( permissionCode ) {}
    MR::Expected<void> checkPermission() const { return Permissions::checkPermission( permissionCode_ ); }
private:
    const std::string permissionCode_;
};

} // namespace Permissions
