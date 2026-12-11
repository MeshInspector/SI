#include "ScansColoringComputer.h"

#include "PaletteColoringUtils.h"

#include "Geometry/Interpolation.h"

#include "Utils/Logs.h"

#include "MRMesh/MRBitSetParallelFor.h"
#include "MRMesh/MRBox.h"
#include "MRMesh/MRMesh.h"
#include "MRMesh/MRPointsToMeshProjector.h"

namespace
{

std::map<float, float> sPrepareLabelsPoints( const std::map<float, float>& points )
{
    std::map<float, float> labelsPoints;
    size_t index = 0;
    for ( const auto& [segment, val] : points )
    {
        const float pos = index / (float)( points.size() - 1 );
        labelsPoints[pos] = segment;
        ++index;
    }
    return labelsPoints;
}

float sGetInterpolatedValue( float x, const std::map<float, float>& points )
{
    if ( points.empty() )
        return -1.0f;

    if ( x <= points.begin()->first )
    {
        return 0.0f; // we need all smallest values
    }

    if ( x >= points.rbegin()->first )
    {
        return -1.0f;
    }

    const auto it_upper = points.upper_bound( x );
    if ( it_upper == points.begin() )
    {
        return -1.0f;
    }

    const auto it_lower = std::prev( it_upper );
    const float x0 = it_lower->first;
    const float y0 = it_lower->second;
    const float x1 = it_upper->first;
    const float y1 = it_upper->second;
    return GeometryUtils::linearInterpolationByTwoPoints( x, x0, x1, y0, y1 );
}

} // namespace

namespace Coloring
{

std::vector<MR::Palette::Label> createPaletteLabels(
    const std::map<float, float>& invertedPoints, int labelsDiscretization )
{
    std::vector<MR::Palette::Label> labels;
    for ( int i = 0; i < labelsDiscretization; ++i )
    {
        const float innerPaletteValue = float( i ) / float( labelsDiscretization - 1 );
        const float realValue = GeometryUtils::findCubicInterpolatedValue( innerPaletteValue, invertedPoints );
        labels.emplace_back( innerPaletteValue, fmt::format( "{:.{}f}", realValue, 2 ) );
    }
    return labels;
}

std::vector<MR::Palette::Label> createPaletteLabels( float startPoint, float endPoint, int labelsDiscretization )
{
    std::map<float, float> invertedPoints;
    invertedPoints[0.0f] = startPoint;
    invertedPoints[1.0f] = endPoint;
    return createPaletteLabels( invertedPoints, labelsDiscretization );
}

DistanceColorMap::DistanceColorMap( const std::map<float, float>& distanceMap, const std::vector<MR::Color>& colors )
  : distanceMap_( distanceMap ), palette_( colors )
{}

void DistanceColorMap::update(
    const std::map<float, float>& distanceMap, const int discretization, const std::string& filter,
    const std::vector<MR::Color>& colors, const int labelsDiscretization )
{
    if ( distanceMap.size() < 2 )
    {
        Logs::error( "Occlusogram palette points should be >= 2" );
        return;
    }
    if ( labelsDiscretization < 2 )
    {
        Logs::error( "Occlusogram labels discretization points should be >= 2" );
        return;
    }
    if ( colors.size() < 2 )
    {
        Logs::error( "Occlusogram palette colors should be >= 2" );
        return;
    }
    distanceMap_ = distanceMap;
    palette_.setBaseColors( colors );
    palette_.setDiscretizationNumber( discretization );

    if ( filter == "Linear" )
        palette_.setFilterType( MR::FilterType::Linear );
    else if ( filter == "Discrete" )
        palette_.setFilterType( MR::FilterType::Discrete );
    else
        Logs::error( "Unknown type of palette filter: {}", filter );

    const auto labelsPoints = sPrepareLabelsPoints( distanceMap_ );
    auto labels = Coloring::createPaletteLabels( labelsPoints, labelsDiscretization );
    palette_.setCustomLabels( labels );
}

MR::Color DistanceColorMap::operator()( const float x ) const
{
    const float colorCoord = sGetInterpolatedValue( x, distanceMap_ );
    if ( colorCoord < 0 )
    {
        return {};
    }
    return palette_.getColor( colorCoord );
}

IScansColoringComputer::IScansColoringComputer()
  : palette_( PaletteColoringUtils::initPalette( MR::Color::blue(), MR::Color::red(), 0.5f ) )
{}

std::optional<float> IScansColoringComputer::distanceAt(
    const MR::MeshTriPoint&, const bool, const MR::Mesh&, const MR::Mesh&, const MR::AffineXf3f&,
    const MR::AffineXf3f& ) const
{
    return std::nullopt;
}

void IScansColoringComputer::updateSettings(
    const std::map<float, float>& points, const int discretization, const std::string& filter,
    const std::vector<MR::Color>& colors, int labelsDiscretization )
{
    assert( !points.empty() );
    if ( points.size() < 2 )
    {
        Logs::error( "Occlusogram palette points should be >= 2" );
        return;
    }
    if ( labelsDiscretization < 2 )
    {
        Logs::error( "Occlusogram labels discretization points should be >= 2" );
        return;
    }
    if ( colors.size() < 2 )
    {
        Logs::error( "Occlusogram palette colors should be >= 2" );
        return;
    }

    points_ = points;
    palette_ = std::make_shared<MR::Palette>( MR::Palette::DefaultColors );
    palette_->setDiscretizationNumber( discretization );

    if ( filter == "Linear" )
        palette_->setFilterType( MR::FilterType::Linear );
    else if ( filter == "Discrete" )
        palette_->setFilterType( MR::FilterType::Discrete );
    else
        Logs::error( "Unknown type of palette filter: {}", filter );

    palette_->setBaseColors( colors );

    const auto labelsPoints = sPrepareLabelsPoints( points );
    auto labels = createPaletteLabels( labelsPoints, labelsDiscretization );
    palette_->setCustomLabels( labels );

    searchLimit_ = std::max( std::abs( points_.begin()->first ), std::abs( points_.rbegin()->first ) );
    searchLimitSq_ = searchLimit_ * searchLimit_;
}

ScansColoringComputerByMRProjector::ScansColoringComputerByMRProjector()
  : IScansColoringComputer(), cpuProjectorOntoB_( std::make_shared<MR::PointsToMeshProjector>() ),
    cpuProjectorOntoA_( std::make_shared<MR::PointsToMeshProjector>() )
{}

void ScansColoringComputerByMRProjector::processScan_(
    const std::shared_ptr<MR::PointsToMeshProjector>& projector, const MR::AffineXf3f& pointsTransform,
    const MR::AffineXf3f& oppositeMeshTransform, const MR::Mesh& coloredMesh, const MR::Mesh& oppositeMesh,
    MR::VertColors& colorsComputed )
{
    const auto meshToPointsTransform = oppositeMeshTransform.inverse() * pointsTransform;

    std::vector<MR::MeshProjectionResult> projections;
    projector->findProjections(
        projections, coloredMesh.points, &pointsTransform, &oppositeMeshTransform, searchLimitSq_, 0 );

    MR::BitSetParallelFor(
        coloredMesh.topology.getValidVerts(),
        [&]( MR::VertId i )
        {
            if ( projections[i].valid() )
            {
                const float res = oppositeMesh.signedDistance(
                    meshToPointsTransform( coloredMesh.points[MR::VertId( i )] ), projections[i] );

                const float colorCoord = sGetInterpolatedValue( res, points_ );
                if ( colorCoord >= 0.0f )
                {
                    colorsComputed[i] = palette_->getColor( colorCoord );
                }
            }
        } );
}

void ScansColoringComputerByMRProjector::calculateColoring(
    const MR::Mesh& meshA, const MR::Mesh& meshB, MR::VertColors& colorsForA, MR::VertColors& colorsForB,
    const MR::AffineXf3f& meshATransform, const MR::AffineXf3f& meshBTransform )
{
    cpuProjectorOntoB_->updateMeshData( &meshB );
    cpuProjectorOntoA_->updateMeshData( &meshA );

    processScan_( cpuProjectorOntoB_, meshATransform, meshBTransform, meshA, meshB, colorsForA );
    processScan_( cpuProjectorOntoA_, meshBTransform, meshATransform, meshB, meshA, colorsForB );
}

ScansColoringComputerBBoxOptimized::ScansColoringComputerBBoxOptimized(
    const MR::Vector3f& worldBboxMinDeltaA, const MR::Vector3f& worldBboxMaxDeltaA,
    const MR::Vector3f& worldBboxMinDeltaB, const MR::Vector3f& worldBboxMaxDeltaB )
  : IScansColoringComputer(), worldBboxMinDeltaA_( worldBboxMinDeltaA ), worldBboxMaxDeltaA_( worldBboxMaxDeltaA ),
    worldBboxMinDeltaB_( worldBboxMinDeltaB ), worldBboxMaxDeltaB_( worldBboxMaxDeltaB )
{}

ScansColoringComputerBBoxOptimized::Opposite ScansColoringComputerBBoxOptimized::opposite_(
    const MR::AffineXf3f& pointsTransform, const MR::AffineXf3f& oppositeMeshTransform, const MR::Mesh& oppositeMesh,
    const MR::Vector3f& minBboxDeltaOppositeMesh, const MR::Vector3f& maxBboxDeltaOppositeMesh ) const
{
    MR::Box3f oppositeMeshBbox = oppositeMesh.computeBoundingBox( &oppositeMeshTransform );
    oppositeMeshBbox.min += minBboxDeltaOppositeMesh;
    oppositeMeshBbox.max += maxBboxDeltaOppositeMesh;
    MR::Box3f oppositeMeshBboxExtended = MR::Box3f(
        oppositeMeshBbox.min - MR::Vector3f( searchLimit_, searchLimit_, searchLimit_ ),
        oppositeMeshBbox.max + MR::Vector3f( searchLimit_, searchLimit_, searchLimit_ ) );
    oppositeMeshBboxExtended.min += minBboxDeltaOppositeMesh;
    oppositeMeshBboxExtended.max += maxBboxDeltaOppositeMesh;
    return {
        .mesh = oppositeMesh,
        .pointsToMesh = oppositeMeshTransform.inverse() * pointsTransform,
        .bbox = oppositeMeshBbox,
        .bboxExtended = oppositeMeshBboxExtended };
}

std::optional<float> ScansColoringComputerBBoxOptimized::coloredDistance_(
    const MR::Vector3f& localPoint, const MR::AffineXf3f& pointsTransform, const Opposite& opposite ) const
{
    // option 1: if a point of a coloredMesh is outside the oppositeMeshBboxExtended -- it is defenitely too far from
    // the oppositeMeshTransform to be colored option 2: if a point of a coloredMesh is inside the
    // oppositeMeshBboxExtended, but outside the oppositeMeshBbox -- it may me close enough to be colored (but only on
    // positive signed distance) option 3: if a point of a coloredMesh is inside the oppositeMeshBbox -- it may be both
    // inside and outside the oppositeMesh (i.e. on negative or positive signed distance)
    const MR::Vector3f pt = pointsTransform( localPoint );
    std::optional<float> dist;
    if ( opposite.bbox.contains( pt ) )
    {
        // color option 3 (distance range is [-infinity, +limit])
        // maxDistSq goes to infinity because of extended bbox'es, so is not specified here
        dist = opposite.mesh.signedDistance( opposite.pointsToMesh( localPoint ) );
    }
    else if ( opposite.bboxExtended.contains( pt ) )
    {
        // color option 2 (distance range is [0, +limit])
        const auto proj =
            MR::findProjection( opposite.pointsToMesh( localPoint ), opposite.mesh, searchLimitSq_, 0, 0.f );
        if ( proj.proj.face.valid() )
            dist = sqrt( proj.distSq );
    }
    if ( !dist || sGetInterpolatedValue( *dist, points_ ) < 0.0f )
        return std::nullopt;
    return dist;
}

void ScansColoringComputerBBoxOptimized::processScan_(
    const MR::AffineXf3f& pointsTransform, const MR::AffineXf3f& oppositeMeshTransform, const MR::Mesh& coloredMesh,
    const MR::Mesh& oppositeMesh, const MR::Vector3f& minBboxDeltaOppositeMesh,
    const MR::Vector3f& maxBboxDeltaOppositeMesh, MR::VertColors& colorsComputed )
{
    const Opposite opposite = opposite_(
        pointsTransform, oppositeMeshTransform, oppositeMesh, minBboxDeltaOppositeMesh, maxBboxDeltaOppositeMesh );
    MR::BitSetParallelFor(
        coloredMesh.topology.getValidVerts(),
        [&]( MR::VertId i )
        {
            if ( const auto dist = coloredDistance_( coloredMesh.points[i], pointsTransform, opposite ) )
                colorsComputed[i] = palette_->getColor( sGetInterpolatedValue( *dist, points_ ) );
        } );
}

std::optional<float> ScansColoringComputerBBoxOptimized::distanceAt(
    const MR::MeshTriPoint& point, const bool onA, const MR::Mesh& meshA, const MR::Mesh& meshB,
    const MR::AffineXf3f& meshATransform, const MR::AffineXf3f& meshBTransform ) const
{
    // the same pairing calculateColoring makes: the boxes of the opposite mesh moved by its deltas
    const Opposite opposite = onA
        ? opposite_( meshATransform, meshBTransform, meshB, worldBboxMinDeltaB_, worldBboxMaxDeltaB_ )
        : opposite_( meshBTransform, meshATransform, meshA, worldBboxMinDeltaA_, worldBboxMaxDeltaA_ );
    const MR::Mesh& coloredMesh = onA ? meshA : meshB;
    const MR::AffineXf3f& pointsTransform = onA ? meshATransform : meshBTransform;
    return blendColoredCorners(
        point, coloredMesh.topology,
        [&]( const MR::VertId v ) { return coloredDistance_( coloredMesh.points[v], pointsTransform, opposite ); } );
}

void ScansColoringComputerBBoxOptimized::calculateColoring(
    const MR::Mesh& meshA, const MR::Mesh& meshB, MR::VertColors& colorsForA, MR::VertColors& colorsForB,
    const MR::AffineXf3f& meshATransform, const MR::AffineXf3f& meshBTransform )
{
    tbb::parallel_for(
        0, 2,
        [&]( const size_t index )
        {
            if ( index == 0 )
                processScan_(
                    meshATransform, meshBTransform, meshA, meshB, worldBboxMinDeltaB_, worldBboxMaxDeltaB_,
                    colorsForA ); // meshA_ is being colored
            else
                processScan_(
                    meshBTransform, meshATransform, meshB, meshA, worldBboxMinDeltaA_, worldBboxMaxDeltaA_,
                    colorsForB ); // meshB_ is being colored
        } );
}

// A normal palette requires equal intervals in distance between all colors for correct display. The specificity of this
// task is that our upper limit of the acceptable interval differs (more in the case of veneers) from the lower one.
// Therefore, we generate a ColorMap from a larger number of colors than 3,  dividing a wider interval into several
// parts with a step equal to the lower interval.
// LIMITATION.The larger of the `float cMinDist`,  `float cMaxDist` values must be a strict multiple of the lower one.
std::shared_ptr<Coloring::DistanceColorMap> prepareBalanced3ColorDistanceColorMap(
    float middleDistValue, float minDist, float maxDist, std::vector<MR::Color> colours )
{
    colours.resize( 3 );
    std::vector<MR::Color> usedColours;

    const auto& negativeOffset = std::abs( middleDistValue - minDist );
    const auto& positiveOffset = std::abs( maxDist - middleDistValue );
    constexpr float th = 1e-6f;
    std::map<float, float> points, pointsExt;
    points[minDist - th] = 0.0f;
    points[middleDistValue] = 0.5f;
    points[maxDist + th] = 1.0f;

    auto step = std::min( positiveOffset, negativeOffset );
    auto count = std::round( ( maxDist - minDist ) / step );
    auto cmTmp = std::make_shared<Coloring::DistanceColorMap>( points, colours );
    cmTmp->setPaletteFilterType( MR::FilterType::Linear );
    for ( int i = 0; i <= (int)( count ); ++i )
    {
        float uvCoord = i * step + minDist;
        pointsExt[uvCoord] = float( i ) / float( count );
        std::vector<int> vColor;
        vColor.reserve( 4 );
        auto color = ( *cmTmp )( uvCoord );
        if ( uvCoord >= maxDist + th )
        {
            usedColours.push_back( colours[2] );
        }
        else
        {
            usedColours.push_back( color );
        }
    }

    auto balancedColourMap = std::make_shared<Coloring::DistanceColorMap>( pointsExt, usedColours );
    balancedColourMap->setPaletteFilterType( MR::FilterType::Linear );
    return balancedColourMap;
}

std::optional<float> blendColoredCorners(
    const MR::MeshTriPoint& point, const MR::MeshTopology& topology,
    const std::function<std::optional<float>( MR::VertId )>& valueAt )
{
    float value = 0.f;
    float weight = 0.f;
    for ( const auto& corner : point.getWeightedVerts( topology ) )
    {
        if ( corner.weight <= 0.f )
            continue;
        if ( const auto cornerValue = valueAt( corner.v ) )
        {
            value += corner.weight * *cornerValue;
            weight += corner.weight;
        }
    }
    if ( weight <= 0.f )
        return std::nullopt;
    return value / weight;
}

}; // namespace Coloring
