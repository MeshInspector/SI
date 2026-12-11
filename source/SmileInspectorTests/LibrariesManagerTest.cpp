#include "DataModelUtils/LibrariesManager.h"

#include "MRMesh/MRSerializer.h"

#include <gtest/gtest.h>

#include <string>

namespace
{

Json::Value sParse( const std::string& text )
{
    auto root = MR::deserializeJsonValue( text );
    EXPECT_TRUE( root.has_value() );
    return root ? *root : Json::Value();
}

constexpr size_t cAllCaseTypes = size_t( Utils::CaseType::_count );

} // namespace

using Libraries::caseTypesForFile;

// The fixture base record of a manifest names no case type at all, and reading it used to throw
TEST( SmileInspectorTests_LibrariesManager, NoDescriptionMeansEveryCaseType )
{
    EXPECT_EQ( caseTypesForFile( Json::Value() ).size(), cAllCaseTypes );
}

TEST( SmileInspectorTests_LibrariesManager, NoCaseTypeKeyMeansEveryCaseType )
{
    EXPECT_EQ( caseTypesForFile( sParse( "{}" ) ).size(), cAllCaseTypes );
}

TEST( SmileInspectorTests_LibrariesManager, AnEmptyListOrStringMeansEveryCaseType )
{
    EXPECT_EQ( caseTypesForFile( sParse( R"({ "caseType": [] })" ) ).size(), cAllCaseTypes );
    EXPECT_EQ( caseTypesForFile( sParse( R"({ "caseType": "" })" ) ).size(), cAllCaseTypes );
}

TEST( SmileInspectorTests_LibrariesManager, AListNamesItsCaseTypes )
{
    const auto caseTypes = caseTypesForFile( sParse( R"({ "caseType": [ "Orthodontical", "Retainer" ] })" ) );
    ASSERT_EQ( caseTypes.size(), 2u );
    EXPECT_EQ( caseTypes[0], Utils::CaseType::Orthodontical );
    EXPECT_EQ( caseTypes[1], Utils::CaseType::Retainer );
}
