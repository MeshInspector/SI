#pragma once

#include "Geometry/XfUtils.h"

#include "MRMesh/MRAffineXf3.h"

#include <gtest/gtest.h>

#include <cmath>

// EXPECT_XF_NEAR / ASSERT_XF_NEAR: XfUtils::closeEnough as a gtest assertion, naming the components that differ.

namespace XfUtils
{

inline testing::AssertionResult xfNearPredicate(
    const char* actualExpr, const char* expectedExpr, const char* /*toleranceExpr*/, const MR::AffineXf3f& actual,
    const MR::AffineXf3f& expected, const float tolerance )
{
    if ( closeEnough( actual, expected, tolerance ) )
        return testing::AssertionSuccess();

    testing::AssertionResult failure = testing::AssertionFailure();
    failure << actualExpr << " and " << expectedExpr << " differ by more than " << tolerance << ":";

    for ( int row = 0; row < 3; ++row )
    {
        for ( int column = 0; column < 3; ++column )
        {
            const float difference = actual.A[row][column] - expected.A[row][column];
            if ( std::abs( difference ) > tolerance )
            {
                failure << "\n  A[" << row << "][" << column << "]: " << actual.A[row][column] << " vs "
                        << expected.A[row][column] << ", off by " << difference;
            }
        }
    }
    for ( int row = 0; row < 3; ++row )
    {
        const float difference = actual.b[row] - expected.b[row];
        if ( std::abs( difference ) > tolerance )
        {
            failure << "\n  b[" << row << "]: " << actual.b[row] << " vs " << expected.b[row] << ", off by "
                    << difference;
        }
    }
    return failure;
}

} // namespace XfUtils

#define EXPECT_XF_NEAR( actual, expected, tolerance ) \
    EXPECT_PRED_FORMAT3( XfUtils::xfNearPredicate, actual, expected, tolerance )
#define ASSERT_XF_NEAR( actual, expected, tolerance ) \
    ASSERT_PRED_FORMAT3( XfUtils::xfNearPredicate, actual, expected, tolerance )
