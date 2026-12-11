#include "JawType.h"

#include "Utils/JsonReflections.h"

#include "magic_enum/magic_enum.hpp"

std::string toString( const JawType jawType )
{
    return std::string( magic_enum::enum_name( jawType ) );
};

std::string toLetter( const JawType jawType )
{
    if ( jawType == JawType::Unknown )
        return {}; // handle, since also 'U'

    std::string s = toString( jawType );
    return std::string( 1, s.front() );
}

JawType fromString( const std::string& stringJawType )
{
    auto optional = magic_enum::enum_cast<JawType>( stringJawType );
    if ( optional )
        return *optional;
    else
        return JawType::Unknown;
}

JawType getOppositeJaw( const JawType jawType )
{
    switch ( jawType )
    {
    case JawType::Upper:
        return JawType::Lower;
    case JawType::Lower:
        return JawType::Upper;
    case JawType::Unknown:
        return JawType::Unknown;
    default:
        return JawType::Unknown;
    }
}

JawType fromQuadrant( const JawQuadrant quadrant )
{
    switch ( quadrant )
    {
    case JawQuadrant::UpperRight:
    case JawQuadrant::UpperLeft:
        return JawType::Upper;
    case JawQuadrant::LowerLeft:
    case JawQuadrant::LowerRight:
        return JawType::Lower;
    default:
        assert( false );
        return JawType::Unknown;
    }
}
