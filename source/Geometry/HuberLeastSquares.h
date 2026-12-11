#pragma once

#include "exports.h"

#include <optional>
#include <vector>

// Huber's reweighting of a least squares fit: an observation farther off the fit than delta weighs delta / residual
struct HuberFitParams
{
    int robustIterations = 3; // reweighting passes after the plain fit; 0 is a plain least squares fit
    float huberDelta = 1.f; // the residual, in the units of the targets, beyond which the weight falls off; 0 is off
};

struct HuberLeastSquaresFit
{
    std::vector<float> coefficients;
    std::vector<float> weights; // of the last pass: 1 for an observation within delta of the fit
    std::vector<float> residuals; // targets minus the fit, after the last pass
    float weightedResidualSq = 0.f;
};

// The coefficients with basisRows[i] . coefficients ~ targets[i]; empty when the rows do not span the coefficients
GEOMETRY_API std::optional<HuberLeastSquaresFit> fitHuberLeastSquares(
    const std::vector<std::vector<float>>& basisRows, const std::vector<float>& targets, const HuberFitParams& params );
