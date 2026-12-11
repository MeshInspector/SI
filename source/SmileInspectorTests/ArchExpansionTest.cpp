#include "DentalGeometry/TeethPositioning.h"

#include "DataModel/DentalBitset.h"
#include "DataModel/DentalContainer.h"
#include "DataModel/Tooth.h"
#include "DataModel/ToothId.h"
#include "DataModel/TreatmentPlanStrategy.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRConstants.h"
#include "MRMesh/MRCube.h"
#include "MRMesh/MRMatrix3.h"
#include "MRMesh/MRMesh.h"

#include <gtest/gtest.h>

#include <cmath>
#include <memory>
#include <vector>

namespace
{

using TeethPositioning::ArchExpansionMode;

const MR::Vector3f cOcclusalDir = MR::Vector3f::plusZ();

DentalBitset fdiSet( const std::vector<int>& fdis )
{
    return DentalBitset::fromFdiVector( fdis );
}

// A 10 mm cube standing for a tooth: mesial along x, buccal along y, occlusal along z, origin at its centre.
std::shared_ptr<DataModel::Tooth> cubeTooth( const ToothID id )
{
    MR::Mesh mesh = MR::makeCube( MR::Vector3f::diagonal( 10.f ), MR::Vector3f::diagonal( -5.f ) );
    auto tooth = std::make_shared<DataModel::Tooth>();
    tooth->setToothID( id );
    tooth->setCrownFaces( mesh.topology.getValidFaces() );
    tooth->setMesh( std::make_shared<MR::Mesh>( std::move( mesh ) ) );
    tooth->setAnatomicalBasis( {} );
    return tooth;
}

DentalContainer<std::shared_ptr<DataModel::Tooth>> cubeTeeth( const DentalBitset& ids )
{
    DentalContainer<std::shared_ptr<DataModel::Tooth>> teeth;
    for ( const ToothID id : ids )
        teeth[id] = cubeTooth( id );
    return teeth;
}

// every tooth still in its initial position, so the whole restriction is left to it
DentalContainer<MR::AffineXf3f> initialTransforms( const DentalBitset& ids )
{
    DentalContainer<MR::AffineXf3f> transforms;
    for ( const ToothID id : ids )
        transforms[id] = MR::AffineXf3f{};
    return transforms;
}

DataModel::ClinicalRestriction buccalRestriction( const float negativeLimit, const float positiveLimit )
{
    DataModel::ClinicalRestriction restriction;
    restriction.negativeLimits.buccal.value = negativeLimit;
    restriction.positiveLimits.buccal.value = positiveLimit;
    return restriction;
}

// the upper right quadrant counts buccal movement as positive, so the limits read as they are written
const ToothID cRoomyTooth = ToothID::fromFdi( 11 );
const ToothID cTightTooth = ToothID::fromFdi( 12 );

DentalContainer<DataModel::ClinicalRestriction> roomyAndTightRestrictions()
{
    DentalContainer<DataModel::ClinicalRestriction> restrictions;
    restrictions[cRoomyTooth] = buccalRestriction( -4.f, 2.f );
    restrictions[cTightTooth] = buccalRestriction( -1.f, 1.f );
    return restrictions;
}

DentalContainer<float> expansionDistances(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalBitset& movable, const float distance,
    const ArchExpansionMode mode, const DentalContainer<DataModel::ClinicalRestriction>& restrictions = {} )
{
    return TeethPositioning::archExpansionDistances(
        teeth, movable, initialTransforms( teeth.index() ), cOcclusalDir, distance, mode, restrictions );
}

} // namespace

TEST( SmileInspectorTests_ArchExpansion, TheDirectionIsTheBuccalDirectionOfTheTooth )
{
    const auto direction = TeethPositioning::archExpansionDirection( *cubeTooth( cRoomyTooth ), {}, cOcclusalDir );
    EXPECT_NEAR( direction.x, 0.f, 1e-5f );
    EXPECT_NEAR( direction.y, 1.f, 1e-5f );
    EXPECT_NEAR( direction.z, 0.f, 1e-5f );
}

TEST( SmileInspectorTests_ArchExpansion, TheDirectionOfATiltedToothStaysInTheOcclusalPlane )
{
    const MR::AffineXf3f tilt = MR::AffineXf3f::linear( MR::Matrix3f::rotation( MR::Vector3f::plusX(), MR::PI_F / 6 ) );
    const auto direction = TeethPositioning::archExpansionDirection( *cubeTooth( cRoomyTooth ), tilt, cOcclusalDir );
    EXPECT_NEAR( direction.z, 0.f, 1e-5f );
    EXPECT_NEAR( direction.length(), 1.f, 1e-5f );
    EXPECT_GT( direction.y, 0.f );
}

TEST( SmileInspectorTests_ArchExpansion, SimpleMovesEveryMovableToothTheWholeDistance )
{
    const auto teeth = cubeTeeth( fdiSet( { 11, 12, 13 } ) );
    const auto distances = expansionDistances( teeth, teeth.index(), 0.5f, ArchExpansionMode::Simple );
    EXPECT_EQ( distances.index(), teeth.index() );
    for ( const auto& distanceIt : distances )
        EXPECT_FLOAT_EQ( *distanceIt, 0.5f );
}

TEST( SmileInspectorTests_ArchExpansion, TheTeethOutsideMovableAreLeftOut )
{
    const auto teeth = cubeTeeth( fdiSet( { 11, 12, 13 } ) );
    const auto distances = expansionDistances( teeth, fdiSet( { 11, 13 } ), 0.5f, ArchExpansionMode::Simple );
    EXPECT_EQ( distances.index(), fdiSet( { 11, 13 } ) );
}

TEST( SmileInspectorTests_ArchExpansion, ExpandMovesTheToothOutwardsAndShrinkInwards )
{
    const auto teeth = cubeTeeth( fdiSet( { 11 } ) );
    for ( const float distance : { 0.5f, -0.5f } )
    {
        auto transforms = initialTransforms( teeth.index() );
        DentalContainer<float> distances;
        distances[cRoomyTooth] = distance;
        TeethPositioning::expandArch( teeth, distances, transforms, cOcclusalDir );
        EXPECT_NEAR( transforms[cRoomyTooth].b.x, 0.f, 1e-5f );
        EXPECT_NEAR( transforms[cRoomyTooth].b.y, distance, 1e-5f );
        EXPECT_NEAR( transforms[cRoomyTooth].b.z, 0.f, 1e-5f );
        EXPECT_EQ( transforms[cRoomyTooth].A, MR::Matrix3f() );
    }
}

TEST( SmileInspectorTests_ArchExpansion, TheAllowedTranslationIsTheRoomLeftToTheLimit )
{
    const auto tooth = cubeTooth( cRoomyTooth );
    const auto restriction = buccalRestriction( -4.f, 2.f );
    EXPECT_NEAR( TeethPositioning::allowedTranslation( *tooth, {}, MR::Vector3f::plusY(), restriction ), 2.f, 1e-4f );
    EXPECT_NEAR( TeethPositioning::allowedTranslation( *tooth, {}, MR::Vector3f::minusY(), restriction ), 4.f, 1e-4f );

    const auto movedTransform = MR::AffineXf3f::translation( { 0.f, 1.5f, 0.f } );
    EXPECT_NEAR(
        TeethPositioning::allowedTranslation( *tooth, movedTransform, MR::Vector3f::plusY(), restriction ), 0.5f,
        1e-4f );
}

TEST( SmileInspectorTests_ArchExpansion, AToothPastItsLimitHasNoRoomLeft )
{
    const auto transform = MR::AffineXf3f::translation( { 0.f, 3.f, 0.f } );
    EXPECT_FLOAT_EQ(
        TeethPositioning::allowedTranslation(
            *cubeTooth( cRoomyTooth ), transform, MR::Vector3f::plusY(), buccalRestriction( -4.f, 2.f ) ),
        0.f );
}

TEST( SmileInspectorTests_ArchExpansion, TheOcclusalLimitDoesNotHoldAnInclinedToothBack )
{
    const auto tooth = cubeTooth( cRoomyTooth );
    const float inclination = MR::PI_F / 12;
    tooth->setOcclusalDirection( { 0.f, -std::sin( inclination ), std::cos( inclination ) } );
    tooth->setBuccalDirection( { 0.f, std::cos( inclination ), std::sin( inclination ) } );
    auto restriction = buccalRestriction( -4.f, 2.f );
    restriction.negativeLimits.occlusal.value = 0.f;
    restriction.positiveLimits.occlusal.value = 0.f;

    const auto direction = TeethPositioning::archExpansionDirection( *tooth, {}, cOcclusalDir );
    EXPECT_NEAR(
        TeethPositioning::allowedTranslation( *tooth, {}, direction, restriction ), 2.f / std::cos( inclination ),
        1e-3f );
}

TEST( SmileInspectorTests_ArchExpansion, SmartSharesTheDistanceByTheRoomOfEachTooth )
{
    const auto teeth = cubeTeeth( fdiSet( { 11, 12 } ) );
    const auto distances =
        expansionDistances( teeth, teeth.index(), 1.f, ArchExpansionMode::Smart, roomyAndTightRestrictions() );
    EXPECT_NEAR( distances[cRoomyTooth], 1.f, 1e-4f );
    EXPECT_NEAR( distances[cTightTooth], 0.5f, 1e-4f );
}

TEST( SmileInspectorTests_ArchExpansion, SmartNeverTakesAToothPastItsRestriction )
{
    const auto teeth = cubeTeeth( fdiSet( { 11, 12 } ) );
    const auto distances =
        expansionDistances( teeth, teeth.index(), 3.f, ArchExpansionMode::Smart, roomyAndTightRestrictions() );
    EXPECT_NEAR( distances[cRoomyTooth], 2.f, 1e-4f );
    EXPECT_NEAR( distances[cTightTooth], 1.f, 1e-4f );
}

TEST( SmileInspectorTests_ArchExpansion, SmartShrinkIsBoundByTheNegativeLimits )
{
    const auto teeth = cubeTeeth( fdiSet( { 11, 12 } ) );
    const auto distances =
        expansionDistances( teeth, teeth.index(), -2.f, ArchExpansionMode::Smart, roomyAndTightRestrictions() );
    EXPECT_NEAR( distances[cRoomyTooth], -2.f, 1e-4f );
    EXPECT_NEAR( distances[cTightTooth], -0.5f, 1e-4f );
}

TEST( SmileInspectorTests_ArchExpansion, SmartLeavesOutAToothAtItsLimit )
{
    const auto teeth = cubeTeeth( fdiSet( { 11, 12 } ) );
    auto transforms = initialTransforms( teeth.index() );
    transforms[cTightTooth] = MR::AffineXf3f::translation( { 0.f, 1.f, 0.f } );
    const auto distances = TeethPositioning::archExpansionDistances(
        teeth, teeth.index(), transforms, cOcclusalDir, 1.f, ArchExpansionMode::Smart, roomyAndTightRestrictions() );
    EXPECT_EQ( distances.index(), fdiSet( { 11 } ) );
}

TEST( SmileInspectorTests_ArchExpansion, SmartMovesAToothWithoutRestrictionTheWholeDistance )
{
    const auto teeth = cubeTeeth( fdiSet( { 11, 12, 13 } ) );
    const auto distances =
        expansionDistances( teeth, teeth.index(), 1.f, ArchExpansionMode::Smart, roomyAndTightRestrictions() );
    EXPECT_NEAR( distances[ToothID::fromFdi( 13 )], 1.f, 1e-4f );
}
