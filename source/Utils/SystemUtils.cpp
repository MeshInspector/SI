#include "SystemUtils.h"

#include <clocale>

namespace Utils
{

namespace System
{

int getSystemBitness()
{
#if defined( __LP64__ ) || defined( _WIN64 ) || defined( __x86_64__ ) || defined( _M_X64 ) || defined( __ia64 ) || \
    defined( _M_IA64 ) || defined( __aarch64__ ) || defined( __powerpc64__ )
    return 64;
#else
    // return sizeof(size_t) * 8;
    return 32;
#endif
}

void setupInitialLocale()
{
    // try set utf8 locale for functions (ifstream, ofstream and other) which convert strings to Windows locale when
    // "Use Unicode UTF-8 for worldwide language support" checkbox is not set
    try
    {
        std::setlocale( LC_CTYPE, ".utf8" );
    }
    catch ( ... )
    {}
}

} // namespace System

} // namespace Utils
