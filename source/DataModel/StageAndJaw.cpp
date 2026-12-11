#include "StageAndJaw.h"

std::string toString( const StageAndJaw& sj )
{
    return "stage: " + std::to_string( sj.stageIndex ) + ", jaw: " + toString( sj.jawType );
}
