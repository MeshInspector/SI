#include "ArrowMeshUtils.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRCylinder.h"
#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRMatrix3.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshFillHole.h"
#include "MRMesh/MRMeshTrimWithPlane.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRTorus.h"

namespace
{
std::vector<MR::EdgeLoop> findBoundWithXAxisSign( const MR::Mesh& mesh, const int xSign )
{
    auto holes = MR::findRightBoundary( mesh.topology );
    holes.erase(
        std::remove_if(
            holes.begin(), holes.end(),
            [&mesh, xSign]( const MR::EdgeLoop& loop )
            {
                auto point = mesh.edgePoint( loop[0], 0 );
                return point.x * xSign < 0;
            } ),
        holes.end() );
    return holes;
}
} // namespace

namespace ArrowMeshUtils
{

MR::Mesh makeArrowMesh(
    const MR::Vector3f& center, const MR::Vector3f& position, const float radius, const float length )
{
    auto arrowMesh = MR::makeCylinderAdvanced( radius, 0.0f, 0.0f, 2.0f * MR::PI_F, length, 64 );
    arrowMesh.transform(
        MR::AffineXf3f( MR::Matrix3f::rotation( MR::Vector3f::plusZ(), position - center ), position ) );
    return arrowMesh;
}

MR::Mesh makeLineMesh(
    const MR::Vector3f& center, const MR::Vector3f& position, const float radius, const int resolution /* = 64 */ )
{
    auto lineMesh = MR::makeCylinder( radius, ( center - position ).length(), resolution );
    lineMesh.transform(
        MR::AffineXf3f::xfAround( MR::Matrix3f::rotation( MR::Vector3f::plusZ(), position - center ), center ) );
    return lineMesh;
}

MR::Mesh makeActiveArrowMesh(
    const MR::Vector3f& center, const MR::Vector3f& position, const float arrowRadius, const float length,
    const float radius, const bool doubleSide )
{
    auto mesh = makeArrowMesh( center, position, arrowRadius, length );
    auto lineMesh = makeLineMesh( center, position, radius );
    mesh.addMesh( lineMesh );
    if ( doubleSide )
    {
        MR::TrimWithPlaneParams trimParams;
        trimParams.plane =
            MR::Plane3f::fromDirAndPt( position - center, center + ( position - center ).normalized() * radius );
        MR::trimWithPlane( mesh, trimParams );
        auto backMesh = mesh;
        backMesh.mirror( MR::Plane3f::fromDirAndPt( position - center, center ) );
        mesh.addMesh( backMesh );
        auto loops = MR::findRightBoundary( mesh.topology );
        assert( loops.size() == 2 );
        MR::stitchHoles( mesh, loops[0][0], loops[1][0] );
    }
    return mesh;
}

MR::Mesh makeTorusSectorMesh(
    const float primaryRadius, const float secondaryRadius, float sector, const int primaryResolution /* = 512 */,
    const int secondaryResolution /* = 32 */ )
{
    auto rotMesh = MR::makeTorus( primaryRadius, secondaryRadius, primaryResolution, secondaryResolution );
    sector = std::min( std::fabs( sector ), MR::PI_F );

    MR::TrimWithPlaneParams trimParams;
    trimParams.plane = MR::Plane3f::fromDirAndPt(
        MR::Matrix3f::rotationFromEuler( { 0.0f, 0.0f, -sector * 0.5f } ) * MR::Vector3f::plusX(), {} );
    MR::trimWithPlane( rotMesh, trimParams );

    trimParams.plane = MR::Plane3f::fromDirAndPt(
        MR::Matrix3f::rotationFromEuler( { 0.0f, 0.0f, sector * 0.5f } ) * MR::Vector3f::minusX(), {} );
    MR::trimWithPlane( rotMesh, trimParams );
    return rotMesh;
}

MR::Mesh makeRotationArrowMesh(
    const float primaryRadius, const float secondaryRadius, const float sector, const float emptySector,
    const bool withArrow, const float arrowRadius, const float arrowLength )
{
    auto arrowMesh = makeTorusSectorMesh( primaryRadius, secondaryRadius, sector );

    if ( emptySector > 0.0f )
    {
        MR::TrimWithPlaneParams trimParams;
        trimParams.plane = MR::Plane3f::fromDirAndPt(
            MR::Matrix3f::rotationFromEuler( { 0.0f, 0.0f, -emptySector * 0.5f } ) * MR::Vector3f::minusX(), {} );
        MR::trimWithPlane( arrowMesh, trimParams );
        auto helpMeshCopy = arrowMesh;
        helpMeshCopy.mirror( MR::Plane3f::fromDirAndPt( MR::Vector3f::plusX(), {} ) );
        arrowMesh.addMesh( helpMeshCopy );
    }

    if ( withArrow )
    {
        auto arrow = makeArrowMesh( {}, MR::Vector3f::plusX(), arrowRadius, arrowLength );
        arrow.transform(
            MR::AffineXf3f::translation( MR::Vector3f::minusX() + MR::Vector3f::minusY() * primaryRadius ) );
        arrow.transform( MR::AffineXf3f::linear( MR::Matrix3f::rotationFromEuler( { 0.0f, 0.0f, sector * 0.5f } ) ) );
        arrowMesh.addMesh( arrow );
    }

    return arrowMesh;
}

MR::Mesh makeSausageMesh( const float primaryRadius, const float secondaryRadius, float sector )
{
    auto sausageMesh = makeTorusSectorMesh( primaryRadius, secondaryRadius, sector * 0.95f );

    auto sphere = MR::makeSphere( { secondaryRadius, 256 } );

    MR::TrimWithPlaneParams trimParams;
    trimParams.plane = MR::Plane3f::fromDirAndPt( MR::Vector3f::plusX(), {} );
    MR::trimWithPlane( sphere, trimParams );
    sphere.transform( MR::AffineXf3f::translation( MR::Vector3f::minusY() * primaryRadius ) );
    sphere.transform(
        MR::AffineXf3f::linear(
            MR::Matrix3f::rotationFromEuler( { 0.0f, 0.0f, sector * 0.5f + MR::PI_F * 0.001f } ) ) );

    sausageMesh.addMesh( sphere );
    sphere.mirror( MR::Plane3f::fromDirAndPt( MR::Vector3f::plusX(), {} ) );
    sausageMesh.addMesh( sphere );

    auto loops = findBoundWithXAxisSign( sausageMesh, 1 );
    assert( loops.size() == 2 );
    MR::stitchHoles( sausageMesh, loops[1][0], loops[0][0] );
    loops = findBoundWithXAxisSign( sausageMesh, -1 );
    assert( loops.size() == 2 );
    MR::stitchHoles( sausageMesh, loops[0][0], loops[1][0] );

    return sausageMesh;
}

MR::Mesh makeActiveSausageMesh(
    const float primaryRadius, const float secondaryRadius, const float sector, const float helperRadius,
    const float helperSector, const bool withArrows, const float arrowRadius, const float arrowLength,
    const bool doubleSide, const float rotateRad )
{
    auto mesh = makeSausageMesh( primaryRadius, secondaryRadius, sector );
    auto arrowMesh = makeRotationArrowMesh(
        primaryRadius, helperRadius, helperSector, sector, withArrows, arrowRadius, arrowLength );
    mesh.addMesh( arrowMesh );
    if ( doubleSide )
    {
        auto backMesh = mesh;
        backMesh.mirror( MR::Plane3f::fromDirAndPt( MR::Vector3f::plusY(), {} ) );
        mesh.addMesh( backMesh );
    }
    mesh.transform( MR::AffineXf3f::linear( MR::Matrix3f::rotationFromEuler( { 0.0f, 0.0f, rotateRad } ) ) );
    return mesh;
}

MR::Mesh makeActiveHoverMesh(
    const float primaryRadius, const float secondaryRadius, const float sector, const bool doubleSide,
    const float rotateRad )
{
    auto mesh = makeTorusSectorMesh( primaryRadius, secondaryRadius, sector, 32, 16 );
    if ( doubleSide )
    {
        auto backMesh = mesh;
        backMesh.mirror( MR::Plane3f::fromDirAndPt( MR::Vector3f::plusY(), {} ) );
        mesh.addMesh( backMesh );
    }
    mesh.transform( MR::AffineXf3f::linear( MR::Matrix3f::rotationFromEuler( { 0.0f, 0.0f, rotateRad } ) ) );
    return mesh;
}

} // namespace ArrowMeshUtils
