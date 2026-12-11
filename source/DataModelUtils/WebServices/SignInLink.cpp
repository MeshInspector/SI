#include "SignInLink.h"

#include "Utils/StringUtils.h"

namespace WebServices
{

std::optional<SignInLink> parseSignInLink( const std::string_view url )
{
    const auto query = url.find( '?' );
    if ( query == std::string_view::npos )
        return {};
    // a fragment a provider appends ("#_=_") is not a part of the last value
    const auto fragment = url.find( '#', query );

    SignInLink link;
    // '+' stays '+', as in an email: the browser sends the keys percent-encoded
    for ( auto& [key, value] : Utils::Strings::parseUrlQuery( url.substr( query, fragment - query ) ) )
    {
        if ( key == "email" )
            link.email = std::move( value );
        else if ( key == "refresh-token" )
            link.refreshToken = std::move( value );
    }
    if ( link.refreshToken.empty() )
        return {};
    return link;
}

} // namespace WebServices
