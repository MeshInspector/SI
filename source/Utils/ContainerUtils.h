#pragma once
#include <algorithm>
#include <utility>
#include <vector>

namespace Utils
{

namespace Container
{

template <typename T1, typename T2>
void splitVectorPairs(
    const std::vector<std::pair<T1, T2>>& input, std::vector<T1>& firstElements, std::vector<T2>& secondElements )
{
    firstElements.clear();
    secondElements.clear();
    firstElements.reserve( input.size() );
    secondElements.reserve( input.size() );
    for ( const auto& pair : input )
    {
        firstElements.push_back( pair.first );
        secondElements.push_back( pair.second );
    }
}

template <typename T1, typename T2>
std::pair<std::vector<T1>, std::vector<T2>> splitVectorPairs( const std::vector<std::pair<T1, T2>>& input )
{
    std::pair<std::vector<T1>, std::vector<T2>> out;
    splitVectorPairs( input, out.first, out.second );
    return out;
}

template <typename T1, typename T2>
std::vector<std::pair<T1, T2>> combineVectorPairs(
    const std::vector<T1>& firstElements, const std::vector<T2>& secondElements )
{
    std::vector<std::pair<T1, T2>> combined;
    const size_t minVectorSize = std::min( firstElements.size(), secondElements.size() );
    combined.reserve( minVectorSize );

    for ( size_t i = 0; i < minVectorSize; ++i )
    {
        combined.emplace_back( firstElements[i], secondElements[i] );
    }

    return combined;
}

} // namespace Container

} // namespace Utils
