#pragma once
#include "exports.h"

#include "ImguiBoundingBox.h"

#include "MRMesh/MRMeshTriPoint.h"

#include <optional>
#include <vector>

inline const float InvalidCoord = std::numeric_limits<float>::lowest();

namespace HelpersUI::Gui2D
{

COREPLUGINS_API bool drawTextButton(
    ImVec2 pos, const std::string& text, ImVec2 alignment = ImVec2( 0.5f, 0.5f ), MR::ViewportId id = {} );

struct ImageButtonParams
{
    ImTextureID textureId = 0;
    ImVec2 imageSize;
    ImVec2 alignment = ImVec2( 0.5f, 0.5f );
    MR::ViewportId viewportId = {};
    ImU32 hoverColor = IM_COL32( 255, 170, 0, 255 );
    ImU32 holdColor = IM_COL32( 255, 0, 0, 255 );
};

// Draw 2D button with image / texture
// This function makes own imgui window.
// With last param we may take pointer to that window.
// Example of possible usage: take draw list of that window and draw something after main code of window.
COREPLUGINS_API bool drawImageButton( ImVec2 pos, ImageButtonParams params );

COREPLUGINS_API bool drawTextLabel(
    ImVec2 pos, const std::string& text, ImVec2 alignment = ImVec2( 0.5f, 0.5f ), MR::ViewportId id = {} );

COREPLUGINS_API void drawDashedLine(
    ImDrawList* drawList, const MR::Vector2f& p1, const MR::Vector2f& p2, ImU32 color, float thickness,
    float dashLength, float gapLength );

// hexagon with separate horizontal and vertical radii (vertices on the left and on the right);
// unlike ImDrawList::AddNgon it can be stretched to fit wider text
COREPLUGINS_API void drawHexagon( ImDrawList* drawList, ImVec2 center, ImVec2 radius, ImU32 color, float thickness );

// draws text centered in the current font; vertically it centers the glyphs themselves, not the line box,
// which reserves room for descenders and makes digits look shifted up
COREPLUGINS_API void drawCenteredText( ImDrawList* drawList, ImVec2 center, const char* text, ImU32 color );

COREPLUGINS_API MR::ViewportRectangle viewportRectangle( const MR::Viewport& viewport );

COREPLUGINS_API ImVec2 screenPointToNormalized( const MR::Viewport& viewport, ImVec2 pos );
COREPLUGINS_API ImVec2 normalizedPointToScreen( const MR::Viewport& viewport, ImVec2 pos );

// height of quick access toolbar + offset from ribbon menu
COREPLUGINS_API float getTopToolbarIndentY();

// Return bounding box of object projected to screen coords
COREPLUGINS_API ImGuiBoundigBox
get2DBoundingBoxInScreenCoords( const MR::Viewport& viewport, const MR::Box3f& boundingBox );
COREPLUGINS_API ImGuiBoundigBox get2DBoundingBoxInScreenCoords(
    const MR::Viewport& viewport, const MR::Mesh& mesh, const MR::VertBitSet& region, MR::AffineXf3f worldXf = {} );

// What of @p objects the cursor stands over: the nearest the ray from camera through it meets, in viewport under it
struct MeshUnderCursor
{
    size_t index = 0; // in objects given
    MR::MeshTriPoint point;
};
// None while cursor is over window of ImGui or off viewports, with no mouse or button held (camera turning), or ray
// meets none of visible ones. By ray,
// not render pick: objects drawn over them, see-through ones too, do not hide them
COREPLUGINS_API std::optional<MeshUnderCursor> meshUnderCursor(
    const std::vector<const MR::ObjectMeshHolder*>& objects );

} // namespace HelpersUI::Gui2D
