#pragma once

#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace RealGingiva
{

// What a deformer works out once per set of teeth a stage lacks, shared by the stages it deforms in parallel.
template <typename Key, typename Value>
class StageSetCache
{
public:
    // The value cached for the key, else the one makeValue() returns, which runs unlocked; thread-safe.
    template <typename MakeValue>
    std::shared_ptr<const Value> findOrMake( const Key& key, MakeValue&& makeValue )
    {
        {
            std::scoped_lock lock( mutex_ );
            if ( auto cachedValue = findLocked_( key ) )
                return cachedValue;
        }
        // its parallel loops may run another stage's deform on this thread, which takes the lock too
        std::shared_ptr<const Value> madeValue = makeValue();
        std::scoped_lock lock( mutex_ );
        if ( auto cachedValue = findLocked_( key ) )
            return cachedValue;
        return entries_.emplace_back( key, std::move( madeValue ) ).second;
    }

    void clear()
    {
        std::scoped_lock lock( mutex_ );
        entries_.clear();
    }
private:
    std::shared_ptr<const Value> findLocked_( const Key& key ) const
    {
        for ( const auto& [cachedKey, cachedValue] : entries_ )
            if ( cachedKey == key )
                return cachedValue;
        return nullptr;
    }

    std::mutex mutex_;
    std::vector<std::pair<Key, std::shared_ptr<const Value>>> entries_;
};

} // namespace RealGingiva
