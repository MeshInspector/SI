#pragma once
#include "../exports.h"

namespace CaseSummaryHtml
{

SMILEINSPECTORPLUGINS_API const std::filesystem::path getHtmlFile(
    const std::filesystem::path& savePathFolder, const std::vector<std::filesystem::path>* downloadedFiles = nullptr );

}
