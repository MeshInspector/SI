#include "DentalMaterials.h"

namespace
{

std::optional<DentalMaterials::DentalMaterial> materialTooth;
std::optional<DentalMaterials::DentalMaterial> materialCTTooth;
std::optional<DentalMaterials::DentalMaterial> materialGingiva;
std::optional<DentalMaterials::DentalMaterial> materialGingivaInactive;
std::optional<DentalMaterials::DentalMaterial> materialGingivaDefault;
std::optional<DentalMaterials::DentalMaterial> materialDentalMeshObjectDefault;
std::optional<DentalMaterials::GlowParams> glowTeethRegion;
std::optional<DentalMaterials::GlowParams> glowActiveGingiva;
std::optional<DentalMaterials::GlowParams> glowInactiveGingiva;
std::optional<DentalMaterials::GreyOutParams> greyOutInactiveGingiva;

unsigned glowRevision = 0;
JawType highlightedJaw = JawType::Unknown;

} // namespace

namespace DentalMaterials
{

DentalMaterial& getMaterialTooth()
{
    if ( !materialTooth )
        resetMaterialTooth();

    return *materialTooth;
}

void setMaterialTooth( const DentalMaterial& material )
{
    materialTooth = material;
}

void resetMaterialTooth()
{
    const auto& material = MLHelpers::getConfig<DentalMaterial, "technical.VisualProperties.DentalMaterials.Tooth">();
    materialTooth = material;
}

DentalMaterial& getMaterialCTTooth()
{
    if ( !materialCTTooth )
        resetMaterialCTTooth();

    return *materialCTTooth;
}

void setMaterialCTTooth( const DentalMaterial& material )
{
    materialCTTooth = material;
}

void resetMaterialCTTooth()
{
    const auto& material = MLHelpers::getConfig<DentalMaterial, "technical.VisualProperties.DentalMaterials.CTTooth">();
    materialCTTooth = material;
}

DentalMaterial& getMaterialGingivaColorized()
{
    if ( !materialGingiva )
        resetMaterialGingivaColorized();

    return *materialGingiva;
}

void setMaterialGingivaColorized( const DentalMaterial& material )
{
    materialGingiva = material;
}

void resetMaterialGingivaColorized()
{
    const auto& material =
        MLHelpers::getConfig<DentalMaterial, "technical.VisualProperties.DentalMaterials.GingivaColorized">();
    materialGingiva = material;
}

DentalMaterial& getMaterialGingivaColorizedInactive()
{
    if ( !materialGingivaInactive )
        resetMaterialGingivaColorizedInactive();

    return *materialGingivaInactive;
}

void resetMaterialGingivaColorizedInactive()
{
    const auto& material =
        MLHelpers::getConfig<DentalMaterial, "technical.VisualProperties.DentalMaterials.GingivaColorizedInactive">();
    materialGingivaInactive = material;
}

DentalMaterial& getMaterialGingiva()
{
    if ( !materialGingivaDefault )
        resetMaterialGingiva();

    return *materialGingivaDefault;
}

void setMaterialGingiva( const DentalMaterial& material )
{
    materialGingivaDefault = material;
}

void resetMaterialGingiva()
{
    const auto& material = MLHelpers::getConfig<DentalMaterial, "technical.VisualProperties.DentalMaterials.Gingiva">();
    materialGingivaDefault = material;
}

DentalMaterial& getMaterialDentalMeshObjectDefault()
{
    if ( !materialDentalMeshObjectDefault )
        resetMaterialDentalMeshObjectDefault();

    return *materialDentalMeshObjectDefault;
}

void setMaterialDentalMeshObjectDefault( const DentalMaterial& material )
{
    materialDentalMeshObjectDefault = material;
}

void resetMaterialDentalMeshObjectDefault()
{
    const auto& material =
        MLHelpers::getConfig<DentalMaterial, "technical.VisualProperties.DentalMaterials.DentalMeshObjectDefault">();
    materialDentalMeshObjectDefault = material;
}

GlowParams& getGlowTeethRegion()
{
    if ( !glowTeethRegion )
        resetGlowTeethRegion();

    return *glowTeethRegion;
}

void resetGlowTeethRegion()
{
    const auto& glow = MLHelpers::getConfig<GlowParams, "technical.VisualProperties.GlowHighlight.TeethRegion">();
    glowTeethRegion = glow;
}

GlowParams& getGlowActiveGingiva()
{
    if ( !glowActiveGingiva )
        resetGlowActiveGingiva();

    return *glowActiveGingiva;
}

void resetGlowActiveGingiva()
{
    const auto& glow = MLHelpers::getConfig<GlowParams, "technical.VisualProperties.GlowHighlight.ActiveGingiva">();
    glowActiveGingiva = glow;
}

GreyOutParams& getGreyOutInactiveGingiva()
{
    if ( !greyOutInactiveGingiva )
        resetGreyOutInactiveGingiva();

    return *greyOutInactiveGingiva;
}

void resetGreyOutInactiveGingiva()
{
    const auto& greyOut =
        MLHelpers::getConfig<GreyOutParams, "technical.VisualProperties.GlowHighlight.InactiveGingivaGreyOut">();
    greyOutInactiveGingiva = greyOut;
}

GlowParams& getGlowInactiveGingiva()
{
    if ( !glowInactiveGingiva )
        resetGlowInactiveGingiva();

    return *glowInactiveGingiva;
}

void resetGlowInactiveGingiva()
{
    const auto& glow = MLHelpers::getConfig<GlowParams, "technical.VisualProperties.GlowHighlight.InactiveGingiva">();
    glowInactiveGingiva = glow;
}

void refreshGlowHighlights()
{
    ++glowRevision;
}

unsigned glowHighlightsRevision()
{
    return glowRevision;
}

void setHighlightedJaw( JawType jaw )
{
    highlightedJaw = jaw;
}

JawType getHighlightedJaw()
{
    return highlightedJaw;
}

} // namespace DentalMaterials
