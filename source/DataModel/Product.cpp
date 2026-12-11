#include "Product.h"

#include "DataModelUtils.h"

namespace DataModel
{
Product::Product()
  : upperRange_( DentalBitset::Presets::upperTeeth() ), lowerRange_( DentalBitset::Presets::lowerTeeth() )
{}

void Product::setVeneersRange( const JawType jaw, const DentalBitset& range )
{
    Logs::info(
        "Set veneer range for {} jaw, teeth range [{}, {}] ", toString( jaw ), range.begin().index(),
        range.end().index() );
    if ( jaw == JawType::Upper )
        upperRange_ = range;
    if ( jaw == JawType::Lower )
        lowerRange_ = range;
}

DentalBitset Product::veneersRange( const JawType jaw ) const
{
    if ( jaw == JawType::Upper )
        return upperRange_;

    if ( jaw == JawType::Lower )
        return lowerRange_;

    return DentalBitset::Presets::allTeeth();
}

} // namespace DataModel
