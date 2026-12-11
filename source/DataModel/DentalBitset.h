#pragma once
#include "exports.h"

#include "ToothId.h"

#define BOOST_DYNAMIC_BITSET_DONT_USE_FRIENDS
#include <boost/dynamic_bitset.hpp>

#include <algorithm>

// !!! ATTENTION !!! Multithread unsafe (use DentalBitsetThreadSafe for multithread writing)

class DentalBitset
{
public:
    using value_type = ToothID; // for json reflection

    DATAMODEL_API static const int TEETH_COUNT;
    class Iterator
    {
        friend class DentalBitset;
        Iterator( const DentalBitset& bitset, const int step, const int index );
        void findNext_( const int signum );
    public:
        using iterator_category = std::bidirectional_iterator_tag;
        using value_type = ToothID;
        using difference_type = std::ptrdiff_t;
        using pointer = ToothID*;
        using reference = ToothID&;

        DATAMODEL_API DentalBitset::Iterator& operator=( const DentalBitset::Iterator& other );
        DATAMODEL_API DentalBitset::Iterator& operator++();
        DATAMODEL_API DentalBitset::Iterator operator++( int );
        DATAMODEL_API DentalBitset::Iterator& operator--();
        DATAMODEL_API DentalBitset::Iterator operator--( int );
        DATAMODEL_API bool operator!=( const DentalBitset::Iterator& other ) const;
        DATAMODEL_API bool operator==( const DentalBitset::Iterator& other ) const;
        DATAMODEL_API ToothID operator*() const;
        int index() const { return index_; }
        DATAMODEL_API operator bool() const;
    private:
        const boost::dynamic_bitset<uint32_t>& bitset_;
        const int step_;
        int index_ = -1;

        bool isIndexValid_( const int index ) const { return index >= 0 && index < bitset_.size(); }
    };

    class Range
    {
        friend class DentalBitset;
        Range( DentalBitset::Iterator begin, DentalBitset::Iterator end ) : begin_( begin ), end_( end ) {}
    public:
        DATAMODEL_API const DentalBitset::Iterator& begin() const { return begin_; }
        DATAMODEL_API const DentalBitset::Iterator& end() const { return end_; }
    private:
        DentalBitset::Iterator begin_;
        DentalBitset::Iterator end_;
    };

    DATAMODEL_API static DentalBitset fromVector( const std::vector<ToothID> teethId );
    DATAMODEL_API static DentalBitset fromFdiVector( const std::vector<int> teethFDI );
    DATAMODEL_API static DentalBitset fromCustomRange( const ToothID first, const ToothID last );

    struct Presets
    {
        DATAMODEL_API static const DentalBitset& allTeeth();
        DATAMODEL_API static const DentalBitset& upperTeeth();
        DATAMODEL_API static const DentalBitset& lowerTeeth();
        DATAMODEL_API static const DentalBitset& leftTeeth();
        DATAMODEL_API static const DentalBitset& rightTeeth();
        DATAMODEL_API static const DentalBitset& anteriorTeeth();
        DATAMODEL_API static const DentalBitset& canineTeeth();
        DATAMODEL_API static const DentalBitset& molarTeeth();
        DATAMODEL_API static const DentalBitset& premolarTeeth();
        DATAMODEL_API static const DentalBitset& posteriorTeeth();
        DATAMODEL_API static const DentalBitset& boltonAnteriorTeeth();
        DATAMODEL_API static const DentalBitset& boltonOverallTeeth();
        DATAMODEL_API static const DentalBitset& jawTeeth( const JawType jawType );
        DATAMODEL_API static const DentalBitset& quadrantTeeth( const JawQuadrant jawQuadrant );
    };

    // same as range()
    DATAMODEL_API DentalBitset::Iterator begin() const;
    DATAMODEL_API DentalBitset::Iterator end() const;

    // First / last set tooth-id in forward range() iteration order (vertical, column-major across
    // tooth-id layers), or an invalid ToothID if the bitset is empty. Prefer these over
    // begin()/std::prev(end()): end() sits at an invalid index where backward stepping degrades to
    // raw-index order and diverges from forward order once higher layers (pontics) are populated.
    DATAMODEL_API ToothID firstId() const;
    DATAMODEL_API ToothID lastId() const;

    // bit3   3     6     9
    // bit2   2     5     8
    // bit1   1     4     7
    //       fdi1  fdi2  fdi3
    DATAMODEL_API Range range() const;
    // bit3   7     4     1
    // bit2   8     5     2
    // bit1   9     6     3
    //       fdi1  fdi2  fdi3
    DATAMODEL_API Range rangeReversed() const;
    // bit3   7     8     9
    // bit2   4     5     6
    // bit1   1     2     3
    //       fdi1  fdi2  fdi3
    DATAMODEL_API Range rangeBitOrdered() const;
    // bit3   3     2     1
    // bit2   6     5     4
    // bit1   9     8     7
    //       fdi1  fdi2  fdi3
    DATAMODEL_API Range rangeBitOrderedReversed() const;
    // bit3
    // bitN   1     2     3
    // bit1
    //       fdi1  fdi2  fdi3
    DATAMODEL_API Range rangeForBit( const int bit ) const;
    // bit3
    // bitN   3     2     1
    // bit1
    //       fdi1  fdi2  fdi3
    DATAMODEL_API Range rangeForBitReversed( const int bit ) const;

    DATAMODEL_API DentalBitset operator&( const DentalBitset& other ) const;
    DATAMODEL_API DentalBitset operator|( const DentalBitset& other ) const;
    DATAMODEL_API DentalBitset operator-( const DentalBitset& other ) const;

    DATAMODEL_API bool operator[]( const ToothID toothId ) const;
    DATAMODEL_API bool operator==( const DentalBitset& other ) const;
    DATAMODEL_API void set( const ToothID toothId, const bool exists );
    DATAMODEL_API void insert( const ToothID toothId );
    DATAMODEL_API void remove( const ToothID toothId );
    DATAMODEL_API int bitSize() const;
    DATAMODEL_API int count() const;
    DATAMODEL_API bool empty() const;
    DATAMODEL_API void clear();
private:
    boost::dynamic_bitset<uint32_t> bitset_;
};

namespace DataModel
{

DATAMODEL_API ToothID getNextToothId( const ToothID tid, const DentalBitset& dentalBitset );
DATAMODEL_API ToothID getPrevToothId( const ToothID tid, const DentalBitset& dentalBitset );

} // namespace DataModel
