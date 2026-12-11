#pragma once
#include "exports.h"

#include "DataModel/DentalMaterial.h"
#include "DataModel/JawType.h"

// The materials objects of each kind are drawn with: read from the config, tunable at run time in developer mode.
namespace DentalMaterials
{

BASICUTILS_API DentalMaterial& getMaterialTooth();
BASICUTILS_API void setMaterialTooth( const DentalMaterial& material );
BASICUTILS_API void resetMaterialTooth(); // reset to values from config

BASICUTILS_API DentalMaterial& getMaterialCTTooth();
BASICUTILS_API void setMaterialCTTooth( const DentalMaterial& material );
BASICUTILS_API void resetMaterialCTTooth(); // reset to values from config

BASICUTILS_API DentalMaterial& getMaterialGingiva();
BASICUTILS_API void setMaterialGingiva( const DentalMaterial& material );
BASICUTILS_API void resetMaterialGingiva(); // reset to values from config

BASICUTILS_API DentalMaterial& getMaterialGingivaColorized();
BASICUTILS_API void setMaterialGingivaColorized( const DentalMaterial& material );
BASICUTILS_API void resetMaterialGingivaColorized(); // reset to values from config

// Colorized gingiva of the jaw not being worked on, drawn by Final Position instead of the one above
BASICUTILS_API DentalMaterial& getMaterialGingivaColorizedInactive();
BASICUTILS_API void resetMaterialGingivaColorizedInactive(); // reset to values from config

BASICUTILS_API DentalMaterial& getMaterialDentalMeshObjectDefault();
BASICUTILS_API void setMaterialDentalMeshObjectDefault( const DentalMaterial& material );
BASICUTILS_API void resetMaterialDentalMeshObjectDefault(); // reset to values from config

// The halos that mark a selection, one look each: the teeth a tool works on, the gingiva of either jaw
BASICUTILS_API GlowParams& getGlowTeethRegion();
BASICUTILS_API void resetGlowTeethRegion(); // reset to values from config
BASICUTILS_API GlowParams& getGlowActiveGingiva();
BASICUTILS_API void resetGlowActiveGingiva(); // reset to values from config
BASICUTILS_API GlowParams& getGlowInactiveGingiva();
BASICUTILS_API void resetGlowInactiveGingiva(); // reset to values from config
BASICUTILS_API GreyOutParams& getGreyOutInactiveGingiva();
BASICUTILS_API void resetGreyOutInactiveGingiva(); // reset to values from config
// call after editing any of the params above; a new revision is what tells the highlighters to redraw
BASICUTILS_API void refreshGlowHighlights();
BASICUTILS_API unsigned glowHighlightsRevision();

// The jaw of the active pair whose gingiva is drawn as active, the other as inactive; Unknown draws both as usual
BASICUTILS_API void setHighlightedJaw( JawType jaw );
[[nodiscard]] BASICUTILS_API JawType getHighlightedJaw();

} // namespace DentalMaterials
