#pragma once
#include "exports.h"

#include "DataModel/TeethTransforms.h"

#include <optional>

// Axes of a tooth the user works in: the compass on a tooth stands along them, the table of movements reads in
// them. One choice for all the plugins - what was chosen for the session, else what the config of the account
// says. Nothing below the plugins asks: a preset, an export or a clinical limit takes the axes it is handed
namespace ToothAxes
{

// What was chosen for the session, else clinical.ToothAxes of the account. The settings keep the user's choice
// of their own and set it here at startup
[[nodiscard]] COREPLUGINS_API TeethTransforms::ToothMovementAxes get();
// Either one left out goes back to the config of the account
COREPLUGINS_API void set(
    const std::optional<TeethTransforms::ToothMovementBasis> basis,
    const std::optional<TeethTransforms::ToothMovementBasisOrigin> origin );

// Axes the translation of a movement is written in: those of the tooth at the end of that movement, or those of
// its basis, as it always was. The account sets it in the config (technical.MovementTable), the clinical
// settings flip it for the session
[[nodiscard]] COREPLUGINS_API bool translationInTargetBasis();
COREPLUGINS_API void setTranslationInTargetBasis( const bool inTargetBasis );

} // namespace ToothAxes
