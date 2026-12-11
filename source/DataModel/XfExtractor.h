#pragma once
#include "exports.h"

#include "JawQuadrant.h"
#include "ToothId.h"

#include "Geometry/AngleUtils.h"
#include "Geometry/LengthUtils.h"

#include "Utils/ReflectedStructuresCompositeTraits.h"

#include "MRMesh/MRAffineXf3.h"

namespace XfUtils
{

enum class TransformType
{
    Inclination = 0, // around mesial, X axis
    Angulation, // around buccal, Y axis
    Rotation, // around occlusal, Z axis
    Mesial, // X axis
    Buccal, // Y axis
    Occlusal, // Z axis
};

template <typename A, typename L>
struct TransformValuesT
{
    AngleTypeT<A> inclination;
    AngleTypeT<A> angulation;
    AngleTypeT<A> rotation;
    LengthTypeT<L> mesial;
    LengthTypeT<L> buccal;
    LengthTypeT<L> occlusal;
};

template <typename A, typename L>
TransformValuesT<A, L> operator-( const TransformValuesT<A, L>& s1, const TransformValuesT<A, L>& s2 )
{
    return { s1.inclination - s2.inclination, s1.angulation - s2.angulation, s1.rotation - s2.rotation,
             s1.mesial - s2.mesial,           s1.buccal - s2.buccal,         s1.occlusal - s2.occlusal };
}
template <typename A, typename L>
TransformValuesT<A, L> operator+( const TransformValuesT<A, L>& s1, const TransformValuesT<A, L>& s2 )
{
    return { s1.inclination + s2.inclination, s1.angulation + s2.angulation, s1.rotation + s2.rotation,
             s1.mesial + s2.mesial,           s1.buccal + s2.buccal,         s1.occlusal + s2.occlusal };
}
template <typename A, typename L>
TransformValuesT<A, L> operator*( const TransformValuesT<A, L>& s1, const int s2 )
{
    return { s1.inclination * s2, s1.angulation * s2, s1.rotation * s2,
             s1.mesial * s2,      s1.buccal * s2,     s1.occlusal * s2 };
}

template <typename A, typename L>
bool operator==( const TransformValuesT<A, L>& s1, const TransformValuesT<A, L>& s2 )
{
    return s1.inclination == s2.inclination && s1.angulation == s2.angulation && s1.rotation == s2.rotation &&
        s1.mesial == s2.mesial && s1.buccal == s2.buccal && s1.occlusal == s2.occlusal;
}

using TransformValues = TransformValuesT<float, float>;
using TransformValuesD = TransformValuesT<double, double>;

// this named type is only for serialize/deserialize values as named values (for example for config file)
template <typename A, typename L>
struct TransformValuesNamedT : public TransformValuesT<A, L>
{
    TransformValuesNamedT() = default;
    TransformValuesNamedT( const TransformValuesT<A, L>& val ) : TransformValuesT<A, L>( val ) {}
    TransformValuesNamedT( TransformValuesT<A, L>&& val ) : TransformValuesT<A, L>( std::move( val ) ) {}
};

using TransformValuesNamed = TransformValuesNamedT<float, float>;

// true when Rotation is reported with the sign opposite to the default mesial-out-positive convention
[[nodiscard]] DATAMODEL_API bool isRotationSignInverted();

[[nodiscard]] DATAMODEL_API int getTransformValueSign( const JawQuadrant quadrant, const TransformType transformType );

[[nodiscard]] DATAMODEL_API TransformValues extractXf( const MR::AffineXf3f& xf );
[[nodiscard]] DATAMODEL_API TransformValues extractXfSigned( const MR::AffineXf3f& xf, const ToothID tid );

[[nodiscard]] DATAMODEL_API MR::AffineXf3f loadXf( const TransformValues& values );
[[nodiscard]] DATAMODEL_API MR::AffineXf3f loadXfSigned( const TransformValues& values, const ToothID tid );

// return delta xf values in reference basis, targetXf and sourceXf in identity basis
[[nodiscard]] DATAMODEL_API TransformValues getDeltaXfValuesInReferenceBasis(
    const MR::AffineXf3f& referenceBasis, const MR::AffineXf3f& targetXf, const MR::AffineXf3f& sourceXf, ToothID tid );

// add delta xf values in reference basis to source xf in identity basis, return target xf in identity basis
[[nodiscard]] DATAMODEL_API MR::AffineXf3f addDeltaXfValuesInReferenceBasisToXf(
    const MR::AffineXf3f& referenceBasis, const TransformValues& deltaXfValuesInReferenceBasis,
    const MR::AffineXf3f& xfSource, ToothID tid );

// The same delta, with the translation written in the axes the tooth has turned to at targetXf rather
// than in the axes of the basis. The angles are the same either way - a transform commutes with
// itself - but a tooth dragged along one of its own axes now moves one value and leaves the rest be,
// which is what the table of movements is read for. The length of the displacement does not change.
[[nodiscard]] DATAMODEL_API TransformValues getDeltaXfValuesInTargetBasis(
    const MR::AffineXf3f& referenceBasis, const MR::AffineXf3f& targetXf, const MR::AffineXf3f& sourceXf, ToothID tid );

// Reverse of getDeltaXfValuesInTargetBasis: target xf whose delta from xfSource reads as these values
[[nodiscard]] DATAMODEL_API MR::AffineXf3f addDeltaXfValuesInTargetBasisToXf(
    const MR::AffineXf3f& referenceBasis, const TransformValues& deltaXfValuesInTargetBasis,
    const MR::AffineXf3f& xfSource, ToothID tid );

} // namespace XfUtils

template <typename A, typename L>
MLHELPERS_COMPOSITE_TRAITS_UNNAMED(
    (XfUtils::TransformValuesT<A, L>), (inclination)(angulation)(rotation)(mesial)(buccal)( occlusal ) )

template <typename A, typename L>
MLHELPERS_COMPOSITE_TRAITS_NAMED(
    (XfUtils::TransformValuesNamedT<A, L>),
    ( inclination, "Inclination" )( angulation, "Angulation" )( rotation, "Rotation" )( mesial, "Mesial" )(
        buccal, "Buccal" )( occlusal, "Occlusal" ) )
