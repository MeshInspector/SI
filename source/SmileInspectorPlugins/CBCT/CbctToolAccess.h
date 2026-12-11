#pragma once

#include <string>

// What the volume tools of CBCT tab share: when they are available and what they work on
namespace CbctTools
{

// why tool is unavailable: no case open for editing, or no CBCT scan in it; empty when available
std::string unavailableReason();

// selects first selectable volume of scene: tool takes selected one when enabled
void selectFirstVolume();

} // namespace CbctTools
