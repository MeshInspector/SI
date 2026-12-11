#include "ColorizeGum.h"

#include "MRMesh/MRBitSetParallelFor.h"

namespace
{

// from requred params: pct = d/10 uv = ( 0, floor( pct * 2048 + 0.5 ) )
constexpr float GINGIVA_DISTANCE_LIMIT = 10.f;

DentalBitset expandRangeByNeighbors(
    const DentalBitset& rangeModified, const DentalContainer<const MR::Mesh*>& toothMeshes, const JawType jawType )
{
    DentalBitset range = rangeModified;
    if ( range.empty() )
        range = toothMeshes.index();

    for ( auto it = toothMeshes.begin(); it != toothMeshes.end(); ++it )
    {
        if ( !range[it.id()] )
            continue;

        if ( it.id().jawType() != jawType )
        {
            range.set( it.id(), false );
            continue;
        }
        if ( it != toothMeshes.begin() )
        {
            const auto prev = std::prev( it );
            if ( prev.id().jawType() == jawType )
                range.insert( prev.id() );
        }
        const auto nextIt = std::next( it );
        if ( nextIt != toothMeshes.end() )
        {
            if ( nextIt.id().jawType() == jawType )
                range.insert( nextIt.id() );
        }
    }
    return range;
}

// the box around a tooth inside which the gingiva takes its colour from it
MR::Box3f sCalcReach( const MR::Mesh& toothMesh, const MR::AffineXf3f& toothXf, const float distanceLimit )
{
    MR::Box3f reach = toothMesh.computeBoundingBox( &toothXf );
    const MR::Vector3f margin = MR::Vector3f::diagonal( distanceLimit );
    reach.include( reach.min - margin );
    reach.include( reach.max + margin );
    return reach;
}

MR::Box3f sCalcReachNowAndBefore(
    const MR::Mesh& toothMesh, const ToothID toothId, const DentalContainer<MR::AffineXf3f>& transforms,
    const DentalContainer<MR::AffineXf3f>& previousTransforms, const float distanceLimit )
{
    MR::Box3f reach = sCalcReach( toothMesh, transforms[toothId], distanceLimit );
    if ( previousTransforms.index()[toothId] )
        reach.include( sCalcReach( toothMesh, previousTransforms[toothId], distanceLimit ) );
    return reach;
}

// a vertex recoloured takes its colour from every tooth reaching it, so a tooth reaching into the range joins it
DentalBitset sExpandRangeByReach(
    const DentalBitset& range, const DentalContainer<const MR::Mesh*>& toothMeshes, const JawType jawType,
    const DentalContainer<MR::AffineXf3f>& transforms, const DentalContainer<MR::AffineXf3f>& previousTransforms,
    const float distanceLimit )
{
    std::vector<MR::Box3f> rangeReaches;
    for ( const auto& toothMesh : toothMeshes )
        if ( range[toothMesh.id()] )
            rangeReaches.push_back(
                sCalcReachNowAndBefore( **toothMesh, toothMesh.id(), transforms, previousTransforms, distanceLimit ) );

    DentalBitset expandedRange = range;
    for ( const auto& toothMesh : toothMeshes )
    {
        if ( range[toothMesh.id()] || toothMesh.id().jawType() != jawType )
            continue;
        const MR::Box3f reach = sCalcReach( **toothMesh, transforms[toothMesh.id()], distanceLimit );
        if ( std::ranges::any_of(
                 rangeReaches, [&reach]( const MR::Box3f& rangeReach ) { return rangeReach.intersects( reach ); } ) )
            expandedRange.insert( toothMesh.id() );
    }
    return expandedRange;
}

DentalContainer<const MR::Mesh*> sViewToothMeshes( const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth )
{
    DentalContainer<const MR::Mesh*> toothMeshes;
    for ( const auto& tooth : teeth )
        toothMeshes[tooth.id()] = ( *tooth )->meshPtr();
    return toothMeshes;
}

} // namespace

MR::Vector<MR::UVCoord, MR::VertId> getColorMap(
    const MR::Mesh& meshGum, const JawType jawType, const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& transforms, const DentalBitset& rangeModified,
    const MR::Vector<MR::UVCoord, MR::VertId>& uvMapSource, const ColorGumParams& params )
{
    return getColorMap(
        meshGum.points, meshGum.topology.getValidVerts(), jawType, teeth, transforms, rangeModified, uvMapSource,
        params );
}

MR::Vector<MR::UVCoord, MR::VertId> getColorMap(
    const MR::VertCoords& gumPoints, const MR::VertBitSet& gumVerts, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const DentalContainer<MR::AffineXf3f>& transforms,
    const DentalBitset& rangeModified, const MR::Vector<MR::UVCoord, MR::VertId>& uvMapSource,
    const ColorGumParams& params, const DentalContainer<MR::AffineXf3f>* previousTransforms /*= nullptr*/ )
{
    return getColorMap(
        gumPoints, gumVerts, jawType, sViewToothMeshes( teeth ), transforms, rangeModified, uvMapSource, params,
        previousTransforms );
}

MR::Vector<MR::UVCoord, MR::VertId> getColorMap(
    const MR::VertCoords& gumPoints, const MR::VertBitSet& gumVerts, const JawType jawType,
    const DentalContainer<const MR::Mesh*>& toothMeshes, const DentalContainer<MR::AffineXf3f>& transforms,
    const DentalBitset& rangeModified, const MR::Vector<MR::UVCoord, MR::VertId>& uvMapSource,
    const ColorGumParams& params, const DentalContainer<MR::AffineXf3f>* previousTransforms /*= nullptr*/ )
{
    if ( params.distanceLimit <= 0 || params.distanceLimit > GINGIVA_DISTANCE_LIMIT )
    {
        Logs::error( "Colorize Gum: invalid parameter distanceLimit ({})", params.distanceLimit );
        return {};
    }

    float distBorderLimit = params.borderLimit;
    if ( distBorderLimit < 0.f )
        distBorderLimit = 0.f;
    if ( distBorderLimit > params.distanceLimit )
        distBorderLimit = params.distanceLimit;

    DentalBitset range = expandRangeByNeighbors( rangeModified, toothMeshes, jawType );
    if ( previousTransforms )
        range =
            sExpandRangeByReach( range, toothMeshes, jawType, transforms, *previousTransforms, params.distanceLimit );

    MR::Vector<MR::UVCoord, MR::VertId> uvMap;

    DentalContainer<std::optional<MR::Box3f>> extendedBBoxes;
    DentalContainer<MR::AffineXf3f> inverseTeethTransforms;
    for ( const auto& toothMesh : toothMeshes )
    {
        if ( !range[toothMesh.id()] )
            continue;

        const auto toothXf = transforms[toothMesh.id()];
        inverseTeethTransforms[toothMesh.id()] = toothXf.inverse();
        // the gingiva left where a moved tooth stood is recoloured too
        extendedBBoxes[toothMesh.id()] = previousTransforms
            ? sCalcReachNowAndBefore(
                  **toothMesh, toothMesh.id(), transforms, *previousTransforms, params.distanceLimit )
            : sCalcReach( **toothMesh, toothXf, params.distanceLimit );
    }

    // try recalculate only part of UV map with rangeModified
    uvMap = uvMapSource;
    const bool oldUVMapPresented = uvMap.size() == gumPoints.size();
    if ( !oldUVMapPresented )
    {
        uvMap.resize( gumPoints.size() );
    }
    const float distLimitSq = params.distanceLimit * params.distanceLimit;

    MR::BitSetParallelFor(
        gumVerts,
        [&]( MR::VertId vert )
        {
            if ( !oldUVMapPresented )
                uvMap[vert] = MR::UVCoord{ 0.f, 1.f };

            std::optional<float> distToTooth;
            for ( const auto& bbox : extendedBBoxes.range() )
            {
                if ( !( *bbox )->contains( gumPoints[vert] ) )
                    continue;

                const auto id = bbox.id();
                const auto projRes =
                    MR::findProjection( inverseTeethTransforms[id]( gumPoints[vert] ), *toothMeshes[id], distLimitSq );
                if ( projRes.distSq < distLimitSq )
                {
                    const auto res = sqrtf( projRes.distSq );
                    if ( !distToTooth || distToTooth > res )
                        distToTooth = res;
                }
                if ( distToTooth )
                {
                    const auto distance = *distToTooth;
                    if ( distance < distBorderLimit )
                    {
                        if ( distBorderLimit > 0.f )
                        {
                            const auto coeff = distance / distBorderLimit;
                            // coeff from 0 to borderGradientMaxCoeff
                            uvMap[vert] = MR::UVCoord{ 0.f, coeff * params.borderGradientMaxCoeff };
                        }
                    }
                    else
                    {
                        const float coeff = params.beerLambertJaw
                            ? 1.f - exp( -params.diffuseCoef * ( distance - distBorderLimit ) )
                            : ( ( distance - distBorderLimit ) / ( params.distanceLimit - distBorderLimit ) );
                        uvMap[vert] = MR::UVCoord{ 0.f, params.borderGradientMaxCoeff + coeff };
                    }
                }
                else
                {
                    if ( oldUVMapPresented )
                        uvMap[vert] = MR::UVCoord{ 0.f, 1.f };
                }
            }
        } );

    return uvMap;
}
