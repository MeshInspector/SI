#include "DentalGeometry/TeethPositioning.h"

#include "DataModel/DentalBitset.h"
#include "DataModel/DentalContainer.h"
#include "DataModel/Tooth.h"
#include "DataModel/ToothId.h"

#include "Geometry/ArchFormApproximation.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRConstants.h"
#include "MRMesh/MRCube.h"
#include "MRMesh/MRMatrix3.h"
#include "MRMesh/MRMesh.h"

#include <gtest/gtest.h>

#include <map>
#include <memory>
#include <vector>

namespace
{

DentalBitset fdiSet( const std::vector<int>& fdis )
{
    return DentalBitset::fromFdiVector( fdis );
}

// the range a Snap-On-Smile case usually carries units on
const DentalBitset cVeneerRow = DentalBitset::fromCustomRange( ToothID::fromFdi( 15 ), ToothID::fromFdi( 25 ) );

// A 10 mm cube standing for a veneer unit: mesial along x, buccal along y, occlusal along z, origin at its centre.
// Its most buccal point is then the centre of the face at y = 5, and its top level is z = 5.
std::shared_ptr<DataModel::Tooth> cubeUnit( const ToothID id )
{
    MR::Mesh mesh = MR::makeCube( MR::Vector3f::diagonal( 10.f ), MR::Vector3f::diagonal( -5.f ) );
    auto unit = std::make_shared<DataModel::Tooth>();
    unit->setToothID( id );
    unit->setCrownFaces( mesh.topology.getValidFaces() );
    unit->setMesh( std::make_shared<MR::Mesh>( std::move( mesh ) ) );
    unit->setAnatomicalBasis( {} );
    return unit;
}

DentalContainer<std::shared_ptr<DataModel::Tooth>> cubeUnits( const DentalBitset& ids )
{
    DentalContainer<std::shared_ptr<DataModel::Tooth>> units;
    for ( const ToothID id : ids )
        units[id] = cubeUnit( id );
    return units;
}

// units standing in a row along x, one every 11 mm, in the order the container iterates them
DentalContainer<MR::AffineXf3f> rowTransforms( const DentalContainer<std::shared_ptr<DataModel::Tooth>>& units )
{
    DentalContainer<MR::AffineXf3f> transforms;
    float x = 0.f;
    for ( const auto& unit : units )
    {
        transforms[unit.id()] = MR::AffineXf3f::translation( { x, 0.f, 0.f } );
        x += 11.f;
    }
    return transforms;
}

constexpr float cArchY = 20.f;
constexpr float cUnitHalfSize = 5.f;

// A straight arch along x at y = cArchY in the z = 0 plane, so every expectation below is exact.
// ArchFormTest covers the fitted arches; here the arch is a fixture, not the thing under test.
class StraightArch : public IArchForm
{
public:
    virtual std::shared_ptr<IArchForm> clone() const override { return std::make_shared<StraightArch>( *this ); }
    virtual std::shared_ptr<MR::Polyline3> buildPolyline( float ) override { return {}; }
    virtual MR::Vector3f operator()( const float t ) const override { return { t, cArchY, 0.f }; }
    virtual bool operator==( const IArchForm& other ) const override
    {
        return dynamic_cast<const StraightArch*>( &other ) != nullptr;
    }
    virtual MR::Vector3f tangentNorm( const float ) const override { return MR::Vector3f::plusX(); }
    virtual MR::Vector3f outerOrthoNorm( const float ) const override { return MR::Vector3f::plusY(); }
    virtual float getClosestPoint( const MR::Vector3f& point, const float*, float ) const override { return point.x; }
    virtual MR::Plane3f getBasePlane() const override { return { MR::Vector3f::plusZ(), 0.f }; }
    virtual MR::Matrix3f getBasis() const override { return {}; }
    virtual std::map<float, float> buildLengthMap( const float, const bool, const float, const float ) const override
    {
        return {};
    }
    virtual void modifyArchKeypoint( const KeyPoint, const MR::Vector3f& ) override {}
    virtual void modifyArchShape( const float, const MR::Vector3f& ) override {}
    virtual void applyTransform( const MR::AffineXf3f& ) override {}
    virtual const std::vector<float> getControlsPoints( const int ) const override { return {}; }
    virtual int getOriginIndex( const int ) const override { return 0; }
};

std::shared_ptr<IArchForm> straightArch()
{
    return std::make_shared<StraightArch>();
}

} // namespace

// Redistribute: the veneer tools hand it every unit of the jaw, so the pair around the midline is all that a fixed
// midline keeps in place

TEST( SmileInspectorTests_VeneerPositioning, RedistributeKeepsTheUnitsAroundTheMidline )
{
    const auto [id, nextId] = TeethPositioning::midlineTeeth( cVeneerRow );
    EXPECT_EQ( id, ToothID::fromFdi( 11 ) );
    EXPECT_EQ( nextId, ToothID::fromFdi( 21 ) );
    EXPECT_EQ( TeethPositioning::withoutMidlineTeeth( cVeneerRow ), cVeneerRow - fdiSet( { 11, 21 } ) );
}

TEST( SmileInspectorTests_VeneerPositioning, TheFixedPairIsTheMesialMostUnitOfEachSide )
{
    const auto rowWithoutCentralIncisors = cVeneerRow - fdiSet( { 11, 21 } );
    const auto [id, nextId] = TeethPositioning::midlineTeeth( rowWithoutCentralIncisors );
    EXPECT_EQ( id, ToothID::fromFdi( 12 ) );
    EXPECT_EQ( nextId, ToothID::fromFdi( 22 ) );
    EXPECT_EQ(
        TeethPositioning::withoutMidlineTeeth( rowWithoutCentralIncisors ),
        rowWithoutCentralIncisors - fdiSet( { 12, 22 } ) );
}

TEST( SmileInspectorTests_VeneerPositioning, AOneSidedRowKeepsItsMesialMostUnit )
{
    const auto rightSideOnly = fdiSet( { 15, 14, 13, 12, 11 } );
    const auto [id, nextId] = TeethPositioning::midlineTeeth( rightSideOnly );
    EXPECT_FALSE( id.isValid() );
    EXPECT_EQ( nextId, ToothID::fromFdi( 11 ) );
    EXPECT_EQ( TeethPositioning::withoutMidlineTeeth( rightSideOnly ), rightSideOnly - fdiSet( { 11 } ) );
}

// The arch tools: the veneer tools hand them every unit of the jaw, so no unit of the row is left standing

TEST( SmileInspectorTests_VeneerPositioning, TheArchToolMovesEveryUnitOfTheRowOntoTheArch )
{
    const auto units = cubeUnits( cVeneerRow );
    auto transforms = rowTransforms( units );
    const auto transformsBefore = transforms;

    TeethPositioning::placeOnArch(
        units, units.index(), transforms, straightArch(), ArchUtils::MovementType::Translation );

    for ( const auto& unit : units )
    {
        const ToothID id = unit.id();
        EXPECT_NE( transforms[id], transformsBefore[id] ) << "unit " << id.fdi() << " was left standing";
        EXPECT_NEAR( transforms[id].b.y, cArchY - cUnitHalfSize, 1e-4f ) << "unit " << id.fdi() << " missed the arch";
        EXPECT_NEAR( transforms[id].b.x, transformsBefore[id].b.x, 1e-4f );
        EXPECT_NEAR( transforms[id].b.z, transformsBefore[id].b.z, 1e-4f );
    }
}

TEST( SmileInspectorTests_VeneerPositioning, TheArchToolLeavesTheUnitsOutsideTheMovableSet )
{
    const auto units = cubeUnits( cVeneerRow );
    auto transforms = rowTransforms( units );
    const auto transformsBefore = transforms;
    const auto movable = fdiSet( { 13, 12, 11, 21, 22, 23 } );

    TeethPositioning::placeOnArch( units, movable, transforms, straightArch(), ArchUtils::MovementType::Translation );

    for ( const auto& unit : units )
    {
        const ToothID id = unit.id();
        if ( movable[id] )
            EXPECT_NEAR( transforms[id].b.y, cArchY - cUnitHalfSize, 1e-4f );
        else
            EXPECT_EQ( transforms[id], transformsBefore[id] ) << "unit " << id.fdi() << " moved while fixed";
    }
}

TEST( SmileInspectorTests_VeneerPositioning, TranslationToTheArchDoesNotTurnTheUnit )
{
    const auto units = cubeUnits( fdiSet( { 11 } ) );
    const ToothID id = ToothID::fromFdi( 11 );
    DentalContainer<MR::AffineXf3f> transforms;
    transforms[id] = MR::AffineXf3f::translation( { 3.f, 7.f, 2.f } );

    TeethPositioning::placeOnArch(
        units, units.index(), transforms, straightArch(), ArchUtils::MovementType::Translation );

    EXPECT_EQ( transforms[id].A, MR::Matrix3f() );
    EXPECT_NEAR( transforms[id].b.x, 3.f, 1e-4f );
    EXPECT_NEAR( transforms[id].b.y, cArchY - cUnitHalfSize, 1e-4f );
    EXPECT_NEAR( transforms[id].b.z, 2.f, 1e-4f );
}

TEST( SmileInspectorTests_VeneerPositioning, RotationToTheArchTurnsTheUnitAroundItsOrigin )
{
    const auto units = cubeUnits( fdiSet( { 11 } ) );
    const ToothID id = ToothID::fromFdi( 11 );
    const MR::Vector3f unitPosition{ 3.f, 7.f, 2.f };
    DentalContainer<MR::AffineXf3f> transforms;
    transforms[id] = MR::AffineXf3f::translation( unitPosition ) *
        MR::AffineXf3f::linear( MR::Matrix3f::rotation( MR::Vector3f::plusZ(), MR::PI_F / 6 ) );

    TeethPositioning::placeOnArch(
        units, units.index(), transforms, straightArch(), ArchUtils::MovementType::Rotation );

    const MR::Vector3f buccalAfter = transforms[id].linearOnly( units[id]->getBuccalDirection() ).normalized();
    EXPECT_NEAR( buccalAfter.x, 0.f, 1e-4f );
    EXPECT_NEAR( buccalAfter.y, 1.f, 1e-4f );
    EXPECT_NEAR( buccalAfter.z, 0.f, 1e-4f );

    const MR::Vector3f originAfter = transforms[id]( units[id]->getOrigin() );
    EXPECT_NEAR( originAfter.x, unitPosition.x, 1e-4f );
    EXPECT_NEAR( originAfter.y, unitPosition.y, 1e-4f );
    EXPECT_NEAR( originAfter.z, unitPosition.z, 1e-4f );
}

// Auto-leveling: the veneer tools level every unit of the jaw against the one being dragged

TEST( SmileInspectorTests_VeneerPositioning, LevelingLiftsTheUnitsToTheirLevelsRelativeToTheReference )
{
    const auto ids = fdiSet( { 13, 12, 11 } );
    const auto units = cubeUnits( ids );
    DentalContainer<MR::AffineXf3f> transforms;
    transforms[ToothID::fromFdi( 11 )] = MR::AffineXf3f::translation( { 0.f, 0.f, 0.f } );
    transforms[ToothID::fromFdi( 12 )] = MR::AffineXf3f::translation( { 11.f, 0.f, 2.f } );
    transforms[ToothID::fromFdi( 13 )] = MR::AffineXf3f::translation( { 22.f, 0.f, -3.f } );
    const std::map<ToothID, float> levels{
        { ToothID::fromFdi( 11 ), 0.f }, { ToothID::fromFdi( 12 ), 1.f }, { ToothID::fromFdi( 13 ), -1.f } };

    const auto lifted =
        TeethPositioning::level( units, ids, transforms, ToothID::fromFdi( 11 ), levels, MR::Vector3f::plusZ() );

    EXPECT_EQ( lifted.index(), fdiSet( { 13, 12 } ) ) << "the reference unit must stay where it is";
    EXPECT_NEAR( lifted[ToothID::fromFdi( 12 )].b.z, 1.f, 1e-4f );
    EXPECT_NEAR( lifted[ToothID::fromFdi( 13 )].b.z, -1.f, 1e-4f );
}

TEST( SmileInspectorTests_VeneerPositioning, LevelingLeavesTheUnitsWithoutALevelAndOutsideTheMovableSet )
{
    const auto ids = fdiSet( { 14, 13, 12, 11 } );
    const auto units = cubeUnits( ids );
    DentalContainer<MR::AffineXf3f> transforms;
    for ( const ToothID id : ids )
        transforms[id] = MR::AffineXf3f::translation( { 11.f * id.number(), 0.f, 2.f } );
    const std::map<ToothID, float> levels{
        { ToothID::fromFdi( 11 ), 0.f }, { ToothID::fromFdi( 12 ), 1.f }, { ToothID::fromFdi( 13 ), -1.f } };

    const auto lifted = TeethPositioning::level(
        units, ids - fdiSet( { 13 } ), transforms, ToothID::fromFdi( 11 ), levels, MR::Vector3f::plusZ() );

    EXPECT_EQ( lifted.index(), fdiSet( { 12 } ) );
}
