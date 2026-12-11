#pragma once
#include "exports.h"

#include <string>

// Stepping through the stages, apart from the player that draws them. The hotkeys, the player's own
// buttons and the bottom panel all ask the same questions here, so none of them can disagree with the
// others. Honours the animating mode, where a step moves the animation position and not the active stage.
namespace StageNavigation
{

// Empty while stepping is possible at all, otherwise why it is not - ready to be shown to the user
COREPLUGINS_API std::string disableReason();
COREPLUGINS_API bool isAvailable();

// Whether this case has anything to step through, which is what the player is shown by. Unlike
// disableReason, a tool holding the stages for a moment does not make it false - what is drawn for
// stepping should not come and go while the user works. Answers yes to everything for now: the body
// is commented out until it is agreed what exactly loses the player
COREPLUGINS_API bool hasStagesToStep();

// The animation holds the position instead of the stage controller, and a step plays the way there
COREPLUGINS_API bool isAnimatingMode();

COREPLUGINS_API bool canGoNext();
COREPLUGINS_API bool canGoPrevious();

// Each does nothing when it cannot: a hotkey pressed at the last stage is not an error
COREPLUGINS_API void goNext();
COREPLUGINS_API void goPrevious();
COREPLUGINS_API void goInitial();
COREPLUGINS_API void goFinal();

} // namespace StageNavigation
