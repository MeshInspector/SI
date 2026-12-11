#include "EncryptionBase64.h"

#include "GeneralMacros.h"

#include "MRMesh/MRBase64.h"

#include <boost/algorithm/string.hpp>
#include <boost/archive/iterators/base64_from_binary.hpp>
#include <boost/archive/iterators/binary_from_base64.hpp>
#include <boost/archive/iterators/transform_width.hpp>

namespace MLHelpers::Base64
{

std::size_t encodeBufSize( std::size_t srcSize )
{
    std::size_t ret = srcSize / 3 * 4;
    srcSize %= 3;
    if ( srcSize > 0 )
        ret += srcSize + 1;
    return ret;
}

void encode( const std::uint8_t* src, size_t srcSize, char* dest )
{
#if defined( _MSC_VER ) && !defined( __clang__ )
    MLHELPERS_DIAGNOSTICS_PUSH
    MLHELPERS_DIAGNOSTICS_IGNORE(
        4127 ) // Warning treated as error: "conditional expression is constant" inside of Boost.
#endif

    using namespace boost::archive::iterators;
    using Iter = base64_from_binary<transform_width<const std::uint8_t*, 6, 8>>;
    std::copy( Iter( src ), Iter( src + srcSize ), dest );

#if defined( _MSC_VER ) && !defined( __clang__ )
    MLHELPERS_DIAGNOSTICS_POP
#endif
}

std::size_t decodeBufSize( std::size_t srcSize )
{
    std::size_t ret = srcSize / 4 * 3;
    srcSize %= 4;
    if ( srcSize == 1 )
        throw std::runtime_error( "Base64 decoding: Invalid size. Size mod 4 can't be 1." );
    if ( srcSize > 0 )
        ret += srcSize - 1;
    return ret;
}

void decode( const char* src, std::size_t srcSize, std::uint8_t* dest )
{
    if ( std::any_of( src, src + srcSize, []( char ch ) { return ch == '='; } ) )
        throw std::runtime_error( "Base64 decoding: Expected no padding `=` characters." );

#if defined( _MSC_VER ) && !defined( __clang__ )
    MLHELPERS_DIAGNOSTICS_PUSH
    MLHELPERS_DIAGNOSTICS_IGNORE(
        4127 ) // Warning treated as error: "conditional expression is constant" inside of Boost.
#endif

    using namespace boost::archive::iterators;
    using Iter = transform_width<binary_from_base64<const char*>, 8, 6>;

    std::copy( Iter( src ), Iter( src + srcSize ), dest );

#if defined( _MSC_VER ) && !defined( __clang__ )
    MLHELPERS_DIAGNOSTICS_POP
#endif
}

// MR::decode64 knows only the standard alphabet and throws on anything else, so the input is checked here
// and a bad one becomes an error.
MR::Expected<std::vector<std::uint8_t>> decodeBase64Url( std::string value )
{
    for ( char& c : value )
    {
        if ( c == '-' )
            c = '+';
        else if ( c == '_' )
            c = '/';
        else if ( !( ( c >= 'A' && c <= 'Z' ) || ( c >= 'a' && c <= 'z' ) || ( c >= '0' && c <= '9' ) || c == '=' ) )
            return MR::unexpected( std::string( "Invalid base64url data." ) );
    }
    if ( value.size() % 4 == 1 )
        return MR::unexpected( std::string( "Invalid base64url length." ) );
    return MR::decode64( value );
}

MR::Expected<std::string> decodeJWT( const std::string& token )
{
    const auto headerEnd = token.find( '.' );
    if ( headerEnd == std::string::npos )
        return MR::unexpected( std::string( "Invalid token supplied." ) );
    const auto payloadEnd = token.find( '.', headerEnd + 1 );
    if ( payloadEnd == std::string::npos )
        return MR::unexpected( std::string( "Invalid token supplied." ) );

    const auto decoded = decodeBase64Url( token.substr( headerEnd + 1, payloadEnd - headerEnd - 1 ) );
    if ( !decoded )
        return MR::unexpected( "Cannot decode token payload: " + decoded.error() );
    return std::string{ decoded->begin(), decoded->end() };
}

} // namespace MLHelpers::Base64
