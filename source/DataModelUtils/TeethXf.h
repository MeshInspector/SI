#pragma once

#include "exports.h"

#include "DataModel/DentalContainer.h"
#include "DataModel/Tooth.h"

#include <functional>
#include <memory>

namespace TeethXf
{

// Pause and resume of whoever watches xf of scene objects one by one; set by it, without one nothing is paused
struct Watching
{
    std::function<void()> pause;
    std::function<void()> resume;
};
DATAMODELUTILS_API void setWatching( Watching watching );

// Sets xf of teeth that have one in @p transforms, crowns too when configured; with @p sendSignal one TeethXfChanged
// for all of them. Returns teeth whose xf changed
DATAMODELUTILS_API DentalBitset setTeethXf(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalContainer<MR::AffineXf3f>& transforms,
    const bool sendSignal = true );

} // namespace TeethXf
