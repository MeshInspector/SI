#include "TypeNamesConstexprString.h"

#ifndef _MSC_VER
#include <cxxabi.h>
#endif

#include "StringHelpers.h"

namespace MLHelpers::impl::MetaTypeNames
{

std::string processTypeidName( const char* name )
{
#ifndef _MSC_VER
    // On platforms other than MSVC, demangle the name.
    int status = -4;
    char* ret = abi::__cxa_demangle( name, nullptr, 0, &status );
    MLHELPERS_FINALLY( std::free( ret ); );
    if ( status == -2 )
        throw std::runtime_error( "Unable to demangle a name." );
    if ( status != 0 ) // -1 = out of memory, -2 = invalid string, -3 = invalid usage
        return name;
    return ret;
#else
    // On MSVC, remove elaborated type prefixes: `class`, `struct`, etc.
    std::string ret = name;
    for ( std::string_view pattern : elaboratedPrefixes )
        ret = Strings::replace( ret, pattern, "" );
    return ret;
#endif
}

} // namespace MLHelpers::impl::MetaTypeNames
