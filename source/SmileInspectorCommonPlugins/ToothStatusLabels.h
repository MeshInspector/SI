#pragma once
#include "exports.h"

#include "DataModel/ToothChart.h"

#include <optional>
#include <string>

// The user-visible names of a tooth status. They live here rather than beside the status itself: the model
// has no reader for them, every caller is a plugin, and translating in DataModel would tie it to MRViewer.
namespace ToothStatusLabels
{

// Name shown for the status; for a tooth extracted on a stage the stage number is part of the name.
COREPLUGINS_API std::string name( const ToothChartStatus status, const std::optional<int> extractionStage = {} );

} // namespace ToothStatusLabels
