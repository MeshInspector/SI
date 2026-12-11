#pragma once
#include "exports.h"

#include <filesystem>

namespace CaseSummaryJson
{
// The id the summary files are named by: the cloud case id, or the case name of a local case
DATAMODELUTILS_API const std::string& getSummaryCaseId();
DATAMODELUTILS_API std::filesystem::path getSummaryJsonFileNameWithExtension();
DATAMODELUTILS_API bool saveJsonIfApplicable( const std::filesystem::path& filePath, bool* jsonFileSaved = nullptr );
} // namespace CaseSummaryJson
