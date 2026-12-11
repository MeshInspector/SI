#include "DataModelUtils/AttachmentPresetsText.h"

#include "DataModel/AttachmentPresets.h"
#include "DataModel/XfExtractor.h"

#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <fstream>

namespace
{

using namespace AttachmentPresets;

AngleType deg( const float value )
{
    return AngleType( degToRad<float>( value ) );
}

// A movement large in either direction, which is how the table writes "> +/- 10".
Bounds outside( const float low, const float high )
{
    return Bounds{ .outside = Interval{ low, high } };
}

// A movement small in either direction - "< +/- 10".
Bounds inside( const float low, const float high )
{
    return Bounds{ .inside = Interval{ low, high } };
}

// The signed one-sided forms, an interval with one end left open.
Bounds above( const float low )
{
    return Bounds{ .inside = Interval{ low, std::nullopt } };
}

Bounds below( const float high )
{
    return Bounds{ .inside = Interval{ std::nullopt, high } };
}

// Tooth 16 of the customer table: root correction as soon as one movement is large, the retention latch
// when every one of them is small.
ToothRules rulesOfFirstMolar()
{
    return ToothRules{
        .priorities = std::vector<Rule>{
            Rule{
                .activator = "rootCorrectionHorizontal",
                .match = Match::any,
                .rotation = outside( -10.f, 10.f ),
                .buccal = outside( -0.5f, 0.5f ),
                .occlusal = above( 0.2f ),
                .mesial = outside( -0.4f, 0.4f ),
                .angulation = outside( -3.f, 3.f ),
                .inclination = outside( -10.f, 10.f ) },
            Rule{
                .activator = "retentionLatch",
                .match = Match::all,
                .rotation = inside( -10.f, 10.f ),
                .buccal = inside( -0.5f, 0.5f ),
                .occlusal = below( 0.2f ),
                .mesial = inside( -0.4f, 0.4f ),
                .angulation = inside( -3.f, 3.f ),
                .inclination = inside( -10.f, 10.f ) } } };
}

// Tooth 13 of the customer table, where the rotation window between the two priorities leaves the
// rotational activator reachable: over 10 degrees is root correction, 6 to 10 is rotation.
ToothRules rulesOfCanine()
{
    return ToothRules{
        .priorities = std::vector<Rule>{
            Rule{
                .activator = "rootCorrectionVertical",
                .match = Match::any,
                .rotation = outside( -10.f, 10.f ),
                .angulation = outside( -3.f, 3.f ) },
            Rule{
                .activator = "rotational",
                .match = Match::all,
                .rotation = outside( -6.f, 6.f ),
                .occlusal = below( 0.2f ),
                .mesial = inside( -0.6f, 0.6f ),
                .angulation = inside( -3.f, 3.f ) },
            Rule{
                .activator = "extrusion",
                .match = Match::all,
                .rotation = inside( -6.f, 6.f ),
                .occlusal = above( 0.2f ),
                .mesial = inside( -0.6f, 0.6f ),
                .angulation = inside( -3.f, 3.f ) } } };
}

// The same canine as the three named fields of a configuration written before the list, which is what an
// account still holds. rulesOfCanine() above is the form the configuration takes from now on.
ToothRules rulesOfCanineInTheOldForm()
{
    const auto rules = *rulesOfCanine().priorities;
    return ToothRules{ .first = rules[0], .second = rules[1], .third = rules[2] };
}

// Tooth 46 the way a client wrote it: one movement per rule, six of them, which is what the three named
// fields could not hold.
ToothRules rulesOfSixPriorities()
{
    return ToothRules{
        .priorities = std::vector<Rule>{
            Rule{ .activator = "rootCorrectionHorizontal", .buccal = outside( -0.5f, 0.5f ) },
            Rule{ .activator = "retentionLatch", .mesial = outside( -3.f, 3.f ) },
            Rule{ .activator = "rotational", .rotation = outside( -6.f, 6.f ) },
            Rule{ .activator = "rootCorrectionVertical", .inclination = outside( -10.f, 10.f ) },
            Rule{ .activator = "rotational", .angulation = outside( -3.f, 3.f ) },
            Rule{ .activator = "extrusion", .occlusal = above( 0.2f ) } } };
}

Preset presetOfTable()
{
    Preset preset;
    for ( const char* id :
          { "rootCorrectionHorizontal", "rootCorrectionVertical", "retentionLatch", "rotational", "extrusion" } )
        preset.activators[id] = Activator{ .library = "Attachments", .shape = "Root tip" };
    preset.teeth["16"] = rulesOfFirstMolar();
    preset.teeth["13"] = rulesOfCanine();
    // The canine of the other side, to see the same movement read alike on both halves of the jaw.
    preset.teeth["23"] = rulesOfCanine();
    return preset;
}

std::optional<std::string> chosen( const int fdi, const XfUtils::TransformValues& movement )
{
    return chooseActivator( presetOfTable(), ToothID::fromFdi( fdi ), movement );
}

// What the automatic placement writes to the log about one tooth.
std::vector<std::string> traced( const Preset& preset, const int fdi, const XfUtils::TransformValues& movement )
{
    std::vector<std::string> lines;
    (void)chooseActivator( preset, ToothID::fromFdi( fdi ), movement, &lines );
    return lines;
}

// The transform a tooth carries when the movement is planned for it, in its own basis.
MR::AffineXf3f xfOf( const XfUtils::TransformValues& movement, const int fdi )
{
    return XfUtils::loadXfSigned( movement, ToothID::fromFdi( fdi ) );
}

// And back: what the plugin reads off a tooth, signed per quadrant as the rules expect it.
XfUtils::TransformValues movementOf( const MR::AffineXf3f& xf, const int fdi )
{
    return XfUtils::extractXfSigned( xf, ToothID::fromFdi( fdi ) );
}

std::optional<std::string> chosenForXf( const int fdi, const MR::AffineXf3f& xf )
{
    return chosen( fdi, movementOf( xf, fdi ) );
}

} // namespace

TEST( SmileInspectorTests_AttachmentPresets, AnIntervalNeedNotBeSymmetric )
{
    // What a preset of "-3 to +10" asks for: the movement is large below, and takes more room above.
    const Rule rule{ .activator = "rotational", .match = Match::all, .rotation = outside( -3.f, 10.f ) };
    EXPECT_TRUE( ruleHolds( rule, { .rotation = deg( -4.f ) } ) );
    EXPECT_TRUE( ruleHolds( rule, { .rotation = deg( 11.f ) } ) );
    EXPECT_FALSE( ruleHolds( rule, { .rotation = deg( -2.f ) } ) );
    EXPECT_FALSE( ruleHolds( rule, { .rotation = deg( 9.f ) } ) );
}

TEST( SmileInspectorTests_AttachmentPresets, AnOpenEndIsNoBound )
{
    EXPECT_TRUE( ruleHolds( Rule{ .activator = "extrusion", .occlusal = above( 0.2f ) }, { .occlusal = 900.f } ) );
    EXPECT_TRUE( ruleHolds( Rule{ .activator = "extrusion", .occlusal = below( 0.2f ) }, { .occlusal = -900.f } ) );
}

TEST( SmileInspectorTests_AttachmentPresets, TheEndOfAnIntervalGoesToTheRuleThatWantsItLarge )
{
    // The pair a table writes as "> +/- 6" above "< +/- 6": between them they answer every rotation, and
    // the 6 itself belongs to the first - at the threshold the movement counts as the large one.
    const Rule large{ .activator = "rootCorrectionVertical", .rotation = outside( -6.f, 6.f ) };
    const Rule small{ .activator = "rotational", .rotation = inside( -6.f, 6.f ) };

    EXPECT_TRUE( ruleHolds( large, { .rotation = deg( 6.f ) } ) );
    EXPECT_FALSE( ruleHolds( small, { .rotation = deg( 6.f ) } ) );
    EXPECT_TRUE( ruleHolds( large, { .rotation = deg( -6.f ) } ) );
    EXPECT_FALSE( ruleHolds( small, { .rotation = deg( -6.f ) } ) );

    EXPECT_FALSE( ruleHolds( large, { .rotation = deg( 5.9f ) } ) );
    EXPECT_TRUE( ruleHolds( small, { .rotation = deg( 5.9f ) } ) );
}

TEST( SmileInspectorTests_AttachmentPresets, AnAxisLeftOutIsNoCondition )
{
    // The rule asks only about rotation, so a large movement anywhere else leaves it unanswered.
    const Rule rule{ .activator = "rotational", .match = Match::any, .rotation = outside( -6.f, 6.f ) };
    EXPECT_TRUE( ruleHolds( rule, { .rotation = deg( 7.f ) } ) );
    EXPECT_FALSE( ruleHolds( rule, { .rotation = deg( 5.f ), .mesial = 3.f, .buccal = 3.f } ) );
}

TEST( SmileInspectorTests_AttachmentPresets, ARuleWithoutConditionsNeverFires )
{
    EXPECT_FALSE( ruleHolds( Rule{ .activator = "extrusion", .match = Match::all }, { .rotation = deg( 20.f ) } ) );
    EXPECT_FALSE( ruleHolds( Rule{ .activator = "extrusion", .match = Match::any }, { .rotation = deg( 20.f ) } ) );
}

TEST( SmileInspectorTests_AttachmentPresets, MatchAllWantsEveryCondition )
{
    const Rule rule{
        .activator = "retentionLatch",
        .match = Match::all,
        .rotation = inside( -10.f, 10.f ),
        .mesial = inside( -0.4f, 0.4f ) };
    EXPECT_TRUE( ruleHolds( rule, { .rotation = deg( 4.f ), .mesial = 0.1f } ) );
    EXPECT_FALSE( ruleHolds( rule, { .rotation = deg( 4.f ), .mesial = 0.9f } ) );
}

TEST( SmileInspectorTests_AttachmentPresets, MatchAnyWantsOne )
{
    const Rule rule{
        .activator = "rootCorrectionHorizontal",
        .match = Match::any,
        .rotation = outside( -10.f, 10.f ),
        .mesial = outside( -0.4f, 0.4f ) };
    EXPECT_TRUE( ruleHolds( rule, { .rotation = deg( 2.f ), .mesial = 0.9f } ) );
    EXPECT_FALSE( ruleHolds( rule, { .rotation = deg( 2.f ), .mesial = 0.1f } ) );
}

TEST( SmileInspectorTests_AttachmentPresets, ExtrusionKeepsItsSign )
{
    // The interval is signed, so an intrusion of any depth does not pass a threshold set on extrusion.
    const Rule rule{ .activator = "extrusion", .match = Match::all, .occlusal = above( 0.2f ) };
    EXPECT_TRUE( ruleHolds( rule, { .occlusal = 0.3f } ) );
    EXPECT_FALSE( ruleHolds( rule, { .occlusal = -0.9f } ) );
}

TEST( SmileInspectorTests_AttachmentPresets, ThePriorityOrderDecides )
{
    // A canine rotated past both thresholds answers the first rule, and the second never gets its turn.
    EXPECT_EQ( chosen( 13, { .rotation = deg( 12.f ) } ), "rootCorrectionVertical" );
    EXPECT_EQ( chosen( 13, { .rotation = deg( 7.f ) } ), "rotational" );
    EXPECT_EQ( chosen( 13, { .rotation = deg( 2.f ), .occlusal = 0.4f } ), "extrusion" );
    EXPECT_EQ( chosen( 13, { .rotation = deg( 2.f ) } ), std::nullopt );
}

TEST( SmileInspectorTests_AttachmentPresets, TheMolarTakesOneOfItsTwo )
{
    EXPECT_EQ( chosen( 16, { .angulation = deg( 5.f ) } ), "rootCorrectionHorizontal" );
    EXPECT_EQ( chosen( 16, { .rotation = deg( 1.f ), .mesial = 0.1f } ), "retentionLatch" );
}

TEST( SmileInspectorTests_AttachmentPresets, ATeethEntryOutsideThePresetIsLeftAlone )
{
    EXPECT_EQ( chosen( 27, { .rotation = deg( 20.f ) } ), std::nullopt );
}

TEST( SmileInspectorTests_AttachmentPresets, TheTraceTellsEveryRuleOfTheTooth )
{
    // The canine rotated between the two thresholds: the first rule fails on both of its conditions, the
    // second passes on all four, and the third is never tried.
    const auto lines = traced( presetOfTable(), 13, { .rotation = deg( 7.f ) } );
    ASSERT_EQ( lines.size(), 3u );
    EXPECT_EQ(
        lines[0],
        "AutoAttachmentPlacement: Tooth 13 (UNS 6) -> Check 1 \"rootCorrectionVertical\" (at least one condition) "
        "-> Fail -> Problem: Rotation 7.00\xc2\xb0 not match (<= -10 or >= 10); Angulation 0.00\xc2\xb0 not match "
        "(<= -3 or >= 3) => Skip attachment \"rootCorrectionVertical\"" );
    EXPECT_EQ(
        lines[1],
        "AutoAttachmentPlacement: Tooth 13 (UNS 6) -> Check 2 \"rotational\" (all conditions) -> Pass -> Occlusal "
        "0.0 mm match (< 0.2); Mesial 0.0 mm match (> -0.6 and < 0.6); Rotation 7.00\xc2\xb0 match (<= -6 or >= 6); "
        "Angulation 0.00\xc2\xb0 match (> -3 and < 3) => Setup attachment \"rotational\"" );
    EXPECT_EQ(
        lines[2],
        "AutoAttachmentPlacement: Tooth 13 (UNS 6) -> Check 3 \"extrusion\" -> Not checked: check 2 already "
        "passed => Skip attachment \"extrusion\"" );
}

TEST( SmileInspectorTests_AttachmentPresets, TheTraceLeavesTheChoiceAsItIs )
{
    // Asked for a trace, the walk goes on past the rule that holds; the answer must not move with it.
    for ( const XfUtils::TransformValues& movement : std::vector<XfUtils::TransformValues>{
              { .rotation = deg( 12.f ) },
              { .rotation = deg( 7.f ) },
              { .rotation = deg( 2.f ), .occlusal = 0.4f },
              { .rotation = deg( 2.f ) },
              { .angulation = deg( 5.f ) } } )
    {
        std::vector<std::string> lines;
        EXPECT_EQ(
            chooseActivator( presetOfTable(), ToothID::fromFdi( 13 ), movement, &lines ), chosen( 13, movement ) );
    }
}

TEST( SmileInspectorTests_AttachmentPresets, TheTraceNamesAnActivatorByItsTitle )
{
    Preset preset = presetOfTable();
    preset.activators["rotational"].title = "Rotational";
    const auto lines = traced( preset, 13, { .rotation = deg( 7.f ) } );
    ASSERT_EQ( lines.size(), 3u );
    EXPECT_TRUE( lines[1].ends_with( "=> Setup attachment \"Rotational\"" ) ) << lines[1];
}

TEST( SmileInspectorTests_AttachmentPresets, ALaterRuleOfTheChosenActivatorSkipsNothing )
{
    // Tooth 46 names "rotational" at priorities 3 and 5: the fifth must not say it skips what the third set up.
    Preset preset = presetOfTable();
    preset.teeth["46"] = rulesOfSixPriorities();
    const auto lines = traced( preset, 46, { .rotation = deg( 7.f ) } );
    ASSERT_EQ( lines.size(), 6u );
    EXPECT_TRUE( lines[2].contains( "-> Pass ->" ) ) << lines[2];
    EXPECT_TRUE(
        lines[4].ends_with( "Not checked: check 3 already passed => Attachment \"rotational\" is set up by check 3" ) )
        << lines[4];
    EXPECT_TRUE( lines[5].ends_with( "=> Skip attachment \"extrusion\"" ) ) << lines[5];
}

TEST( SmileInspectorTests_AttachmentPresets, TheTraceNeverRoundsAValueOntoItsThreshold )
{
    // 0.16 mm at the one decimal of the table is 0.2, and "0.2 match (< 0.2)" would contradict itself.
    const auto lines = traced( presetOfTable(), 13, { .rotation = deg( 7.f ), .occlusal = 0.16f } );
    ASSERT_EQ( lines.size(), 3u );
    EXPECT_TRUE( lines[1].contains( "Occlusal 0.16 mm match (< 0.2)" ) ) << lines[1];
}

TEST( SmileInspectorTests_AttachmentPresets, TheTraceWritesBothIntervalsOfACondition )
{
    Preset preset = presetOfTable();
    preset.teeth["11"] = ToothRules{
        .priorities = std::vector<Rule>{ Rule{
            .activator = "rotational",
            .rotation = Bounds{ .inside = Interval{ -10.f, 10.f }, .outside = Interval{ -6.f, 6.f } } } } };
    const auto lines = traced( preset, 11, { .rotation = deg( 3.f ) } );
    ASSERT_EQ( lines.size(), 1u );
    EXPECT_TRUE( lines[0].contains( "Rotation 3.00\xc2\xb0 not match ((> -10 and < 10) and (<= -6 or >= 6))" ) )
        << lines[0];
}

TEST( SmileInspectorTests_AttachmentPresets, AnIntervalOpenAtBothEndsIsWrittenAsSuch )
{
    EXPECT_EQ( boundsText( Bounds{ .inside = Interval{} } ), "any value" );
    EXPECT_EQ( boundsText( Bounds{ .outside = Interval{} } ), "no value" );
}

TEST( SmileInspectorTests_AttachmentPresets, TheExplanationShowsTheValueTheLogShows )
{
    // The dialog is translated, so only the number is compared: 0.16 mm, not the 0.2 of its threshold.
    const auto lines =
        explainChoice( presetOfTable(), ToothID::fromFdi( 13 ), { .rotation = deg( 7.f ), .occlusal = 0.16f } );
    EXPECT_TRUE( std::ranges::any_of( lines, []( const Explanation& line ) { return line.text.contains( "0.16" ); } ) );
}

TEST( SmileInspectorTests_AttachmentPresets, TheTraceNamesOnlyTheConditionsThatBrokeARule )
{
    // Every condition of the rotational rule holds but the rotation, and the rotation is all it reports.
    const auto lines = traced( presetOfTable(), 13, { .rotation = deg( 2.f ) } );
    ASSERT_EQ( lines.size(), 3u );
    EXPECT_TRUE(
        lines[1].ends_with(
            "-> Fail -> Problem: Rotation 2.00\xc2\xb0 not match (<= -6 or >= 6) => Skip attachment \"rotational\"" ) );
    EXPECT_TRUE(
        lines[2].ends_with(
            "-> Fail -> Problem: Occlusal 0.0 mm not match (> 0.2) => Skip attachment \"extrusion\"" ) );
}

TEST( SmileInspectorTests_AttachmentPresets, TheTraceSaysWhenTheToothHasNoRules )
{
    EXPECT_EQ(
        traced( presetOfTable(), 27, { .rotation = deg( 20.f ) } ),
        std::vector<std::string>{
            "AutoAttachmentPlacement: Tooth 27 (UNS 15) -> No checks -> Problem: the preset has no rules for this tooth" } );
}

TEST( SmileInspectorTests_AttachmentPresets, ATurnedToothAsksForRootCorrection )
{
    // The whole way round: a transform of the tooth, decomposed, and put to the rules of that tooth.
    EXPECT_EQ( chosenForXf( 13, xfOf( { .rotation = deg( 12.f ) }, 13 ) ), "rootCorrectionVertical" );
    EXPECT_EQ( chosenForXf( 13, xfOf( { .rotation = deg( 7.f ) }, 13 ) ), "rotational" );
}

TEST( SmileInspectorTests_AttachmentPresets, AToothPulledOutAsksForExtrusion )
{
    EXPECT_EQ( chosenForXf( 13, xfOf( { .occlusal = 0.4f }, 13 ) ), "extrusion" );
    // Pushed in instead: the threshold is signed, and no other rule of the canine answers it.
    EXPECT_EQ( chosenForXf( 13, xfOf( { .occlusal = -0.4f }, 13 ) ), std::nullopt );
}

TEST( SmileInspectorTests_AttachmentPresets, TheMolarTakesOneOfItsTwoFromATransform )
{
    EXPECT_EQ( chosenForXf( 16, xfOf( { .angulation = deg( 5.f ) }, 16 ) ), "rootCorrectionHorizontal" );
    EXPECT_EQ( chosenForXf( 16, xfOf( { .rotation = deg( 1.f ), .mesial = 0.1f }, 16 ) ), "retentionLatch" );
}

TEST( SmileInspectorTests_AttachmentPresets, TheMirroredQuadrantChoosesTheSame )
{
    // The same movement asked of both canines turns the teeth opposite ways in the scene...
    const XfUtils::TransformValues planned{ .rotation = deg( 7.f ) };
    EXPECT_GT( XfUtils::extractXf( xfOf( planned, 13 ) ).rotation.degrees(), 0.f );
    EXPECT_LT( XfUtils::extractXf( xfOf( planned, 23 ) ).rotation.degrees(), 0.f );

    // ...and the rules, reading it signed per quadrant, answer alike.
    EXPECT_EQ( chosenForXf( 13, xfOf( planned, 13 ) ), "rotational" );
    EXPECT_EQ( chosenForXf( 23, xfOf( planned, 23 ) ), "rotational" );
}

TEST( SmileInspectorTests_AttachmentPresets, TheMovementSurvivesTheTransform )
{
    // What the rules are asked about is what was planned: the tests above rest on this.
    const XfUtils::TransformValues planned{ .rotation = deg( 7.f ), .mesial = 0.5f, .occlusal = 0.4f };
    const auto read = movementOf( xfOf( planned, 23 ), 23 );
    EXPECT_NEAR( read.rotation.degrees(), 7.f, 0.01f );
    EXPECT_NEAR( read.mesial.mm(), 0.5f, 0.001f );
    EXPECT_NEAR( read.occlusal.mm(), 0.4f, 0.001f );
}

TEST( SmileInspectorTests_AttachmentPresets, ValidateAcceptsTheTable )
{
    EXPECT_TRUE( validate( presetOfTable() ).empty() );
}

TEST( SmileInspectorTests_AttachmentPresets, ValidateFindsTheUnreachableRule )
{
    // Both priorities ask the same rotation, which is what the customer table does on eight premolars:
    // the first one answers every movement the second would, so the second is dead.
    Preset preset = presetOfTable();
    preset.teeth["15"] = ToothRules{
        .priorities = std::vector<Rule>{
            Rule{ .activator = "rootCorrectionVertical", .match = Match::any, .rotation = outside( -6.f, 6.f ) },
            Rule{ .activator = "rotational", .match = Match::all, .rotation = outside( -6.f, 6.f ) } } };

    const auto problems = validate( preset );
    ASSERT_EQ( problems.size(), 1 );
    EXPECT_NE( problems.front().find( "tooth 15, priority 2" ), std::string::npos );
    EXPECT_NE( problems.front().find( "never fires" ), std::string::npos );
}

TEST( SmileInspectorTests_AttachmentPresets, ValidateFindsWhatIsMissing )
{
    Preset preset;
    preset.teeth["17"] = ToothRules{
        .priorities = std::vector<Rule>{ Rule{ .activator = "noSuchActivator", .rotation = outside( -1.f, 1.f ) } } };
    preset.teeth["99"] = ToothRules{ .priorities = std::vector<Rule>{ Rule{ .activator = "noSuchActivator" } } };

    const auto problems = validate( preset );
    EXPECT_EQ( problems.size(), 4 ); // two unknown activators, one tooth that is not FDI, one rule without conditions
}

TEST( SmileInspectorTests_AttachmentPresets, ValidateFindsAToothWithoutRules )
{
    Preset preset = presetOfTable();
    preset.teeth["15"] = ToothRules{};

    const auto problems = validate( preset );
    ASSERT_EQ( problems.size(), 1 );
    EXPECT_NE( problems.front().find( "tooth 15" ), std::string::npos );
    EXPECT_NE( problems.front().find( "no rules" ), std::string::npos );
}

TEST( SmileInspectorTests_AttachmentPresets, TheOldThreeNamedPrioritiesAreReadAsTheListIs )
{
    Preset asList = presetOfTable();
    Preset asNamed = presetOfTable();
    asNamed.teeth["13"] = rulesOfCanineInTheOldForm();

    EXPECT_TRUE( validate( asNamed ).empty() );
    // The configuration holds them differently and the application sees one and the same tooth.
    EXPECT_EQ( teethAsConfigJson( asNamed.teeth, 0 ), teethAsConfigJson( asList.teeth, 0 ) );

    for ( const XfUtils::TransformValues& movement :
          { XfUtils::TransformValues{ .rotation = deg( 12.f ) }, XfUtils::TransformValues{ .rotation = deg( 7.f ) },
            XfUtils::TransformValues{ .rotation = deg( 2.f ), .occlusal = 0.4f } } )
    {
        EXPECT_EQ(
            chooseActivator( asNamed, ToothID::fromFdi( 13 ), movement ),
            chooseActivator( asList, ToothID::fromFdi( 13 ), movement ) );
    }
}

TEST( SmileInspectorTests_AttachmentPresets, AToothCarryingBothFormsTakesTheOldOne )
{
    // What a configuration merge gives when an account still writes the three named fields over a
    // default that holds the list: the account wrote the named ones, so they answer for the tooth.
    Preset preset = presetOfTable();
    ToothRules both = rulesOfCanineInTheOldForm();
    both.priorities = std::vector<Rule>{ Rule{ .activator = "retentionLatch", .occlusal = above( 0.2f ) } };
    preset.teeth["13"] = both;

    const auto problems = validate( preset );
    ASSERT_EQ( problems.size(), 1 );
    EXPECT_NE( problems.front().find( "at once" ), std::string::npos );

    // The list would latch a pulled-out tooth; the named ones extrude it, and they are what answers.
    EXPECT_EQ(
        chooseActivator( preset, ToothID::fromFdi( 13 ), { .rotation = deg( 2.f ), .occlusal = 0.4f } ), "extrusion" );
}

TEST( SmileInspectorTests_AttachmentPresets, ThePresetSurvivesTheTableItIsHandedOutAs )
{
    Preset preset = presetOfTable();
    // The table carries the titles, the configuration the ids: the round trip has to find the way back.
    preset.activators["rootCorrectionHorizontal"].title = "Root correction, horizontal";
    preset.activators["rootCorrectionVertical"].title = "Root correction, vertical";
    preset.activators["retentionLatch"].title = "Retention latch";
    preset.activators["rotational"].title = "Rotational";
    preset.activators["extrusion"].title = "Extrusion";

    const auto folder = MR::UniqueTemporaryFolder();
    const std::filesystem::path file = folder / "attachment_preset.csv";
    {
        std::ofstream out( file, std::ios::binary );
        out << presetAsTable( preset );
        ASSERT_TRUE( out.good() );
    }

    std::ifstream in( file, std::ios::binary );
    const std::string table{ std::istreambuf_iterator<char>( in ), std::istreambuf_iterator<char>() };
    ASSERT_FALSE( table.empty() );

    const auto read = presetFromTable( table, preset );
    EXPECT_TRUE( read.problems.empty() );
    // Compared as the configuration would hold them, since the rules carry no comparison of their own.
    EXPECT_EQ( teethAsConfigJson( read.teeth, 0 ), teethAsConfigJson( preset.teeth, 0 ) );
}

TEST( SmileInspectorTests_AttachmentPresets, AToothKeepsEveryPriorityItsTableNames )
{
    // The table a client sent: six rules on a tooth, one movement each, which the three named fields of the
    // configuration could not hold and the reader turned away whole.
    Preset preset = presetOfTable();
    preset.teeth["46"] = rulesOfSixPriorities();
    EXPECT_TRUE( validate( preset ).empty() );

    const auto read = presetFromTable( presetAsTable( preset ), preset );
    EXPECT_TRUE( read.problems.empty() );
    EXPECT_EQ( teethAsConfigJson( read.teeth, 0 ), teethAsConfigJson( preset.teeth, 0 ) );

    // The sixth is reachable: every movement before it is small, and the tooth is pulled out.
    EXPECT_EQ( chooseActivator( preset, ToothID::fromFdi( 46 ), { .occlusal = 0.5f } ), "extrusion" );
    EXPECT_EQ(
        chooseActivator( preset, ToothID::fromFdi( 46 ), { .buccal = 0.9f, .occlusal = 0.5f } ),
        "rootCorrectionHorizontal" );
}

TEST( SmileInspectorTests_AttachmentPresets, ATableThatSkipsAPriorityYieldsNoHalfPreset )
{
    // They run from one, in order and without a gap: a row deleted in the spreadsheet leaves the rest of
    // the tooth answering a priority nobody wrote.
    const Preset preset = presetOfTable();
    const auto table = presetAsTable( preset );

    const auto secondRule = table.find( '\n', table.find( '\n' ) + 1 ) + 1;
    const auto lineEnd = table.find( '\n', secondRule );
    ASSERT_NE( lineEnd, std::string::npos );
    const std::string broken = table.substr( 0, secondRule ) + table.substr( lineEnd + 1 );

    const auto read = presetFromTable( broken, preset );
    EXPECT_FALSE( read.problems.empty() );
    EXPECT_TRUE( read.teeth.empty() );
}

TEST( SmileInspectorTests_AttachmentPresets, ATableNobodyCanReadYieldsNoHalfPreset )
{
    const Preset preset = presetOfTable();
    const auto table = presetAsTable( preset );

    // What a customer does to a cell: a word of their own where a condition was. The cell is found by
    // counting columns of the first rule, since the words themselves depend on the language.
    const auto firstRule = table.find( '\n' ) + 1;
    const auto lineEnd = table.find( '\n', firstRule );
    ASSERT_NE( lineEnd, std::string::npos );

    std::vector<std::string> cells;
    for ( size_t at = firstRule; at <= lineEnd; )
    {
        const auto next = std::min( table.find( ';', at ), lineEnd );
        cells.push_back( table.substr( at, next - at ) );
        at = next + 1;
    }
    ASSERT_EQ( cells.size(), 10 ); // tooth, priority, activator, conditions and the six axes
    cells[4] = "what the orthodontist thinks";

    std::string broken = table.substr( 0, firstRule );
    for ( size_t column = 0; column < cells.size(); ++column )
        broken += ( column ? ";" : "" ) + cells[column];
    broken += table.substr( lineEnd );

    const auto read = presetFromTable( broken, preset );
    EXPECT_FALSE( read.problems.empty() );
    EXPECT_TRUE( read.teeth.empty() );
}

TEST( SmileInspectorTests_AttachmentPresets, ATableWritesAToothInBothNumberings )
{
    const auto table = presetAsTable( presetOfTable() );
    // Tooth 16 is the first molar, sixth from the midline of the upper right quadrant: universal 3.
    EXPECT_NE( table.find( "\n3 (16);" ), std::string::npos );
    // And 13, the canine of the same quadrant, is universal 6.
    EXPECT_NE( table.find( "\n6 (13);" ), std::string::npos );
}

TEST( SmileInspectorTests_AttachmentPresets, TheSectionCarriesEveryFieldOfAnActivator )
{
    Preset preset = presetOfTable();
    preset.activators["rotational"] = Activator{
        .title = "Rotational",
        .library = "Attachments",
        .shape = "Rotation CW",
        .shapeBySign = ShapeBySign{ .axis = "rotation", .positive = "Rotation CW", .negative = "Rotation CCW" },
        .orientation = Orientation::vertical,
        .position = Placement{ .anchor = Anchor::cervical, .offset = 1.5f, .mesialOffset = -0.5f } };

    const auto json = presetAsConfigJson( preset, 6 );
    for ( const char* written :
          { "\"AutoPlacement\"", "\"activators\"", "\"teeth\"", "\"title\": \"Rotational\"",
            "\"library\": \"Attachments\"", "\"shape\": \"Rotation CW\"", "\"axis\": \"rotation\"",
            "\"negative\": \"Rotation CCW\"", "\"orientation\": \"vertical\"", "\"anchor\": \"cervical\"",
            "\"offset\": 1.5", "\"mesialOffset\": -0.5" } )
    {
        EXPECT_NE( json.find( written ), std::string::npos ) << written;
    }
}
