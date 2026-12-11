#include "XfExtractor.h"

#include "Geometry/XfUtils.h"

#include "Settings/global_config.h"
#include "Utils/Reflection.h"

#include "MRMesh/MRMatrix3.h"

#include <array>
#include <map>

namespace
{
// inclination, angulation, rotation, mesial, buccal, occlusal
constexpr std::array<int, 6> DefaultTransformValuesSigns[] = {
    { -1, 1, 1, 1, 1, 1 }, // upper right
    { -1, -1, -1, -1, 1, 1 }, // upper left
    { -1, 1, 1, 1, 1, 1 }, // lower left
    { -1, -1, -1, -1, 1, 1 } // lower right
};

struct XfValuesSign
{
    int inclination;
    int angulation;
    int rotation;
    int mesial;
    int buccal;
    int occlusal;
    MLHELPERS_REFLECTED( (inclination) (angulation) (rotation) (mesial) (buccal) (occlusal) )
};

} // namespace

namespace XfUtils
{

bool isRotationSignInverted()
{
    return MLHelpers::getConfig<bool, "technical.InvertRotationSign">();
}

int getTransformValueSign( const JawQuadrant quadrant, const TransformType transformType )
{
    static auto getSigns = []()
    {
        std::array<std::array<int, 6>, 4> signs = {};
        const std::map<JawQuadrant, XfValuesSign> fromConfig =
            MLHelpers::getConfig<std::map<JawQuadrant, XfValuesSign>, "technical.XfValuesSigns">();
        for ( auto quadrant : {
                  JawQuadrant::UpperRight,
                  JawQuadrant::UpperLeft,
                  JawQuadrant::LowerLeft,
                  JawQuadrant::LowerRight,
              } )
        {
            const int index = static_cast<int>( quadrant ) - 1;
            const auto& it = fromConfig.find( quadrant );
            if ( it == fromConfig.end() )
            {
                signs[index] = DefaultTransformValuesSigns[index];
            }
            else
            {
                const XfValuesSign& xfValuesSign = it->second;
                signs[index] = { xfValuesSign.inclination, xfValuesSign.angulation, xfValuesSign.rotation,
                                 xfValuesSign.mesial,      xfValuesSign.buccal,     xfValuesSign.occlusal };
            }
        }
        return signs;
    };
    static std::array<std::array<int, 6>, 4> signs = getSigns();
    const int index = static_cast<int>( quadrant ) - 1;
    // the per-quadrant table is cached once, the switch is not, so that it stays changeable at runtime
    const int rotationFlip = ( transformType == TransformType::Rotation && isRotationSignInverted() ) ? -1 : 1;
    return rotationFlip * signs[index][static_cast<int>( transformType )];
}

TransformValues extractXf( const MR::AffineXf3f& xf )
{
    const auto angles = xf.A.toEulerAngles();
    return { angles.x, angles.y, angles.z, xf.b[0], xf.b[1], xf.b[2] };
}

TransformValues extractXfSigned( const MR::AffineXf3f& xf, const ToothID tid )
{
    const TransformValues res = extractXf( xf );
    return {
        getTransformValueSign( tid.quadrant(), TransformType::Inclination ) * res.inclination.radians(),
        getTransformValueSign( tid.quadrant(), TransformType::Angulation ) * res.angulation.radians(),
        getTransformValueSign( tid.quadrant(), TransformType::Rotation ) * res.rotation.radians(),
        getTransformValueSign( tid.quadrant(), TransformType::Mesial ) * res.mesial.mm(),
        getTransformValueSign( tid.quadrant(), TransformType::Buccal ) * res.buccal.mm(),
        getTransformValueSign( tid.quadrant(), TransformType::Occlusal ) * res.occlusal.mm() };
}

MR::AffineXf3f loadXf( const TransformValues& values )
{
    return {
        MR::Matrix3f::rotationFromEuler(
            { values.inclination.radians(), values.angulation.radians(), values.rotation.radians() } ),
        { values.mesial.mm(), values.buccal.mm(), values.occlusal.mm() } };
}

MR::AffineXf3f loadXfSigned( const TransformValues& values, const ToothID tid )
{
    return {
        MR::Matrix3f::rotationFromEuler(
            { getTransformValueSign( tid.quadrant(), TransformType::Inclination ) * values.inclination.radians(),
              getTransformValueSign( tid.quadrant(), TransformType::Angulation ) * values.angulation.radians(),
              getTransformValueSign( tid.quadrant(), TransformType::Rotation ) * values.rotation.radians() } ),
        { getTransformValueSign( tid.quadrant(), TransformType::Mesial ) * values.mesial.mm(),
          getTransformValueSign( tid.quadrant(), TransformType::Buccal ) * values.buccal.mm(),
          getTransformValueSign( tid.quadrant(), TransformType::Occlusal ) * values.occlusal.mm() } };
}

TransformValues getDeltaXfValuesInReferenceBasis(
    const MR::AffineXf3f& referenceBasis, const MR::AffineXf3f& targetXf, const MR::AffineXf3f& sourceXf, ToothID tid )
{
    const auto targetXfValues = extractXfSigned( XfUtils::toReferenceBasis( referenceBasis, targetXf ), tid );
    const auto sourceXfValues = extractXfSigned( XfUtils::toReferenceBasis( referenceBasis, sourceXf ), tid );

    return { targetXfValues - sourceXfValues };
}

TransformValues getDeltaXfValuesInTargetBasis(
    const MR::AffineXf3f& referenceBasis, const MR::AffineXf3f& targetXf, const MR::AffineXf3f& sourceXf, ToothID tid )
{
    const auto target = XfUtils::toReferenceBasis( referenceBasis, targetXf );
    const auto source = XfUtils::toReferenceBasis( referenceBasis, sourceXf );
    // the displacement itself, turned into the axes the tooth stands in at the end of the movement
    const MR::Vector3f translation = target.A.transposed() * ( target.b - source.b );

    TransformValues values = getDeltaXfValuesInReferenceBasis( referenceBasis, targetXf, sourceXf, tid );
    values.mesial = getTransformValueSign( tid.quadrant(), TransformType::Mesial ) * translation.x;
    values.buccal = getTransformValueSign( tid.quadrant(), TransformType::Buccal ) * translation.y;
    values.occlusal = getTransformValueSign( tid.quadrant(), TransformType::Occlusal ) * translation.z;
    return values;
}

MR::AffineXf3f addDeltaXfValuesInTargetBasisToXf(
    const MR::AffineXf3f& referenceBasis, const TransformValues& deltaXfValuesInTargetBasis,
    const MR::AffineXf3f& xfSource, ToothID tid )
{
    const auto source = XfUtils::toReferenceBasis( referenceBasis, xfSource );
    // the angles add up as they always did, and tell the axes the translation has to be turned out of
    const auto rotation = loadXfSigned( extractXfSigned( source, tid ) + deltaXfValuesInTargetBasis, tid ).A;

    const MR::Vector3f translation{
        getTransformValueSign( tid.quadrant(), TransformType::Mesial ) * deltaXfValuesInTargetBasis.mesial.mm(),
        getTransformValueSign( tid.quadrant(), TransformType::Buccal ) * deltaXfValuesInTargetBasis.buccal.mm(),
        getTransformValueSign( tid.quadrant(), TransformType::Occlusal ) * deltaXfValuesInTargetBasis.occlusal.mm() };

    return XfUtils::fromReferenceBasis( referenceBasis, { rotation, source.b + rotation * translation } );
}

MR::AffineXf3f addDeltaXfValuesInReferenceBasisToXf(
    const MR::AffineXf3f& referenceBasis, const TransformValues& deltaXfValuesInReferenceBasis,
    const MR::AffineXf3f& xfSource, ToothID tid )
{
    const auto xfSourceValuesInReferenceBasis =
        extractXfSigned( XfUtils::toReferenceBasis( referenceBasis, xfSource ), tid );

    const auto xfTargetValuesInReferenceBasis = xfSourceValuesInReferenceBasis + deltaXfValuesInReferenceBasis;

    return XfUtils::fromReferenceBasis( referenceBasis, loadXfSigned( xfTargetValuesInReferenceBasis, tid ) );
}

} // namespace XfUtils
