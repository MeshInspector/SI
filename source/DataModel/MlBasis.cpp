#include "MlBasis.h"

#include "DataModelUtils.h"

#include "Geometry/VectorUtils.h"
#include "Geometry/XfUtils.h"

#include "Settings/global_config.h"

namespace DataModel
{

MlBasisDirections getMlBasisDirections()
{
    return {
        .occlusal = MLHelpers::getConfig<MR::Vector3f, "technical.FinalPosPlugin.AIPrediction.mlOcclusalDirection">(),
        .facial = MLHelpers::getConfig<MR::Vector3f, "technical.FinalPosPlugin.AIPrediction.mlFacialDirection">() };
}

MR::Expected<MR::AffineXf3f> buildCaseToMlBasisXf( const MlBasisDirections& ml )
{
    const MR::Vector3f& rawMlOcclusal = ml.occlusal;
    const MR::Vector3f& rawMlFacial = ml.facial;
    if ( VectorUtils::isDegenerateLength( rawMlOcclusal ) || VectorUtils::isDegenerateLength( rawMlFacial ) )
        return MR::unexpected( "configured ML occlusal/facial direction is degenerate." );

    const MR::Vector3f mlOcclusalDirection = rawMlOcclusal.normalized();
    const MR::Vector3f mlFacialOrtho = VectorUtils::normalComponentOfTo( rawMlFacial, mlOcclusalDirection );
    if ( VectorUtils::isDegenerateLength( mlFacialOrtho ) )
        return MR::unexpected( "configured ML occlusal and facial directions are colinear." );
    const MR::Vector3f mlFacialDirection = mlFacialOrtho.normalized();

    // Axes of config only: case recorded along other axes is brought to them by JawPair::xf(), which
    // caller applies to geometry - reading case's own axes here would turn it twice
    const MR::AffineXf3f fromFOBasis = getWorldBasisToGlobalFacialOcclusalBasisTransform();

    const MR::AffineXf3f fromMLBasis = XfUtils::worldToBasis( mlFacialDirection, mlOcclusalDirection, {} );

    MR::AffineXf3f resultXf;
    resultXf.A = ( fromMLBasis * fromFOBasis.inverse() ).A;
    return resultXf;
}

MR::Expected<ToMlBasisXfs> buildJawsToMlBasisXfs( const std::shared_ptr<JawPair>& jawPair, const MlBasisDirections& ml )
{
    const auto preXf = buildCaseToMlBasisXf( ml );
    if ( !preXf )
        return MR::unexpected( preXf.error() );

    // Without virtual bite jump: it belongs to staging, and stage index is unused then
    return ToMlBasisXfs{
        .upper = *preXf * getJawGlobalTransform( jawPair, JawType::Upper, 0, false ),
        .lower = *preXf * getJawGlobalTransform( jawPair, JawType::Lower, 0, false ) };
}

} // namespace DataModel
