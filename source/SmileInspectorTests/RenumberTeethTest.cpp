#include "DataModel/CaseObjects.h"
#include "DataModel/Crown.h"
#include "DataModel/DataModelUtils.h"
#include "DataModel/FillerData.h"
#include "DataModel/Jaw.h"
#include "DataModel/JawPair.h"
#include "DataModel/Pontic.h"
#include "DataModel/TeethIPRUtils.h"
#include "DataModel/ToothChart.h"
#include "DataModel/ToothId.h"

#include <gtest/gtest.h>

#include <memory>

namespace
{

std::shared_ptr<DataModel::JawPair> makeJawPairWithCrowns( const std::vector<int>& fdis )
{
    auto jawPair = std::make_shared<DataModel::JawPair>();
    auto jaw = std::make_shared<DataModel::Jaw>();
    jaw->setJawType( JawType::Upper );
    jawPair->addChild( jaw );

    DataModel::ToothChart chart;
    for ( const int fdi : fdis )
    {
        const ToothID id = ToothID::fromFdi( fdi );
        auto crown = std::make_shared<DataModel::Crown>();
        crown->setToothID( id );
        crown->setName( DataModel::crownObjectName( id ) );
        DataModel::addCrown( jawPair, std::move( crown ) );
        chart.setStatus( id, ToothChartStatus::Exist );
    }
    jawPair->setToothChart( std::move( chart ) );
    return jawPair;
}

// ToothID::operator< compares the internal index, not the FDI number.
// In the upper jaw index(15)=3 < index(14)=4 < index(13)=5, so FDI order
// is not canonical order. This helper always puts the smaller index first.
DataModel::ToothPairId makeCanonicalPair( const ToothID a, const ToothID b )
{
    return a < b ? DataModel::ToothPairId{ a, b } : DataModel::ToothPairId{ b, a };
}

} // namespace

TEST( SmileInspectorTests_RenumberTeeth, SwapNeighboursPreservesIPRUnderCanonicalKey )
{
    const ToothID id14 = ToothID::fromFdi( 14 );
    const ToothID id15 = ToothID::fromFdi( 15 );
    const DataModel::ToothPairId canonicalPair = makeCanonicalPair( id14, id15 );

    auto jawPair = makeJawPairWithCrowns( { 14, 15 } );
    TeethIPRUtils::setTeethIPR( 0.3f, *jawPair, canonicalPair, 1 );

    ASSERT_TRUE( jawPair->getIPR().contains( canonicalPair ) );

    DentalContainer<ToothID> mapping;
    mapping[id14] = id15;
    mapping[id15] = id14;

    const auto result = DataModel::renumberTeeth( jawPair, mapping );
    ASSERT_TRUE( result.has_value() ) << result.error();

    const auto crown14 = DataModel::getCrown( jawPair, id14 );
    const auto crown15 = DataModel::getCrown( jawPair, id15 );
    ASSERT_NE( crown14, nullptr );
    ASSERT_NE( crown15, nullptr );
    EXPECT_EQ( crown14->name(), DataModel::crownObjectName( id14 ) );
    EXPECT_EQ( crown15->name(), DataModel::crownObjectName( id15 ) );

    const auto& ipr = jawPair->getIPR();
    ASSERT_TRUE( ipr.contains( canonicalPair ) );
    const auto& stages = ipr.at( canonicalPair );
    ASSERT_TRUE( stages.contains( 1 ) );
    EXPECT_FLOAT_EQ( stages.at( 1 ), 0.3f );
}

TEST( SmileInspectorTests_RenumberTeeth, MoveCrownOntoFreeNumberTakesStatusOfFreeSlot )
{
    const ToothID id11 = ToothID::fromFdi( 11 );
    const ToothID id21 = ToothID::fromFdi( 21 );

    auto jawPair = makeJawPairWithCrowns( { 11 } );
    ASSERT_EQ( jawPair->getToothChart().getStatus( id21 ), ToothChartStatus::NotExist );

    DentalContainer<ToothID> mapping;
    mapping[id11] = id21;

    const auto result = DataModel::renumberTeeth( jawPair, mapping );
    ASSERT_TRUE( result.has_value() ) << result.error();

    const auto crown = DataModel::getCrown( jawPair, id21 );
    ASSERT_NE( crown, nullptr );
    EXPECT_EQ( crown->getToothID(), id21 );
    EXPECT_EQ( crown->name(), DataModel::crownObjectName( id21 ) );

    EXPECT_EQ( jawPair->getToothChart().getStatus( id11 ), ToothChartStatus::NotExist );
    EXPECT_EQ( jawPair->getToothChart().getStatus( id21 ), ToothChartStatus::Exist );
}

TEST( SmileInspectorTests_RenumberTeeth, InverseMappingRestoresOriginalState )
{
    const ToothID id13 = ToothID::fromFdi( 13 );
    const ToothID id14 = ToothID::fromFdi( 14 );
    const DataModel::ToothPairId pair = makeCanonicalPair( id13, id14 );

    auto jawPair = makeJawPairWithCrowns( { 13, 14 } );
    TeethIPRUtils::setTeethIPR( 0.25f, *jawPair, pair, 2 );

    ASSERT_TRUE( jawPair->getIPR().contains( pair ) );

    const std::string name13before = DataModel::getCrown( jawPair, id13 )->name();
    const std::string name14before = DataModel::getCrown( jawPair, id14 )->name();

    DentalContainer<ToothID> forward;
    forward[id13] = id14;
    forward[id14] = id13;
    ASSERT_TRUE( DataModel::renumberTeeth( jawPair, forward ).has_value() );

    DentalContainer<ToothID> inverse;
    inverse[id13] = id14;
    inverse[id14] = id13;
    ASSERT_TRUE( DataModel::renumberTeeth( jawPair, inverse ).has_value() );

    EXPECT_EQ( DataModel::getCrown( jawPair, id13 )->name(), name13before );
    EXPECT_EQ( DataModel::getCrown( jawPair, id14 )->name(), name14before );

    const auto& ipr = jawPair->getIPR();
    ASSERT_TRUE( ipr.contains( pair ) );
    EXPECT_FLOAT_EQ( ipr.at( pair ).at( 2 ), 0.25f );
}

TEST( SmileInspectorTests_RenumberTeeth, PonticMovesWithPosition )
{
    const ToothID id14 = ToothID::fromFdi( 14 );
    const ToothID id15 = ToothID::fromFdi( 15 );

    auto jawPair = makeJawPairWithCrowns( { 14, 15 } );
    const ToothID ponticId = ToothID::fromToothIndexAndBitIndex( id14.toothIndex(), 1 );
    auto pontic = std::make_shared<DataModel::Pontic>();
    pontic->setToothID( ponticId );
    pontic->setName( DataModel::ponticObjectName( ponticId ) );
    DataModel::addPontic( jawPair, pontic );

    DentalContainer<ToothID> mapping;
    mapping[id14] = id15;
    mapping[id15] = id14;

    const auto result = DataModel::renumberTeeth( jawPair, mapping );
    ASSERT_TRUE( result.has_value() ) << result.error();

    const ToothID expectedId = ToothID::fromToothIndexAndBitIndex( id15.toothIndex(), 1 );
    const auto pontics = DataModel::getPontics( jawPair, JawType::Upper );
    const auto& remappedPontic = pontics[expectedId];
    ASSERT_NE( remappedPontic, nullptr );
    EXPECT_EQ( remappedPontic->getToothID(), expectedId );
    EXPECT_EQ( remappedPontic->name(), DataModel::ponticObjectName( expectedId ) );
}

TEST( SmileInspectorTests_RenumberTeeth, FillerPairNormalisedAfterSwap )
{
    const ToothID id13 = ToothID::fromFdi( 13 );
    const ToothID id14 = ToothID::fromFdi( 14 );

    auto jawPair = makeJawPairWithCrowns( { 13, 14 } );
    const auto jaw = DataModel::getJaw( jawPair, JawType::Upper );
    ASSERT_NE( jaw, nullptr );

    const DataModel::ToothPairId canonicalPair = makeCanonicalPair( id13, id14 );
    auto fillerData = std::make_shared<DataModel::FillerData>();
    fillerData->setToothPairId( canonicalPair );
    DataModel::addFillerData( jaw, fillerData );

    DentalContainer<ToothID> mapping;
    mapping[id13] = id14;
    mapping[id14] = id13;

    const auto result = DataModel::renumberTeeth( jawPair, mapping );
    ASSERT_TRUE( result.has_value() ) << result.error();

    const auto fillerObjects = DataModel::getFillerDataObjects( jaw );
    ASSERT_EQ( fillerObjects.size(), 1u );
    const auto& newPair = fillerObjects.front()->getToothPairId();
    EXPECT_TRUE( newPair.toothId < newPair.nextToothId );
    EXPECT_EQ( newPair, canonicalPair );
}
