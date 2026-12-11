#pragma once
#include "exports.h"

#include "JawQuadrant.h"
#include "JawType.h"

#include "Utils/PlatformDepended.h"

#include <assert.h>

#include <cmath>
#include <optional>
#include <utility>

using ToothIDRaw_t = int;

// Tooth numbering notation shown to the user; config param technical.formatToothId
enum class ToothIdFormat
{
    FDI,
    Universal,
    Palmer
};

class ToothID
{
    static constexpr int INVALID_INDEX = -1;
    ToothID( const int index ) : index_( static_cast<ToothIDRaw_t>( index ) ) {}
public:
    // MAX_VALID_INDEX is needed to work in DentalBitsets with invalid indices. All indices above it are invalid.
    // MAX_VALID_INDEX can be easily increased in case of supporting of supernumerary teeth.
    static constexpr int MAX_VALID_INDEX = 63;

    // creators of ToothID with known state
    DATAMODEL_API static ToothID fromIndex( const int index );
    DATAMODEL_API static ToothID fromToothIndexAndBitIndex( const int toothIndex, const int bitIndex );
    DATAMODEL_API static ToothID fromFdi( const int fdi );
    DATAMODEL_API static ToothID fromQuadAndNumber( const JawQuadrant quad, const int number, const int bit = 0 );
    DATAMODEL_API static ToothID fromUniversal( int universal ) noexcept;

    DATAMODEL_API ToothID( void ) = default;
    friend constexpr auto operator<=>( const ToothID&, const ToothID& ) = default;

    // Checks if the tooth is in the lower jaw
    DATAMODEL_API bool isLower() const noexcept;

    // Checks if the tooth is in the upper jaw
    DATAMODEL_API bool isUpper() const noexcept;

    // Checks if the tooth ID is valid
    DATAMODEL_API bool isValid() const noexcept;

    // Returns the quadrant of the tooth
    DATAMODEL_API JawQuadrant quadrant() const noexcept;

    int index() const { return index_; }

    // Returns the number of the tooth within its quadrant
    DATAMODEL_API int number() const noexcept;

    // index of tooth [0 - 31]
    int toothIndex() const { return index_ & 31; }

    // index of bit [0 - ...]
    int bitIndex() const { return index_ >> 5; }

    // Tooth-id layering convention: even bitIndex == real tooth (layer 0, 2, ...),
    // odd bitIndex == pontic (layer 1, 3, ...). See DataModel::getTeethAndPontics / ExactToothType.
    bool isPontic() const { return ( bitIndex() % 2 ) != 0; }

    // Returns the tooth ID in FDI notation
    DATAMODEL_API int fdi() const noexcept;

    // FDI of the linked real tooth position, without the supernumerary layer prefix (e.g. 11 for a pontic, not 111).
    int linkedFdi() const noexcept { return fdi() % 100; }

    // Universal number of the linked real tooth position, without the supernumerary layer (e.g. 8 for a pontic at 11).
    // This is the one a doctor is shown; universal() counts the layer in and gives 40 for the same pontic.
    int linkedUniversal() const noexcept { return toothIndex() + 1; }

    // First of the 32 private-use code points of SmileInspectorPalmer.ttf, one per tooth position
    static constexpr int PALMER_GLYPH_BASE = 0xE900;

    // Position of the linked real tooth in Palmer (Zsigmondy-Palmer) notation, as the single glyph of
    // SmileInspectorPalmer.ttf that carries the number inside the corner of its quadrant.
    DATAMODEL_API std::string palmer() const;

    // Linked real tooth position rendered in the notation currently selected for the UI
    DATAMODEL_API std::string linkedLabel() const;

    // Returns the tooth ID in the universal numbering system, counting the supernumerary layer in, so a pontic
    // lands outside 1-32. Use linkedUniversal() for anything a doctor reads.
    DATAMODEL_API int universal() const noexcept;

    // Returns the ToothID of the antagonist tooth
    DATAMODEL_API ToothID antagonist() const noexcept;

    // Returns the ToothID of the symmetric tooth
    DATAMODEL_API ToothID symmetric() const noexcept;

    // Checks if the tooth is on the left side of the dental arch
    DATAMODEL_API bool isLeftSide() const noexcept;

    // Checks if the tooth is on the right side of the dental arch
    DATAMODEL_API bool isRightSide() const noexcept;

    // Checks if the tooth is an incisor (FDI positions 1, 2)
    DATAMODEL_API bool isIncisor() const noexcept;

    // Checks if the tooth is a canine (FDI position 3)
    DATAMODEL_API bool isCanine() const noexcept;

    // Checks if the tooth is a premolar (FDI positions 4, 5)
    DATAMODEL_API bool isPremolar() const noexcept;

    // Checks if the tooth is a molar (FDI positions 6, 7, 8)
    DATAMODEL_API bool isMolar() const noexcept;

    // Checks if the tooth is a anterior (FDI positions 1, 2, 3)
    DATAMODEL_API bool isAnterior() const noexcept;

    // Checks if the tooth is a posterior (FDI positions 4, 5, 6, 7, 8)
    DATAMODEL_API bool isPosterior() const noexcept;

    DATAMODEL_API JawType jawType() const noexcept;

    // Static method to check if a given ID is valid
    static constexpr bool isValidFDI( ToothIDRaw_t rawFdi ) noexcept
    {
        int fdi = rawFdi % 100;
        auto quadrant = fdi / 10;
        auto number = fdi % 10;
        return ( quadrant >= 1 && quadrant <= 4 ) && ( number >= 1 && number <= 8 );
    }

    // check if need to flip mesial axis direction for tasks when direction from distal to mesial is required for all
    // teeth fdis in the UL and LR have mesial axis direction from mesial to distal - from anteriors to posteriors
    DATAMODEL_API static bool needFlipMesialDistal( const ToothID fdi ) noexcept;

    DATAMODEL_API void reset() noexcept { index_ = INVALID_INDEX; }
private:
    template <typename T>
    friend struct std::hash;

    int quadrant_() const noexcept;

    ToothIDRaw_t index_ = INVALID_INDEX; // normal tooth is tooth with index in [0 : 31]
    // values greater than 31 are supernumerary: [32 : 63] [64 : 95] ... [N * 32 : N * 32 + 31]
};

// Hash for using ToothID as key (for ex in the unordered map)
namespace std
{
template <>
struct hash<ToothID>
{
    size_t operator()( const ToothID& k ) const noexcept { return std::hash<int>()( k.index_ ); }
};
} // namespace std

namespace std
{
template <>
struct hash<std::pair<ToothID, ToothID>>
{
    size_t operator()( const std::pair<ToothID, ToothID>& p ) const noexcept
    {
        size_t h1 = std::hash<ToothID>()( p.first );
        size_t h2 = std::hash<ToothID>()( p.second );
        return Utils::Platform::combineHash( h1, h2 );
    }
};
} // namespace std

// Notation currently in effect for the user-visible tooth numbers
DATAMODEL_API ToothIdFormat toothIdFormat();

// Overrides the notation for the rest of the session; std::nullopt follows technical.formatToothId again.
// The override lives outside the config, so reloading the config cannot discard it. Persisting is up to the caller.
DATAMODEL_API void setToothIdFormat( std::optional<ToothIdFormat> format );

/*
 * This function returns tooth id formatted in the notation reported by toothIdFormat()
 * For using in UI only (do not use for serialization/deserialization)
 */
DATAMODEL_API std::string toString( const ToothID& id );

DATAMODEL_API void adl_fromSerializableFormat( std::nullptr_t, ToothID& object, int val );
DATAMODEL_API int adl_toSerializableFormat( std::nullptr_t, ToothID val );
