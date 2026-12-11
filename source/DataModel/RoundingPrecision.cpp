#include "RoundingPrecision.h"

#include "Settings/global_config.h"

#include <cassert>

namespace DataModel
{

int precisionTranslationDefault()
{
    int precision = MLHelpers::getConfig<int, "technical.RoundingPrecision.Translation">();
    if ( precision < 1 || precision > 3 )
    {
        assert( false );
        precision = 1;
    }
    return precision;
}

int precisionRotationDefault()
{
    int precision = MLHelpers::getConfig<int, "technical.RoundingPrecision.Rotation">();
    if ( precision < 1 || precision > 3 )
    {
        assert( false );
        precision = 2;
    }
    return precision;
}

} // namespace DataModel
