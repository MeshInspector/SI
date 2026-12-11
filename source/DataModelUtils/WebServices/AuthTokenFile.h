#pragma once

#include "../exports.h"

#include <string>

namespace WebServices
{

// The refresh token kept between runs on a desktop, in `<user config dir>/Token/.token`. Same file and format as
// earlier builds wrote, so token saved before this file existed still signs in
struct AuthToken
{
    std::string login;
    std::string token;
};

// Empty token when there is no file or it cannot be read
DATAMODELUTILS_API AuthToken loadAuthToken();

DATAMODELUTILS_API void saveAuthToken( const AuthToken& authToken );

} // namespace WebServices
