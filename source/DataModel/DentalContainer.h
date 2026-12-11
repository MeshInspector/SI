#pragma once

#include "DentalBitset.h"

#include "Utils/FatalErrors.h"
#include "Utils/JsonReflections.h"

// !!! ATTENTION !!! Multithread unsafe (use DentalContainerThreadSafe for multithread writing)

template <typename T>
class DentalContainer
{
public:
    class RefWithId
    {
    public:
        RefWithId( T& value, const DentalBitset::Iterator& it ) : it_( it ), value_( value ) {}

        RefWithId( const RefWithId& ) = delete;
        RefWithId& operator=( const RefWithId& ) = delete;
        RefWithId( RefWithId&& ) noexcept = delete;
        RefWithId& operator=( RefWithId&& ) noexcept = delete;

        const T& operator*() const { return value_; }
        T& operator*() { return value_; }
        const T* operator->() const { return &value_; }
        T* operator->() { return &value_; }
        operator const T&() const { return value_; }
        operator T&() { return value_; }

        ToothID id() const { return *it_; }
        const T& value() const { return value_; }
        T& value() { return value_; }
    private:
        const DentalBitset::Iterator it_;
        T& value_;
    };

    class ConstRefWithId
    {
    public:
        ConstRefWithId( const T& value, const DentalBitset::Iterator& it ) : it_( it ), value_( value ) {}

        ConstRefWithId( const ConstRefWithId& ) = delete;
        ConstRefWithId& operator=( const ConstRefWithId& ) = delete;
        ConstRefWithId( ConstRefWithId&& ) noexcept = delete;
        ConstRefWithId& operator=( ConstRefWithId&& ) noexcept = delete;

        const T& operator*() const { return value_; }
        const T* operator->() const { return &value_; }
        operator const T&() const { return value_; }

        ToothID id() const { return *it_; }
        const T& value() const { return value_; }
    private:
        const DentalBitset::Iterator it_;
        const T& value_;
    };

    class Iterator
    {
        friend class DentalContainer;
        Iterator( std::vector<T>& data, const DentalBitset::Iterator& it ) : it_( it ), data_( data ) {}
    public:
        using iterator_category = std::bidirectional_iterator_tag;
        using value_type = RefWithId;
        using difference_type = std::ptrdiff_t;
        using pointer = RefWithId*;
        using reference = RefWithId&;

        Iterator( const Iterator& other ) : it_( other.it_ ), data_( other.data_ ) {}
        Iterator& operator=( const Iterator& other )
        {
            if ( &data_ != &other.data_ )
            {
                const std::string error = std::string( "Failed to copy DentalContainer iterators with different data" );
                MLHelpers::fatalError( error );
            }
            it_ = other.it_;
            return *this;
        }
        Iterator& operator++()
        {
            ++it_;
            return *this;
        }
        Iterator operator++( int ) { return { data_, it_++ }; }
        Iterator& operator--()
        {
            --it_;
            return *this;
        }
        Iterator operator--( int ) { return { data_, it_-- }; }
        bool operator!=( const Iterator& other ) const { return &data_ != &other.data_ || it_ != other.it_; }
        bool operator==( const Iterator& other ) const { return !operator!=( other ); }
        RefWithId operator*() const { return { data_[it_.index()], it_ }; }
        ToothID id() const { return *it_; }
        T value() const { return data_[it_.index()]; }
        operator bool() const { return it_; }
    private:
        DentalBitset::Iterator it_;
        std::vector<T>& data_;
    };

    class ConstIterator
    {
        friend class DentalContainer;
        ConstIterator( const std::vector<T>& data, const DentalBitset::Iterator& it ) : it_( it ), data_( data ) {}
    public:
        using iterator_category = std::bidirectional_iterator_tag;
        using value_type = ConstRefWithId;
        using difference_type = std::ptrdiff_t;
        using pointer = ConstRefWithId*;
        using reference = ConstRefWithId&;

        ConstIterator( const ConstIterator& other ) : it_( other.it_ ), data_( other.data_ ) {}
        ConstIterator& operator=( const ConstIterator& other )
        {
            if ( &data_ != &other.data_ )
            {
                const std::string error = std::string( "Failed to copy DentalContainer iterators with different data" );
                MLHelpers::fatalError( error );
            }
            it_ = other.it_;
            return *this;
        }
        ConstIterator& operator++()
        {
            ++it_;
            return *this;
        }
        ConstIterator operator++( int ) { return { data_, it_++ }; }
        ConstIterator& operator--()
        {
            --it_;
            return *this;
        }
        ConstIterator operator--( int ) { return { data_, it_-- }; }
        bool operator!=( const ConstIterator& other ) const { return &data_ != &other.data_ || it_ != other.it_; }
        bool operator==( const ConstIterator& other ) const { return !operator!=( other ); }
        ConstRefWithId operator*() const { return { data_[it_.index()], it_ }; }
        ToothID id() const { return *it_; }
        const T value() const { return data_[it_.index()]; }
        operator bool() const { return it_; }
    private:
        DentalBitset::Iterator it_;
        const std::vector<T>& data_;
    };

    class Range
    {
        friend class DentalContainer;
        Range( std::vector<T>& data, const DentalBitset::Range& range )
          : begin_( data, range.begin() ), end_( data, range.end() )
        {}
    public:
        const Iterator& begin() const { return begin_; }
        const Iterator& end() const { return end_; }
    private:
        Iterator begin_;
        Iterator end_;
    };

    class ConstRange
    {
        friend class DentalContainer;
        ConstRange( const std::vector<T>& data, const DentalBitset::Range& range )
          : begin_( data, range.begin() ), end_( data, range.end() )
        {}
    public:
        const ConstIterator& begin() const { return begin_; }
        const ConstIterator& end() const { return end_; }
    private:
        ConstIterator begin_;
        ConstIterator end_;
    };

    // same as range()
    Iterator begin() { return { data_, index_.begin() }; }
    Iterator end() { return { data_, index_.end() }; }
    ConstIterator begin() const { return { data_, index_.begin() }; }
    ConstIterator end() const { return { data_, index_.end() }; }

    // bit3   3     6     9
    // bit2   2     5     8
    // bit1   1     4     7
    //       fdi1  fdi2  fdi3
    Range range() { return { data_, index_.range() }; }
    // bit3   7     4     1
    // bit2   8     5     2
    // bit1   9     6     3
    //       fdi1  fdi2  fdi3
    Range rangeReversed() { return { data_, index_.rangeReversed() }; }
    // bit3   7     8     9
    // bit2   4     5     6
    // bit1   1     2     3
    //       fdi1  fdi2  fdi3
    Range rangeBitOrdered() { return { data_, index_.rangeBitOrdered() }; }
    // bit3   3     2     1
    // bit2   6     5     4
    // bit1   9     8     7
    //       fdi1  fdi2  fdi3
    Range rangeBitOrderedReversed() { return { data_, index_.rangeBitOrderedReversed() }; }
    // bit3
    // bitN   1     2     3
    // bit1
    //       fdi1  fdi2  fdi3
    Range rangeForBit( const int bit ) { return { data_, index_.rangeForBit( bit ) }; }
    // bit3
    // bitN   3     2     1
    // bit1
    //       fdi1  fdi2  fdi3
    Range rangeForBitReversed( const int bit ) { return { data_, index_.rangeForBitReversed( bit ) }; }
    // bit3   3     6     9
    // bit2   2     5     8
    // bit1   1     4     7
    //       fdi1  fdi2  fdi3
    ConstRange range() const { return { data_, index_.range() }; }
    // bit3   7     4     1
    // bit2   8     5     2
    // bit1   9     6     3
    //       fdi1  fdi2  fdi3
    ConstRange rangeReversed() const { return { data_, index_.rangeReversed() }; }
    // bit3   7     8     9
    // bit2   4     5     6
    // bit1   1     2     3
    //       fdi1  fdi2  fdi3
    ConstRange rangeBitOrdered() const { return { data_, index_.rangeBitOrdered() }; }
    // bit3   3     2     1
    // bit2   6     5     4
    // bit1   9     8     7
    //       fdi1  fdi2  fdi3
    ConstRange rangeBitOrderedReversed() const { return { data_, index_.rangeBitOrderedReversed() }; }
    // bit3
    // bitN   1     2     3
    // bit1
    //       fdi1  fdi2  fdi3
    ConstRange rangeForBit( const int bit ) const { return { data_, index_.rangeForBit( bit ) }; }
    // bit3
    // bitN   3     2     1
    // bit1
    //       fdi1  fdi2  fdi3
    ConstRange rangeForBitReversed( const int bit ) const { return { data_, index_.rangeForBitReversed( bit ) }; }

    T& operator[]( const ToothID id ) { return getValue_( id ); }
    const T& operator[]( const ToothID id ) const { return data_[id.index()]; }

    bool operator==( const DentalContainer<T>& other ) const
    {
        return index_ == other.index_ &&
            std::all_of(
                   index_.begin(), index_.end(),
                   [this, &other]( const ToothID id ) { return data_[id.index()] == other.data_[id.index()]; } );
    }
    void operator&=( const DentalBitset& index );
    void operator|=( const DentalContainer<T>& other );
    // the union; where both have an id, other's value wins, as in |=
    DentalContainer<T> operator|( const DentalContainer<T>& other ) const;
    DentalContainer<T> operator&( const DentalBitset& index ) const;
    void fill( const T& value )
    {
        for ( auto id : index_ )
            data_[id.index()] = value;
    }
    void fill( const DentalBitset& index, const T& value )
    {
        for ( auto id : index )
            getValue_( id ) = value;
    }
    void remove( const ToothID id ) { removeValue_( id ); }
    void remove( const DentalBitset ids )
    {
        for ( auto id : index_& ids )
            removeValue_( id );
    }
    int count() const { return index_.count(); }
    bool empty() const { return index_.empty(); }
    void clear()
    {
        index_.clear();
        data_.clear();
    }
    const DentalBitset& index() const { return index_; }
private:
    DentalBitset index_;
    std::vector<T> data_;

    T& getValue_( const ToothID id );
    void removeValue_( const ToothID id );
};

template <typename T>
inline T& DentalContainer<T>::getValue_( const ToothID id )
{
    if ( !index_[id] )
    {
        const int previousBitsize = index_.bitSize();
        index_.insert( id );
        const int actualBitsize = index_.bitSize();
        if ( previousBitsize != actualBitsize )
        {
            data_.resize( actualBitsize * DentalBitset::TEETH_COUNT );
        }
    }
    return data_[id.index()];
}

template <typename T>
inline void DentalContainer<T>::removeValue_( const ToothID id )
{
    if ( index_[id] )
    {
        index_.remove( id );
        data_[id.index()] = {};
    }
}

template <typename T>
inline void DentalContainer<T>::operator&=( const DentalBitset& index )
{
    for ( const auto id : index_ - index )
    {
        removeValue_( id );
    }
    index_ = index_ & index;
}

template <typename T>
inline void DentalContainer<T>::operator|=( const DentalContainer<T>& other )
{
    for ( const auto id : other )
    {
        getValue_( id.id() ) = id.value();
    }
}

template <typename T>
inline DentalContainer<T> DentalContainer<T>::operator|( const DentalContainer<T>& other ) const
{
    DentalContainer<T> out = *this;
    out |= other;
    return out;
}

template <typename T>
inline DentalContainer<T> DentalContainer<T>::operator&( const DentalBitset& index ) const
{
    DentalContainer<T> out;
    for ( const auto id : index_& index )
    {
        out.getValue_( id ) = data_.at( id.index() );
    }
    return out;
}

template <typename T>
inline void adl_fromSerializableFormat(
    std::nullptr_t, DentalContainer<T>& object, const std::vector<std::pair<ToothID, T>>& vector )
{
    object.clear();
    for ( const auto& value : vector )
    {
        object[value.first] = value.second;
    }
}

template <typename T>
inline std::vector<std::pair<ToothID, T>> adl_toSerializableFormat(
    std::nullptr_t, const DentalContainer<T>& container )
{
    std::vector<std::pair<ToothID, T>> values;
    for ( const auto& value : container )
    {
        values.push_back( { value.id(), *value } );
    }
    return values;
}
