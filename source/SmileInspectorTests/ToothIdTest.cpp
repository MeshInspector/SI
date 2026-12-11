#include "DataModel/JawQuadrant.h"
#include "DataModel/JawType.h"
#include "DataModel/ToothId.h"

#include "Settings/global_config.h"
#include "Utils/GeneralMacros.h"

#include <gtest/gtest.h>

#include <optional>
#include <string>
#include <vector>

TEST( SmileInspectorTests_ToothID, Initialization )
{
    struct ToothIDTest
    {
        int index;
        int fdi;
        JawQuadrant quadrant;
        int number;
        int universal;
    };

    std::vector<ToothIDTest> tests = {
        { 0, 18, JawQuadrant::UpperRight, 8, 1 },   { 7, 11, JawQuadrant::UpperRight, 1, 8 },
        { 8, 21, JawQuadrant::UpperLeft, 1, 9 },    { 15, 28, JawQuadrant::UpperLeft, 8, 16 },
        { 16, 38, JawQuadrant::LowerLeft, 8, 17 },  { 23, 31, JawQuadrant::LowerLeft, 1, 24 },
        { 24, 41, JawQuadrant::LowerRight, 1, 25 }, { 31, 48, JawQuadrant::LowerRight, 8, 32 } };

    for ( const auto& test : tests )
    {
        auto ToothIdIndex = ToothID::fromIndex( test.index );
        auto ToothIdFdi = ToothID::fromFdi( test.fdi );
        auto ToothIdQuadAndNumber = ToothID::fromQuadAndNumber( test.quadrant, test.number );
        auto ToothIdUniversal = ToothID::fromUniversal( test.universal );
        ASSERT_EQ( ToothIdIndex, ToothIdFdi );
        ASSERT_EQ( ToothIdFdi, ToothIdQuadAndNumber );
        ASSERT_EQ( ToothIdQuadAndNumber, ToothIdUniversal );
    }
}

TEST( SmileInspectorTests_ToothID, isLowerUpper )
{
    struct ToothIDBoolTest
    {
        int index;
        bool expectedIsLower;
    };

    std::vector<ToothIDBoolTest> tests = { { 0, false }, { 1, false }, { 15, false },
                                           { 16, true }, { 17, true }, { 31, true } };

    for ( const auto& test : tests )
    {
        ASSERT_EQ( ToothID::fromIndex( test.index ).isLower(), test.expectedIsLower );
        ASSERT_NE( ToothID::fromIndex( test.index ).isUpper(), test.expectedIsLower );
    }
}

TEST( SmileInspectorTests_ToothID, quadrant )
{
    struct ToothIDQuadrantTest
    {
        int index;
        JawQuadrant expectedQuadrant;
    };

    std::vector<ToothIDQuadrantTest> tests = { { 0, JawQuadrant::UpperRight },  { 7, JawQuadrant::UpperRight },
                                               { 8, JawQuadrant::UpperLeft },   { 15, JawQuadrant::UpperLeft },
                                               { 16, JawQuadrant::LowerLeft },  { 23, JawQuadrant::LowerLeft },
                                               { 24, JawQuadrant::LowerRight }, { 31, JawQuadrant::LowerRight } };

    for ( const auto& test : tests )
    {
        auto toothId = ToothID::fromIndex( test.index );
        ASSERT_EQ( toothId.quadrant(), test.expectedQuadrant );
    }
}

TEST( SmileInspectorTests_ToothID, number )
{
    struct ToothIDNumberTest
    {
        int index;
        int expectedNumber;
    };

    std::vector<ToothIDNumberTest> tests = { { 0, 8 },  { 1, 7 },  { 7, 1 },  { 8, 1 }, { 15, 8 },
                                             { 16, 8 }, { 23, 1 }, { 24, 1 }, { 31, 8 } };

    for ( const auto& test : tests )
    {
        auto toothId = ToothID::fromIndex( test.index );
        ASSERT_EQ( toothId.number(), test.expectedNumber );
    }
}

TEST( SmileInspectorTests_ToothID, toothBitIndex )
{
    struct ToothIDIndexTest
    {
        int index;
        int expectedToothIndex;
        int expectedBitIndex;
    };

    std::vector<ToothIDIndexTest> tests = { { 0, 0, 0 },  { 1, 1, 0 },   { 31, 31, 0 }, { 32, 0, 1 },
                                            { 33, 1, 1 }, { 63, 31, 1 }, { 64, 0, 2 },  { 95, 31, 2 } };

    for ( const auto& test : tests )
    {
        auto toothId = ToothID::fromIndex( test.index );
        ASSERT_EQ( toothId.toothIndex(), test.expectedToothIndex );
        ASSERT_EQ( toothId.bitIndex(), test.expectedBitIndex );
    }
}

TEST( SmileInspectorTests_ToothID, ToothFDIAndUniversalIndex )
{
    struct ToothIDConversionTest
    {
        int index;
        int expectedFDI;
        int expectedUniversal;
    };

    std::vector<ToothIDConversionTest> tests = { { 0, 18, 1 },   { 1, 17, 2 },   { 15, 28, 16 },  { 16, 38, 17 },
                                                 { 17, 37, 18 }, { 31, 48, 32 }, { 32, 118, 33 }, { 33, 117, 34 } };

    for ( const auto& test : tests )
    {
        auto toothId = ToothID::fromIndex( test.index );
        ASSERT_EQ( toothId.fdi(), test.expectedFDI );
        ASSERT_EQ( toothId.universal(), test.expectedUniversal );
    }
}

TEST( SmileInspectorTests_ToothID, ToothAntagonist )
{
    struct ToothIDAntagonistTest
    {
        int index;
        int expectedAntagonistIndex;
    };

    std::vector<ToothIDAntagonistTest> tests = { { 0, 31 },  { 1, 30 }, { 15, 16 }, { 16, 15 },
                                                 { 17, 14 }, { 31, 0 }, { 8, 23 },  { 23, 8 } };

    for ( const auto& test : tests )
    {
        auto toothId = ToothID::fromIndex( test.index );
        auto expectedAntagonist = ToothID::fromIndex( test.expectedAntagonistIndex );
        ASSERT_EQ( toothId.antagonist(), expectedAntagonist );
    }
}

TEST( SmileInspectorTests_ToothID, ToothSymmetric )
{
    struct ToothIDSymmetricTest
    {
        int index;
        int expectedSymmetricIndex;
    };

    std::vector<ToothIDSymmetricTest> tests = { { 0, 15 }, // Upper right to upper left
                                                { 1, 14 },  { 7, 8 },   { 8, 7 }, // Upper left to upper right
                                                { 14, 1 },  { 15, 0 },  { 16, 31 }, // Lower left to lower right
                                                { 17, 30 }, { 23, 24 }, { 24, 23 }, // Lower right to lower left
                                                { 30, 17 }, { 31, 16 } };

    for ( const auto& test : tests )
    {
        auto toothId = ToothID::fromIndex( test.index );
        auto expectedSymmetric = ToothID::fromIndex( test.expectedSymmetricIndex );
        ASSERT_EQ( toothId.symmetric(), expectedSymmetric );
    }
}

TEST( SmileInspectorTests_ToothID, ToothCharacteristics )
{
    struct ToothIDCharacteristicsTest
    {
        int index;
        bool expectedIsLeftSide;
        bool expectedIsRightSide;
        bool expectedIsIncisor;
        bool expectedIsCanine;
        bool expectedIsPremolar;
        bool expectedIsMolar;
    };

    std::vector<ToothIDCharacteristicsTest> tests = {
        { 0, false, true, false, false, false, true },  { 1, false, true, false, false, false, true },
        { 2, false, true, false, false, false, true },  { 3, false, true, false, false, true, false },
        { 4, false, true, false, false, true, false },  { 5, false, true, false, true, false, false },
        { 6, false, true, true, false, false, false },  { 7, false, true, true, false, false, false },
        { 8, true, false, true, false, false, false },  { 9, true, false, true, false, false, false },
        { 10, true, false, false, true, false, false }, { 11, true, false, false, false, true, false },
        { 12, true, false, false, false, true, false }, { 13, true, false, false, false, false, true },
        { 14, true, false, false, false, false, true }, { 15, true, false, false, false, false, true },
        { 16, true, false, false, false, false, true }, { 17, true, false, false, false, false, true },
        { 18, true, false, false, false, false, true }, { 19, true, false, false, false, true, false },
        { 20, true, false, false, false, true, false }, { 21, true, false, false, true, false, false },
        { 22, true, false, true, false, false, false }, { 23, true, false, true, false, false, false },
        { 24, false, true, true, false, false, false }, { 25, false, true, true, false, false, false },
        { 26, false, true, false, true, false, false }, { 27, false, true, false, false, true, false },
        { 28, false, true, false, false, true, false }, { 29, false, true, false, false, false, true },
        { 30, false, true, false, false, false, true }, { 31, false, true, false, false, false, true } };

    for ( const auto& test : tests )
    {
        auto toothId = ToothID::fromIndex( test.index );
        ASSERT_EQ( toothId.isLeftSide(), test.expectedIsLeftSide );
        ASSERT_EQ( toothId.isRightSide(), test.expectedIsRightSide );
        ASSERT_EQ( toothId.isIncisor(), test.expectedIsIncisor );
        ASSERT_EQ( toothId.isCanine(), test.expectedIsCanine );
        ASSERT_EQ( toothId.isPremolar(), test.expectedIsPremolar );
        ASSERT_EQ( toothId.isMolar(), test.expectedIsMolar );
    }
}

TEST( SmileInspectorTests_ToothID, ToothJawType )
{
    struct ToothIDJawTypeTest
    {
        int index;
        JawType expectedJawType;
    };

    std::vector<ToothIDJawTypeTest> tests = { { 0, JawType::Upper },  { 1, JawType::Upper },  { 7, JawType::Upper },
                                              { 8, JawType::Upper },  { 15, JawType::Upper }, { 16, JawType::Lower },
                                              { 17, JawType::Lower }, { 23, JawType::Lower }, { 24, JawType::Lower },
                                              { 31, JawType::Lower } };

    for ( const auto& test : tests )
    {
        auto toothId = ToothID::fromIndex( test.index );
        ASSERT_EQ( toothId.jawType(), test.expectedJawType );
    }
}

TEST( SmileInspectorTests_ToothID, ToothNeedFlipMesialDistal )
{
    struct ToothIDFlipTest
    {
        int index;
        bool expectedNeedFlip;
    };

    std::vector<ToothIDFlipTest> tests = { { 0, false },  { 1, false },  { 15, true }, { 16, false },
                                           { 17, false }, { 23, false }, { 24, true }, { 31, true } };

    for ( const auto& test : tests )
    {
        auto toothId = ToothID::fromIndex( test.index );
        ASSERT_EQ( ToothID::needFlipMesialDistal( toothId ), test.expectedNeedFlip );
    }
}

TEST( SmileInspectorTests_ToothID, ToStringNotation )
{
    MLHELPERS_FINALLY( setToothIdFormat( std::nullopt ); );

    setToothIdFormat( ToothIdFormat::FDI );
    ASSERT_EQ( toString( ToothID::fromIndex( 0 ) ), "18" );
    ASSERT_EQ( toString( ToothID::fromIndex( 8 ) ), "21" );
    ASSERT_EQ( toString( ToothID::fromIndex( 31 ) ), "48" );

    setToothIdFormat( ToothIdFormat::Universal );
    ASSERT_EQ( toString( ToothID::fromIndex( 0 ) ), "1" );
    ASSERT_EQ( toString( ToothID::fromIndex( 8 ) ), "9" );
    ASSERT_EQ( toString( ToothID::fromIndex( 31 ) ), "32" );
}

TEST( SmileInspectorTests_ToothID, ToStringPalmerNotation )
{
    MLHELPERS_FINALLY( setToothIdFormat( std::nullopt ); );
    setToothIdFormat( ToothIdFormat::Palmer );

    struct ToothIDPalmerTest
    {
        int fdi;
        int expectedGlyph;
    };

    const int base = ToothID::PALMER_GLYPH_BASE;
    const std::vector<ToothIDPalmerTest> tests = {
        { 11, base + 0 },  { 18, base + 7 }, // upper right, positions 1 and 8
        { 21, base + 8 },  { 28, base + 15 }, // upper left
        { 31, base + 16 }, { 38, base + 23 }, // lower left
        { 41, base + 24 }, { 48, base + 31 } // lower right
    };

    for ( const auto& test : tests )
    {
        const std::string label = toString( ToothID::fromFdi( test.fdi ) );
        ASSERT_EQ( label.size(), 3u ); // one private-use glyph, three bytes of UTF-8
        const int glyph = ( ( label[0] & 0x0F ) << 12 ) | ( ( label[1] & 0x3F ) << 6 ) | ( label[2] & 0x3F );
        ASSERT_EQ( glyph, test.expectedGlyph );
    }
}

TEST( SmileInspectorTests_ToothID, ToStringPonticNotation )
{
    const bool initialLabelWithNumber = MLHelpers::getConfig<bool, "technical.pontics.labelWithNumber">();
    const std::string ponticLabel = MLHelpers::getConfig<std::string, "technical.pontics.label">();
    MLHELPERS_FINALLY(
        MLHelpers::GlobalConfig::modifyValue<bool>( "technical.pontics.labelWithNumber", initialLabelWithNumber );
        setToothIdFormat( std::nullopt ); );

    const ToothID pontic = ToothID::fromToothIndexAndBitIndex( 7, 1 );
    ASSERT_TRUE( pontic.isPontic() );

    MLHelpers::GlobalConfig::modifyValue<bool>( "technical.pontics.labelWithNumber", false );
    ASSERT_EQ( toString( pontic ), ponticLabel );

    MLHelpers::GlobalConfig::modifyValue<bool>( "technical.pontics.labelWithNumber", true );
    setToothIdFormat( ToothIdFormat::FDI );
    ASSERT_EQ( toString( pontic ), ponticLabel + "11" );

    setToothIdFormat( ToothIdFormat::Universal );
    ASSERT_EQ( toString( pontic ), ponticLabel + "8" );

    // the layer prefix must not reach the glyph either: a pontic at 11 is the upper right first position
    setToothIdFormat( ToothIdFormat::Palmer );
    const std::string palmerLabel = toString( pontic );
    ASSERT_EQ( palmerLabel, ponticLabel + toString( ToothID::fromFdi( 11 ) ) );
    ASSERT_EQ( palmerLabel.size(), ponticLabel.size() + 3u );
}
