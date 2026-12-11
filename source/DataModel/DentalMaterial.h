#pragma once

#include "Utils/JsonReflections.h"

#include "MRMesh/MRColor.h"

namespace DentalMaterials
{

// How a dental object is lit. The materials come from the config through BasicUtils, like the colours;
// the initialisers only keep an object nobody gave one to from reading garbage.
struct DentalMaterial
{
    float ambient = 0.07f;
    float diffuse = 1.f;
    float specular = 0.5f;
    float shininess = 41.54f;
    float envCoeff = 0.f;
    float gamma = 1.f;
    bool useEnvironmentMap = false;
    MLHELPERS_REFLECTED( ("AmbientStrength", ambient) ("Diffuse", diffuse) ("SpecularStrength", specular) ("Shininess", shininess) ("EnvironmentCoeff", envCoeff)  ("Gamma", gamma) ("UseEnvironmentMap", useEnvironmentMap) )
};

// A rim halo over the lit colour that marks a group of objects out; a Fresnel term, so no pass of its own
struct GlowParams
{
    bool enabled = true;
    MR::Color color = MR::Color( 64, 224, 190, 255 ); // alpha is how strongly the halo tints the surface
    float width = 0.35f; // thickness, as the share of the silhouette the halo covers
    MLHELPERS_REFLECTED( ("Enabled", enabled) ("Color", color) ("Width", width) )
    bool operator==( const GlowParams& ) const = default;
};

// Desaturation of an object pushed to the background
struct GreyOutParams
{
    bool enabled = false;
    float amount = 0.85f; // 0 keeps the colour, 1 is fully grey
    MLHELPERS_REFLECTED( ("Enabled", enabled) ("Amount", amount) )
};

} // namespace DentalMaterials
