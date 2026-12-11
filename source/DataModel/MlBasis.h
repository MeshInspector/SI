#pragma once

#include "exports.h"

#include "ToothId.h"

#include "MRMesh/MRAffineXf3.h"
#include "MRMesh/MRExpected.h"
#include "MRMesh/MRVector3.h"

#include <memory>

namespace DataModel
{

class JawPair;

/// Directions ML model of final position was trained in, in model's own frame
struct MlBasisDirections
{
    MR::Vector3f occlusal;
    MR::Vector3f facial;
};

/// Directions as config gives them: technical.FinalPosPlugin.AIPrediction.mlOcclusalDirection / mlFacialDirection
DATAMODEL_API MlBasisDirections getMlBasisDirections();

/// Rotation from global facial-occlusal basis of config to ML-model basis (`preXf` of FinalPos AI prediction).
/// Error when @p ml directions are degenerate or colinear.
DATAMODEL_API MR::Expected<MR::AffineXf3f> buildCaseToMlBasisXf( const MlBasisDirections& ml );

/// Takes tooth from basis of its own jaw into ML-model basis: jaw's placement in pair first, then rotation
/// into model's basis
struct ToMlBasisXfs
{
    MR::AffineXf3f upper;
    MR::AffineXf3f lower;

    const MR::AffineXf3f& operator()( const ToothID tid ) const
    {
        return tid.jawType() == JawType::Upper ? upper : lower;
    }
};

/// ToMlBasisXfs of both jaws of @p jawPair; error when @p ml directions are degenerate or colinear
DATAMODEL_API MR::Expected<ToMlBasisXfs> buildJawsToMlBasisXfs(
    const std::shared_ptr<JawPair>& jawPair, const MlBasisDirections& ml );

} // namespace DataModel
