#include "DividedTrimLine.h"

#include "Geometry/MeshGeometryUtils.h"
#include "Geometry/XfUtils.h"

#include "Utils/FloatUtils.h"
#include "Utils/Logs.h"

#include "MRMesh/MRConstants.h"
#include "MRMesh/MRMatrix3.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRVector2.h"

#include <cfloat>

namespace Geometry
{

namespace
{

float averageLengthSq( const std::vector<MR::Vector3f>& line )
{
    if ( line.empty() )
        return -FLT_MAX;
    float lengthSqSum = 0.f;
    for ( const auto& linePoint : line )
        lengthSqSum += linePoint.lengthSq();
    return lengthSqSum / float( line.size() );
}

} // namespace

DividedTrimLineOutput extractDividedTrimLine(
    const std::vector<MR::Vector3f>& trimline, const MR::Vector3f& occlusal, const MR::Vector3f& facial )
{
    MR::Vector3f sideDir = MR::cross( occlusal, facial ).normalized();

    size_t length = trimline.size();
    MR::BitSet left( length );
    MR::BitSet right( length );
    for ( size_t i = 0; i < length; i++ )
    {
        if ( MR::dot( trimline[i], sideDir ) > 0.f )
            left.set( i );
        else
            right.set( i );
    }
    if ( left.none() )
        Logs::debug( "Left is empty!" );
    else
        Logs::debug( "Left count is {}", left.count() );

    if ( right.none() )
        Logs::debug( "Right is empty!" );
    else
        Logs::debug( "Right count is {}", right.count() );

    size_t leftLowId = 0;
    size_t rightLowId = 0;
    float maxAngle = -FLT_MAX;
    float minAngle = FLT_MAX;
    if ( left.none() || right.none() )
    {
        const MR::Vector3f lingualAxis = -facial;
        const MR::Vector3f sideAxis = MR::cross( occlusal, lingualAxis );
        const MR::Matrix3f localAxes( sideAxis, lingualAxis, occlusal );
        const MR::Matrix3f worldToLocal = localAxes.inverse();
        for ( size_t i = 0; i < length; i++ )
        {
            float occlusalDot = MR::dot( trimline[i], occlusal );
            auto localPoint = worldToLocal * trimline[i];
            if ( !Utils::Float::isSameFloat( occlusalDot, localPoint.z ) )
                Logs::warn( "occlusalDot = {}; localPoint.z = {}", occlusalDot, localPoint.z );
            MR::Vector2f localPoint2d( localPoint.x, localPoint.y );
            float angle = XfUtils::angleSigned( MR::Vector2f::plusY(), localPoint2d.normalized() );
            if ( angle < 0.f )
                angle += 2 * MR::PI_F;
            if ( minAngle > angle )
            {
                minAngle = angle;
                leftLowId = i;
            }
            if ( maxAngle < angle )
            {
                maxAngle = angle;
                rightLowId = i;
            }
        }
    }
    else
    {
        leftLowId = GeometryUtils::getTopIndex( -facial, trimline, &left );
        rightLowId = GeometryUtils::getTopIndex( -facial, trimline, &right );
    }
    DividedTrimLineOutput dividedTrimLine;
    dividedTrimLine.verts.first.resize( length );
    dividedTrimLine.verts.second.resize( length );
    std::vector<MR::Vector3f>* activePoints = &dividedTrimLine.points.first;
    MR::BitSet* activeVerts = &dividedTrimLine.verts.first;

    for ( size_t i = 0; i < length; i++ )
    {
        if ( i == leftLowId || i == rightLowId )
        {
            if ( activePoints == &dividedTrimLine.points.first )
            {
                activePoints = &dividedTrimLine.points.second;
                activeVerts = &dividedTrimLine.verts.second;
            }
            else
            {
                activePoints = &dividedTrimLine.points.first;
                activeVerts = &dividedTrimLine.verts.first;
            }
        }
        activePoints->push_back( trimline[i] );
        activeVerts->set( i );
    }
    Logs::trace( "first = {}, second = {}", dividedTrimLine.points.first.size(), dividedTrimLine.points.second.size() );

    if ( averageLengthSq( dividedTrimLine.points.first ) < averageLengthSq( dividedTrimLine.points.second ) )
    {
        std::swap( dividedTrimLine.points.first, dividedTrimLine.points.second );
        std::swap( dividedTrimLine.verts.first, dividedTrimLine.verts.second );
    }
    return dividedTrimLine;
}

std::pair<MR::VertBitSet, MR::VertBitSet> extractDividedBoundary(
    const MR::Mesh& mesh, MR::Vector3f occlusal, MR::Vector3f facial )
{
    MR::EdgeLoops edgeLoops = MR::findLeftBoundary( mesh.topology );
    if ( edgeLoops.size() != 1 )
    {
        Logs::error( "Mesh has {} boundaries. One expected.", edgeLoops.size() );
        return {};
    }
    const MR::EdgeLoop& edges = edgeLoops.front();
    if ( edges.size() < 3 )
    {
        Logs::error( "Mesh boundary has {} edges.", edges.size() );
        return {};
    }

    std::vector<MR::VertId> vertIds;
    std::vector<MR::Vector3f> trimline;

    MR::VertId firstVert = mesh.topology.org( edges[0] );
    vertIds.push_back( firstVert );
    trimline.push_back( mesh.points[firstVert] );

    for ( auto e : edges )
    {
        MR::VertId v = mesh.topology.dest( e );
        vertIds.push_back( v );
        trimline.push_back( mesh.points[v] );
    }

    const auto& [buccalBitSet, lingualBitSet] = extractDividedTrimLine( trimline, occlusal, facial ).verts;
    auto vertCount = mesh.topology.getValidVerts().size();
    MR::VertBitSet buccalVerts( vertCount );
    MR::VertBitSet lingualVerts( vertCount );
    for ( auto i : buccalBitSet )
        buccalVerts.set( vertIds[i] );
    for ( auto i : lingualBitSet )
        lingualVerts.set( vertIds[i] );

    return { buccalVerts, lingualVerts };
}

} // namespace Geometry
