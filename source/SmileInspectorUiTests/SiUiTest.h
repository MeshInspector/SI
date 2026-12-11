#pragma once

#include "GuiThread.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace SmileInspectorUiTests
{

/// A path in the UI test engine tree, e.g. { "About", "Close" }; an empty path is the root.
using UiPath = std::vector<std::string>;

/// Base of every UI test: `class OpenCase : public SiUiTest {};` then `TEST_F( OpenCase, … )`.
/// The test body runs on a worker thread, as a plain sequence of steps; the helpers below do their work on the main
/// thread and wait for it. Each returns an AssertionResult, so `ASSERT_TRUE( press( … ) )` reports why it failed.
class SiUiTest : public ::testing::Test
{
protected:
    /// Presses the button at `path`. A button drawn disabled is retried until `timeout`, which rides out the startup,
    /// when everything reads "Application is not initialized"; a missing path fails at once.
    /// Then it waits the frames the press takes to land.
    ::testing::AssertionResult press(
        const UiPath& path, std::chrono::milliseconds timeout = std::chrono::seconds( 10 ) );

    /// Writes `value` into the widget at `path` - a combo takes the name of an item. Retried while the widget is drawn
    /// disabled, as `press` does; a missing path or a value the widget does not allow fails at once.
    ::testing::AssertionResult write(
        const UiPath& path, const std::string& value, std::chrono::milliseconds timeout = std::chrono::seconds( 10 ) );
    /// The same for a number: a drag, a slider, or a tab - which the test engine takes as a value, 1 to open it.
    ::testing::AssertionResult write(
        const UiPath& path, std::int64_t value, std::chrono::milliseconds timeout = std::chrono::seconds( 10 ) );

    /// Waits for the entry at `path` to appear in, or vanish from, the UI tree.
    ::testing::AssertionResult waitForEntry(
        const UiPath& path, std::chrono::milliseconds timeout = std::chrono::seconds( 10 ) );
    ::testing::AssertionResult waitForEntryGone(
        const UiPath& path, std::chrono::milliseconds timeout = std::chrono::seconds( 10 ) );

    /// Waits until `condition`, evaluated on the main thread, holds; `what` names it in the failure message.
    ::testing::AssertionResult waitUntil(
        std::function<bool()> condition, const std::string& what,
        std::chrono::milliseconds timeout = std::chrono::seconds( 1 ) );

    /// Waits until no progress bar is up: a few frames first, so a progress bar ordered by the last input shows up.
    ::testing::AssertionResult waitForProgressBar( std::chrono::milliseconds timeout = std::chrono::minutes( 2 ) );

    /// Names in the group at `path`, comma-separated, for a message that says what was there instead.
    static std::string describeGroup( const UiPath& path );

    /// Opens a local case file the way File > Open does, and waits until it is open and its progress bar is gone.
    ::testing::AssertionResult openCaseLocal(
        const std::filesystem::path& path, std::chrono::milliseconds timeout = std::chrono::minutes( 2 ) );

    /// Saves the open case into `path` the way Save As does, and waits until the file is written.
    ::testing::AssertionResult saveCaseAs(
        const std::filesystem::path& path, std::chrono::milliseconds timeout = std::chrono::minutes( 2 ) );

    /// Closes the open case without saving it, the way File > Close Case does: the open dialogs are closed first, and a
    /// case of the cloud is unlocked.
    ::testing::AssertionResult closeCase( std::chrono::milliseconds timeout = std::chrono::seconds( 30 ) );

    /// Folder of the test cases: SI_UI_TEST_CASES if set, else test_suite/cases of the checkout the executable was
    /// built in (build/Release_x64/../../test_suite/cases).
    static std::filesystem::path testCasesDir();

    /// Every test has to leave the application usable for the next one: no modal dialog blocking the UI, and no case
    /// left open by a test that failed half-way.
    void TearDown() override;

    /// The status of an entry a modal dialog blocks - "disabled: blocked by modal '<name>'" - or empty if none is.
    static std::string blockedStatus();
private:
    /// Closes the modal that `blocked` - the status of an entry it blocks - names, by its Ok, Cancel or Close, else by
    /// Escape. False when it could not, or the modal stayed.
    bool dismissModal_( const std::string& blocked );
};

} // namespace SmileInspectorUiTests
