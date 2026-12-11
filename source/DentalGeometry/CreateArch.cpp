
#include "CreateArch.h"

#include "Geometry/DentalMeshGeometryUtils.h"

namespace TeethArch
{

DualArchInputParams buildDualArchParams(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<MR::Vector3f>& centers )
{
    DualArchInputParams params;
    params.facialDir = DataModel::getJawFacialDirectionLocal( jawPair, jawType );
    params.localOcclusialDir = DataModel::getJawOcclusalDirectionLocal( jawPair, jawType );

    // Simple FDI-quadrant partition. Upper-right + lower-left -> pointsA; upper-left +
    // lower-right -> pointsB. The condition isLeftSide() == isLower() captures both
    // halves with one rule and preserves the natural arch-traversal order under
    // DentalContainer iteration (back-molar -> medial on pointsA, medial -> back-molar
    // on pointsB).
    //
    // The arch constructor (via buildArchBasis2D) handles the rest: best-fit plane,
    // basis origin, 2D re-partition if a tooth has been physically swapped across the
    // midline, and per-side ordering. So this function stays intentionally trivial.
    params.ordering = MLHelpers::getConfig<ArchPointOrdering, "technical.Arch.pointOrdering">();
    params.polynomialFit = polynomial4FitParams();

    for ( const auto& it : centers )
    {
        if ( it.id().isLeftSide() == it.id().isLower() )
            params.pointsA.push_back( *it );
        else
            params.pointsB.push_back( *it );
    }

    return params;
}

DentalContainer<MR::Vector3f> teethArchPoints(
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const ArchPointType archPointType )
{
    DentalContainer<MR::Vector3f> points;
    for ( const auto& tooth : teeth )
    {
        switch ( archPointType )
        {
        case ArchPointType::Origin:
            points[tooth.id()] = ( *tooth )->getOrigin();
            break;
        case ArchPointType::MostBuccalCrown:
            points[tooth.id()] = DentalGeometryUtils::findMostBuccalToothPoint(
                *( *tooth )->meshPtr(), *( *tooth )->getCrownFaces(), ( *tooth )->getOcclusalDirection(),
                ( *tooth )->getBuccalDirection() );
            break;
        }
    }
    return points;
}

std::shared_ptr<IArchForm> computeArch(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<MR::Vector3f>& points, const ArchType archType )
{
    return createArch( archType, buildDualArchParams( jawPair, jawType, points ) );
}

const ArchToolsProperties& getArchToolsProperties()
{
    return MLHelpers::getConfig<ArchToolsProperties, "technical.ArchTools">();
}

HuberFitParams polynomial4FitParams()
{
    const auto& properties = getArchToolsProperties();
    return { .robustIterations = properties.robustFitIterations, .huberDelta = properties.robustFitHuberDeltaMm };
}

std::shared_ptr<IArchForm> computeTeethArch(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms, const ArchPointType archPointType, const ArchType archType )
{
    DentalContainer<MR::Vector3f> points;
    for ( const auto& point : teethArchPoints( teeth, archPointType ) )
        points[point.id()] = teethTransforms[point.id()]( *point );
    return computeArch( jawPair, jawType, points, archType );
}

std::shared_ptr<IArchForm> computeArchForm(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<MR::Vector3f>& points )
{
    return computeArch( jawPair, jawType, points, ArchType::Bezier3 );
}

std::shared_ptr<IArchForm> computeTeethArchForm(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth,
    const DentalContainer<MR::AffineXf3f>& teethTransforms,
    const ArchPointType archPointType /*= ArchPointType::Origin*/ )
{
    return computeTeethArch( jawPair, jawType, teeth, teethTransforms, archPointType, ArchType::Bezier3 );
}

std::shared_ptr<IArchForm> getArchForm(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<std::shared_ptr<DataModel::Tooth>>& teeth, const int stageIndex )
{
    DentalContainer<MR::AffineXf3f> teethTransforms;
    for ( const auto& tooth : teeth )
        teethTransforms[tooth.id()] = DataModel::calcToothStageTransform( *tooth, stageIndex );
    return computeTeethArchForm( jawPair, jawType, teeth, teethTransforms );
}

std::shared_ptr<IArchForm> fitToolArch(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const JawType jawType,
    const DentalContainer<MR::Vector3f>& points, const DentalBitset& movable, const ArchType toolCurve )
{
    std::vector<ToothID> ids;
    std::vector<MR::Vector3f> positions;
    std::vector<bool> movableFlags;
    for ( const auto& point : points )
    {
        ids.push_back( point.id() );
        positions.push_back( *point );
        movableFlags.push_back( movable[point.id()] );
    }
    const auto arch = computeArch( jawPair, jawType, points, toolCurve );
    // with a region the fixed teeth would pin the arch they hold to themselves, so the arch is of the whole jaw instead
    const DentalBitset movableWithoutRegion =
        DataModel::getTeethIdsMovableInFinePos( jawPair, jawType ) & points.index();
    if ( !arch || !arch->holdsItsPointsOnRefit() || !( movableWithoutRegion - movable ).empty() )
        return arch;
    return ArchUtils::fitArchHoldingPoints(
        positions, movableFlags,
        [&]( const std::vector<MR::Vector3f>& fittedPositions )
        {
            DentalContainer<MR::Vector3f> fittedPoints;
            for ( size_t i = 0; i < ids.size(); ++i )
                fittedPoints[ids[i]] = fittedPositions[i];
            return computeArch( jawPair, jawType, fittedPoints, toolCurve );
        } );
}

} // namespace TeethArch
