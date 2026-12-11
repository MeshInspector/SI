#pragma once

#include "exports.h"

#include "DentalBitset.h"
#include "JawType.h"

#include "Utils/CaseType.h"
#include "Utils/Reflection.h"

namespace DataModel
{

struct Product
{
    Product();

    DATAMODEL_API DentalBitset veneersRange( const JawType jaw ) const;
    DATAMODEL_API void setVeneersRange( const JawType jaw, const DentalBitset& tange );

    DentalBitset upperRange_;
    DentalBitset lowerRange_;

    MLHELPERS_REFLECTED ( ("upperRange", upperRange_) ("lowerRange", lowerRange_))
};
} // namespace DataModel
