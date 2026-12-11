#include "DentalBitset.h"

#include "Utils/FatalErrors.h"
#include "Utils/JsonReflections.h"
#include "Utils/Logs.h"

#include <tbb/parallel_for_each.h>

const int DentalBitset::TEETH_COUNT = 32;

// Within a tooth column the layers (bitIndex) are ordered so that a higher bitIndex is more mesial.
// The mesial direction flips between the left and right sides of the arch, so on the left quadrants
// (UL, LR) the layer order is reversed. The flip predicate is (toothIndex >> 3) & 1, which is true
// exactly for quadrants 2 (UL, toothIndex 8-15) and 4 (LR, toothIndex 24-31)
// (equivalent to ToothID::needFlipMesialDistal). See SI-3629.
inline bool needFlipLayerOrder( const int toothIndex )
{
    return ( toothIndex >> 3 ) & 1;
}

inline int toVerticalIndex( const int index, const int verticalSize )
{
    const int toothIndex = index & 31;
    const int bitIndex = index >> 5;
    const int offset = needFlipLayerOrder( toothIndex ) ? ( verticalSize - 1 - bitIndex ) : bitIndex;
    return offset + toothIndex * verticalSize;
}

inline int fromVerticalIndex( const int verticalIndex, const int verticalSize )
{
    const int toothIndex = verticalIndex / verticalSize;
    const int offset = verticalIndex - toothIndex * verticalSize;
    const int bitIndex = needFlipLayerOrder( toothIndex ) ? ( verticalSize - 1 - offset ) : offset;
    return toothIndex + ( bitIndex << 5 );
}

DentalBitset::Iterator::Iterator( const DentalBitset& bitset, const int step, const int index )
  : bitset_( bitset.bitset_ ), step_( step ), index_( index )
{
    if ( !operator bool() && ( ( index_ < bitset_.size() && step_ > 0 ) || ( index_ >= 0 && step_ < 0 ) ) )
    {
        findNext_( 1 );
    }
}

void DentalBitset::Iterator::findNext_( const int signum )
{
    const int step = step_ * signum;
    const int size = static_cast<int>( bitset_.size() );
    if ( step == 1 )
    {
        if ( index_ < -1 || index_ >= size )
        {
            ++index_;
            return;
        }
        const int nextIndex = static_cast<int>( bitset_.find_next( index_ ) );
        index_ = ( nextIndex == static_cast<int>( boost::dynamic_bitset<>::npos ) ) ? size : nextIndex;
        return;
    }
    const int bitCount = size >> 5;
    if ( step == -1 || bitCount <= 1 || !isIndexValid_( index_ ) )
    {
        do
        {
            step < 0 ? --index_ : ++index_;
        }
        while ( isIndexValid_( index_ ) && !bitset_.test( index_ ) );
    }
    else
    {
        int verticalIndex = toVerticalIndex( index_, bitCount );
        do
        {
            step < 0 ? --verticalIndex : ++verticalIndex;
            index_ = fromVerticalIndex( verticalIndex, bitCount );
        }
        while ( isIndexValid_( verticalIndex ) && !bitset_.test( index_ ) );
        if ( !isIndexValid_( verticalIndex ) )
        {
            index_ = verticalIndex;
        }
    }
}

DentalBitset::Iterator& DentalBitset::Iterator::operator=( const DentalBitset::Iterator& other )
{
    if ( &bitset_ != &other.bitset_ )
    {
        const std::string error = std::string( "Failed to copy DentalBitset iterators from different bitsets" );
        MLHelpers::fatalError( error );
    }
    if ( step_ != other.step_ )
    {
        const std::string error = std::string(
            "Failed to copy DentalBitset iterators with different steps; step1: " + std::to_string( step_ ) +
            ", step2: " + std::to_string( other.step_ ) );
        MLHelpers::fatalError( error );
    }
    index_ = other.index_;
    return *this;
}

DentalBitset::Iterator& DentalBitset::Iterator::operator++()
{
    findNext_( 1 );
    return *this;
}

DentalBitset::Iterator DentalBitset::Iterator::operator++( int )
{
    DentalBitset::Iterator copy = *this;
    findNext_( 1 );
    return copy;
}

DentalBitset::Iterator& DentalBitset::Iterator::operator--()
{
    findNext_( -1 );
    return *this;
}

DentalBitset::Iterator DentalBitset::Iterator::operator--( int )
{
    DentalBitset::Iterator copy = *this;
    findNext_( -1 );
    return copy;
}

bool DentalBitset::Iterator::operator!=( const DentalBitset::Iterator& other ) const
{
    if ( &bitset_ != &other.bitset_ )
    {
        const std::string error = std::string( "Failed to compare DentalBitset iterators from different bitsets" );
        MLHelpers::fatalError( error );
    }
    if ( step_ != other.step_ )
    {
        const std::string error = std::string(
            "Failed to compare DentalBitset iterators with different steps; step1: " + std::to_string( step_ ) +
            ", step2: " + std::to_string( other.step_ ) );
        MLHelpers::fatalError( error );
    }
    return index_ != other.index_;
}

bool DentalBitset::Iterator::operator==( const DentalBitset::Iterator& other ) const
{
    return !operator!=( other );
}

ToothID DentalBitset::Iterator::operator*() const
{
    return ToothID::fromIndex( index_ );
}

DentalBitset::Iterator::operator bool() const
{
    return isIndexValid_( index_ ) && bitset_.at( index_ );
}

DentalBitset DentalBitset::fromVector( std::vector<ToothID> teethId )
{
    DentalBitset out;
    for ( const auto& toothId : teethId )
    {
        out.insert( toothId );
    }
    return out;
}

DentalBitset DentalBitset::fromFdiVector( const std::vector<int> teethFDI )
{
    std::vector<ToothID> teethId;
    std::transform(
        teethFDI.begin(), teethFDI.end(), std::back_inserter( teethId ),
        []( const int fdi ) -> ToothID { return ToothID::fromFdi( fdi ); } );
    return fromVector( teethId );
}

const DentalBitset& DentalBitset::Presets::allTeeth()
{
    static const DentalBitset bitset = fromCustomRange( ToothID::fromFdi( 18 ), ToothID::fromFdi( 48 ) );
    return bitset;
}

const DentalBitset& DentalBitset::Presets::upperTeeth()
{
    static const DentalBitset bitset = fromCustomRange( ToothID::fromFdi( 18 ), ToothID::fromFdi( 28 ) );
    return bitset;
}

const DentalBitset& DentalBitset::Presets::lowerTeeth()
{
    static const DentalBitset bitset = fromCustomRange( ToothID::fromFdi( 38 ), ToothID::fromFdi( 48 ) );
    return bitset;
}

const DentalBitset& DentalBitset::Presets::leftTeeth()
{
    static const DentalBitset bitset = fromCustomRange( ToothID::fromFdi( 21 ), ToothID::fromFdi( 31 ) );
    return bitset;
}

const DentalBitset& DentalBitset::Presets::rightTeeth()
{
    static const DentalBitset bitset = fromCustomRange( ToothID::fromFdi( 11 ), ToothID::fromFdi( 18 ) ) |
        fromCustomRange( ToothID::fromFdi( 41 ), ToothID::fromFdi( 48 ) );
    return bitset;
}

const DentalBitset& DentalBitset::Presets::anteriorTeeth()
{
    static const DentalBitset bitset = fromFdiVector( { 13, 12, 11, 21, 22, 23, 33, 32, 31, 41, 42, 43 } );
    return bitset;
}

const DentalBitset& DentalBitset::Presets::posteriorTeeth()
{
    static const DentalBitset bitset =
        fromFdiVector( { 18, 17, 16, 15, 14, 24, 25, 26, 27, 28, 38, 37, 36, 35, 34, 44, 45, 46, 47, 48 } );
    return bitset;
}

const DentalBitset& DentalBitset::Presets::canineTeeth()
{
    static const DentalBitset bitset = fromFdiVector( { 13, 23, 33, 43 } );
    return bitset;
}

const DentalBitset& DentalBitset::Presets::molarTeeth()
{
    static const DentalBitset bitset = fromFdiVector( { 18, 17, 16, 28, 27, 26, 38, 37, 36, 48, 47, 46 } );
    return bitset;
}

const DentalBitset& DentalBitset::Presets::premolarTeeth()
{
    static const DentalBitset bitset = fromFdiVector( { 15, 14, 25, 24, 35, 34, 45, 44 } );
    return bitset;
}

const DentalBitset& DentalBitset::Presets::boltonAnteriorTeeth()
{
    static const DentalBitset bitset = fromFdiVector( { 33, 32, 31, 41, 42, 43, 13, 12, 11, 21, 22, 23 } );
    return bitset;
}
const DentalBitset& DentalBitset::Presets::boltonOverallTeeth()
{
    static const DentalBitset bitset = fromFdiVector(
        { 16, 15, 14, 13, 12, 11, 21, 22, 23, 24, 25, 26, 36, 35, 34, 33, 32, 31, 41, 42, 43, 44, 45, 46 } );
    return bitset;
}

const DentalBitset& DentalBitset::Presets::jawTeeth( const JawType jawType )
{
    switch ( jawType )
    {
    case JawType::Upper:
        return upperTeeth();
    case JawType::Lower:
        return lowerTeeth();
    case JawType::Unknown:
        break;
    default:
        break;
    }
    Logs::error( "Wrong jaw type: {}", static_cast<int>( jawType ) );
    assert( false );
    return allTeeth();
}

const DentalBitset& DentalBitset::Presets::quadrantTeeth( const JawQuadrant jawQuadrant )
{
    static const DentalBitset bitsetLL = lowerTeeth() & leftTeeth();
    static const DentalBitset bitsetLR = lowerTeeth() & rightTeeth();
    static const DentalBitset bitsetUL = upperTeeth() & leftTeeth();
    static const DentalBitset bitsetUR = upperTeeth() & rightTeeth();
    switch ( jawQuadrant )
    {
    case JawQuadrant::LowerLeft:
        return bitsetLL;
    case JawQuadrant::LowerRight:
        return bitsetLR;
    case JawQuadrant::UpperLeft:
        return bitsetUL;
    case JawQuadrant::UpperRight:
        return bitsetUR;
    default:
        break;
    }
    Logs::error( "Wrong jaw quadrant type: {}", static_cast<int>( jawQuadrant ) );
    return allTeeth();
}

DentalBitset DentalBitset::fromCustomRange( const ToothID first, const ToothID last )
{
    const int index1 = first.index();
    const int index2 = last.index();
    DentalBitset out;
    for ( int i = std::min( index1, index2 ); i <= std::max( index1, index2 ); ++i )
    {
        out.insert( ToothID::fromIndex( i ) );
    }
    return out;
}

DentalBitset::Iterator DentalBitset::begin() const
{
    return DentalBitset::Iterator( *this, DentalBitset::TEETH_COUNT, 0 );
}

DentalBitset::Iterator DentalBitset::end() const
{
    return DentalBitset::Iterator( *this, DentalBitset::TEETH_COUNT, static_cast<int>( bitset_.size() ) );
}

ToothID DentalBitset::firstId() const
{
    const Range r = range();
    return r.begin() != r.end() ? *r.begin() : ToothID();
}

ToothID DentalBitset::lastId() const
{
    const Range r = rangeReversed();
    return r.begin() != r.end() ? *r.begin() : ToothID();
}

DentalBitset::Range DentalBitset::range() const
{
    return { begin(), end() };
}

DentalBitset::Range DentalBitset::rangeReversed() const
{
    // Reverse traversal must start at the element with the maximum vertical index. Because of the
    // per-column mesial layer flip (see toVerticalIndex), the maximum vertical index is no longer the
    // raw index (size - 1), so map it back explicitly. For an empty bitset fall back to the -1 sentinel.
    const int size = static_cast<int>( bitset_.size() );
    const int beginIndex = size > 0 ? fromVerticalIndex( size - 1, size >> 5 ) : -1;
    return { { *this, -DentalBitset::TEETH_COUNT, beginIndex }, { *this, -DentalBitset::TEETH_COUNT, -1 } };
}

DentalBitset::Range DentalBitset::rangeBitOrdered() const
{
    return { { *this, 1, 0 }, { *this, 1, static_cast<int>( bitset_.size() ) } };
}

DentalBitset::Range DentalBitset::rangeBitOrderedReversed() const
{
    return { { *this, -1, static_cast<int>( bitset_.size() ) - 1 }, { *this, -1, -1 } };
}

DentalBitset::Range DentalBitset::rangeForBit( const int bit ) const
{
    DentalBitset::Iterator it( *this, 1, bit << 5 );
    DentalBitset::Iterator itEnd( *this, 1, ( bit + 1 ) << 5 );
    while ( it != itEnd && !it )
    {
        ++it;
    }
    return { std::move( it ), std::move( itEnd ) };
}

DentalBitset::Range DentalBitset::rangeForBitReversed( const int bit ) const
{
    DentalBitset::Iterator it( *this, -1, ( ( bit + 1 ) << 5 ) - 1 );
    DentalBitset::Iterator itEnd( *this, -1, ( bit << 5 ) - 1 );
    while ( it != itEnd && !it )
    {
        ++it;
    }
    return { std::move( it ), std::move( itEnd ) };
}

DentalBitset DentalBitset::operator&( const DentalBitset& other ) const
{
    DentalBitset out = *this;
    const size_t minSize = std::min( out.bitset_.size(), other.bitset_.size() );
    out.bitset_.resize( other.bitset_.size() );
    out.bitset_ &= other.bitset_;
    out.bitset_.resize( minSize );
    return out;
}

DentalBitset DentalBitset::operator|( const DentalBitset& other ) const
{
    DentalBitset out = *this;
    const size_t maxSize = std::max( out.bitset_.size(), other.bitset_.size() );
    out.bitset_.resize( maxSize );
    if ( other.bitset_.size() != maxSize )
    {
        DentalBitset otherCopy = other;
        otherCopy.bitset_.resize( maxSize );
        out.bitset_ |= otherCopy.bitset_;
    }
    else
    {
        out.bitset_ |= other.bitset_;
    }
    return out;
}

DentalBitset DentalBitset::operator-( const DentalBitset& other ) const
{
    DentalBitset out = *this;
    const size_t maxSize = std::max( out.bitset_.size(), other.bitset_.size() );
    out.bitset_.resize( maxSize );
    if ( other.bitset_.size() != maxSize )
    {
        DentalBitset otherCopy = other;
        otherCopy.bitset_.resize( maxSize );
        out.bitset_ -= otherCopy.bitset_;
    }
    else
    {
        out.bitset_ -= other.bitset_;
    }
    return out;
}

bool DentalBitset::operator[]( const ToothID toothId ) const
{
    const unsigned int index = toothId.index();
    return index < bitset_.size() ? bitset_.test( index ) : false;
}

bool DentalBitset::operator==( const DentalBitset& other ) const
{
    if ( bitset_.size() < other.bitset_.size() )
    {
        auto bitsetCopy = bitset_;
        bitsetCopy.resize( other.bitset_.size() );
        return bitsetCopy == other.bitset_;
    }
    else if ( bitset_.size() > other.bitset_.size() )
    {
        auto bitsetCopy = other.bitset_;
        bitsetCopy.resize( bitset_.size() );
        return bitsetCopy == bitset_;
    }
    return bitset_ == other.bitset_;
}

void DentalBitset::set( const ToothID toothId, const bool exists )
{
    const int index = toothId.index();
    if ( bitset_.size() <= index && exists )
    {
        bitset_.resize( static_cast<size_t>( ( ( index >> 5 ) + 1 ) << 5 ), 0 );
    }
    if ( index < bitset_.size() )
    {
        bitset_.set( index, exists );
    }
}

void DentalBitset::insert( const ToothID toothId )
{
    set( toothId, true );
}

void DentalBitset::remove( const ToothID toothId )
{
    set( toothId, false );
}

int DentalBitset::bitSize() const
{
    return static_cast<int>( bitset_.size() >> 5 );
}

int DentalBitset::count() const
{
    return static_cast<int>( bitset_.count() );
}

bool DentalBitset::empty() const
{
    return bitset_.count() == 0;
}

void DentalBitset::clear()
{
    bitset_.clear();
}

namespace
{

ToothID getNextToothId_( const ToothID tid, const DentalBitset& dentalBitset, bool next )
{
    DentalBitset temp = dentalBitset;
    temp.set( tid, true );
    if ( tid.isValid() )
    {
        bool found = false;
        for ( const auto toothId : next ? temp.range() : temp.rangeReversed() )
        {
            if ( found )
                return toothId;

            if ( tid == toothId )
                found = true;
        }
    }
    return ToothID();
}

} // namespace

namespace DataModel
{

ToothID getNextToothId( const ToothID tid, const DentalBitset& dentalBitset )
{
    return getNextToothId_( tid, dentalBitset, true );
}

ToothID getPrevToothId( const ToothID tid, const DentalBitset& dentalBitset )
{
    return getNextToothId_( tid, dentalBitset, false );
}

} // namespace DataModel
