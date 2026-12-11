#include "DataModel/Case.h"
#include "DataModel/CaseObjects.h"
#include "DataModel/Jaw.h"
#include "DataModel/JawPair.h"
#include "DataModel/PrintableModel.h"

#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRSerializer.h"
#include "MRMesh/MRUniqueTemporaryFolder.h"

#include <gtest/gtest.h>

namespace
{

const MR::AffineXf3f cArticulation = MR::AffineXf3f::translation( { 0.f, 0.f, 1.f } );

// the first json, as loadFromFolder takes it
std::filesystem::path sFindCaseJson( const std::filesystem::path& caseFolder )
{
    std::filesystem::path caseJsonPath;
    for ( const auto& entry : std::filesystem::directory_iterator( caseFolder ) )
        if ( caseJsonPath.empty() && entry.path().extension() == ".json" )
            caseJsonPath = entry.path();
    return caseJsonPath;
}

// the version is written over after the save, which always writes the current one
void sSaveArticulatedCase( const std::filesystem::path& caseFolder, const int dataModelVersion )
{
    auto upperJaw = std::make_shared<DataModel::Jaw>();
    upperJaw->setJawType( JawType::Upper );
    upperJaw->setArticulation( cArticulation );
    auto jawPair = std::make_shared<DataModel::JawPair>();
    jawPair->addChild( upperJaw );
    auto metadata = std::make_shared<DataModel::CaseMetadata>();
    metadata->setName( "CaseMetadata" );
    MR::Object caseRoot;
    caseRoot.setName( "Case" );
    caseRoot.addChild( jawPair );
    caseRoot.addChild( metadata );
    ASSERT_TRUE( DataModel::saveToFolder( caseRoot, caseFolder, DataModel::CaseFileType::Autosave ) );

    const std::filesystem::path caseJsonPath = sFindCaseJson( caseFolder );
    ASSERT_FALSE( caseJsonPath.empty() );
    auto caseJson = MR::deserializeJsonValue( caseJsonPath );
    ASSERT_TRUE( caseJson );
    ( *caseJson )["DataModelVersion"] = dataModelVersion;
    ASSERT_TRUE( MR::serializeJsonValue( *caseJson, caseJsonPath ) );
}

struct OpenedUpperJaw
{
    bool articulated = false;
    MR::AffineXf3f xf;
};

OpenedUpperJaw sOpenUpperJaw( const std::filesystem::path& caseFolder )
{
    auto& caseInstance = DataModel::Case::instance();
    const bool opened =
        caseInstance.loadFromFolder( caseFolder, DataModel::CaseFileType::Autosave, {}, {}, {} ).has_value();
    EXPECT_TRUE( opened );
    const auto upperJaw = opened ? DataModel::getJaw( caseInstance.getJawPairs().front(), JawType::Upper ) : nullptr;
    EXPECT_TRUE( upperJaw );
    OpenedUpperJaw openedUpperJaw;
    if ( upperJaw )
        openedUpperJaw = { .articulated = upperJaw->isArticulated(), .xf = upperJaw->xf() };
    caseInstance.reset();
    return openedUpperJaw;
}

} // namespace

TEST( SmileInspectorTests_CaseTree, ReadCarriesTheVersionTheFileWasWrittenIn )
{
    const MR::UniqueTemporaryFolder caseFolder;
    ASSERT_NO_FATAL_FAILURE( sSaveArticulatedCase( caseFolder, 5 ) );

    const auto caseTree = DataModel::loadFromFolder( caseFolder, DataModel::CaseFileType::Autosave );
    ASSERT_TRUE( caseTree );
    EXPECT_TRUE( caseTree->root );
    EXPECT_EQ( caseTree->dataModelVersion, 5 );
}

TEST( SmileInspectorTests_CaseTree, CaseOfVersion4IsUpgradedOnOpen )
{
    const MR::UniqueTemporaryFolder caseFolder;
    ASSERT_NO_FATAL_FAILURE( sSaveArticulatedCase( caseFolder, 4 ) );
    // the 4->5 step drops an articulation a pair without crowns and directions cannot have had
    const OpenedUpperJaw openedUpperJaw = sOpenUpperJaw( caseFolder );
    EXPECT_FALSE( openedUpperJaw.articulated );
    EXPECT_EQ( openedUpperJaw.xf, MR::AffineXf3f() );
}

TEST( SmileInspectorTests_CaseTree, CaseOfVersion5KeepsItsArticulation )
{
    const MR::UniqueTemporaryFolder caseFolder;
    ASSERT_NO_FATAL_FAILURE( sSaveArticulatedCase( caseFolder, 5 ) );
    const OpenedUpperJaw openedUpperJaw = sOpenUpperJaw( caseFolder );
    EXPECT_TRUE( openedUpperJaw.articulated );
    EXPECT_EQ( openedUpperJaw.xf, cArticulation );
}

TEST( SmileInspectorTests_CaseTree, PrintableModelKeepsItsInterproximalRegion )
{
    auto printableModel = std::make_shared<DataModel::PrintableModel>();
    printableModel->setMesh( std::make_shared<MR::Mesh>( MR::makeUVSphere( 1.f, 8, 8 ) ) );
    DataModel::PrintableModelRegions regions;
    regions.interproximal = MR::FaceBitSet( printableModel->meshPtr()->topology.faceSize() );
    regions.interproximal.set( MR::FaceId( 3 ) );
    regions.interproximal.set( MR::FaceId( 7 ) );
    printableModel->setRegions( regions );
    MR::Object caseRoot;
    caseRoot.setName( "Case" );
    caseRoot.addChild( printableModel );
    const MR::UniqueTemporaryFolder caseFolder;
    ASSERT_TRUE( DataModel::saveToFolder( caseRoot, caseFolder, DataModel::CaseFileType::Autosave ) );

    const auto caseTree = DataModel::loadFromFolder( caseFolder, DataModel::CaseFileType::Autosave );
    ASSERT_TRUE( caseTree ) << caseTree.error();
    const auto loaded = caseTree->root->find<DataModel::PrintableModel>();
    ASSERT_TRUE( loaded );
    EXPECT_EQ( loaded->getRegions().interproximal, regions.interproximal );
}
