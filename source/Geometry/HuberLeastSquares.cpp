#include "HuberLeastSquares.h"

#include "MRPch/MREigen.h"

#include <algorithm>
#include <cmath>

std::optional<HuberLeastSquaresFit> fitHuberLeastSquares(
    const std::vector<std::vector<float>>& basisRows, const std::vector<float>& targets, const HuberFitParams& params )
{
    const int rowCount = int( basisRows.size() );
    if ( rowCount == 0 || rowCount != int( targets.size() ) )
        return {};
    const int coefficientCount = int( basisRows.front().size() );
    if ( coefficientCount == 0 || rowCount < coefficientCount )
        return {};

    Eigen::MatrixXf basisValues( rowCount, coefficientCount );
    Eigen::VectorXf targetValues( rowCount );
    for ( int i = 0; i < rowCount; ++i )
    {
        if ( int( basisRows[i].size() ) != coefficientCount )
            return {};
        for ( int k = 0; k < coefficientCount; ++k )
            basisValues( i, k ) = basisRows[i][k];
        targetValues( i ) = targets[i];
    }

    Eigen::VectorXf weights = Eigen::VectorXf::Ones( rowCount );
    Eigen::VectorXf solution;
    Eigen::VectorXf residuals;
    for ( int pass = 0; pass <= std::max( 0, params.robustIterations ); ++pass )
    {
        // the weights scale the rows by their square roots, so the QR solves the weighted least squares as is
        const Eigen::VectorXf rowScales = weights.cwiseSqrt();
        const Eigen::ColPivHouseholderQR<Eigen::MatrixXf> solver( rowScales.asDiagonal() * basisValues );
        if ( solver.info() != Eigen::Success || solver.rank() < coefficientCount )
            return {};
        solution = solver.solve( rowScales.asDiagonal() * targetValues );
        residuals = targetValues - basisValues * solution;
        if ( pass == params.robustIterations || params.huberDelta <= 0.f )
            break;
        for ( int i = 0; i < rowCount; ++i )
        {
            const float residual = std::abs( residuals( i ) );
            weights( i ) = residual <= params.huberDelta ? 1.f : params.huberDelta / residual;
        }
    }

    HuberLeastSquaresFit fit;
    fit.coefficients.assign( solution.data(), solution.data() + coefficientCount );
    fit.weights.assign( weights.data(), weights.data() + rowCount );
    fit.residuals.assign( residuals.data(), residuals.data() + rowCount );
    fit.weightedResidualSq = residuals.dot( weights.asDiagonal() * residuals );
    return fit;
}
