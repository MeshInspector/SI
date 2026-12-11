#pragma once
#include "exports.h"

#include "Case.h"

namespace DataModel
{

namespace Validating
{

bool validateDataModel( Case* caseInst, const int storedVersion );

} // namespace Validating

} // namespace DataModel
