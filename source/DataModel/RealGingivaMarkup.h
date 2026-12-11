#pragma once
#include "exports.h"

#include "DentalContainer.h"
#include "Gingiva.h"
#include "GingivaBasis.h"

#include "MRMesh/MRBitSet.h"

namespace DataModel
{

// What a deformer reads besides the zero-stage mesh; every bitset is indexed on that mesh's topology.
struct RealGingivaMarkup
{
    // The regions the printable-model export consumes, filled on the zero-stage mesh.
    GingivaRegions exportRegions;
    // The patch that closes the hole the crown left in the cut scan, one per tooth.
    DentalContainer<MR::FaceBitSet> underTooth;
    // Union of underTooth plus the collar of scan faces around it: the faces a deformer may move.
    MR::FaceBitSet deformable;
    // Occlusal coordinate of the base plane, i.e. dot( basis.occlusalDir, any bottom point ).
    float bottomOcclusalLevel = 0.f;
    // Per tooth, what is smoothed where it is missing.
    DentalContainer<MR::FaceBitSet> toothSockets;

    MLHELPERS_REFLECTED( ( exportRegions )( underTooth )( deformable )( bottomOcclusalLevel )( toothSockets ) )
};

} // namespace DataModel
