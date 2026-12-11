#include "SiUiTest.h"

#include "SmileInspectorCommonPlugins/PluginsManager.h"

#include "MRViewer/MRRibbonMenuItem.h"
#include "MRViewer/MRUITestEngineControl.h"

#include <optional>

// Every button of the analysis panel over an open case turns its tool on, and pressed again off; the buttons that
// expand show their group of tools and hide it again.

namespace SmileInspectorUiTests
{

namespace
{

constexpr auto cMatchedCase = "4_Matched.zip";
const std::string cPanel = "ISpacedButtonsWidget##SmileInspectorAnalysisPanelWidget";

// Whether the ribbon item of that name is on; empty when there is no such item. Main thread only.
std::optional<bool> itemActive( const std::string& name )
{
    if ( const auto item = PluginsManager::getPluginByName( name ) )
        return item->isActive();
    return {};
}

} // namespace

class AnalysisPanel : public SiUiTest
{
protected:
    std::optional<bool> active( const std::string& name )
    {
        std::optional<bool> result;
        runOnGui( [&] { result = itemActive( name ); } );
        return result;
    }

    // Presses the button at `path` twice: the item `name` behind it turns over, and back.
    void toggleTwice( const UiPath& path, const std::string& name )
    {
        const auto before = active( name );
        ASSERT_TRUE( before ) << "no ribbon item " << name << " behind "
                              << MR::UI::TestEngine::Control::pathToString( path );
        ASSERT_TRUE( press( path ) );
        EXPECT_TRUE( waitUntil(
            [name, was = *before] { return itemActive( name ) == !was; }, name + " turns over",
            std::chrono::seconds( 3 ) ) );
        ASSERT_TRUE( press( path ) );
        EXPECT_TRUE( waitUntil(
            [name, was = *before] { return itemActive( name ) == was; }, name + " turns back",
            std::chrono::seconds( 3 ) ) );
    }

    // A button of the panel that expands into a group of tools: the group shows, each tool turns over and back, and
    // the button pressed again hides the group.
    void expand( const std::string& button, const std::string& group, const std::vector<std::string>& tools )
    {
        ASSERT_TRUE( press( { cPanel, button } ) );
        ASSERT_TRUE( waitForEntry( { group } ) );
        for ( const auto& tool : tools )
        {
            toggleTwice( { group, tool }, tool );
            if ( HasFatalFailure() )
                return;
        }
        ASSERT_TRUE( press( { cPanel, button } ) );
        ASSERT_TRUE( waitForEntryGone( { group } ) );
    }
};

TEST_F( AnalysisPanel, EveryButtonOnAndOff )
{
    const auto source = testCasesDir() / cMatchedCase;
    ASSERT_TRUE( std::filesystem::is_regular_file( source ) ) << PathUtils::pathToString( source ) << " is not there";
    ASSERT_TRUE( openCaseLocal( source ) );
    ASSERT_TRUE( waitForEntry( { cPanel } ) );

    expand(
        "Visibility", "ISegmentedButtonsWidgetVisibility Grid",
        { "Upper Jaw", "Lower Jaw", "Upper Jaw Scan", "Lower Jaw Scan", "Upper Gingiva Scan", "Lower Gingiva Scan",
          "Upper Gingiva", "Lower Gingiva", "Upper Crowns", "Lower Crowns", "Upper Teeth", "Lower Teeth", "Upper Arch",
          "Lower Arch", "Individual Crowns", "Individual Teeth" } );
    ASSERT_FALSE( HasFatalFailure() );
    expand(
        "Grid Tools", "ISegmentedButtonsWidgetGrid Tools Expand",
        { "Grid", "Guidelines", "Measure Feature Distance" } );
    ASSERT_FALSE( HasFatalFailure() );
    expand(
        "Midplane Tools", "ISegmentedButtonsWidgetMidplane Tools Expand", { "Show Midplane", "Show Midplane Axes" } );
    ASSERT_FALSE( HasFatalFailure() );

    for ( const auto& tool :
          { "Occlusogram", "Movement Colors", "IP Contacts", "IPR Values", "Teeth Numeration", "Ghost Teeth" } )
    {
        toggleTwice( { cPanel, tool }, tool );
        ASSERT_FALSE( HasFatalFailure() );
    }

    expand(
        "Diagnostics", "ISegmentedButtonsWidgetDiagnostics Expand",
        { "Alveolar Discrepancy", "Anatomical Basis", "Bite Classification", "Bolton Analysis", "Overbite Overjet" } );
    ASSERT_FALSE( HasFatalFailure() );

    // the comments live in the CMS, so a case opened from a file has none: the button is drawn disabled
    std::string commentsStatus;
    runOnGui(
        [&commentsStatus]
        {
            if ( const auto entries = MR::UI::TestEngine::Control::listEntries( { cPanel } ) )
                for ( const auto& entry : *entries )
                    if ( entry.name == "Case Comments" )
                        commentsStatus = entry.status;
        } );
    EXPECT_NE( commentsStatus.find( "disabled" ), std::string::npos )
        << "Case Comments over a case opened from a file is \"" << commentsStatus << "\", not disabled";

    // the buttons of the header
    toggleTwice( { "Case info" }, "Case info" );
    ASSERT_FALSE( HasFatalFailure() );
    ASSERT_TRUE( press( { "About Smile Inspector" } ) );
    ASSERT_TRUE( waitForEntry( { "About", "Close" } ) );
    ASSERT_TRUE( press( { "About", "Close" } ) );
    ASSERT_TRUE( waitForEntryGone( { "About" } ) );
    ASSERT_TRUE( press( { "Shortcuts" } ) );
    ASSERT_TRUE( waitForEntry( { "Close" } ) );
    ASSERT_TRUE( press( { "Close" } ) );
}

} // namespace SmileInspectorUiTests
