#include "Utils/ContainerUtils.h"

#include <gtest/gtest.h>

#include <utility>
#include <vector>

namespace Utils
{

namespace Container
{

TEST( SmileInspectorTests_VectorPairFunctions, SplitVectorPairs )
{
    std::vector<std::pair<std::string, int>> input = { { "Apple", 1 }, { "Banana", 2 }, { "Cherry", 3 } };

    std::vector<std::string> expected_first = { "Apple", "Banana", "Cherry" };
    std::vector<int> expected_second = { 1, 2, 3 };

    std::vector<std::string> first_elements;
    std::vector<int> second_elements;

    splitVectorPairs( input, first_elements, second_elements );
    EXPECT_EQ( first_elements, expected_first );
    EXPECT_EQ( second_elements, expected_second );
}

TEST( SmileInspectorTests_VectorPairFunctions, CombineVectorPairs )
{
    std::vector<std::string> first_elements = { "Apple", "Banana", "Cherry" };
    std::vector<int> second_elements = { 1, 2, 3 };
    std::vector<std::pair<std::string, int>> expected = { { "Apple", 1 }, { "Banana", 2 }, { "Cherry", 3 } };
    auto result = combineVectorPairs( first_elements, second_elements );
    EXPECT_EQ( result, expected );
}

TEST( SmileInspectorTests_VectorPairFunctions, CombineVectorPairsUnequalSizes )
{
    std::vector<std::string> first_elements = { "Apple", "Banana" };
    std::vector<int> second_elements = { 1, 2, 3 };
    std::vector<std::pair<std::string, int>> expected = { { "Apple", 1 }, { "Banana", 2 } };
    auto result = combineVectorPairs( first_elements, second_elements );
    EXPECT_EQ( result, expected );
}

TEST( SmileInspectorTests_VectorPairFunctions, SplitVectorPairsReturnPair )
{
    std::vector<std::pair<std::string, int>> input = { { "Apple", 1 }, { "Banana", 2 }, { "Cherry", 3 } };
    std::vector<std::string> expected_first = { "Apple", "Banana", "Cherry" };
    std::vector<int> expected_second = { 1, 2, 3 };
    auto [first_elements, second_elements] = splitVectorPairs( input );
    EXPECT_EQ( first_elements, expected_first );
    EXPECT_EQ( second_elements, expected_second );
}

} // namespace Container

} // namespace Utils
