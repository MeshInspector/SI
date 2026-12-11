#include "DentalBitsetThreadSafe.h"

#include <mutex>

bool DentalBitsetThreadSafe::operator[]( const ToothID toothId )
{
    std::lock_guard<std::mutex> guard( mutex_ );
    return bitset_[toothId];
}

void DentalBitsetThreadSafe::set( const ToothID toothId, const bool exists )
{
    std::lock_guard<std::mutex> guard( mutex_ );
    bitset_.set( toothId, exists );
}

void DentalBitsetThreadSafe::insert( const ToothID toothId )
{
    std::lock_guard<std::mutex> guard( mutex_ );
    bitset_.insert( toothId );
}

void DentalBitsetThreadSafe::remove( const ToothID toothId )
{
    std::lock_guard<std::mutex> guard( mutex_ );
    bitset_.remove( toothId );
}

int DentalBitsetThreadSafe::bitSize()
{
    std::lock_guard<std::mutex> guard( mutex_ );
    return bitset_.bitSize();
}

int DentalBitsetThreadSafe::count()
{
    std::lock_guard<std::mutex> guard( mutex_ );
    return bitset_.count();
}

bool DentalBitsetThreadSafe::empty()
{
    std::lock_guard<std::mutex> guard( mutex_ );
    return bitset_.empty();
}

void DentalBitsetThreadSafe::clear()
{
    std::lock_guard<std::mutex> guard( mutex_ );
    bitset_.clear();
}
