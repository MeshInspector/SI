#include "SiUiTest.h"

#include "DataModel/CaseObjects.h"
#include "DataModel/ToothChart.h"
#include "DataModel/ToothStages.h"

#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <json/value.h>

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <optional>
#include <string_view>

// The tools of Final Position, applied to the jaws of a case, move its teeth to the final positions of a reference
// file, test_suite/cases/ref_fipos/*.json.

namespace SmileInspectorUiTests
{

namespace
{

constexpr auto cFinalPositionCase = "Before_FiPos.zip";
constexpr double cTolerance = 1e-3;

struct Tool
{
    std::string name; // of the test
    std::string reference; // in test_suite/cases/ref_fipos
    std::vector<UiPath> presses; // on each jaw, in order
    std::optional<std::string> specialDesign; // of the Advanced tab, applied on each jaw instead of the presses
    // The jaws the tool is used on, by the buttons of the jaw switch: the Apply of a design is disabled on the jaw it
    // does not shape (presetDesignJaws_) - Class II is for the upper, Class III for the lower.
    std::vector<std::string> jaws = { "##Upper jaw", "##Lower jaw" };
};

std::ostream& operator<<( std::ostream& out, const Tool& tool )
{
    return out << tool.name;
}

const UiPath cDialog = { "Final Position" };

UiPath inDialog( const std::string& name )
{
    return { "Final Position", name };
}

// The final transform of every tooth of the open case that the tooth chart does not call absent, against the
// reference: rotation rows and translation, each number within the tolerance. Main thread only.
std::vector<std::string> compareFinalPositions( const Json::Value& reference )
{
    const auto& theCase = DataModel::Case::instance();
    if ( !theCase.hasJawPairs() )
        return { "the case has no jaw pair" };
    const auto& jawPair = theCase.getJawPair( 0 );
    const auto& toothChart = jawPair->getToothChart();

    std::vector<std::string> errors;
    int compared = 0;
    for ( auto&& entry : DataModel::getTeeth( jawPair ) )
    {
        if ( toothChart.getStatus( entry.id() ) == ToothChartStatus::NotExist )
            continue;
        const int fdi = entry.id().fdi();
        const auto& expected = reference[std::to_string( fdi )];
        if ( !expected.isArray() || expected.size() != 2 )
        {
            errors.push_back( fmt::format( "tooth {} is not in the reference", fdi ) );
            continue;
        }
        ++compared;
        const auto xf = entry.value()->getStages().getFinalXf();
        const MR::Vector3f* rows[] = { &xf.A.x, &xf.A.y, &xf.A.z };
        for ( int r = 0; r < 3; ++r )
            for ( int c = 0; c < 3; ++c )
                if ( const double want = expected[0][r][c].asDouble(), got = ( *rows[r] )[c];
                     std::abs( got - want ) > cTolerance )
                    errors.push_back(
                        fmt::format( "tooth {}: rotation[{}][{}] is {}, the reference {}", fdi, r, c, got, want ) );
        for ( int c = 0; c < 3; ++c )
            if ( const double want = expected[1][c].asDouble(), got = xf.b[c]; std::abs( got - want ) > cTolerance )
                errors.push_back(
                    fmt::format( "tooth {}: translation[{}] is {}, the reference {}", fdi, c, got, want ) );
    }
    if ( compared == 0 )
        errors.push_back( "no tooth of the case was compared" );
    return errors;
}

// With SI_UI_TEST_WRITE_REFERENCES=1 a test writes its reference instead of comparing with it, for a change to the
// final positions that is meant; test_suite/README.md says how to use it.
bool writeReferences()
{
    const char* value = std::getenv( "SI_UI_TEST_WRITE_REFERENCES" );
    return value && std::string_view( value ) == "1";
}

// A number the way the references hold it: the shortest text that reads back the same, with ".0" for a whole one -
// so a reference written anew differs only where a position does.
std::string jsonNumber( float value )
{
    auto text = fmt::format( "{}", double( value ) );
    if ( text.find_first_of( ".en" ) == std::string::npos )
        text += ".0";
    return text;
}

// The final transform of every tooth compareFinalPositions looks at, as the text of a reference file; empty when the
// case has none. Main thread only.
std::string finalPositionsAsReference()
{
    const auto& theCase = DataModel::Case::instance();
    if ( !theCase.hasJawPairs() )
        return {};
    const auto& jawPair = theCase.getJawPair( 0 );
    const auto& toothChart = jawPair->getToothChart();

    const auto vector = []( const MR::Vector3f& v )
    {
        return fmt::format( "[{}, {}, {}]", jsonNumber( v.x ), jsonNumber( v.y ), jsonNumber( v.z ) );
    };
    std::map<int, std::string> byNumber; // the references list the teeth in the order of their numbers
    for ( auto&& entry : DataModel::getTeeth( jawPair ) )
    {
        if ( toothChart.getStatus( entry.id() ) == ToothChartStatus::NotExist )
            continue;
        const auto xf = entry.value()->getStages().getFinalXf();
        byNumber[entry.id().fdi()] =
            fmt::format( "[[{}, {}, {}], {}]", vector( xf.A.x ), vector( xf.A.y ), vector( xf.A.z ), vector( xf.b ) );
    }

    std::string text;
    for ( const auto& [fdi, xf] : byNumber )
        text += fmt::format( "{}\"{}\": {}", text.empty() ? "{" : ", ", fdi, xf );
    return text.empty() ? text : text + "}";
}

} // namespace

class FinalPosition : public SiUiTest, public ::testing::WithParamInterface<Tool>
{};

TEST_P( FinalPosition, MatchesTheReference )
{
    const auto& tool = GetParam();
    const auto source = testCasesDir() / cFinalPositionCase;
    ASSERT_TRUE( std::filesystem::is_regular_file( source ) ) << PathUtils::pathToString( source ) << " is not there";
    const auto referenceFile = testCasesDir() / "ref_fipos" / tool.reference;
    const bool writing = writeReferences();
    const auto reference =
        writing ? MR::Expected<Json::Value>( Json::Value{} ) : MR::deserializeJsonValue( referenceFile );
    ASSERT_TRUE( reference ) << "cannot read " << PathUtils::pathToString( referenceFile ) << ": " << reference.error();

    const MR::UniqueTemporaryFolder temp;
    ASSERT_TRUE( temp ) << "no temporary folder";
    const auto savedCase = temp / cFinalPositionCase;

    ASSERT_TRUE( openCaseLocal( source ) );
    // the dialog outlives the case: one a failed test left open is still open, and the ribbon button would close it
    if ( !waitForEntry( cDialog, std::chrono::milliseconds( 0 ) ) )
        ASSERT_TRUE( press( { "Ribbon", "Final Position" } ) );
    ASSERT_TRUE( waitForEntry( cDialog ) );

    if ( tool.specialDesign )
    {
        // a tab is a value of the test engine, not a button, and what it holds is there once it has been drawn
        ASSERT_TRUE( write( inDialog( "Advanced" ), std::int64_t( 1 ) ) );
        ASSERT_TRUE( waitForEntry( inDialog( "Apply##FinalPosPlugin" ) ) );
    }

    for ( const auto& jaw : tool.jaws )
    {
        ASSERT_TRUE( press( inDialog( jaw ) ) );
        if ( tool.specialDesign )
        {
            ASSERT_TRUE( write( inDialog( "Special design##FinalPosPlugin" ), *tool.specialDesign ) );
            ASSERT_TRUE( press( inDialog( "Apply##FinalPosPlugin" ) ) );
        }
        for ( const auto& path : tool.presses )
            ASSERT_TRUE( press( path ) );
        ASSERT_TRUE( waitForProgressBar() );
    }
    ASSERT_TRUE( press( { "Ribbon", "Final Position" } ) );

    // what is compared is the saved case, opened again
    ASSERT_TRUE( saveCaseAs( savedCase ) );
    ASSERT_TRUE( closeCase() );
    ASSERT_TRUE( openCaseLocal( savedCase ) );
    if ( writing )
    {
        std::string text;
        runOnGui( [&] { text = finalPositionsAsReference(); } );
        ASSERT_FALSE( text.empty() ) << "the case has no tooth to write";
        std::ofstream file( referenceFile, std::ios::binary );
        file << text;
        file.close();
        ASSERT_FALSE( file.fail() ) << "cannot write " << PathUtils::pathToString( referenceFile );
        std::printf( "Wrote the reference %s\n", PathUtils::pathToString( referenceFile ).c_str() );
        return;
    }
    std::vector<std::string> errors;
    runOnGui( [&] { errors = compareFinalPositions( *reference ); } );
    for ( const auto& error : errors )
        ADD_FAILURE() << error;
}

INSTANTIATE_TEST_SUITE_P(
    Tools, FinalPosition,
    ::testing::Values(
        Tool{ "Redistribute", "redistr.json", { inDialog( "##Redistribute##FinalPosPlugin" ) } },
        Tool{ "ArchAlignRotations", "rotate.json", { inDialog( "##Arch" ), inDialog( "##Align rotations" ) } },
        Tool{ "ArchTranslate", "translate.json", { inDialog( "##Arch" ), inDialog( "##Translate to arch" ) } },
        // "Equal" is not a design of the combo any more: the Simple tab sets that spacing with a button of its own
        Tool{ "DesignEqual", "arch_design_equal.json", { inDialog( "##Set contact distance##FinalPosPlugin" ) } },
        Tool{ "DesignClassII", "arch_design_class2.json", {}, "Class II cases", { "##Upper jaw" } },
        Tool{ "DesignClassIII", "arch_design_class3.json", {}, "Class III cases", { "##Lower jaw" } },
        Tool{ "DesignRightMidline", "arch_design_right_midline.json", {}, "Right Midline asymmetry (Max)" },
        Tool{ "DesignLeftMidline", "arch_design_left_midline.json", {}, "Left Midline asymmetry (Max)" } ),
    []( const auto& info ) { return info.param.name; } );

} // namespace SmileInspectorUiTests
