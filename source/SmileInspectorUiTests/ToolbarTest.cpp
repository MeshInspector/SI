#include "SiUiTest.h"

#include "DataModel/CaseObjects.h"

#include "MRViewer/MRViewer.h"
#include "MRViewer/MRViewport.h"

#include <array>
#include <cmath>

// The tools of the toolbar over an open case: each one does what it is for, and the ones that are a dialog open and
// close.

namespace SmileInspectorUiTests
{

namespace
{

constexpr auto cInitialCase = "1_Initial.zip";

UiPath toolbar( const std::string& name )
{
    return { "Toolbar", name };
}

// Whether each jaw of the first setup is shown in the current viewport, upper then lower: the jaw tools may hide it
// there alone (VisibilityWidget.manageVisibilityOnlyInCurrentViewport). Main thread only.
std::array<bool, 2> jawsVisible()
{
    std::array<bool, 2> visible{};
    const auto& theCase = DataModel::Case::instance();
    if ( !theCase.hasJawPairs() )
        return visible;
    const auto viewport = MR::getViewerInstance().viewport().id;
    for ( const auto jawType : { JawType::Upper, JawType::Lower } )
        if ( const auto jaw = DataModel::getJaw( theCase.getJawPair( 0 ), jawType ) )
            visible[int( jawType )] = jaw->isVisible( viewport );
    return visible;
}

// The rotation of the camera of the first viewport. Main thread only.
MR::Quaternionf cameraRotation()
{
    return MR::getViewerInstance().viewport().getParameters().cameraTrackballAngle;
}

bool sameRotation( const MR::Quaternionf& a, const MR::Quaternionf& b )
{
    // q and -q are the same rotation
    return std::abs( std::abs( MR::dot( a, b ) ) - 1.f ) < 1e-4f;
}

} // namespace

class Toolbar : public SiUiTest
{
protected:
    template <typename T>
    T onGui( std::function<T()> read )
    {
        T value{};
        runOnGui( [&] { value = read(); } );
        return value;
    }

    // Presses the tool of a dialog, which must open, and then again, which must close it.
    void openAndClose( const std::string& tool, const UiPath& dialog, const std::vector<UiPath>& pressesInside = {} )
    {
        ASSERT_TRUE( press( toolbar( tool ) ) );
        ASSERT_TRUE( waitForEntry( dialog ) );
        for ( const auto& path : pressesInside )
            ASSERT_TRUE( press( path ) );
        ASSERT_TRUE( press( toolbar( tool ) ) );
        ASSERT_TRUE( waitForEntryGone( dialog ) );
    }
};

TEST_F( Toolbar, ToolsOverAnOpenCase )
{
    const auto source = testCasesDir() / cInitialCase;
    ASSERT_TRUE( std::filesystem::is_regular_file( source ) ) << PathUtils::pathToString( source ) << " is not there";
    ASSERT_TRUE( openCaseLocal( source ) );
    ASSERT_TRUE( waitForEntry( { "Toolbar" } ) );

    // a jaw tool changes what is shown, and the second press takes it back
    using JawsShown = std::array<bool, 2>; // a name of its own: the comma of the template breaks the gtest macros
    const auto shown = onGui<JawsShown>( jawsVisible );
    for ( const auto& tool : { "Lower Jaw", "Upper Jaw" } )
    {
        ASSERT_TRUE( press( toolbar( tool ) ) );
        EXPECT_NE( onGui<JawsShown>( jawsVisible ), shown ) << tool << " changed nothing that is shown";
        ASSERT_TRUE( press( toolbar( tool ) ) );
        EXPECT_EQ( onGui<JawsShown>( jawsVisible ), shown ) << tool << " pressed again did not take it back";
    }

    // each view turns the camera to a side of its own; the turn may be animated, so it is waited for
    ASSERT_TRUE( press( toolbar( "Fit To Screen" ) ) );
    std::vector<std::pair<std::string, MR::Quaternionf>> views;
    for ( const auto& view : { "Back", "Top", "Left", "Front", "Right", "Bottom", "ChinUp" } )
    {
        const auto before = onGui<MR::Quaternionf>( cameraRotation );
        ASSERT_TRUE( press( toolbar( view ) ) );
        EXPECT_TRUE( waitUntil(
            [before] { return !sameRotation( cameraRotation(), before ); }, std::string( view ) + " turns the camera",
            std::chrono::seconds( 3 ) ) );
        skipFrames( 30 ); // the end of the turn
        const auto rotation = onGui<MR::Quaternionf>( cameraRotation );
        for ( const auto& [other, otherRotation] : views )
            EXPECT_FALSE( sameRotation( rotation, otherRotation ) ) << view << " looks from where " << other << " does";
        views.emplace_back( view, rotation );
    }

    ASSERT_TRUE( press( toolbar( "Experimental Compass plugin" ) ) );
    ASSERT_TRUE( press( toolbar( "Experimental Compass plugin" ) ) );

    openAndClose(
        "SI Object Section", { "SI Object Section" },
        { { "SI Object Section", "##Import Plane" },
          { "SI Object Section", "##Plane XY" },
          { "SI Object Section", "##Plane XZ" },
          { "SI Object Section", "##Plane YZ" } } );
    ASSERT_FALSE( HasFatalFailure() );

    std::vector<UiPath> sculpting;
    for ( const auto& name :
          { "##Add##SculptingPlugin", "##Free Form##SculptingPlugin", "##Patch##SculptingPlugin",
            "##Remove##SculptingPlugin", "##Smooth##SculptingPlugin", "High##SculptingPlugin",
            "Medium##SculptingPlugin", "Small##SculptingPlugin", "C1##SculptingPlugin", "Save##SculptingPlugin",
            "C2##SculptingPlugin", "Cancel##SculptingPlugin" } )
        sculpting.push_back( { "Sculpting Tools", name } );
    openAndClose( "Sculpting Tools", { "Sculpting Tools" }, sculpting );
    ASSERT_FALSE( HasFatalFailure() );

    // Select Area: the tool itself, a dialog named Cleanup
    ASSERT_TRUE( press( toolbar( "Select Area" ) ) );
    ASSERT_TRUE( waitForEntry( { "Cleanup" } ) );
    for ( const auto& name :
          { "##Brush##CleanupWidget", "##Lasso##CleanupWidget", "##Pick##CleanupWidget", "##Polygon##CleanupWidget",
            "##Rect##CleanupWidget", "##Reversed Brush##CleanupWidget", "##Inverse Selection##CleanupWidget",
            "##Inverse Selection##CleanupWidget", "##Delete Selection##CleanupWidget", "##Fill Holes##CleanupWidget" } )
        ASSERT_TRUE( press( { "Cleanup", name } ) );

    // the layouts of the viewports
    const auto viewports = []
    {
        return int( MR::getViewerInstance().getViewports().size() );
    };
    for ( const auto& [layout, count] :
          { std::pair{ "Quad Viewports", 4 }, std::pair{ "Vertical Viewports", 2 },
            std::pair{ "Single Viewport", 1 } } )
    {
        ASSERT_TRUE( press( toolbar( layout ) ) );
        EXPECT_EQ( onGui<int>( viewports ), count ) << "the viewports after " << layout;
    }

    ASSERT_TRUE( press( toolbar( "SmileInspector Viewer settings" ) ) );
}

} // namespace SmileInspectorUiTests
