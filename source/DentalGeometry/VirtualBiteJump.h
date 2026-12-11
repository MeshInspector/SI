#pragma once
#include "exports.h"

namespace VirtualBiteJump
{

struct Params
{
    DataModel::VirtualBiteMode mode = DataModel::VirtualBiteMode::PerStage;
};

// Bite jump xf of the stage: rigid xf bringing upper teeth into bite with lower ones, in jaw pair frame
// (computed in world basis, occlusal +Z), to be applied left of articulation
DENTALGEOMETRY_API MR::AffineXf3f calcBiteJumpXf( const std::shared_ptr<DataModel::JawPair>& jawPair, const int stage );

// Bite jump xfs of all stages of StageController the mode covers: final (taken from teeth) apart, others in map,
// initial gets identity there
DENTALGEOMETRY_API DataModel::VirtualBiteXfs calcVirtualBite(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const Params& params );

// Present bite jump in another mode: final is kept (its manual edit survives), missing parts are computed
DENTALGEOMETRY_API DataModel::VirtualBiteXfs changeVirtualBiteMode(
    const std::shared_ptr<DataModel::JawPair>& jawPair, const DataModel::VirtualBiteMode mode );

} // namespace VirtualBiteJump
