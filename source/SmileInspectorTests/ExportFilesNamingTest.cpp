#include "SmileInspectorPlugins/ExportFilesNaming.h"

#include "DataModel/Case.h"
#include "DataModel/JawPair.h"

#include <gtest/gtest.h>

using CaseExport::makeCaseSummaryHtmlExportFileName;

namespace
{

// The case the names are made of; reset however the test ends
struct NamedCase
{
    std::shared_ptr<DataModel::JawPair> jawPair = std::make_shared<DataModel::JawPair>();

    NamedCase()
    {
        auto& theCase = DataModel::Case::instance();
        theCase.setCaseName( "Smith J" );
        theCase.setCloudCMSId( "3059170535" );
        theCase.setExternalId( "EXT-77" );
        theCase.setPatientFirstName( "Dandy" );
        theCase.setPatientLastName( "510-326-338" );
        jawPair->setRevisionName( "Setup 1" );
    }
    ~NamedCase() { DataModel::Case::instance().reset(); }
};

// the extension of a model is the user's choice: the names are compared without it
std::string sStem( const std::string& fileName )
{
    return fileName.substr( 0, fileName.rfind( '.' ) );
}

} // namespace

TEST( SmileInspectorTests_ExportFilesNaming, TheShippedTemplateNamesAsBefore )
{
    const NamedCase namedCase;
    // the template shipped before SI-4295 and the one shipped since give the same name
    for ( const std::string prefix :
          { "${CaseName}_${SetupName}_${Stage}_${Jaw}_${ContentType}",
            "${CaseName}_${SetupName}_${Stage:02}_${Jaw}_${ContentType}" } )
    {
        EXPECT_EQ(
            sStem( CaseExport::makePrintableModelExportFileName( prefix, { 1, JawType::Upper }, namedCase.jawPair ) ),
            "Smith J_Setup_1_01_Upper_PrintableModel" );
        EXPECT_EQ(
            sStem( CaseExport::makeAlignerExportFileName( prefix, { 12, JawType::Lower }, namedCase.jawPair ) ),
            "Smith J_Setup_1_12_Lower_Aligner" );
    }
}

TEST( SmileInspectorTests_ExportFilesNaming, ATemplateWithoutAContentTypeGetsOneAppended )
{
    const NamedCase namedCase;
    EXPECT_EQ(
        CaseExport::makeTrimlineExportFileName(
            "${CaseName}_${Stage}", { 3, JawType::Upper }, namedCase.jawPair, "txt" ),
        "Smith J_03_Trimline.txt" );
    // a content type with a format may no longer tell the files apart: the full type is appended all the same
    EXPECT_EQ(
        sStem(
            CaseExport::makeAlignerExportFileName(
                "${CaseName}_${ShortContentType:-1}", { 3, JawType::Upper }, namedCase.jawPair ) ),
        "Smith J_A_Aligner" );
}

TEST( SmileInspectorTests_ExportFilesNaming, TheNewPlaceholdersAndFormatsNameAFile )
{
    const NamedCase namedCase;
    EXPECT_EQ(
        sStem(
            CaseExport::makeAlignerExportFileName(
                "${CaseCode}_${Stage:02}_${JawLetter}_${ShortContentType}", { 1, JawType::Upper },
                namedCase.jawPair ) ),
        "3059170535_01_U_A" );
    EXPECT_EQ(
        sStem(
            CaseExport::makeAlignerExportFileName(
                "A${PatientLastName:digits:-5}_${JawLetter}${Stage:02}_${ShortContentType}", { 10, JawType::Lower },
                namedCase.jawPair ) ),
        "A26338_L10_A" );
    EXPECT_EQ(
        sStem(
            CaseExport::makeAlignerExportFileName(
                "${ExternalId}_${PatientName}_${ContentType}", { 2, JawType::Upper }, namedCase.jawPair ) ),
        "EXT-77_Dandy 510-326-338_Aligner" );
}

TEST( SmileInspectorTests_ExportFilesNaming, AFieldIsCutAfterItsFormatHasReadIt )
{
    const NamedCase namedCase;
    // a last name longer than a field of a file name, the order number at its end
    DataModel::Case::instance().setPatientLastName( std::string( 80, 'x' ) + " 510-326-338" );
    EXPECT_EQ(
        sStem(
            CaseExport::makeAlignerExportFileName(
                "${PatientLastName:digits:-5}_${ShortContentType}", { 1, JawType::Upper }, namedCase.jawPair ) ),
        "26338_A" );
    // without a format the field is cut to 64 bytes, as the case name always was
    EXPECT_EQ(
        sStem(
            CaseExport::makeAlignerExportFileName(
                "${PatientLastName}_${ShortContentType}", { 1, JawType::Upper }, namedCase.jawPair ) ),
        std::string( 64, 'x' ) + "_A" );
}

TEST( SmileInspectorTests_ExportFilesNaming, CaseSummaryCarriesTheCaseId )
{
    EXPECT_EQ( makeCaseSummaryHtmlExportFileName( "4f2a91c7" ), "CaseSummary_4f2a91c7.html" );
    EXPECT_EQ( makeCaseSummaryHtmlExportFileName( "John Smith" ), "CaseSummary_John Smith.html" );
}

TEST( SmileInspectorTests_ExportFilesNaming, CaseSummaryReplacesWhatAFileNameCannotHold )
{
    EXPECT_EQ( makeCaseSummaryHtmlExportFileName( "Smith: A/B\\C?" ), "CaseSummary_Smith_ A_B_C_.html" );
}

TEST( SmileInspectorTests_ExportFilesNaming, CaseSummaryCutsALongIdOnACharacterBoundary )
{
    EXPECT_EQ(
        makeCaseSummaryHtmlExportFileName( std::string( 100, 'a' ) ),
        "CaseSummary_" + std::string( 64, 'a' ) + ".html" );

    std::string cyrillic;
    for ( int i = 0; i < 40; ++i )
        cyrillic += "\xD0\x96"; // Ж, two bytes
    EXPECT_EQ( makeCaseSummaryHtmlExportFileName( cyrillic ), "CaseSummary_" + cyrillic.substr( 0, 64 ) + ".html" );
}

TEST( SmileInspectorTests_ExportFilesNaming, CaseSummaryOfACaseWithNoIdKeepsThePrefix )
{
    EXPECT_EQ( makeCaseSummaryHtmlExportFileName( "" ), "CaseSummary_.html" );
}

TEST( SmileInspectorTests_ExportFilesNaming, OnlyAContentTypeWithoutAFormatIsTheContentType )
{
    EXPECT_TRUE( CaseExport::hasContentTypePlaceholder( "${CaseName}_${ContentType}" ) );
    EXPECT_TRUE( CaseExport::hasContentTypePlaceholder( "${CaseName}_${ShortContentType}" ) );
    // a format may drop what tells the files apart: the teeth 11 and 21 would both be "1"
    EXPECT_FALSE( CaseExport::hasContentTypePlaceholder( "${CaseName}_${ShortContentType:-1}" ) );
    EXPECT_FALSE( CaseExport::hasContentTypePlaceholder( "${ContentType:digits}_${Stage:02}" ) );
    EXPECT_FALSE( CaseExport::hasContentTypePlaceholder( "${CaseName}_${Stage:02}_${Jaw}" ) );
    EXPECT_FALSE( CaseExport::hasContentTypePlaceholder( "${ContentTypeX}" ) );
}
