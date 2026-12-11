#pragma once
#include "exports.h"

namespace MetadataExtractor
{
DATAMODELUTILS_API MR::Expected<DataModel::CaseMetadata> extract(
    const std::filesystem::path&, const char* password = nullptr );
}
