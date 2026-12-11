#include "DentalGeometry/GingivaGeneration.h"

#include "DataModel/Case.h"
#include "DataModel/CaseObjects.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/FakeGingiva.h"
#include "DataModel/Jaw.h"
#include "DataModel/JawPair.h"

#include "Utils/JsonReflections.h"

#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <gtest/gtest.h>

namespace
{

const DataModel::GingivaBaseSettings cOldCaseBase{
    .occlusalDirection = MR::Vector3f( 0.f, 0.f, 1.f ),
    .facialDirection = MR::Vector3f( 0.f, 1.f, 0.f ),
    .occlusalPlanePoint = MR::Vector3f( 1.f, 2.f, 3.f ),
    .bottomInclinationAngle = 0.125f,
    .baseOcclusalShift = -17.5f,
    .baseWidth = 5.5f,
    .baseLingualShift = 2.25f };

// a fake gingiva as a case of version 7 wrote it: the base inside the generator params and beside them
Json::Value makeOldCaseFakeGingivaJson()
{
    Json::Value root;
    root["GeneratorParams"]["baseOcclusalShift"] = cOldCaseBase.baseOcclusalShift;
    root["GeneratorParams"]["baseWidth"] = cOldCaseBase.baseWidth;
    root["GeneratorParams"]["baseLingualShift"] = cOldCaseBase.baseLingualShift;
    root["GeneratorParams"]["bottomInclinationAngle"] = cOldCaseBase.bottomInclinationAngle;
    root["GeneratorParamsOcclusalDirection"] =
        MLHelpers::JsonReflection::serializeObject( cOldCaseBase.occlusalDirection );
    root["GeneratorParamsFacialDirection"] = MLHelpers::JsonReflection::serializeObject( cOldCaseBase.facialDirection );
    root["GeneratorParamsOcclusalPlanePoint"] =
        MLHelpers::JsonReflection::serializeObject( cOldCaseBase.occlusalPlanePoint );
    return root;
}

std::shared_ptr<DataModel::FakeGingiva> makeOldCaseFakeGingiva()
{
    auto fakeGingiva = std::make_shared<DataModel::FakeGingiva>();
    DataModel::DeserializationGuard guard( DataModel::CaseFileType::Default, 7 );
    fakeGingiva->deserializeFieldsDental_( makeOldCaseFakeGingivaJson() );
    return fakeGingiva;
}

std::shared_ptr<DataModel::JawPair> makeUpperJawPairWithFakeGingiva(
    const std::shared_ptr<DataModel::FakeGingiva>& fakeGingiva )
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    auto jaw = std::make_shared<DataModel::Jaw>();
    jaw->setJawType( JawType::Upper );
    jawPair->addChild( jaw );
    DataModel::addFakeGingiva( jawPair, JawType::Upper, fakeGingiva );
    return jawPair;
}

// the version is written over after the save, which always writes the current one
void sSaveCaseOfVersion(
    const std::filesystem::path& caseFolder, const std::shared_ptr<DataModel::JawPair>& jawPair,
    const int dataModelVersion )
{
    auto metadata = std::make_shared<DataModel::CaseMetadata>();
    metadata->setName( "CaseMetadata" );
    MR::Object caseRoot;
    caseRoot.setName( "Case" );
    caseRoot.addChild( jawPair );
    caseRoot.addChild( metadata );
    ASSERT_TRUE( DataModel::saveToFolder( caseRoot, caseFolder, DataModel::CaseFileType::Autosave ) );

    std::filesystem::path caseJsonPath;
    for ( const auto& entry : std::filesystem::directory_iterator( caseFolder ) )
        if ( caseJsonPath.empty() && entry.path().extension() == ".json" )
            caseJsonPath = entry.path();
    ASSERT_FALSE( caseJsonPath.empty() );
    auto caseJson = MR::deserializeJsonValue( caseJsonPath );
    ASSERT_TRUE( caseJson );
    ( *caseJson )["DataModelVersion"] = dataModelVersion;
    ASSERT_TRUE( MR::serializeJsonValue( *caseJson, caseJsonPath ) );
}

std::optional<DataModel::GingivaBaseSettings> sOpenedUpperJawBase( const std::filesystem::path& caseFolder )
{
    auto& caseInstance = DataModel::Case::instance();
    const bool opened =
        caseInstance.loadFromFolder( caseFolder, DataModel::CaseFileType::Autosave, {}, {}, {} ).has_value();
    EXPECT_TRUE( opened );
    const auto upperJaw = opened ? DataModel::getJaw( caseInstance.getJawPairs().front(), JawType::Upper ) : nullptr;
    EXPECT_TRUE( upperJaw );
    std::optional<DataModel::GingivaBaseSettings> upperJawBase;
    if ( upperJaw )
        upperJawBase = upperJaw->getGingivaBase();
    caseInstance.reset();
    return upperJawBase;
}

} // namespace

TEST( SmileInspectorTests_GingivaBaseMigration, FakeGingivaOfAnOldCaseReadsTheBaseItKept )
{
    const auto fakeGingiva = makeOldCaseFakeGingiva();
    EXPECT_EQ( fakeGingiva->getGeneratorParams().deprecatedGingivaBase(), cOldCaseBase );
}

TEST( SmileInspectorTests_GingivaBaseMigration, NewParamsOfAFakeGingivaDropTheBaseAndWriteNoneOfIt )
{
    const auto fakeGingiva = makeOldCaseFakeGingiva();
    fakeGingiva->setGeneratorParams( fakeGingiva->getGeneratorParams() );
    EXPECT_FALSE( fakeGingiva->getGeneratorParams().deprecatedGingivaBase() );

    Json::Value root;
    fakeGingiva->serializeFields_( root );
    EXPECT_TRUE( root["GeneratorParams"].isMember( "baseWidth" ) );
    EXPECT_TRUE( root["GeneratorParams"]["baseWidth"].isNull() );
    EXPECT_FALSE( root.isMember( "GeneratorParamsOcclusalDirection" ) );
}

TEST( SmileInspectorTests_GingivaBaseMigration, PresetWithoutTheBaseKeysIsReadStrictly )
{
    Json::Value presetJson = MLHelpers::JsonReflection::serializeObject( FakeGingivaGeneratorParams{} );
    for ( const char* baseKey : { "baseOcclusalShift", "baseWidth", "baseLingualShift", "bottomInclinationAngle" } )
        presetJson.removeMember( baseKey );

    FakeGingivaGeneratorParams preset;
    MLHelpers::JsonReflection::deserializeObject( preset, presetJson );
    EXPECT_FALSE( preset.deprecatedGingivaBase() );
}

TEST( SmileInspectorTests_GingivaBaseMigration, JawTakesTheBaseItsFakeGingivaKept )
{
    const auto fakeGingiva = makeOldCaseFakeGingiva();
    const auto jawPair = makeUpperJawPairWithFakeGingiva( fakeGingiva );
    EXPECT_EQ( SI::getGingivaBaseOfJaw( jawPair, JawType::Upper ), cOldCaseBase );

    DataModel::takeDeprecatedGingivaBase( jawPair, JawType::Upper );
    EXPECT_EQ( DataModel::getJaw( jawPair, JawType::Upper )->getGingivaBase(), cOldCaseBase );
    EXPECT_FALSE( fakeGingiva->getGeneratorParams().deprecatedGingivaBase() );
    EXPECT_EQ( SI::getGingivaBaseOfJaw( jawPair, JawType::Upper ), cOldCaseBase );
}

TEST( SmileInspectorTests_GingivaBaseMigration, JawWithoutAFakeGingivaIsLeftAsIs )
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    auto jaw = std::make_shared<DataModel::Jaw>();
    jaw->setJawType( JawType::Upper );
    jawPair->addChild( jaw );

    DataModel::takeDeprecatedGingivaBase( jawPair, JawType::Upper );
    EXPECT_FALSE( jaw->getGingivaBase() );
}

TEST( SmileInspectorTests_GingivaBaseMigration, JawKeepsTheBaseItHasAlready )
{
    const auto fakeGingiva = makeOldCaseFakeGingiva();
    const auto jawPair = makeUpperJawPairWithFakeGingiva( fakeGingiva );
    DataModel::GingivaBaseSettings editedBase = cOldCaseBase;
    editedBase.baseWidth = 7.f;
    DataModel::getJaw( jawPair, JawType::Upper )->setGingivaBase( editedBase );

    DataModel::takeDeprecatedGingivaBase( jawPair, JawType::Upper );
    EXPECT_EQ( DataModel::getJaw( jawPair, JawType::Upper )->getGingivaBase(), editedBase );
    EXPECT_FALSE( fakeGingiva->getGeneratorParams().deprecatedGingivaBase() );
}

TEST( SmileInspectorTests_GingivaBaseMigration, CaseOfVersion7MovesTheBaseToTheJawOnOpen )
{
    const MR::UniqueTemporaryFolder caseFolder;
    ASSERT_NO_FATAL_FAILURE(
        sSaveCaseOfVersion( caseFolder, makeUpperJawPairWithFakeGingiva( makeOldCaseFakeGingiva() ), 7 ) );

    // the directions are not written any more, so only the values kept in the params come back
    const auto upperJawBase = sOpenedUpperJawBase( caseFolder );
    ASSERT_TRUE( upperJawBase );
    EXPECT_EQ( upperJawBase->baseOcclusalShift, cOldCaseBase.baseOcclusalShift );
    EXPECT_EQ( upperJawBase->baseWidth, cOldCaseBase.baseWidth );
    EXPECT_EQ( upperJawBase->baseLingualShift, cOldCaseBase.baseLingualShift );
    EXPECT_EQ( upperJawBase->bottomInclinationAngle, cOldCaseBase.bottomInclinationAngle );
}

TEST( SmileInspectorTests_GingivaBaseMigration, CaseOfVersion8IsNotUpgraded )
{
    const MR::UniqueTemporaryFolder caseFolder;
    ASSERT_NO_FATAL_FAILURE(
        sSaveCaseOfVersion( caseFolder, makeUpperJawPairWithFakeGingiva( makeOldCaseFakeGingiva() ), 8 ) );
    EXPECT_FALSE( sOpenedUpperJawBase( caseFolder ) );
}
