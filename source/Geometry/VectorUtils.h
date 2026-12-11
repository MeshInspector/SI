#pragma once
#include "exports.h"

#include "MRMesh/MRVector3.h"

namespace VectorUtils
{

// calculate part of vector 'of' that is along to 'to' vector
GEOMETRY_API MR::Vector3f alongComponentOfTo( const MR::Vector3f& of, const MR::Vector3f& to );

// calculate part of vector 'of' that is perpendicular to 'to' vector
GEOMETRY_API MR::Vector3f normalComponentOfTo( const MR::Vector3f& of, const MR::Vector3f& to );

template <typename T>
bool isZeroVector( const MR::Vector3<T>& v )
{
    return !v.x && !v.y && !v.z;
}

template <typename T>
bool isDegenerateLength( const MR::Vector3<T>& v, T epsSq = T( 1e-12 ) )
{
    return v.lengthSq() <= epsSq;
}

GEOMETRY_API std::pair<size_t, MR::Vector3f> getTopPoint(
    const std::vector<MR::Vector3f>& pts, const MR::Vector3f& dir );

} // namespace VectorUtils
