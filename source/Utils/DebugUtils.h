#pragma once

#include "exports.h"

#include "MRMesh/MRColor.h"
#include "MRMesh/MRVector3.h"

#include <memory>
#include <string>

namespace MR
{
class Object;
class ObjectMesh;
class ObjectLines;
struct Mesh;
} // namespace MR

// Debugging by eye: a sphere where a point is, a segment where a direction is, a mesh as an algorithm
// left it. The twin of Geometry's GeometryDumper - that one writes the same things to disk, this one
// puts them into the scene, where they are visible at once.
namespace DebugUtils
{

UTILS_API std::shared_ptr<MR::Object> makeDebugSphere(
    const MR::Vector3f& pos, const bool depthTest = false, const float size = 0.5f,
    const MR::Color& color = MR::Color::green() );
UTILS_API std::shared_ptr<MR::Object> makeDebugLine(
    const MR::Vector3f& a, const MR::Vector3f& b, const bool depthTest = false,
    const MR::Color& color = MR::Color::green() );

// Main thread only. The scene is not thread safe and nothing here marshals onto the GUI thread, so a
// call from a worker corrupts it - go through the runAndWait of the caller's Threading::MainThread yourself.
UTILS_API void addToScene( const std::shared_ptr<MR::Object>& obj, const std::string& name = {} );
UTILS_API std::shared_ptr<MR::ObjectMesh> addToScene(
    const MR::Mesh& mesh, const std::string& name = {}, const MR::Vector3f& pos = {} );

} // namespace DebugUtils

// The quick way in, after GeometryDumper's DUMP_*: the object is named after the expression it was
// made from, so it is recognizable in the scene tree. Main thread only, as addToScene above.
#define SHOW_POINT( pt, ... ) \
    DebugUtils::addToScene( DebugUtils::makeDebugSphere( pt __VA_OPT__(, ) __VA_ARGS__ ), #pt )
#define SHOW_LINE( a, b, ... ) \
    DebugUtils::addToScene( DebugUtils::makeDebugLine( a, b __VA_OPT__(, ) __VA_ARGS__ ), #a " - " #b )
#define SHOW_MESH( mesh, ... ) DebugUtils::addToScene( mesh, #mesh __VA_OPT__(, ) __VA_ARGS__ )
