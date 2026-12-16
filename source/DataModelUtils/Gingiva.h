#pragma once
#include "exports.h"

#include "DentalGeometry/GingivaData.h"

#include "DataModel/GingivaType.h"

#include <functional>
#include <optional>
#include <vector>

namespace DataModel
{
class DentalMeshObject;
} // namespace DataModel

namespace Threading
{
class MainThread;
} // namespace Threading

namespace Gingiva
{

// How a gingiva looks once its geometry is set: material, colour map. @p uvColorMap empty - not coloured
using Look =
    std::function<void( DataModel::DentalMeshObject& gingiva, MR::Vector<MR::UVCoord, MR::VertId> uvColorMap )>;
// Set by what draws the scene - SmileInspectorBasicUtils, as it is loaded; without one a gingiva gets its geometry and
// colour map only
DATAMODELUTILS_API void setLook( Look look );

// The gingiva of @p type of the jaw around its teeth presented on the active stage, where they stand; Gingiva::apply
// puts it on its object. Reads the active stage and sets the fake gingiva's margins when they are empty: a worker calls
// it only while the main thread leaves the gingiva alone
DATAMODELUTILS_API MR::Expected<GingivaData> generate(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType, const DataModel::GingivaType type,
    const DataModel::ExactToothType toothType, const std::optional<ColorGumParams>& colorGumParams );

// Puts what was built on its object, with the look; main thread only
DATAMODELUTILS_API void apply( GingivaData& gingivaData );
DATAMODELUTILS_API void apply( std::vector<GingivaData>& gingivaDatas );
// At once on the main thread, from a worker through @p mainThread
DATAMODELUTILS_API void applyOnMainThread(
    std::vector<GingivaData> gingivaDatas, const Threading::MainThread& mainThread );

} // namespace Gingiva
