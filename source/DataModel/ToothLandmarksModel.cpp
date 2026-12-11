#include "ToothLandmarksModel.h"

#include "Utils/Logs.h"

namespace DataModel
{

LandmarksModel::LandmarksModel()
{
    constexpr size_t axesCount = toothLandmarksEnumCount<ToothLandmarkAxis>();
    axes_.reserve( axesCount );
    for ( size_t i = 0; i < axesCount; ++i )
    {
        axes_.emplace( static_cast<ToothLandmarkAxis>( i ), std::nullopt );
    }

    constexpr size_t pointsCount = toothLandmarksEnumCount<ToothLandmarkPoint>();
    points_.reserve( pointsCount );
    for ( size_t i = 0; i < pointsCount; ++i )
    {
        points_.emplace( static_cast<ToothLandmarkPoint>( i ), std::nullopt );
    }
}

const std::unordered_map<ToothLandmarkAxis, std::optional<MR::Vector3f>>& LandmarksModel::axes() const noexcept
{
    return axes_;
}

const std::unordered_map<ToothLandmarkPoint, std::optional<MR::Vector3f>>& LandmarksModel::points() const noexcept
{
    return points_;
}

void LandmarksModel::setAxis( const ToothLandmarkAxis a, const MR::Vector3f& newAxis ) noexcept
{
    if ( !axes_.contains( a ) )
        Logs::error( "No landmark axis existed earlier: {}.", toString( a ) );
    axes_.insert_or_assign( a, newAxis );
}

std::optional<MR::Vector3f> LandmarksModel::getAxis( const ToothLandmarkAxis a ) const noexcept
{
    if ( axes_.contains( a ) )
        return axes_.at( a );
    return std::nullopt;
}

void LandmarksModel::setPoint( const ToothLandmarkPoint p, const MR::Vector3f& newPoint ) noexcept
{
    if ( !points_.contains( p ) )
        Logs::error( "No landmark point existed earlier: {}.", toString( p ) );
    points_.insert_or_assign( p, newPoint );
}

std::optional<MR::Vector3f> LandmarksModel::getPoint( const ToothLandmarkPoint p ) const noexcept
{
    if ( points_.contains( p ) )
        return points_.at( p );
    return std::nullopt;
}

void LandmarksModel::clear() noexcept
{
    for ( auto& [_, opt] : axes_ )
        opt.reset();
    for ( auto& [_, opt] : points_ )
        opt.reset();
    // no need in clearing the entire containers
}

} // namespace DataModel
