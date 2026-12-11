#pragma once
#include "exports.h"

#include "DataModelUtils/AttachmentsCorrectness.h"

namespace DataModel
{
class JawPair;
} // namespace DataModel

namespace AttachmentsProblemsColoring
{

/// Whether problem attachments are highlighted in the scene (technical.Attachments.highlightProblemsInScene).
BASICUTILS_API bool isEnabled();

/// Paints every attachment of `jawPair`: the problem color for attachments in `problems` (both sides of a
/// two-attachment problem), the normal color of its type for the rest. Changes only the color.
BASICUTILS_API void paint(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const std::vector<AttachmentsCorrectness::Problem>& problems );

} // namespace AttachmentsProblemsColoring
