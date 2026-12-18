#pragma once

#include "../exports.h"

#include "MRMesh/MRExpected.h"

#include <functional>
#include <string>
#include <vector>

// AI Final Position models the service of FinalPosApi offers: their list and lookup by name, without UI
namespace FinalPosAiModels
{

struct ModelInfo
{
    std::string modelId;
    std::string name;
    std::string description;
    bool deprecated = false;
    bool isDefault = false;
};

using Models = MR::Expected<std::vector<ModelInfo>>;

// Fetches list of models; @p onDone gets it on main thread. Error is in English and already logged
DATAMODELUTILS_API void fetchModels( std::function<void( const Models& models )> onDone );

// Id of model whose name is @p modelName: @p onResolved on unique match, else @p onError with names available
DATAMODELUTILS_API void resolveModelByName(
    const std::string& modelName, std::function<void( const std::string& modelId )> onResolved,
    std::function<void( const std::string& error )> onError );

} // namespace FinalPosAiModels
