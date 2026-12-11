#include "ToothStages.h"

#include "Geometry/XfUtils.h"

#include "Utils/Logs.h"

namespace DataModel
{

const std::string ToothStages::NO_STAGING_NAME = "None";
const std::string ToothStages::AVERAGE_SPEED_STRATEGY_NAME = "AverageSpeed";
const std::string ToothStages::MAX_SPEED_STRATEGY_NAME = "MaxSpeed";

// TODO: make epsilons corresponding to one and two digits after decimal point respectively
const float ToothStages::TRANSLATION_XF_EPSILON = 1.e-4f;
const float ToothStages::ROTATION_XF_EPSILON = 1.e-5f;
const float ToothStages::COMBINED_XF_EPSILON = 1.e-4f;

ToothStages::ToothStages() : strategy_( ToothStages::NO_STAGING_NAME )
{}

void ToothStages::setInitialXf( const MR::AffineXf3f& xf )
{
    initialXf_ = xf;
    auto it = getKeyPointByType_( StagingKeyPointType::Initial );
    if ( it != keyPoints_.end() )
    {
        it->second.xf = xf;
    }
}

void ToothStages::setFinalXf( const MR::AffineXf3f& xf )
{
    finalXf_ = xf;
    auto it = getKeyPointByType_( StagingKeyPointType::Final );
    if ( it != keyPoints_.end() )
    {
        it->second.xf = xf;
    }
}

void ToothStages::initStages()
{
    keyPoints_.clear();
    keyPoints_[0] = { initialXf_, StagingKeyPointType::Initial, MovementFilter{} };
    keyPoints_[1] = { finalXf_, StagingKeyPointType::Final, MovementFilter{} };
}

bool ToothStages::isStaged() const
{
    // ordered by stage: last one tells
    return !keyPoints_.empty() && keyPoints_.rbegin()->first > 1;
}

bool ToothStages::isStagingRequired() const
{
    return !isStaged() && finalXf_ != initialXf_;
}

void ToothStages::insert( const int index )
{
    assert( index > 0 );
    std::vector<std::pair<int, StagingKeyPoint>> toShift;
    for ( auto it = keyPoints_.rbegin(); it != keyPoints_.rend() && it->first >= index; ++it )
    {
        toShift.push_back( *it );
    }
    for ( auto& item : toShift )
        keyPoints_.erase( item.first );
    for ( auto& item : toShift )
        keyPoints_.emplace( item.first + 1, item.second );
}

void ToothStages::remove( const int index )
{
    if ( getInitialStageIndex() == index )
    {
        MLHelpers::fatalError( "ToothStages::remove: can't remove initial key point" );
        return;
    }
    if ( getFinalStageIndex() == index )
    {
        MLHelpers::fatalError( "ToothStages::remove: can't remove final key point" );
        return;
    }

    keyPoints_.erase( index );
    std::vector<std::pair<int, StagingKeyPoint>> toShift;
    for ( auto it = keyPoints_.rbegin(); it != keyPoints_.rend() && it->first > index; ++it )
    {
        toShift.push_back( *it );
    }
    for ( auto& item : toShift )
        keyPoints_.erase( item.first );
    for ( auto& item : toShift )
        keyPoints_.emplace( item.first - 1, item.second );
}

void ToothStages::setKeyPoint( const int index, const StagingKeyPoint& keyPoint )
{
    if ( index < getInitialStageIndex() )
    {
        MLHelpers::fatalError( "ToothStages::setKeyPoint: can't set key point before initial key point" );
        return;
    }
    if ( getInitialStageIndex() == index && keyPoint.type != StagingKeyPointType::Initial )
    {
        MLHelpers::fatalError( "ToothStages::setKeyPoint: can't reset initial key point" );
        return;
    }
    if ( getInitialStageIndex() != index && keyPoint.type == StagingKeyPointType::Initial )
    {
        MLHelpers::fatalError( "ToothStages::setKeyPoint: can't set initial key point more then once" );
        return;
    }
    if ( getFinalStageIndex() == index && keyPoint.type != StagingKeyPointType::Final )
    {
        MLHelpers::fatalError( "ToothStages::setKeyPoint: can't reset final key point" );
        return;
    }
    if ( getFinalStageIndex() != index && keyPoint.type == StagingKeyPointType::Final )
    {
        MLHelpers::fatalError( "ToothStages::setKeyPoint: can't set final key point more then once" );
        return;
    }
    if ( index < getFinalStageIndex() && keyPoint.type == StagingKeyPointType::Overcorrection )
    {
        MLHelpers::fatalError( "ToothStages::setKeyPoint: can't set overcorrection key point before final" );
        return;
    }
    if ( getInitialStageIndex() == index )
        initialXf_ = keyPoint.xf;
    if ( getFinalStageIndex() == index )
        finalXf_ = keyPoint.xf;

    keyPoints_[index] = keyPoint;
}

void ToothStages::setKeyPointXf( const int index, const MR::AffineXf3f& xf )
{
    if ( !keyPoints_.contains( index ) )
    {
        const std::string error = fmt::format( "ToothStages::setKeyPointXf: keyPoint {} is not exist", index );
        MLHelpers::fatalError( error );
    }
    else
        keyPoints_[index].xf = xf;
}

bool ToothStages::moveKeyPoint( const int fromIndex, const int toIndex, bool addExtra )
{
    if ( fromIndex == toIndex )
    {
        return true;
    }

    if ( fromIndex <= getInitialStageIndex() )
    {
        assert( false );
        Logs::error( "ToothStages::moveKeyPoint(): invalid fromIndex {}", fromIndex );
        return false;
    }

    if ( toIndex <= getInitialStageIndex() )
    {
        assert( false );
        Logs::error( "ToothStages::moveKeyPoint(): invalid toIndex {}", toIndex );
        return false;
    }

    auto it = keyPoints_.find( fromIndex );

    if ( it == keyPoints_.end() )
    {
        assert( false );
        Logs::error( "ToothStages::moveKeyPoint(): fromIndex {} not found in key ponts", fromIndex );
        return false;
    }

    if ( it == keyPoints_.begin() )
    {
        assert( false );
        Logs::error( "ToothStages::moveKeyPoint(): fromIndex {} is first stage", fromIndex );
        return false;
    }

    if ( fromIndex > toIndex ) // moving backward
    {
        // key point should not move over the previous key point
        if ( ( --it )->first >= toIndex )
        {
            assert( false );
            Logs::error( "ToothStages::moveKeyPoint(): toIndex {} is before the previous key point", toIndex );
            return false;
        }
    }
    else // moving forward
    {
        // key point should not move over the next key point
        if ( ( ++it ) != keyPoints_.end() && toIndex >= it->first )
        {
            assert( false );
            Logs::error( "ToothStages::moveKeyPoint(): toIndex {} is after the next key point", toIndex );
            return false;
        }
    }

    const auto keyPoint = keyPoints_[fromIndex];
    keyPoints_[toIndex] = keyPoint;
    keyPoints_.erase( fromIndex );

    if ( addExtra && keyPoint.type == StagingKeyPointType::Final && toIndex > fromIndex )
    {
        const auto lastStages = getClosestKeyPoints( fromIndex );

        if ( !XfUtils::closeEnough( ( *lastStages.first )->second.xf, keyPoint.xf, COMBINED_XF_EPSILON ) )
        {
            auto extraKeyPoint = keyPoint;
            extraKeyPoint.type = StagingKeyPointType::Manual;
            setKeyPoint( fromIndex, extraKeyPoint );
        }
    }
    return true;
}

void ToothStages::removeKeyPoint( const int index )
{
    assert( index > 0 );

    if ( getInitialStageIndex() == index )
    {
        MLHelpers::fatalError( "ToothStages::removeKeyPoint: can't remove initial key point" );
        return;
    }
    if ( getFinalStageIndex() == index )
    {
        MLHelpers::fatalError( "ToothStages::removeKeyPoint: can't remove final key point" );
        return;
    }

    assert( keyPoints_.contains( index ) );
    keyPoints_.erase( index );
}

std::pair<
    std::optional<std::map<int, StagingKeyPoint>::iterator>, std::optional<std::map<int, StagingKeyPoint>::iterator>>
ToothStages::getClosestKeyPoints( const int index )
{
    auto it = keyPoints_.upper_bound( index );
    return {
        it == keyPoints_.begin() ? std::nullopt
                                 : std::optional<std::map<int, StagingKeyPoint>::iterator>{ std::prev( it ) },
        it == keyPoints_.end() ? std::nullopt : std::optional<std::map<int, StagingKeyPoint>::iterator>{ it } };
}

std::pair<
    std::optional<std::map<int, StagingKeyPoint>::const_iterator>,
    std::optional<std::map<int, StagingKeyPoint>::const_iterator>>
ToothStages::getClosestKeyPoints( const int index ) const
{
    auto it = keyPoints_.upper_bound( index );
    return {
        it == keyPoints_.begin() ? std::nullopt
                                 : std::optional<std::map<int, StagingKeyPoint>::const_iterator>{ std::prev( it ) },
        it == keyPoints_.end() ? std::nullopt : std::optional<std::map<int, StagingKeyPoint>::const_iterator>( it ) };
}

std::pair<std::optional<int>, std::optional<int>> ToothStages::getClosestKeyPointIndices( const int index ) const
{
    auto it = keyPoints_.upper_bound( index );
    return {
        it == keyPoints_.begin() ? std::nullopt : std::optional<int>( std::prev( it )->first ),
        it == keyPoints_.end() ? std::nullopt : std::optional<int>( it->first ) };
}

int ToothStages::getInitialStageIndex() const
{
    if ( keyPoints_.begin()->second.type != StagingKeyPointType::Initial )
    {
        const std::string error = fmt::format(
            "ToothStages::getInitialStageIndex: first keyPoint {} is not Initial", keyPoints_.begin()->first );
        MLHelpers::fatalError( error );
    }
    return keyPoints_.begin()->first;
}

int ToothStages::getFinalStageIndex() const
{
    const auto it = getKeyPointByType_( StagingKeyPointType::Final );
    if ( it == keyPoints_.end() )
    {
        MLHelpers::fatalError( "ToothStages::getFinalStageIndex: no final keyPoint" );
    }
    return it->first;
}

std::map<int, StagingKeyPoint>::iterator ToothStages::getKeyPointByType_( const StagingKeyPointType type )
{
    return std::find_if(
        keyPoints_.begin(), keyPoints_.end(), [&]( const auto& pair ) { return pair.second.type == type; } );
}

std::map<int, StagingKeyPoint>::const_iterator ToothStages::getKeyPointByType_( const StagingKeyPointType type ) const
{
    return std::find_if(
        keyPoints_.begin(), keyPoints_.end(), [&]( const auto& pair ) { return pair.second.type == type; } );
}

void ToothStages::setMovementFilter( int stage, const MovementFilter& movementFilter )
{
    if ( keyPoints_.contains( stage ) )
    {
        keyPoints_[stage].movementFilter = movementFilter;
    }
}

MovementFilter ToothStages::getMovementFilter( int stage ) const
{
    if ( keyPoints_.contains( stage ) )
    {
        return keyPoints_.at( stage ).movementFilter;
    }

    return MovementFilter{};
}

void ToothStages::validate()
{
    if ( keyPoints_.size() < 2 )
    {
        initStages();
        return;
    }

    // only one key point should have initial type
    for ( auto it = std::next( keyPoints_.begin() ); it != keyPoints_.end(); ++it )
    {
        if ( it->second.type == StagingKeyPointType::Initial )
        {
            Logs::warn( "Extra Initial key point at {}", it->first );
            it->second.type = StagingKeyPointType::Manual;
        }
    }

    // first point must be always initial
    auto& first = keyPoints_.begin()->second;
    if ( first.type != StagingKeyPointType::Initial )
    {
        Logs::warn( "Initial key point is not first" );
        if ( first.xf == initialXf_ && first.type != StagingKeyPointType::Final )
            first.type = StagingKeyPointType::Initial;
        else
        {
            StagingKeyPoint initKeyPoint;
            initKeyPoint.xf = initialXf_;
            initKeyPoint.type = StagingKeyPointType::Initial;

            std::map<int, StagingKeyPoint> updated;
            updated.emplace( 0, std::move( initKeyPoint ) );
            for ( auto& [k, v] : keyPoints_ )
                updated.emplace( k + 1, std::move( v ) );
            keyPoints_ = std::move( updated );
        }
    }

    // try find final key point
    {
        auto finalIt = getKeyPointByType_( StagingKeyPointType::Final );
        if ( finalIt == keyPoints_.end() )
        {
            Logs::warn( "Final key point not found" );
            if ( keyPoints_.rbegin()->second.xf == finalXf_ )
                keyPoints_.rbegin()->second.type = StagingKeyPointType::Final;
            else
            {
                StagingKeyPoint finalKeyPoint;
                finalKeyPoint.xf = finalXf_;
                finalKeyPoint.type = StagingKeyPointType::Final;
                const int key = keyPoints_.rbegin()->first + 1;
                keyPoints_.emplace( key, std::move( finalKeyPoint ) );
            }
        }
        else
        {
            for ( auto it = std::next( finalIt ); it != keyPoints_.end(); ++it )
            {
                if ( it->second.type != StagingKeyPointType::Overcorrection )
                {
                    Logs::warn( "Key point after final keyPoint {}", it->first );
                    it->second.type = StagingKeyPointType::Manual;
                }
            }
        }
    }
}

} // namespace DataModel
