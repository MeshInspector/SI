#include "SiUiTest.h"

#include "SmileInspectorPlugins/SaveCasePlugin.h"

#include "SmileInspectorCommonPlugins/CaseManagementWithProgress.h"
#include "SmileInspectorCommonPlugins/PluginsManager.h"

#include "DataModelUtils/CaseManagement.h"

#include "MRViewer/MRProgressBar.h"
#include "MRViewer/MRUITestEngineControl.h"

#include <imgui.h>

#include <atomic>
#include <cstdlib>
#include <memory>
#include <optional>
#include <thread>

namespace SmileInspectorUiTests
{

namespace Control = MR::UI::TestEngine::Control;

namespace
{

constexpr auto cPollInterval = std::chrono::milliseconds( 100 );

UiPath parentOf( const UiPath& path )
{
    return path.empty() ? path : UiPath( path.begin(), path.end() - 1 );
}

// Main thread only. Looks the name up in the parent group, so it answers for a button as well as for a group.
bool entryExists( const UiPath& path )
{
    if ( path.empty() )
        return true;
    const auto entries = Control::listEntries( parentOf( path ) );
    if ( !entries )
        return false;
    for ( const auto& entry : *entries )
        if ( entry.name == path.back() )
            return true;
    return false;
}

// Main thread only. The status of an entry of the root that a modal dialog blocks - "disabled: blocked by modal
// '<name>'" - or empty when nothing is blocked.
std::string findBlocked()
{
    const auto entries = Control::listEntries( {} );
    if ( !entries )
        return {};
    for ( const auto& entry : *entries )
        if ( entry.status.find( "blocked by modal" ) != std::string::npos )
            return entry.status;
    return {};
}

} // namespace

::testing::AssertionResult SiUiTest::press( const UiPath& path, std::chrono::milliseconds timeout )
{
    const auto pathString = Control::pathToString( path );
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    for ( ;; )
    {
        MR::Expected<std::string> status;
        int framesAfterInput = 0;
        runOnGui(
            [&]
            {
                status = Control::pressButton( path );
                framesAfterInput = MR::getViewerInstance().forceRedrawMinimumIncrementAfterEvents;
            } );
        if ( !status )
            return ::testing::AssertionFailure() << "press " << pathString << ": " << status.error()
                                                 << "; the group holds: " << describeGroup( parentOf( path ) );
        if ( status->empty() )
        {
            Logs::info( "UI test: pressed {}", pathString );
            skipFrames( framesAfterInput );
            return ::testing::AssertionSuccess();
        }
        if ( std::chrono::steady_clock::now() >= deadline )
            return ::testing::AssertionFailure() << "press " << pathString << ": the button stayed " << *status;
        std::this_thread::sleep_for( cPollInterval );
    }
}

namespace
{

// The write of both overloads: `shown` is the value as the messages and the log give it.
template <typename T>
::testing::AssertionResult writeRetrying(
    const UiPath& path, const T& value, const std::string& shown, std::chrono::milliseconds timeout )
{
    const auto pathString = Control::pathToString( path );
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    for ( ;; )
    {
        MR::Expected<std::string> status;
        int framesAfterInput = 0;
        runOnGui(
            [&]
            {
                status = Control::writeValue( path, value );
                framesAfterInput = MR::getViewerInstance().forceRedrawMinimumIncrementAfterEvents;
            } );
        if ( !status )
            return ::testing::AssertionFailure()
                << "write " << shown << " into " << pathString << ": " << status.error();
        if ( status->empty() )
        {
            Logs::info( "UI test: wrote {} into {}", shown, pathString );
            skipFrames( framesAfterInput );
            return ::testing::AssertionSuccess();
        }
        if ( std::chrono::steady_clock::now() >= deadline )
            return ::testing::AssertionFailure() << "write into " << pathString << ": the widget stayed " << *status;
        std::this_thread::sleep_for( cPollInterval );
    }
}

} // namespace

::testing::AssertionResult SiUiTest::write(
    const UiPath& path, const std::string& value, std::chrono::milliseconds timeout )
{
    return writeRetrying( path, value, "\"" + value + "\"", timeout );
}

::testing::AssertionResult SiUiTest::write( const UiPath& path, std::int64_t value, std::chrono::milliseconds timeout )
{
    return writeRetrying( path, value, std::to_string( value ), timeout );
}

::testing::AssertionResult SiUiTest::waitForEntry( const UiPath& path, std::chrono::milliseconds timeout )
{
    if ( waitOnGui( [&path] { return entryExists( path ); }, timeout ) )
        return ::testing::AssertionSuccess();
    return ::testing::AssertionFailure() << Control::pathToString( path ) << " did not appear in " << timeout.count()
                                         << " ms; the group holds: " << describeGroup( parentOf( path ) );
}

::testing::AssertionResult SiUiTest::waitForEntryGone( const UiPath& path, std::chrono::milliseconds timeout )
{
    if ( waitOnGui( [&path] { return !entryExists( path ); }, timeout ) )
        return ::testing::AssertionSuccess();
    return ::testing::AssertionFailure() << Control::pathToString( path ) << " is still there after " << timeout.count()
                                         << " ms";
}

::testing::AssertionResult SiUiTest::waitUntil(
    std::function<bool()> condition, const std::string& what, std::chrono::milliseconds timeout )
{
    if ( waitOnGui( std::move( condition ), timeout ) )
        return ::testing::AssertionSuccess();
    return ::testing::AssertionFailure() << "not true after " << timeout.count() << " ms: " << what;
}

::testing::AssertionResult SiUiTest::waitForProgressBar( std::chrono::milliseconds timeout )
{
    skipFrames( 10 );
    if ( waitOnGui( [] { return !MR::ProgressBar::isOrdered(); }, timeout ) )
        return ::testing::AssertionSuccess();
    return ::testing::AssertionFailure() << "the progress bar is still up after " << timeout.count() << " ms";
}

std::string SiUiTest::describeGroup( const UiPath& path )
{
    std::string names;
    runOnGui(
        [&names, &path]
        {
            const auto entries = Control::listEntries( path );
            if ( !entries )
            {
                names = "<no such group: " + entries.error() + ">";
                return;
            }
            for ( const auto& entry : *entries )
                names += ( names.empty() ? "" : ", " ) + entry.name;
        } );
    return names.empty() ? "<nothing>" : names;
}

::testing::AssertionResult SiUiTest::openCaseLocal(
    const std::filesystem::path& path, std::chrono::milliseconds timeout )
{
    // Both callbacks run on the main thread, and the result is read there too (waitOnGui), so it needs no lock.
    auto opened = std::make_shared<std::optional<MR::Expected<void>>>();
    runOnGui(
        [&path, opened]
        {
            CaseManagement::openCaseLocalWithProgress(
                path, [opened] { *opened = MR::Expected<void>{}; },
                [opened]( const std::string& error ) { *opened = MR::unexpected( error ); } );
        } );
    if ( !waitOnGui( [opened] { return opened->has_value(); }, timeout ) )
        return ::testing::AssertionFailure()
            << "opening " << PathUtils::pathToString( path ) << " gave no result in " << timeout.count() << " ms";
    if ( !**opened )
        return ::testing::AssertionFailure()
            << "opening " << PathUtils::pathToString( path ) << " failed: " << ( *opened )->error();
    // the success callback can come before the post-processing of the case is over
    if ( !waitOnGui( [] { return !MR::ProgressBar::isOrdered(); }, timeout ) )
        return ::testing::AssertionFailure()
            << "the progress bar of opening is still there after " << timeout.count() << " ms";
    Logs::info( "UI test: opened {}", PathUtils::pathToString( path ) );
    return ::testing::AssertionSuccess();
}

::testing::AssertionResult SiUiTest::saveCaseAs( const std::filesystem::path& path, std::chrono::milliseconds timeout )
{
    // saveCaseAs calls back only when the save succeeded; a failure is a notification and nothing else. So the wait is
    // for its progress bar to finish, and the callback tells which way it went.
    auto saved = std::make_shared<std::atomic<bool>>( false );
    runOnGui( [&path, saved] { SaveCasePlugin::saveCaseAs( path, [saved] { *saved = true; } ); } );
    if ( !waitOnGui( [] { return !MR::ProgressBar::isOrdered(); }, timeout ) )
        return ::testing::AssertionFailure()
            << "saving " << PathUtils::pathToString( path ) << " did not finish in " << timeout.count() << " ms";
    if ( !*saved )
        return ::testing::AssertionFailure()
            << "saving " << PathUtils::pathToString( path ) << " failed - the notification and the log say why";
    std::error_code ec;
    if ( !std::filesystem::is_regular_file( path, ec ) )
        return ::testing::AssertionFailure()
            << "the save reported success, but " << PathUtils::pathToString( path ) << " is not there";
    Logs::info( "UI test: saved {}", PathUtils::pathToString( path ) );
    return ::testing::AssertionSuccess();
}

::testing::AssertionResult SiUiTest::closeCase( std::chrono::milliseconds timeout )
{
    // As CloseCasePlugin::close_ does it: the plugins first, or a dialog left open draws a closed case and crashes.
    // Without asking: the test closes without saving, and has nobody to answer a dialog of a plugin.
    runOnGui(
        []
        {
            if ( !DataModel::isCaseOpened() )
                return;
            PluginsManager::disableAllPlugins(
                [] { CaseManagement::closeCase(); }, PluginsManager::getPluginsNotDisabledWhenClosingCase(),
                /*forceDisableWithoutModalDialogs=*/true );
        } );
    if ( waitOnGui( [] { return !DataModel::isCaseOpened(); }, timeout ) )
        return ::testing::AssertionSuccess();
    return ::testing::AssertionFailure() << "the case is still open after " << timeout.count() << " ms";
}

std::filesystem::path SiUiTest::testCasesDir()
{
    if ( const char* dir = std::getenv( "SI_UI_TEST_CASES" ) )
        return PathUtils::stringToPath( dir );
    return Utils::Platform::exeDir() / ".." / ".." / "test_suite" / "cases";
}

void SiUiTest::TearDown()
{
    // an operation the test left running ends first: its progress bar is a modal as well, and not one to answer
    EXPECT_TRUE( waitForProgressBar() );
    EXPECT_TRUE( closeCase() );

    const auto blocked = blockedStatus();
    if ( blocked.empty() )
        return;
    ADD_FAILURE() << "the test left the UI " << blocked;
    // Closed so the tests after this one start from a usable UI. Closing one can bring up another - after "Unable to
    // Open Case" the Open Case dialog comes back - so it goes on for a few.
    for ( int i = 0; i < 3; ++i )
    {
        const auto still = blockedStatus();
        if ( still.empty() || !dismissModal_( still ) )
            break;
    }
    const auto left = blockedStatus();
    EXPECT_TRUE( left.empty() ) << "closing what the test left did not free the UI: it is still " << left;
}

std::string SiUiTest::blockedStatus()
{
    std::string blocked;
    runOnGui( [&blocked] { blocked = findBlocked(); } );
    return blocked;
}

bool SiUiTest::dismissModal_( const std::string& blocked )
{
    const auto open = blocked.find( '\'' );
    const auto close = blocked.rfind( '\'' );
    const std::string modal =
        open != std::string::npos && close > open ? blocked.substr( open + 1, close - open - 1 ) : std::string();
    // its Cancel would cancel the operation, and a progress bar still up after the wait in TearDown is a hang
    if ( modal.empty() || modal.find( "ProgressBar" ) != std::string::npos )
        return false;

    // The buttons of our modal dialogs are not in a group of the dialog - the Ok of an error is an entry of the root -
    // so both places are looked at. A dialog with none of them, such as Open Case, closes on Escape.
    std::optional<UiPath> answer;
    runOnGui(
        [&answer, &modal]
        {
            for ( const char* name : { "Ok", "Cancel", "Close" } )
                for ( const UiPath& path : { UiPath{ modal, name }, UiPath{ name } } )
                    if ( !answer && entryExists( path ) )
                        answer = path;
        } );
    if ( answer )
    {
        if ( !press( *answer ) )
            return false;
    }
    else
    {
        Logs::info( "UI test: pressing Escape on {}", modal );
        runOnGui( [] { ImGui::GetIO().AddKeyEvent( ImGuiKey_Escape, true ); } );
        skipFrames( 2 );
        runOnGui( [] { ImGui::GetIO().AddKeyEvent( ImGuiKey_Escape, false ); } );
        skipFrames( 2 );
    }
    // closed once the UI is free, or blocked by another one
    return waitOnGui( [&blocked] { return findBlocked() != blocked; }, std::chrono::seconds( 10 ) );
}

} // namespace SmileInspectorUiTests
