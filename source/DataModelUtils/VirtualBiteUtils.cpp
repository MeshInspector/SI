#include "VirtualBiteUtils.h"

#include "DataModel/DataModelUtils.h"
#include "DataModel/JawPair.h"

#include "Settings/global_config.h"

namespace DataModel
{

bool isVirtualBiteShownOnCaseOpen( const std::shared_ptr<JawPair>& jawPair )
{
    if ( !jawPair )
        return false;

    // Jump that moves nothing (identity after reset) is not worth showing
    const bool computed = hasVirtualBiteShift( jawPair );
    switch ( MLHelpers::getConfig<VirtualBiteOnCaseOpen, "technical.VirtualBiteJump.onCaseOpen">() )
    {
    case VirtualBiteOnCaseOpen::Saved:
        return computed && jawPair->isVirtualBiteJumpEnabled();
    case VirtualBiteOnCaseOpen::ShowIfComputed:
        return computed;
    case VirtualBiteOnCaseOpen::Hide:
        return false;
    }
    return false;
}

} // namespace DataModel
