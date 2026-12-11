#pragma once
#include "MRMesh/MRQuaternion.h"

namespace QuatUtils
{

template <typename T>
bool isDegenerateNorm( const MR::Quaternion<T>& q, T epsSq = T( 1e-12 ) )
{
    return q.normSq() <= epsSq;
}

} // namespace QuatUtils
