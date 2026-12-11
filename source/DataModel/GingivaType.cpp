#include "GingivaType.h"

#include "Settings/global_config.h"
#include "Utils/CaseType.h"

std::optional<DataModel::GingivaType> DataModel::getGingivaTypeByCaseType( Utils::CaseType caseType )
{
    const auto& gingivaByCase =
        MLHelpers::getConfig<std::map<Utils::CaseType, DataModel::GingivaType>, "technical.Gingiva.GingivaTypes">();
    auto it = gingivaByCase.find( caseType );
    if ( it != gingivaByCase.end() )
    {
        return it->second;
    }
    return std::nullopt;
}

DataModel::GingivaType DataModel::getDefaultGingivaType( Utils::CaseType caseType )
{
    const std::optional<GingivaType> caseGingivaType = getGingivaTypeByCaseType( caseType );
    if ( caseGingivaType && *caseGingivaType != GingivaType::FakeGingiva &&
         *caseGingivaType != GingivaType::RealGingiva )
        return *caseGingivaType;
    const auto defaultGingivaType =
        MLHelpers::getConfig<DataModel::GingivaType, "technical.Gingiva.DefaultGingivaType">();
    // a new jaw has no real gingiva built yet, and a jaw is switched to it only once it is
    return defaultGingivaType == GingivaType::RealGingiva ? GingivaType::FakeGingiva : defaultGingivaType;
}
