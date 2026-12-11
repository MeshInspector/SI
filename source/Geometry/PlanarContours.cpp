#include "PlanarContours.h"

#include "Utils/Logs.h"

#include "MRMesh/MR2DContoursTriangulation.h"
#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRBox.h"
#include "MRMesh/MRConstants.h"
#include "MRMesh/MRMapOrHashMap.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRMeshCollide.h"
#include "MRMesh/MRPartMapping.h"
#include "MRMesh/MRphmap.h"
#include "MRMesh/MRRegionBoundary.h"
#include "MRMesh/MRRingIterator.h"

#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

namespace PlanarContours
{

namespace
{

using MovedPoints = MR::HashMap<MR::VertId, MR::Vector3f>;
using FacePairs = std::vector<std::pair<MR::FaceId, MR::FaceId>>;

void setPoints( MR::Mesh& mesh, const MovedPoints& points )
{
    for ( const auto& [v, p] : points )
        mesh.points[v] = p;
    mesh.invalidateCaches();
}

// moves the vertices of crossing edges' windows towards their neighbours until the loops cross no more
class CrossingRelaxer
{
public:
    CrossingRelaxer(
        MR::Mesh& mesh, const std::vector<MR::EdgeLoop>& cutContours, const MR::FaceBitSet& movableFaces,
        const MR::Vector3f& planeNormal, float maxShift, const RelaxCrossingsParams& params );

    size_t crossingCount() const { return crossingCount_; }
    // true if the loops cross no more; otherwise the mesh is restored
    bool relax();
    const MovedPoints& originalPoints() const { return originalPoints_; }
private:
    using Moves = std::vector<std::pair<MR::VertId, MR::Vector3f>>;

    std::optional<MR::Vector<MR::EdgePair>> findCrossings_() const;
    MR::VertId vertAt_( const MR::EdgeLoop& loop, int pos ) const;
    bool isMovable_( MR::VertId v ) const;
    bool isSharp_( const MR::EdgeLoop& loop, int pos ) const;
    void addWindowMoves_( const MR::EdgeLoop& loop, int edgePos, int radius, bool sharpOnly, Moves& moves ) const;
    Moves findMoves_( int radius, bool sharpOnly ) const;
    void applyMoves_( const Moves& moves );

    MR::Mesh& mesh_;
    const MR::FaceBitSet& movableFaces_;
    MR::Vector3f n_;
    float maxShift_ = 0.f;
    float cosSafeAngle_ = 0.f;
    const RelaxCrossingsParams& params_;
    MR::EdgeLoops loops_;
    MR::HashMap<MR::UndirectedEdgeId, std::pair<int, int>> loopPosition_;
    MR::HashMap<MR::VertId, int> occurrences_;
    std::optional<MR::Vector<MR::EdgePair>> crossings_;
    size_t crossingCount_ = 0;
    MovedPoints originalPoints_;
};

CrossingRelaxer::CrossingRelaxer(
    MR::Mesh& mesh, const std::vector<MR::EdgeLoop>& cutContours, const MR::FaceBitSet& movableFaces,
    const MR::Vector3f& planeNormal, const float maxShift, const RelaxCrossingsParams& params )
  : mesh_( mesh ), movableFaces_( movableFaces ), n_( planeNormal.normalized() ), maxShift_( maxShift ),
    cosSafeAngle_( std::cos( params.safeAngleDeg * MR::PI_F / 180.f ) ), params_( params )
{
    const MR::MeshTopology& topology = mesh_.topology;
    for ( const MR::EdgeLoop& contour : cutContours )
        if ( !contour.empty() )
            loops_.push_back( MR::trackRightBoundaryLoop( topology, contour.front().sym() ) );
    for ( int loopIdx = 0; loopIdx < int( loops_.size() ); ++loopIdx )
    {
        for ( int pos = 0; pos < int( loops_[loopIdx].size() ); ++pos )
        {
            loopPosition_[loops_[loopIdx][pos].undirected()] = { loopIdx, pos };
            ++occurrences_[topology.org( loops_[loopIdx][pos] )];
        }
    }
    crossings_ = findCrossings_();
    if ( crossings_ )
        crossingCount_ = crossings_->size();
}

std::optional<MR::Vector<MR::EdgePair>> CrossingRelaxer::findCrossings_() const
{
    return MR::PlanarTriangulation::findCrossings( mesh_, loops_, n_ );
}

MR::VertId CrossingRelaxer::vertAt_( const MR::EdgeLoop& loop, const int pos ) const
{
    const int size = int( loop.size() );
    return mesh_.topology.org( loop[( pos % size + size ) % size] );
}

bool CrossingRelaxer::isMovable_( const MR::VertId v ) const
{
    // a vertex the loops pass twice would drag both passes with it
    if ( const auto it = occurrences_.find( v ); it == occurrences_.end() || it->second != 1 )
        return false;
    for ( const MR::EdgeId e : MR::orgRing( mesh_.topology, v ) )
        if ( const MR::FaceId f = mesh_.topology.left( e );
             f && !( f < movableFaces_.size() && movableFaces_.test( f ) ) )
            return false;
    return true;
}

bool CrossingRelaxer::isSharp_( const MR::EdgeLoop& loop, const int pos ) const
{
    const MR::Vector3f p = mesh_.points[vertAt_( loop, pos )];
    const MR::Vector3f toPrev = mesh_.points[vertAt_( loop, pos - 1 )] - p;
    const MR::Vector3f toNext = mesh_.points[vertAt_( loop, pos + 1 )] - p;
    const float lengths = toPrev.length() * toNext.length();
    return lengths <= 0.f || MR::dot( toPrev, toNext ) > cosSafeAngle_ * lengths;
}

void CrossingRelaxer::addWindowMoves_(
    const MR::EdgeLoop& loop, const int edgePos, const int radius, const bool sharpOnly, Moves& moves ) const
{
    const int first = edgePos - radius;
    const int last = first + 2 * radius + 2;
    // a loop no longer than the window would shrink to a point
    if ( last - first >= int( loop.size() ) )
        return;
    bool anySharp = false;
    for ( int pos = first; sharpOnly && pos < last && !anySharp; ++pos )
        anySharp = isSharp_( loop, pos ) && isMovable_( vertAt_( loop, pos ) );
    for ( int pos = first; pos < last; ++pos )
    {
        const MR::VertId v = vertAt_( loop, pos );
        if ( ( anySharp && !isSharp_( loop, pos ) ) || !isMovable_( v ) )
            continue;
        const MR::Vector3f mid =
            0.5f * ( mesh_.points[vertAt_( loop, pos - 1 )] + mesh_.points[vertAt_( loop, pos + 1 )] );
        MR::Vector3f shift = 0.5f * ( mid - mesh_.points[v] );
        shift -= MR::dot( shift, n_ ) * n_;
        const auto original = originalPoints_.find( v );
        const MR::Vector3f from = original != originalPoints_.end() ? original->second : mesh_.points[v];
        MR::Vector3f total = mesh_.points[v] + shift - from;
        if ( const float length = total.length(); length > maxShift_ )
            total *= maxShift_ / length;
        moves.emplace_back( v, from + total );
    }
}

CrossingRelaxer::Moves CrossingRelaxer::findMoves_( const int radius, const bool sharpOnly ) const
{
    Moves moves;
    for ( const auto& [e1, e2] : *crossings_ )
    {
        for ( const MR::EdgeId e : { e1, e2 } )
        {
            const auto it = loopPosition_.find( e.undirected() );
            if ( it == loopPosition_.end() )
                continue;
            const auto [loopIdx, edgePos] = it->second;
            addWindowMoves_( loops_[loopIdx], edgePos, radius, sharpOnly, moves );
        }
    }
    return moves;
}

void CrossingRelaxer::applyMoves_( const Moves& moves )
{
    for ( const auto& [v, p] : moves )
    {
        originalPoints_.try_emplace( v, mesh_.points[v] );
        mesh_.points[v] = p;
    }
    mesh_.invalidateCaches();
}

bool CrossingRelaxer::relax()
{
    const int iterations = std::max( params_.iterations, 1 );
    for ( int radius = params_.minRadius; crossings_ && !crossings_->empty() && radius <= params_.maxRadius; ++radius )
    {
        for ( int iteration = 0; iteration < iterations && crossings_ && !crossings_->empty(); ++iteration )
        {
            const Moves moves = findMoves_( radius, iteration == 0 );
            // nothing to move in these windows: a wider one may reach movable vertices
            if ( moves.empty() )
                break;
            applyMoves_( moves );
            crossings_ = findCrossings_();
        }
    }
    if ( crossings_ && crossings_->empty() )
        return true;
    setPoints( mesh_, originalPoints_ );
    return false;
}

// the sorted pairs of crossing faces among `near` that have a face of `touched`, checked on a copy of `near` alone
MR::Expected<FacePairs> crossingsOfTouched(
    const MR::Mesh& mesh, const MR::FaceBitSet& touched, const MR::FaceBitSet& near )
{
    MR::FaceMapOrHashMap nearToMesh = MR::FaceMapOrHashMap::createMap();
    const MR::Mesh nearMesh = mesh.cloneRegion( near, false, { .tgt2srcFaces = &nearToMesh } );
    const auto pairs = MR::findSelfCollidingTriangles( nearMesh );
    if ( !pairs )
        return MR::unexpected( pairs.error() );
    const MR::FaceMap& toMesh = *nearToMesh.getMap();
    FacePairs res;
    for ( const MR::FaceFace& ff : *pairs )
    {
        const MR::FaceId a = toMesh[ff.aFace], b = toMesh[ff.bFace];
        if ( touched.test( a ) || touched.test( b ) )
            res.push_back( std::minmax( a, b ) );
    }
    std::ranges::sort( res );
    return res;
}

MR::FaceBitSet facesAround( const MR::MeshTopology& topology, const MovedPoints& moved )
{
    MR::FaceBitSet res( topology.faceSize() );
    for ( const auto& [v, p] : moved )
        for ( const MR::EdgeId e : MR::orgRing( topology, v ) )
            if ( const MR::FaceId f = topology.left( e ) )
                res.set( f );
    return res;
}

// the faces whose boxes meet the box of `touched`, in both their states, grown by `padding`
MR::FaceBitSet facesNear(
    const MR::Mesh& mesh, const MR::FaceBitSet& touched, const MovedPoints& originalPoints, const float padding )
{
    const MR::MeshTopology& topology = mesh.topology;
    MR::Box3f touchedBox;
    for ( const auto& [v, p] : originalPoints )
        touchedBox.include( p );
    for ( const MR::FaceId f : touched )
        for ( const MR::VertId v : topology.getTriVerts( f ) )
            touchedBox.include( mesh.points[v] );
    touchedBox.min -= MR::Vector3f::diagonal( padding );
    touchedBox.max += MR::Vector3f::diagonal( padding );
    MR::FaceBitSet res( topology.faceSize() );
    MR::BitSetParallelFor(
        topology.getValidFaces(),
        [&]( const MR::FaceId f )
        {
            MR::Box3f faceBox;
            for ( const MR::VertId v : topology.getTriVerts( f ) )
                faceBox.include( mesh.points[v] );
            if ( faceBox.intersects( touchedBox ) )
                res.set( f );
        } );
    return res;
}

enum class WallCheck
{
    Intact,
    TurnedOver,
    NewCrossing
};

// compares the walls on the relaxed vertices with their original state; the mesh is left relaxed only if Intact
MR::Expected<WallCheck> checkRelaxedWalls( MR::Mesh& mesh, const MovedPoints& originalPoints, const float padding )
{
    const MR::FaceBitSet touched = facesAround( mesh.topology, originalPoints );
    const MR::FaceBitSet near = facesNear( mesh, touched, originalPoints, padding );
    std::vector<std::pair<MR::FaceId, MR::Vector3f>> relaxedAreas;
    for ( const MR::FaceId f : touched )
        relaxedAreas.emplace_back( f, mesh.dirDblArea( f ) );
    const auto crossingsAfter = crossingsOfTouched( mesh, touched, near );
    MovedPoints relaxedPoints;
    for ( const auto& [v, p] : originalPoints )
        relaxedPoints[v] = mesh.points[v];
    setPoints( mesh, originalPoints );
    const auto crossingsBefore = crossingsOfTouched( mesh, touched, near );
    if ( !crossingsAfter )
        return MR::unexpected( crossingsAfter.error() );
    if ( !crossingsBefore )
        return MR::unexpected( crossingsBefore.error() );
    for ( const auto& [f, area] : relaxedAreas )
        if ( MR::dot( area, mesh.dirDblArea( f ) ) < 0.f )
            return WallCheck::TurnedOver;
    if ( !std::ranges::includes( *crossingsBefore, *crossingsAfter ) )
        return WallCheck::NewCrossing;
    setPoints( mesh, relaxedPoints );
    return WallCheck::Intact;
}

} // namespace

bool relaxCutContourCrossings(
    MR::Mesh& mesh, const std::vector<MR::EdgeLoop>& cutContours, const MR::FaceBitSet& movableFaces,
    const MR::Vector3f& planeNormal, const float thinnestWall, const RelaxCrossingsParams& params )
{
    CrossingRelaxer relaxer(
        mesh, cutContours, movableFaces, planeNormal, params.maxShiftInWalls * thinnestWall, params );
    if ( relaxer.crossingCount() == 0 || !relaxer.relax() )
        return false;

    const auto walls = checkRelaxedWalls( mesh, relaxer.originalPoints(), thinnestWall );
    if ( !walls )
    {
        Logs::warn(
            "Planar contours: the walls on {} relaxed crossings could not be checked: {}", relaxer.crossingCount(),
            walls.error() );
        return false;
    }
    if ( *walls != WallCheck::Intact )
    {
        Logs::warn(
            "Planar contours: relaxing {} crossings would {}", relaxer.crossingCount(),
            *walls == WallCheck::TurnedOver ? "turn a wall face over" : "make the walls cross" );
        return false;
    }

    float maxMoved = 0.f;
    for ( const auto& [v, p] : relaxer.originalPoints() )
        maxMoved = std::max( maxMoved, ( mesh.points[v] - p ).length() );
    Logs::info(
        "Planar contours: {} crossings relaxed away, {} vertices moved by up to {} mm", relaxer.crossingCount(),
        relaxer.originalPoints().size(), maxMoved );
    return true;
}

} // namespace PlanarContours
