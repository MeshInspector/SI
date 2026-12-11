#include "DataModel/Case.h"
#include "DataModel/TemplatePlaceholders.h"

#include "Utils/StringUtils.h"

#include <gtest/gtest.h>

namespace
{

// The case of a lab order: the order number is the last name; the case is reset however the test ends
struct LabOrderCase
{
    LabOrderCase()
    {
        auto& theCase = DataModel::Case::instance();
        theCase.setPatientFirstName( "Lab" );
        theCase.setPatientLastName( "510-326-338" );
        theCase.setExternalId( "EXT-77" );
    }
    ~LabOrderCase() { DataModel::Case::instance().reset(); }
};

std::string sTag( const std::string& text, const StageAndJaw& stageAndJaw )
{
    return Utils::Strings::replacePlaceholders( text, DataModel::templatePlaceholders( stageAndJaw ) );
}

} // namespace

TEST( SmileInspectorTests_TemplatePlaceholders, TheArgenIdTagOfALabOrderComesFromTheLastName )
{
    const LabOrderCase labOrderCase;
    const std::string tag = "A${PatientLastName:digits:-5} ${JawLetter}${Stage:02}";
    EXPECT_EQ( sTag( tag, { 1, JawType::Upper } ), "A26338 U01" );
    EXPECT_EQ( sTag( tag, { 2, JawType::Lower } ), "A26338 L02" );
    EXPECT_EQ( sTag( tag, { 9, JawType::Upper } ), "A26338 U09" );
    EXPECT_EQ( sTag( tag, { 10, JawType::Lower } ), "A26338 L10" );
    EXPECT_EQ( sTag( tag, { 0, JawType::Upper } ), "A26338 U00" );
    // the whole name gives the same digits: the first name has none
    EXPECT_EQ( sTag( "A${PatientName:digits:-5} ${JawLetter}${Stage:02}", { 1, JawType::Upper } ), "A26338 U01" );
}

TEST( SmileInspectorTests_TemplatePlaceholders, EveryTemplateGetsTheFieldsOfTheCase )
{
    const LabOrderCase labOrderCase;
    const auto values = DataModel::templatePlaceholders( { 3, JawType::Lower } );
    EXPECT_EQ( values.at( "PatientFirstName" ), "Lab" );
    EXPECT_EQ( values.at( "PatientLastName" ), "510-326-338" );
    EXPECT_EQ( values.at( "PatientName" ), "Lab 510-326-338" );
    EXPECT_EQ( values.at( "PatientInitials" ), "L5" );
    EXPECT_EQ( values.at( "ExternalId" ), "EXT-77" );
    EXPECT_EQ( values.at( "ExternalID" ), "EXT-77" );
    // plain values: a template that wrote them otherwise puts its own over these
    EXPECT_EQ( values.at( "Stage" ), "3" );
    EXPECT_EQ( values.at( "Jaw" ), "Lower" );
    EXPECT_EQ( values.at( "JawLetter" ), "L" );
}

TEST( SmileInspectorTests_TemplatePlaceholders, ANameOfOnePartHasNoSpace )
{
    const LabOrderCase labOrderCase;
    DataModel::Case::instance().setPatientFirstName( "" );
    EXPECT_EQ( DataModel::templatePlaceholders( { 1, JawType::Upper } ).at( "PatientName" ), "510-326-338" );
}

TEST( SmileInspectorTests_TemplatePlaceholders, CyrillicAndChineseInitialsAreWholeLetters )
{
    const LabOrderCase labOrderCase;
    auto& theCase = DataModel::Case::instance();
    // Иван Петров, written out byte by byte: two bytes a letter
    theCase.setPatientFirstName( "\xD0\x98\xD0\xB2\xD0\xB0\xD0\xBD" );
    theCase.setPatientLastName( "\xD0\x9F\xD0\xB5\xD1\x82\xD1\x80\xD0\xBE\xD0\xB2" );
    EXPECT_EQ( theCase.getPatientInitials(), "\xD0\x98\xD0\x9F" ); // ИП
    // 伟 张, three bytes a letter
    theCase.setPatientFirstName( "\xE4\xBC\x9F" );
    theCase.setPatientLastName( "\xE5\xBC\xA0" );
    EXPECT_EQ(
        DataModel::templatePlaceholders( { 1, JawType::Upper } ).at( "PatientInitials" ), "\xE4\xBC\x9F\xE5\xBC\xA0" );
}

// SI-4564: a text that names the patient is written to the log as its template
TEST( SmileInspectorTests_TemplatePlaceholders, TextForLogIsTheTemplateWhenItNamesThePatient )
{
    EXPECT_EQ( DataModel::templateTextForLog( "${PatientName} ${Stage}", "Ivan Ivanov 3" ), "${PatientName} ${Stage}" );
    EXPECT_EQ(
        DataModel::templateTextForLog( "A${PatientLastName:digits:-5}", "A26338" ), "A${PatientLastName:digits:-5}" );
    EXPECT_EQ( DataModel::templateTextForLog( "${PatientFirstName}", "Ivan" ), "${PatientFirstName}" );
    EXPECT_EQ( DataModel::templateTextForLog( "${ExternalId}-${Jaw}", "EXT-77-Upper" ), "${ExternalId}-${Jaw}" );
    EXPECT_EQ( DataModel::templateTextForLog( "${ExternalID}", "EXT-77" ), "${ExternalID}" );
}

TEST( SmileInspectorTests_TemplatePlaceholders, TextForLogIsTheTextOtherwise )
{
    EXPECT_EQ( DataModel::templateTextForLog( "${CaseName} ${Stage:02}/${MaxStage}", "pashem 03/12" ), "pashem 03/12" );
    EXPECT_EQ( DataModel::templateTextForLog( "${CaseCode} ${JawLetter}", "3059170535 U" ), "3059170535 U" );
    // initials tell too little to count, and a name that only begins as one of patient's is another placeholder
    EXPECT_EQ( DataModel::templateTextForLog( "${PatientInitials} ${Stage}", "II 3" ), "II 3" );
    EXPECT_EQ( DataModel::templateTextForLog( "${PatientNameOfLab}", "Lab" ), "Lab" );
    EXPECT_EQ( DataModel::templateTextForLog( "no placeholders", "no placeholders" ), "no placeholders" );
}
