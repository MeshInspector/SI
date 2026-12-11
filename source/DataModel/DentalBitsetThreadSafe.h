#pragma once

#include "DentalBitset.h"

#include <mutex>

// Use this DentalBitset wrapper for writing from different threads

class DentalBitsetThreadSafe
{
public:
    DentalBitsetThreadSafe( DentalBitset& bitset ) : bitset_( bitset ) {}

    DATAMODEL_API bool operator[]( const ToothID toothId );
    DATAMODEL_API void set( const ToothID toothId, const bool exists );
    DATAMODEL_API void insert( const ToothID toothId );
    DATAMODEL_API void remove( const ToothID toothId );
    DATAMODEL_API int bitSize();
    DATAMODEL_API int count();
    DATAMODEL_API bool empty();
    DATAMODEL_API void clear();
private:
    std::mutex mutex_;
    DentalBitset& bitset_;
};
