#pragma once
#include "exports.h"

namespace DataModel
{

// Whether jump of opened case is shown, as technical.VirtualBiteJump.onCaseOpen says. Config is read here and
// not in DataModel: model keeps jump, application decides what of it the user sees when case opens
DATAMODELUTILS_API bool isVirtualBiteShownOnCaseOpen( const std::shared_ptr<JawPair>& jawPair );

} // namespace DataModel
