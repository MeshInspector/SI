#include "DentalGeometry/FillerUtils.h"

#include "DataModel/ToothId.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <utility>
#include <vector>

namespace CaseExport
{

namespace
{

// --- Test helpers ------------------------------------------------------------

// Convert ToothID paths to index paths for robust assertions.
std::vector<std::vector<int>> toIndexPaths( const std::vector<std::vector<ToothID>>& in )
{
    std::vector<std::vector<int>> out;
    out.reserve( in.size() );
    for ( const auto& path : in )
    {
        std::vector<int> idx;
        idx.reserve( path.size() );
        for ( const auto& t : path )
            idx.push_back( t.index() );
        out.push_back( std::move( idx ) );
    }
    return out;
}

// Choose lexicographically smaller of forward/reversed for direction-agnostic compare.
std::vector<int> canonicalizePath( std::vector<int> v )
{
    std::vector<int> r = v;
    std::reverse( r.begin(), r.end() );
    return ( r < v ) ? r : v;
}

// Canonicalize and sort a list of paths (order-independent comparison).
std::vector<std::vector<int>> canonicalizePaths( std::vector<std::vector<int>> paths )
{
    for ( auto& p : paths )
        p = canonicalizePath( std::move( p ) );
    std::sort( paths.begin(), paths.end() );
    return paths;
}

void expectPathsEq( const std::vector<std::vector<ToothID>>& actual, const std::vector<std::vector<int>>& expectedIdx )
{
    auto act = canonicalizePaths( toIndexPaths( actual ) );
    auto exp = canonicalizePaths( expectedIdx );
    EXPECT_EQ( act, exp );
}

// --- Tests -------------------------------------------------------------------

TEST( SmileInspectorTests_BuildUniqueFillerPathsVec, EmptyInputProducesEmptyOutput )
{
    std::vector<std::pair<ToothID, ToothID>> in;
    auto out = buildUniqueFillerPaths( in );
    EXPECT_TRUE( out.empty() );
}

TEST( SmileInspectorTests_BuildUniqueFillerPathsVec, SingleFillerProducesSinglePath )
{
    std::vector<std::pair<ToothID, ToothID>> in{ { ToothID::fromIndex( 1 ), ToothID::fromIndex( 2 ) } };
    auto out = buildUniqueFillerPaths( in );
    expectPathsEq( out, { { 1, 2 } } );
}

TEST( SmileInspectorTests_BuildUniqueFillerPathsVec, ReversedInputIsNormalized )
{
    std::vector<std::pair<ToothID, ToothID>> in{
        { ToothID::fromIndex( 2 ), ToothID::fromIndex( 1 ) } // reversed
    };
    auto out = buildUniqueFillerPaths( in );
    expectPathsEq( out, { { 1, 2 } } );
}

TEST( SmileInspectorTests_BuildUniqueFillerPathsVec, LinearChainCollapsesIntoSinglePath )
{
    // Intentionally out-of-order vector to ensure order-independence.
    std::vector<std::pair<ToothID, ToothID>> in{
        { ToothID::fromIndex( 3 ), ToothID::fromIndex( 4 ) },
        { ToothID::fromIndex( 1 ), ToothID::fromIndex( 2 ) },
        { ToothID::fromIndex( 2 ), ToothID::fromIndex( 3 ) } };
    auto out = buildUniqueFillerPaths( in );
    expectPathsEq( out, { { 1, 2, 3, 4 } } );
}

TEST( SmileInspectorTests_BuildUniqueFillerPathsVec, MultipleDisjointChains )
{
    // Chain A: 1-2-3
    // Chain B: 5-6-7 (some reversed in input)
    std::vector<std::pair<ToothID, ToothID>> in{
        { ToothID::fromIndex( 1 ), ToothID::fromIndex( 2 ) },
        { ToothID::fromIndex( 2 ), ToothID::fromIndex( 3 ) },
        { ToothID::fromIndex( 7 ), ToothID::fromIndex( 6 ) },
        { ToothID::fromIndex( 6 ), ToothID::fromIndex( 5 ) } };
    auto out = buildUniqueFillerPaths( in );
    expectPathsEq( out, { { 1, 2, 3 }, { 5, 6, 7 } } );
}

TEST( SmileInspectorTests_BuildUniqueFillerPathsVec, BranchingSplitsIntoSimplePaths )
{
    // Star at 2: (2-1), (2-3), (2-4)
    // Expected: 2 out paths.
    std::vector<std::pair<ToothID, ToothID>> in{
        { ToothID::fromIndex( 2 ), ToothID::fromIndex( 1 ) },
        { ToothID::fromIndex( 2 ), ToothID::fromIndex( 3 ) },
        { ToothID::fromIndex( 2 ), ToothID::fromIndex( 4 ) } };
    auto out = buildUniqueFillerPaths( in );
    expectPathsEq( out, { { 1, 2, 3 }, { 2, 4 } } );
}

TEST( SmileInspectorTests_BuildUniqueFillerPathsVec, UndirectedDuplicatesAreCollapsed )
{
    // Duplicates and reversed duplicates should not create extra paths.
    std::vector<std::pair<ToothID, ToothID>> in{
        { ToothID::fromIndex( 1 ), ToothID::fromIndex( 2 ) },
        { ToothID::fromIndex( 2 ), ToothID::fromIndex( 1 ) }, // duplicate in reverse
        { ToothID::fromIndex( 1 ), ToothID::fromIndex( 2 ) }, // exact duplicate
        { ToothID::fromIndex( 2 ), ToothID::fromIndex( 3 ) } };
    auto out = buildUniqueFillerPaths( in );
    expectPathsEq( out, { { 1, 2, 3 } } );
}

} // namespace

} // namespace CaseExport
