#pragma once

#include "Utils/Reflection.h"

// The settings of the fake gingiva heuristic passes. They live here, not beside the passes in DentalGeometry,
// because FakeGingivaGeneratorParams serializes them - the same reason the Crowding*Settings live here.
namespace FakeGingivaAdditionalProcessing
{

// ---------------------------------------------------------------------------
// Numeric settings. Shared for all presets / all saved cases -- live in a
// single config key (technical.Gingiva.FakeGingivaAdditionalProcessing),
// loaded into FakeGingivaDeformPlugin once when the plugin is activated and
// applied onto params.heuristics.settings before every generation.
// Runtime edits from the developer-mode UI go into the same plugin member,
// so tweaks persist for the session but are not written back to the config.
// Reflected so the JSON schema can carry per-field comments.
// ---------------------------------------------------------------------------

// Laplacian ring-smoothing parameters. See smoothLayerRings() for semantics.
struct SmoothLayerRingsParams
{
    int iterations = 1;
    float factor = 0.5f;
    bool skipLastTeeth = false;
    bool keepVolume = false;

    MLHELPERS_REFLECTED( ( iterations )( factor )( skipLastTeeth )( keepVolume ) )
};

// Arch-monotonic guide-curve tightening parameters. See enforceArchMonotonicProjections().
// On each iteration SHRINK (alpha *= shrinkFactor down to minAlpha) and ROTATE
// (theta += rotationStepDeg, clamped to maxRotationDeg) are applied independently:
// shrinkFactor=1 disables shrink, rotationStepDeg=0 disables rotate, mixing the two usually
// looks nicer than pure shrink.
struct ArchMonotonicParams
{
    int maxIterations = 12;
    float shrinkFactor = 0.7f;
    int numTSamples = 6;
    float minAlpha = 0.0f;
    float mergedEps = 1e-3f;
    float rotationStepDeg = 5.0f;
    float maxRotationDeg = 60.0f;

    MLHELPERS_REFLECTED(
        ( maxIterations )( shrinkFactor )( numTSamples )( minAlpha )( mergedEps )( rotationStepDeg )( maxRotationDeg ) )
};

// Numeric settings for all heuristic passes, bundled together so the plugin can
// copy one struct out of the config and apply it wholesale.
struct Settings
{
    SmoothLayerRingsParams smoothLayerRings;
    ArchMonotonicParams archMonotonic;

    MLHELPERS_REFLECTED( ( smoothLayerRings )( archMonotonic ) )
};

// ---------------------------------------------------------------------------
// Per-heuristic on/off toggles. This is the only part that is reflected into
// per-jaw presets and saved cases -- a case remembers which fixers were
// active when it was saved, but not the numeric settings (those come from
// the plugin's config-backed copy at load time).
// ---------------------------------------------------------------------------
struct Toggles
{
    bool smoothLayerRings = true;
    bool archMonotonic = true;

    MLHELPERS_REFLECTED( ( smoothLayerRings )( archMonotonic ) )
};

// Container glued into GingivaGeneratorParams::heuristics. Only `toggles` is
// reflected here; `settings` is overwritten on every generation from the plugin's
// config-backed copy, so we deliberately exclude it from this structure's reflection to
// avoid settings values leaking into per-preset / per-case JSON.
struct Params
{
    Toggles toggles;
    Settings settings;

    MLHELPERS_REFLECTED( ( toggles ) )
};

} // namespace FakeGingivaAdditionalProcessing
