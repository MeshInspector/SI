#include "Utils/StringUtils.h"

#include <gtest/gtest.h>

#include <cstring>
#include <ctime>
#include <string>

namespace Utils
{

namespace Strings
{

TEST( SmileInspectorTests_StringUtils, ATimeOfThisMachineComesBackFromItsUtcForm )
{
    // whatever the zone of the machine running this, the time read back has to be the one written
    for ( const std::string local : { "2026-01-15 08:30:00", "2026-07-15 23:59:59", "2026-10-20 16:40:12" } )
    {
        const auto utc = localTimeToIso8601Utc( local );
        ASSERT_FALSE( utc.empty() ) << local;
        EXPECT_EQ( utc.size(), 27 ) << utc; // YYYY-MM-DDTHH:MM:SS.000000Z
        EXPECT_EQ( utc[10], 'T' ) << utc;
        EXPECT_EQ( utc.back(), 'Z' ) << utc;

        const auto back = parseIso8601ToLocalTm( utc );
        ASSERT_TRUE( back ) << utc;
        char written[32] = {};
        ASSERT_GT( std::strftime( written, sizeof( written ), "%Y-%m-%d %H:%M:%S", &*back ), size_t( 0 ) );
        EXPECT_EQ( std::string( written ), local );
    }
}

TEST( SmileInspectorTests_StringUtils, TheSeparatorOfTheTimeMayBeASpaceOrATee )
{
    EXPECT_EQ( localTimeToIso8601Utc( "2026-10-20 16:40:12" ), localTimeToIso8601Utc( "2026-10-20T16:40:12" ) );
}

TEST( SmileInspectorTests_StringUtils, NowIsWrittenInUtcAndReadBackAsATimeOfThisMachine )
{
    const auto now = nowIso8601Utc();
    ASSERT_EQ( now.size(), 27 ) << now; // YYYY-MM-DDTHH:MM:SS.ffffffZ
    EXPECT_EQ( now[10], 'T' ) << now;
    EXPECT_EQ( now[19], '.' ) << now;
    EXPECT_EQ( now.back(), 'Z' ) << now;
    EXPECT_TRUE( parseIso8601ToLocalTm( now ) ) << now;
}

TEST( SmileInspectorTests_StringUtils, AUtcTimeKeepsOneFormAndALocalOneIsConverted )
{
    EXPECT_EQ( toIso8601Utc( "2026-10-20T13:40:12.356028Z" ), "2026-10-20T13:40:12.356028Z" );
    EXPECT_EQ( toIso8601Utc( "2026-10-20T13:40:12Z" ), "2026-10-20T13:40:12.000000Z" );
    EXPECT_EQ( toIso8601Utc( "" ), "" );
    EXPECT_EQ( toIso8601Utc( "2026-10-20 16:40:12" ), localTimeToIso8601Utc( "2026-10-20 16:40:12" ) );
}

TEST( SmileInspectorTests_StringUtils, AScreenGetsTheUtcTimeBackInItsOwnZoneAndAnOlderOneUntouched )
{
    const std::string local = "2026-10-20 16:40:12";
    EXPECT_EQ( iso8601UtcToLocalTime( localTimeToIso8601Utc( local ) ), local );
    // a case saved before times became UTC carries a local time, which is shown as it stands
    EXPECT_EQ( iso8601UtcToLocalTime( local ), local );
    EXPECT_EQ( iso8601UtcToLocalTime( "" ), "" );
}

TEST( SmileInspectorTests_StringUtils, WhatIsNoTimeAtAllGivesNothing )
{
    EXPECT_TRUE( localTimeToIso8601Utc( "" ).empty() );
    EXPECT_TRUE( localTimeToIso8601Utc( "yesterday" ).empty() );
    EXPECT_TRUE( localTimeToIso8601Utc( "2026-10-20" ).empty() );
    EXPECT_TRUE( localTimeToIso8601Utc( "2026-10-20 16:40:12 tail" ).empty() );
    EXPECT_TRUE( localTimeToIso8601Utc( "2026-13-20 16:40:12" ).empty() );
}

TEST( SmileInspectorTests_StringUtils, ThePlaceholdersAreReplacedAndAnUnknownOneKept )
{
    const std::unordered_map<std::string, std::string> values = { { "Stage", "1" }, { "Jaw", "U" } };
    EXPECT_EQ( replacePlaceholders( "${Jaw}${Stage} ${Other}", values ), "U1 ${Other}" );
}

TEST( SmileInspectorTests_StringUtils, TheModifiersOfAPlaceholderApplyLeftToRight )
{
    // the ID tag of Argen: A, the last five digits of the order number in the patient's name, the jaw, two-digit stage
    const std::unordered_map<std::string, std::string> values = {
        { "PatientName", "Dandy 510-326-338" }, { "JawLetter", "U" }, { "Stage", "1" } };
    EXPECT_EQ( replacePlaceholders( "A${PatientName:digits:-5} ${JawLetter}${Stage:02}", values ), "A26338 U01" );
    EXPECT_EQ( replacePlaceholders( "${Stage:03}", { { "Stage", "12" } } ), "012" );
    EXPECT_EQ( replacePlaceholders( "${Stage:02}", { { "Stage", "123" } } ), "123" ); // never cut
    EXPECT_EQ( replacePlaceholders( "${Name:-10}", { { "Name", "short" } } ), "short" );
    EXPECT_EQ( replacePlaceholders( "${Name:digits}", { { "Name", "no digits" } } ), "" );
}

TEST( SmileInspectorTests_StringUtils, PlusKeepsTheFirstCharacters )
{
    EXPECT_EQ( replacePlaceholders( "${PatientLastName:+3}", { { "PatientLastName", "Smith" } } ), "Smi" );
    EXPECT_EQ( replacePlaceholders( "${CaseCode:+4}", { { "CaseCode", "3059170535" } } ), "3059" );
    EXPECT_EQ( replacePlaceholders( "${Name:+10}", { { "Name", "short" } } ), "short" );
    EXPECT_EQ( replacePlaceholders( "${Name:+0}", { { "Name", "short" } } ), "" );
    // left to right: the digits, then the first three of them; the first five characters (510-3), then their digits
    EXPECT_EQ( replacePlaceholders( "${Name:digits:+3}", { { "Name", "510-326-338" } } ), "510" );
    EXPECT_EQ( replacePlaceholders( "${Name:+5:digits}", { { "Name", "510-326-338" } } ), "5103" );
    // a sign alone or a count of more than two digits is a typo: the value is left as it is
    EXPECT_EQ( replacePlaceholders( "${Name:+}", { { "Name", "12345" } } ), "12345" );
    EXPECT_EQ( replacePlaceholders( "${Name:+123}", { { "Name", "12345" } } ), "12345" );
}

TEST( SmileInspectorTests_StringUtils, NoSpacesDropsTheSpacesBeforeTheFirstCharacters )
{
    // a name of several words: its first characters without the space between them
    EXPECT_EQ( replacePlaceholders( "${PatientLastName:+3}", { { "PatientLastName", "De la Cruz" } } ), "De " );
    EXPECT_EQ(
        replacePlaceholders( "${PatientLastName:nospaces:+3}", { { "PatientLastName", "De la Cruz" } } ), "Del" );
    EXPECT_EQ( replacePlaceholders( "${Name:nospaces}", { { "Name", "Dandy 510-326-338" } } ), "Dandy510-326-338" );
    EXPECT_EQ( replacePlaceholders( "${Name:nospaces}", { { "Name", " a\tb " } } ), "ab" );
    // only the spaces: an apostrophe and a hyphen stay
    EXPECT_EQ( replacePlaceholders( "${Name:nospaces:+3}", { { "Name", "O'Neil" } } ), "O'N" );
}

TEST( SmileInspectorTests_StringUtils, AnUnknownModifierLeavesTheValue )
{
    EXPECT_EQ( replacePlaceholders( "${Stage:upper}", { { "Stage", "7" } } ), "7" );
    EXPECT_EQ( replacePlaceholders( "${Stage:-}", { { "Stage", "7" } } ), "7" );
    EXPECT_EQ( replacePlaceholders( "${Other:02}", { { "Stage", "7" } } ), "${Other:02}" );
    // a count of more than two digits is a typo, not a thousand characters in an engraving
    EXPECT_EQ( replacePlaceholders( "${Stage:0999}", { { "Stage", "7" } } ), "7" );
    EXPECT_EQ( replacePlaceholders( "${Name:-123}", { { "Name", "12345" } } ), "12345" );
    EXPECT_EQ( replacePlaceholders( "${Name:-12}", { { "Name", "1234567890123" } } ), "234567890123" );
    // two digits after the zero are still a count
    EXPECT_EQ( replacePlaceholders( "${Stage:010}", { { "Stage", "7" } } ), "0000000007" );
    EXPECT_EQ( replacePlaceholders( "${Stage:09}", { { "Stage", "7" } } ), "000000007" );
}

// UTF-8 written out byte by byte, so that the source encoding of the test does not matter
const std::string cZhangWeiMing = "\xE5\xBC\xA0\xE4\xBC\x9F\xE6\x98\x8E"; // 张伟明, three bytes a character
const std::string cWeiMing = "\xE4\xBC\x9F\xE6\x98\x8E"; // 伟明
const std::string cZhang = "\xE5\xBC\xA0"; // 张
const std::string cIvanov = "\xD0\x98\xD0\xB2\xD0\xB0\xD0\xBD\xD0\xBE\xD0\xB2"; // Иванов, two bytes a character
const std::string cNov = "\xD0\xBD\xD0\xBE\xD0\xB2"; // нов
const std::string cIva = "\xD0\x98\xD0\xB2\xD0\xB0"; // Ива
const std::string cOrder = "\xE8\xAE\xA2\xE5\x8D\x95"; // 订单

TEST( SmileInspectorTests_StringUtils, CharactersAreCountedInUtf8 )
{
    EXPECT_EQ( utf8Length( cZhangWeiMing ), 3u );
    EXPECT_EQ( utf8Length( cIvanov ), 6u );
    EXPECT_EQ( utf8Length( "A26338" ), 6u );
    EXPECT_EQ( utf8Head( cZhangWeiMing, 1 ), cZhang );
    EXPECT_EQ( utf8Head( cZhangWeiMing, 5 ), cZhangWeiMing );
    EXPECT_EQ( utf8Head( cZhangWeiMing, 0 ), "" );
    EXPECT_EQ( utf8Tail( cZhangWeiMing, 2 ), cWeiMing );
    EXPECT_EQ( utf8Tail( cIvanov, 3 ), cNov );
    EXPECT_EQ( utf8Tail( cIvanov, 10 ), cIvanov );
    EXPECT_EQ( utf8Tail( cIvanov, 0 ), "" );
}

TEST( SmileInspectorTests_StringUtils, TheModifiersCountCharactersNotBytes )
{
    // the last characters of a Chinese or a Cyrillic name are whole letters, never half of one
    EXPECT_EQ( replacePlaceholders( "${Name:-2}", { { "Name", cZhangWeiMing } } ), cWeiMing );
    EXPECT_EQ( replacePlaceholders( "${Name:-3}", { { "Name", cIvanov } } ), cNov );
    EXPECT_EQ( replacePlaceholders( "${Name:+1}", { { "Name", cZhangWeiMing } } ), cZhang );
    EXPECT_EQ( replacePlaceholders( "${Name:+3}", { { "Name", cIvanov } } ), cIva );
    EXPECT_EQ( replacePlaceholders( "${Name:nospaces:+3}", { { "Name", " " + cIvanov } } ), cIva );
    // the A0 that ends Р is a byte of a letter, not a no-break space
    const std::string cRoman = "\xD0\xA0\xD0\xBE\xD0\xBC\xD0\xB0\xD0\xBD"; // Роман
    EXPECT_EQ( replacePlaceholders( "${Name:nospaces}", { { "Name", cRoman } } ), cRoman );
    // a no-break space of a pasted name and the ideographic one of a Chinese name go whole
    EXPECT_EQ( replacePlaceholders( "${Name:nospaces}", { { "Name", "De\xC2\xA0la Cruz" } } ), "DelaCruz" );
    EXPECT_EQ(
        replacePlaceholders( "${Name:nospaces}", { { "Name", cZhang + "\xE3\x80\x80" + cWeiMing } } ), cZhangWeiMing );
    // the narrow no-break space of French typography, a thin one and a zero-width one
    EXPECT_EQ( replacePlaceholders( "${Name:nospaces:+3}", { { "Name", "De\xE2\x80\xAFla Cruz" } } ), "Del" );
    const std::string cThinSpace = "\xE2\x80\x89"; // U+2009
    const std::string cZeroWidthSpace = "\xE2\x80\x8B"; // U+200B
    EXPECT_EQ(
        replacePlaceholders( "${Name:nospaces}", { { "Name", "a" + cThinSpace + "b" + cZeroWidthSpace } } ), "ab" );
    // broken UTF-8 is kept as it is: a lone lead byte or a stray continuation byte is no space
    const std::string cLoneLead = "\xC2";
    const std::string cStrayContinuation = "\xA0";
    EXPECT_EQ( replacePlaceholders( "${Name:nospaces}", { { "Name", "a" + cLoneLead } } ), "a" + cLoneLead );
    EXPECT_EQ(
        replacePlaceholders( "${Name:nospaces}", { { "Name", cStrayContinuation + "a" } } ), cStrayContinuation + "a" );
    // nor is an overlong space, C0 A0 or E0 80 A0, or a five-byte lead that masks to a no-break space
    const std::string cOverlongSpace = "\xC0\xA0";
    const std::string cOverlongSpace3 = "\xE0\x80\xA0";
    const std::string cFiveByteLead = "\xF8\x80\x82\x80";
    for ( const auto& broken : { cOverlongSpace, cOverlongSpace3, cFiveByteLead } )
        EXPECT_EQ( replacePlaceholders( "${Name:nospaces}", { { "Name", "a" + broken } } ), "a" + broken );
    // the invisible characters a copied name brings: a soft hyphen, a word joiner, DEL
    const std::string cSoftHyphen = "\xC2\xAD"; // U+00AD
    const std::string cWordJoiner = "\xE2\x81\xA0"; // U+2060
    EXPECT_EQ(
        replacePlaceholders( "${Name:nospaces}", { { "Name", "De" + cSoftHyphen + "la" + cWordJoiner + "\x7F" } } ),
        "Dela" );
    // the mark of right to left a Hebrew or an Arabic name copied from a web page starts with is no character of it
    const std::string cRightToLeftMark = "\xE2\x80\x8F"; // U+200F
    EXPECT_EQ( replacePlaceholders( "${Name:nospaces:+2}", { { "Name", cRightToLeftMark + "ab" } } ), "ab" );
    // the joiners spell a Persian or an Indic name: they stay
    const std::string cZeroWidthNonJoiner = "\xE2\x80\x8C"; // U+200C
    const std::string cZeroWidthJoiner = "\xE2\x80\x8D"; // U+200D
    const std::string cJoined = "a" + cZeroWidthNonJoiner + "b" + cZeroWidthJoiner + "c";
    EXPECT_EQ( replacePlaceholders( "${Name:nospaces}", { { "Name", cJoined } } ), cJoined );
    // padded to five characters, not five bytes
    EXPECT_EQ( replacePlaceholders( "${Name:05}", { { "Name", cZhangWeiMing } } ), "00" + cZhangWeiMing );
    EXPECT_EQ( replacePlaceholders( "${Name:03}", { { "Name", cZhangWeiMing } } ), cZhangWeiMing );
    // the digits of an order number among Chinese characters
    EXPECT_EQ( replacePlaceholders( "A${Name:digits:-5}", { { "Name", cOrder + " 510-326-338" } } ), "A26338" );
}

TEST( SmileInspectorTests_StringUtils, AValueIsFinishedAfterItsModifiers )
{
    // a file name cuts its fields to 4 characters: the format reads the whole value first
    const auto cutToFour = []( const std::string&, std::string value )
    {
        return utf8Head( value, 4 );
    };
    EXPECT_EQ(
        replacePlaceholders( "${Name:digits:-5}", { { "Name", cZhangWeiMing + " 510-326-338" } }, cutToFour ), "2633" );
    EXPECT_EQ(
        replacePlaceholders( "${Name}", { { "Name", cZhangWeiMing + cIvanov } }, cutToFour ),
        cZhangWeiMing + "\xD0\x98" );
}

} // namespace Strings

} // namespace Utils
