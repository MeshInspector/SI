#include "TeethContact.h"

namespace DataModel
{

std::string TeethContact::getDistance( const std::optional<int> precision ) const
{
    if ( precision )
    {
        return fmt::format( "{:.{}f}", distance, precision.value() );
    }
    return std::to_string( distance );
}

} // namespace DataModel
