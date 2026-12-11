#include "DebugUtils.h"

#include "MRMesh/MRMakeSphereMesh.h"
#include "MRMesh/MRObjectLines.h"
#include "MRMesh/MRObjectMesh.h"
#include "MRMesh/MRPolyline.h"
#include "MRMesh/MRSceneRoot.h"

namespace DebugUtils
{

std::shared_ptr<MR::Object> makeDebugSphere(
    const MR::Vector3f& pos, const bool depthTest, const float size, const MR::Color& color )
{
    auto sphere = MR::makeSphere( { .radius = size } );
    sphere.transform( MR::AffineXf3f::translation( pos ) );
    auto meshObj = std::make_shared<MR::ObjectMesh>();
    meshObj->setMesh( std::make_shared<MR::Mesh>( std::move( sphere ) ) );
    meshObj->setFrontColor( color, false );
    meshObj->setVisualizeProperty( depthTest, MR::VisualizeMaskType::DepthTest, MR::ViewportMask::all() );
    return meshObj;
}

std::shared_ptr<MR::Object> makeDebugLine(
    const MR::Vector3f& a, const MR::Vector3f& b, const bool depthTest, const MR::Color& color )
{
    auto objectLines = std::make_shared<MR::ObjectLines>();
    auto polyline = std::make_shared<MR::Polyline3>();
    std::vector<MR::Vector3f> points = { a, b };
    polyline->addFromPoints( points.data(), points.size(), false );
    objectLines->setPolyline( polyline );
    objectLines->setFrontColor( color, false );
    objectLines->setVisualizeProperty( depthTest, MR::VisualizeMaskType::DepthTest, MR::ViewportMask::all() );
    return objectLines;
}

void addToScene( const std::shared_ptr<MR::Object>& obj, const std::string& name )
{
    if ( !name.empty() )
        obj->setName( name );
    MR::SceneRoot::get().addChild( obj );
}

std::shared_ptr<MR::ObjectMesh> addToScene( const MR::Mesh& mesh, const std::string& name, const MR::Vector3f& pos )
{
    std::shared_ptr<MR::ObjectMesh> objectMesh = std::make_shared<MR::ObjectMesh>();
    objectMesh->setMesh( std::make_shared<MR::Mesh>( mesh ) );
    objectMesh->setXf( MR::AffineXf3f::translation( pos ) );
    addToScene( objectMesh, name );
    return objectMesh;
}

} // namespace DebugUtils
