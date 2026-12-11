#include "DataModel/TreatmentPlanStrategy.h"
#include "DataModel/XfExtractor.h"

#include "Geometry/AngleUtils.h"

#include "Settings/global_config.h"

#include <gtest/gtest.h>

namespace
{

constexpr float cAngleEps = 1.e-4f;

DataModel::ClinicalRestriction asymmetricRestriction()
{
    DataModel::ClinicalRestriction restriction;
    restriction.negativeLimits.rotation = degToRad( -1.f );
    restriction.positiveLimits.rotation = degToRad( 5.f );
    restriction.negativeLimits.inclination = degToRad( -2.f );
    restriction.positiveLimits.inclination = degToRad( 6.f );
    restriction.negativeLimits.mesial = -0.25f;
    restriction.positiveLimits.mesial = 0.75f;
    return restriction;
}

void setRotationSignInverted( bool inverted )
{
    MLHelpers::GlobalConfig::modifyValue<bool>( "technical.InvertRotationSign", inverted );
}

} // namespace

TEST( SmileInspectorTests_DataModelRestrictions, RotationLimitsAreKeptWithDefaultSign )
{
    const DataModel::ClinicalRestriction restriction = DataModel::withRotationSignApplied( asymmetricRestriction() );

    EXPECT_NEAR( restriction.negativeLimits.rotation.degrees(), -1.f, cAngleEps );
    EXPECT_NEAR( restriction.positiveLimits.rotation.degrees(), 5.f, cAngleEps );
}

TEST( SmileInspectorTests_DataModelRestrictions, RotationLimitsAreMirroredWithInvertedSign )
{
    const bool wasInverted = XfUtils::isRotationSignInverted();
    setRotationSignInverted( true );
    const DataModel::ClinicalRestriction restriction = DataModel::withRotationSignApplied( asymmetricRestriction() );
    setRotationSignInverted( wasInverted );

    EXPECT_NEAR( restriction.negativeLimits.rotation.degrees(), -5.f, cAngleEps );
    EXPECT_NEAR( restriction.positiveLimits.rotation.degrees(), 1.f, cAngleEps );

    EXPECT_NEAR( restriction.negativeLimits.inclination.degrees(), -2.f, cAngleEps );
    EXPECT_NEAR( restriction.positiveLimits.inclination.degrees(), 6.f, cAngleEps );
    EXPECT_NEAR( restriction.negativeLimits.mesial.mm(), -0.25f, cAngleEps );
    EXPECT_NEAR( restriction.positiveLimits.mesial.mm(), 0.75f, cAngleEps );
}

namespace
{

using RestrictionPresets = std::map<std::string, std::vector<DataModel::TeethStageRestriction>>;

RestrictionPresets presetsOfTeeth( const std::vector<int>& fdis )
{
    DataModel::TeethStageRestriction teethGroup;
    for ( const int fdi : fdis )
    {
        teethGroup.tids.push_back( ToothID::fromFdi( fdi ) );
    }
    teethGroup.restriction = asymmetricRestriction();
    return { { "Normal", { teethGroup } } };
}

} // namespace

TEST( SmileInspectorTests_DataModelRestrictions, SavedPresetsAreReadBack )
{
    const Json::Value savedPresetsJson = MLHelpers::JsonReflection::serializeObject( presetsOfTeeth( { 11, 21 } ) );

    const auto readPresets = DataModel::parseRestrictionPresets( savedPresetsJson );

    ASSERT_TRUE( readPresets.has_value() ) << readPresets.error();
    ASSERT_EQ( readPresets->size(), 1 );
    ASSERT_EQ( readPresets->at( "Normal" ).size(), 1 );
    EXPECT_EQ( readPresets->at( "Normal" ).front().tids.size(), 2 );
}

TEST( SmileInspectorTests_DataModelRestrictions, ConfigDiffIsNotTakenForPresets )
{
    Json::Value configDiffJson;
    configDiffJson["technical"]["WebServices"]["dev"]["WebLCSHost"] = "192.168.88.205";

    EXPECT_FALSE( DataModel::parseRestrictionPresets( configDiffJson ).has_value() );
}

TEST( SmileInspectorTests_DataModelRestrictions, NoPresetsAreRejected )
{
    EXPECT_FALSE( DataModel::parseRestrictionPresets( Json::Value( Json::objectValue ) ).has_value() );
    EXPECT_FALSE( DataModel::parseRestrictionPresets( Json::Value( Json::arrayValue ) ).has_value() );
    EXPECT_FALSE( DataModel::parseRestrictionPresets( Json::Value( "Normal" ) ).has_value() );
}

TEST( SmileInspectorTests_DataModelRestrictions, WrongFdiIsRejected )
{
    Json::Value presetsJson = MLHelpers::JsonReflection::serializeObject( presetsOfTeeth( { 11 } ) );
    presetsJson["Normal"][0]["Fdis"][0] = 19;

    EXPECT_FALSE( DataModel::parseRestrictionPresets( presetsJson ).has_value() );
}

TEST( SmileInspectorTests_DataModelRestrictions, ToothTwiceInPresetIsRejected )
{
    const Json::Value presetsJson = MLHelpers::JsonReflection::serializeObject( presetsOfTeeth( { 11, 11 } ) );

    EXPECT_FALSE( DataModel::parseRestrictionPresets( presetsJson ).has_value() );
}

TEST( SmileInspectorTests_DataModelRestrictions, RestrictionOfWrongTypeIsRejected )
{
    Json::Value presetsJson = MLHelpers::JsonReflection::serializeObject( presetsOfTeeth( { 11 } ) );
    presetsJson["Normal"][0]["Restriction"]["MaxAngle"] = "wide";

    EXPECT_FALSE( DataModel::parseRestrictionPresets( presetsJson ).has_value() );
}

TEST( SmileInspectorTests_DataModelRestrictions, PresetNamedTwiceIsRejected )
{
    const Json::Value teethGroupsJson =
        MLHelpers::JsonReflection::serializeObject( presetsOfTeeth( { 11 } ) )["Normal"];
    Json::Value presetsJson( Json::arrayValue );
    for ( int presetCopy = 0; presetCopy < 2; ++presetCopy )
    {
        Json::Value namedPresetJson( Json::arrayValue );
        namedPresetJson.append( "Normal" );
        namedPresetJson.append( teethGroupsJson );
        presetsJson.append( namedPresetJson );
    }

    EXPECT_FALSE( DataModel::parseRestrictionPresets( presetsJson ).has_value() );
}
