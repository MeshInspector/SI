#pragma once
#include "exports.h"

#include "DataModelUtils/LibrariesTeethManager.h"

namespace HelpersUI
{

SMILEINSPECTORPLUGINS_API bool drawLibrarySelector(
    int& index, const std::vector<Libraries::LibrariesTeeth::LibraryFileInfo>& availableLibraries );

}
