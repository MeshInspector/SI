#pragma once

#include "exports.h"

#include "JawQuadrant.h"

#include <string>

enum class JawType
{
    Upper = 0,
    Lower = 1,
    Unknown = 2
};

DATAMODEL_API std::string toString( const JawType jawType );
DATAMODEL_API std::string toLetter( const JawType jawType );
DATAMODEL_API JawType fromString( const std::string& stringJawType );
DATAMODEL_API JawType getOppositeJaw( const JawType jawType );
DATAMODEL_API JawType fromQuadrant( const JawQuadrant quadrant );
