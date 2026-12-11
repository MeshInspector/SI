#include "ToothId.h"

#include "Settings/global_config.h"

#include <atomic>
#include <string>

int indexToFdi( const int index )
{
    const int toothIndex = index & 31;
    const int bitIndex = index >> 5;
    const int q = toothIndex >> 3;
    const int p = toothIndex & 7;
    return 18 + q * 10 - p - ( q & 1 ) * ( 7 - ( p << 1 ) ) + bitIndex * 100;
}

int fdiToIndex( const int fdiWithBit )
{
    const int bit = fdiWithBit / 100;
    const int fdi = fdiWithBit - bit * 100;
    const int q = fdi / 10;
    const int p = fdi - q * 10;
    return p + ( ( q - 1 ) << 3 ) + ( q & 1 ) * ( 9 - ( p << 1 ) ) - 1 + ( bit << 5 );
}

ToothID ToothID::fromIndex( const int index )
{
    assert( index >= 0 );
    return { index };
}

ToothID ToothID::fromToothIndexAndBitIndex( const int toothIndex, const int bitIndex )
{
    assert( toothIndex >= 0 );
    assert( bitIndex >= 0 );
    return { toothIndex + ( bitIndex << 5 ) };
}

ToothID ToothID::fromFdi( const int fdi )
{
    const int index = fdiToIndex( fdi );
    assert( fdi == indexToFdi( index ) );
    return { index };
}

ToothID ToothID::fromQuadAndNumber( const JawQuadrant quad, const int number, const int bit )
{
    assert( number > 0 && number < 9 );
    return { fdiToIndex( ( 10 * static_cast<int>( quad ) + number ) + bit * 100 ) };
}

ToothID ToothID::antagonist() const noexcept
{
    return { 31 - toothIndex() + ( bitIndex() << 5 ) };
}

JawQuadrant changeQuadrantsJawSide( JawQuadrant q ) noexcept
{
    switch ( q )
    {
    case JawQuadrant::UpperRight:
        return JawQuadrant::UpperLeft;
    case JawQuadrant::UpperLeft:
        return JawQuadrant::UpperRight;
    case JawQuadrant::LowerLeft:
        return JawQuadrant::LowerRight;
    case JawQuadrant::LowerRight:
        return JawQuadrant::LowerLeft;
    default:
        assert( false );
        return JawQuadrant::LowerLeft;
    }
}

int ToothID::fdi() const noexcept
{
    return indexToFdi( index_ );
}

ToothID ToothID::fromUniversal( int universal ) noexcept
{
    return ToothID( universal - 1 );
}

bool ToothID::isCanine() const noexcept
{
    auto n = number();
    return n == 3;
}

bool ToothID::isIncisor() const noexcept
{
    auto n = number();
    return n == 1 || n == 2;
}

bool ToothID::isLeftSide() const noexcept
{
    return quadrant() == JawQuadrant::UpperLeft || quadrant() == JawQuadrant::LowerLeft;
}

bool ToothID::isLower() const noexcept
{
    auto q = quadrant();
    return q == JawQuadrant::LowerLeft || q == JawQuadrant::LowerRight;
}

bool ToothID::isMolar() const noexcept
{
    auto n = number();
    return n == 6 || n == 7 || n == 8;
}

bool ToothID::isPremolar() const noexcept
{
    auto n = number();
    return n == 4 || n == 5;
}

bool ToothID::isAnterior() const noexcept
{
    auto n = number();
    return n >= 1 && n <= 3;
}

bool ToothID::isPosterior() const noexcept
{
    auto n = number();
    return n >= 4 && n <= 8;
}

bool ToothID::isRightSide() const noexcept
{
    return quadrant() == JawQuadrant::UpperRight || quadrant() == JawQuadrant::LowerRight;
}

bool ToothID::isUpper() const noexcept
{
    auto q = quadrant();
    return q == JawQuadrant::UpperRight || q == JawQuadrant::UpperLeft;
}

bool ToothID::isValid() const noexcept
{
    return ( ( index_ >= 0 ) && ( index_ <= MAX_VALID_INDEX ) );
}

int ToothID::number() const noexcept
{
    auto n = fdi() % 10;
    assert( n >= 1 && n <= 8 );
    return n;
}

JawQuadrant ToothID::quadrant() const noexcept
{
    auto q = quadrant_();

    if ( q == 1 )
    {
        return JawQuadrant::UpperRight;
    }
    else if ( q == 2 )
    {
        return JawQuadrant::UpperLeft;
    }
    else if ( q == 3 )
    {
        return JawQuadrant::LowerLeft;
    }
    else if ( q == 4 )
    {
        return JawQuadrant::LowerRight;
    }
    assert( q < 5 ); // max tooth FDI number 48
    return JawQuadrant::UpperRight;
}

int ToothID::quadrant_() const noexcept
{
    int fdiToothIndex = fdi() % 100;
    return fdiToothIndex / 10;
}

ToothID ToothID::symmetric() const noexcept
{
    auto universalId = universal();
    auto symmetricUniversal = ( 49 - universalId ) % 32;
    if ( symmetricUniversal == 0 )
        symmetricUniversal = 32;

    return fromUniversal( (int)symmetricUniversal );
}

int ToothID::universal() const noexcept
{
    return index_ + 1;
}

JawType ToothID::jawType() const noexcept
{
    if ( !isValid() )
        return JawType::Unknown;
    const auto q = quadrant();
    return ( q == JawQuadrant::UpperLeft || q == JawQuadrant::UpperRight ) ? JawType::Upper : JawType::Lower;
}

bool ToothID::needFlipMesialDistal( const ToothID fdi ) noexcept
{
    const auto q = fdi.quadrant();
    return ( q == JawQuadrant::UpperLeft || q == JawQuadrant::LowerRight );
}

void adl_fromSerializableFormat( std::nullptr_t, ToothID& object, int val )
{
    object = ToothID::fromFdi( val );
}

int adl_toSerializableFormat( std::nullptr_t, ToothID val )
{
    return val.fdi();
}

namespace
{
// read from worker threads through toString(), written from the settings UI; -1 means no override
std::atomic<int> sToothIdFormatOverride{ -1 };
} // namespace

ToothIdFormat toothIdFormat()
{
    if ( const int overridden = sToothIdFormatOverride.load( std::memory_order_relaxed ); overridden >= 0 )
        return ToothIdFormat( overridden );
    return MLHelpers::getConfig<ToothIdFormat, "technical.formatToothId">();
}

void setToothIdFormat( const std::optional<ToothIdFormat> format )
{
    sToothIdFormatOverride.store( format ? int( *format ) : -1, std::memory_order_relaxed );
}

std::string ToothID::palmer() const
{
    // the glyphs are laid out quadrant by quadrant, eight positions each, in the order of the FDI notation
    const int glyph = PALMER_GLYPH_BASE + ( static_cast<int>( quadrant() ) - 1 ) * 8 + number() - 1;
    assert( glyph >= PALMER_GLYPH_BASE && glyph < PALMER_GLYPH_BASE + 32 );
    // the whole range is three bytes wide in UTF-8
    return {
        static_cast<char>( 0xE0 | ( glyph >> 12 ) ), static_cast<char>( 0x80 | ( ( glyph >> 6 ) & 0x3F ) ),
        static_cast<char>( 0x80 | ( glyph & 0x3F ) ) };
}

std::string ToothID::linkedLabel() const
{
    switch ( toothIdFormat() )
    {
    case ToothIdFormat::Universal:
        return std::to_string( linkedUniversal() );
    case ToothIdFormat::Palmer:
        return palmer();
    case ToothIdFormat::FDI:
        break;
    }
    return std::to_string( linkedFdi() );
}

std::string toString( const ToothID& id )
{
    std::string label;
    if ( id.isPontic() )
    {
        label = MLHelpers::getConfig<std::string, "technical.pontics.label">();
        if ( !MLHelpers::getConfig<bool, "technical.pontics.labelWithNumber">() )
            return label;
    }
    return label + id.linkedLabel();
}
