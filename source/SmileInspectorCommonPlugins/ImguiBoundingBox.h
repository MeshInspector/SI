#pragma once
struct ImGuiBoundigBox
{
    ImVec2 topRight;
    ImVec2 bottomLeft;

    ImVec2 getBottomRight() const { return { topRight.x, bottomLeft.y }; }
    ImVec2 getTopLeft() const { return { bottomLeft.x, topRight.y }; }
};
