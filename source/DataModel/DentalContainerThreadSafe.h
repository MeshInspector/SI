#pragma once

#include "DentalContainer.h"

// Use this DentalContainer wrapper for writing from different threads

template <typename T>
class DentalContainerThreadSafe
{
public:
    DentalContainerThreadSafe( DentalContainer<T>& dentalContainer ) : dentalContainer_( dentalContainer ) {}

    void set( const ToothID id, const T& value )
    {
        std::lock_guard<std::mutex> guard( mutex_ );
        dentalContainer_[id] = value;
    }

    const T& get( const ToothID id )
    {
        std::lock_guard<std::mutex> guard( mutex_ );
        return dentalContainer_[id];
    }

    void fill( const T& value )
    {
        std::lock_guard<std::mutex> guard( mutex_ );
        dentalContainer_.fill( value );
    }

    void remove( const ToothID id )
    {
        std::lock_guard<std::mutex> guard( mutex_ );
        dentalContainer_.remove( id );
    }

    void remove( const DentalBitset ids )
    {
        std::lock_guard<std::mutex> guard( mutex_ );
        dentalContainer_.remove( ids );
    }

    int count()
    {
        std::lock_guard<std::mutex> guard( mutex_ );
        return dentalContainer_.count();
    }

    bool empty()
    {
        std::lock_guard<std::mutex> guard( mutex_ );
        return dentalContainer_.empty();
    }

    void clear()
    {
        std::lock_guard<std::mutex> guard( mutex_ );
        dentalContainer_.clear();
    }
private:
    std::mutex mutex_;
    DentalContainer<T>& dentalContainer_;
};
