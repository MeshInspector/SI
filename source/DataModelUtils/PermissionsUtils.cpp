#include "PermissionsUtils.h"

#include "i18n.h"
#include "WebServices/WebAuthorization.h"

namespace Permissions
{

bool isPermissionAvailable( const std::string& permissionCode )
{
    return checkPermission( permissionCode ).has_value();
}

MR::Expected<void> checkPermission( const std::string& permissionCode )
{
    if ( !WebServices::isWebAuthorizationEnabled() || permissionCode.empty() )
        return {};

    const auto& auth = WebServices::WebAuthorization::instance();
    // Rights only, not access token: request that needs token renews it itself
    if ( !auth.hasPermissions() )
        return MR::unexpected( s_tr( CURRENT_USER_IS_NOT_AUTHORIZED ) );
    if ( !auth.isPermissionGranted( permissionCode ) )
        return MR::unexpected( s_tr( NO_PERMISSION ) );
    return {};
}

} // namespace Permissions
