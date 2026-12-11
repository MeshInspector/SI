#pragma once

#include "CaseManagementFiles.h"

#include <vector>

// What the parts of CaseManagement share inside DataModelUtils; not exported, and no header outside includes it
namespace CaseManagement
{

// The manifest a new case starts with, listing these files; the case keeps it by setManifestJson
Json::Value createManifestJson( const std::vector<ManifestFileDesc>& filesDesc );

} // namespace CaseManagement
