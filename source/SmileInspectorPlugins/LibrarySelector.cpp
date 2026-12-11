#include "LibrarySelector.h"

#include "SmileInspectorCommonPlugins/SIUIElements.h"
#include "SmileInspectorCommonPlugins/UIUtils.h"

namespace HelpersUI
{

// if index <0 it will be replaces to defaul library
bool drawLibrarySelector(
    int& index, const std::vector<Libraries::LibrariesTeeth::LibraryFileInfo>& availableLibraries )
{
    std::vector<std::string> availableLibrariesNames;
    for ( const auto& fileInfo : availableLibraries )
        availableLibrariesNames.push_back( fileInfo.name );

    if ( SI::UI::combo( "Select library", &index, availableLibrariesNames ) )
    {
        return true;
    };
    ImGuiHelpers::setEnabledTooltipIfHovered( "Choose a tooth library to match with the segmented crowns." );

    return false;
}

} // namespace HelpersUI
