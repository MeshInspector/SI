#pragma once
#include "exports.h"

#include "Utils/CaseType.h"

#include <optional>

namespace DataModel
{

enum class GingivaType
{
    FixedTrimLineGingiva,
    FakeGingiva,
    RealGingiva
};

// The gingiva model a viewer's preview keeps of a jaw; AsSet keeps both and the jaw's own type.
enum class PreviewGingiva
{
    AsSet,
    FakeGingiva,
    RealGingiva
};

DATAMODEL_API std::optional<DataModel::GingivaType> getGingivaTypeByCaseType( Utils::CaseType caseType );

// Gingiva type a new jaw gets: the case type's own one, or DefaultGingivaType; never the real one, built later.
DATAMODEL_API GingivaType getDefaultGingivaType( Utils::CaseType caseType );

} // namespace DataModel
