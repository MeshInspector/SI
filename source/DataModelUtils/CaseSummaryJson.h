#pragma once
#include "exports.h"

#include <json/value.h>

#include <filesystem>

namespace CaseSummaryJson
{
enum class PersonalFields
{
    Included,
    Omitted, // without the names of the patient and the doctor and the comments of the doctor
};

// Summary of open case as its json file holds it; null without case open
DATAMODELUTILS_API Json::Value buildSummaryJson( const PersonalFields personalFields );

// The id the summary files are named by: the cloud case id, or the case name of a local case
DATAMODELUTILS_API const std::string& getSummaryCaseId();
DATAMODELUTILS_API std::filesystem::path getSummaryJsonFileNameWithExtension();
DATAMODELUTILS_API bool saveJsonIfApplicable( const std::filesystem::path& filePath, bool* jsonFileSaved = nullptr );
} // namespace CaseSummaryJson
