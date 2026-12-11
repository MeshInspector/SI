#pragma once

// The PDF report is a developer tool of the Windows build, where MeshLib brings libharu; other builds have none
#ifdef _WIN32

#include "../exports.h"

namespace CaseSummaryPdf
{

SMILEINSPECTORPLUGINS_API std::filesystem::path getSummaryPdfFileNameWithExtension();
SMILEINSPECTORPLUGINS_API void pdf(
    const std::filesystem::path& savePath, const std::vector<std::filesystem::path>* downloadedFiles = nullptr );

} // namespace CaseSummaryPdf

#endif // _WIN32
