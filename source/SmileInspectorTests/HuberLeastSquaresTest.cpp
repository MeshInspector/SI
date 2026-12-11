#include "Geometry/HuberLeastSquares.h"

#include <gtest/gtest.h>

namespace
{

// y = 1 + 2x sampled at x = 0..9, as rows { 1, x }
std::pair<std::vector<std::vector<float>>, std::vector<float>> lineSamples()
{
    std::vector<std::vector<float>> rows;
    std::vector<float> targets;
    for ( int i = 0; i < 10; ++i )
    {
        rows.push_back( { 1.f, float( i ) } );
        targets.push_back( 1.f + 2.f * float( i ) );
    }
    return { rows, targets };
}

} // namespace

TEST( SmileInspectorTests_HuberLeastSquares, ThePlainFitGivesTheModelBackExactly )
{
    const auto [rows, targets] = lineSamples();
    const auto fit = fitHuberLeastSquares( rows, targets, { .robustIterations = 0 } );
    ASSERT_TRUE( fit );
    ASSERT_EQ( fit->coefficients.size(), 2u );
    EXPECT_NEAR( fit->coefficients[0], 1.f, 1e-4f );
    EXPECT_NEAR( fit->coefficients[1], 2.f, 1e-4f );
    for ( const float weight : fit->weights )
        EXPECT_EQ( weight, 1.f );
    EXPECT_NEAR( fit->weightedResidualSq, 0.f, 1e-6f );
}

TEST( SmileInspectorTests_HuberLeastSquares, AnObservationFarOffTheFitLosesWeightAndTheFitKeepsTheModel )
{
    auto [rows, targets] = lineSamples();
    targets[4] += 10.f;
    const auto plain = fitHuberLeastSquares( rows, targets, { .robustIterations = 0 } );
    const auto robust = fitHuberLeastSquares( rows, targets, { .robustIterations = 5, .huberDelta = 0.5f } );
    ASSERT_TRUE( plain && robust );
    EXPECT_GT( std::abs( plain->coefficients[0] - 1.f ) + std::abs( plain->coefficients[1] - 2.f ), 0.5f );
    EXPECT_NEAR( robust->coefficients[0], 1.f, 0.1f );
    EXPECT_NEAR( robust->coefficients[1], 2.f, 0.02f );
    EXPECT_LT( robust->weights[4], 0.1f );
    for ( size_t i = 0; i < robust->weights.size(); ++i )
        if ( i != 4 )
            EXPECT_EQ( robust->weights[i], 1.f ) << "row " << i;
    EXPECT_NEAR( robust->residuals[4], 10.f, 0.2f );
}

TEST( SmileInspectorTests_HuberLeastSquares, AZeroDeltaOrNoPassesLeavesThePlainFit )
{
    auto [rows, targets] = lineSamples();
    targets[4] += 10.f;
    const auto plain = fitHuberLeastSquares( rows, targets, { .robustIterations = 0 } );
    const auto noDelta = fitHuberLeastSquares( rows, targets, { .robustIterations = 3, .huberDelta = 0.f } );
    ASSERT_TRUE( plain && noDelta );
    EXPECT_EQ( plain->coefficients, noDelta->coefficients );
}

TEST( SmileInspectorTests_HuberLeastSquares, RowsThatDoNotSpanTheCoefficientsGiveNoFit )
{
    // a quadratic needs three distinct abscissae; two give a singular system however many rows there are
    std::vector<std::vector<float>> rows;
    std::vector<float> targets;
    for ( const float x : { 1.f, 1.f, 2.f, 2.f, 2.f } )
    {
        rows.push_back( { 1.f, x, x * x } );
        targets.push_back( x );
    }
    EXPECT_FALSE( fitHuberLeastSquares( rows, targets, {} ) );
    EXPECT_FALSE( fitHuberLeastSquares( { { 1.f, 2.f } }, { 1.f }, {} ) );
    EXPECT_FALSE( fitHuberLeastSquares( {}, {}, {} ) );
}
