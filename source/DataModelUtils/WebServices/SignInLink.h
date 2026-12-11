#pragma once
#include "../exports.h"

#include <optional>
#include <string>
#include <string_view>

namespace WebServices
{

// What the browser hands back after a sign-in: "smileinspector:///?email=…&refresh-token=…"
struct SignInLink
{
    std::string email;
    std::string refreshToken;
};

// The token a sign-in link carries; none without one, as an empty token would sign the running instance out
DATAMODELUTILS_API std::optional<SignInLink> parseSignInLink( const std::string_view url );

} // namespace WebServices
