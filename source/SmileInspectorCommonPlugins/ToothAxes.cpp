#include "ToothAxes.h"

namespace
{

// Chosen for the session; without it the account's config decides
std::optional<TeethTransforms::ToothMovementBasis> sBasis;
std::optional<TeethTransforms::ToothMovementBasisOrigin> sOrigin;
// Set by the clinical settings for the session; without it the account's config decides
std::optional<bool> sTranslationInTargetBasis;

} // namespace

namespace ToothAxes
{

TeethTransforms::ToothMovementAxes get()
{
    const auto basis =
        sBasis.value_or( MLHelpers::getConfig<TeethTransforms::ToothMovementBasis, "clinical.ToothAxes.basis">() );
    const auto origin = sOrigin.value_or(
        MLHelpers::getConfig<TeethTransforms::ToothMovementBasisOrigin, "clinical.ToothAxes.origin">() );
    return { basis, origin, translationInTargetBasis() };
}

void set(
    const std::optional<TeethTransforms::ToothMovementBasis> basis,
    const std::optional<TeethTransforms::ToothMovementBasisOrigin> origin )
{
    sBasis = basis;
    sOrigin = origin;
}

bool translationInTargetBasis()
{
    if ( sTranslationInTargetBasis )
        return *sTranslationInTargetBasis;

    return MLHelpers::getConfig<bool, "technical.MovementTable.translationInTargetBasis">();
}

void setTranslationInTargetBasis( const bool inTargetBasis )
{
    sTranslationInTargetBasis = inTargetBasis;
}

} // namespace ToothAxes
