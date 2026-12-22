#pragma once

#include "ext/imgui/imgui.h"

namespace CrosshairProduct {
    struct ChargeReading;
    struct ChargeSettings;
    struct Profile;
    struct SharedDrawing;
} // namespace CrosshairProduct

void DrawCrosshair();
void DrawChargeIndicator(ImDrawList* draw, const ImVec2& center, float displayHeight, const CrosshairProduct::Profile& profile, const CrosshairProduct::ChargeSettings& settings, CrosshairProduct::ChargeReading charge);
void DrawConfiguredCrosshair(ImDrawList* draw, const ImVec2& center, const CrosshairProduct::Profile& profile);
// The drawn style's crosshair. Its picture is made when the profile changes and drawn as one image after that.
// Presentation thread.
void DrawDrawing(ImDrawList* draw, const ImVec2& center, const CrosshairProduct::Profile& profile);
// Only the drawn style's outline, enlarged for the canvas: `middle` is the corner of the middle square and `square`
// the size of one. Presentation thread.
void DrawDrawingOutline(ImDrawList* draw, const ImVec2& middle, float square, const CrosshairProduct::Profile& profile);
// Icons stay within `room` of their center.
void DrawDrawingIcon(ImDrawList* draw, const ImVec2& center, float room, const CrosshairProduct::SharedDrawing& drawing, bool smooth);
void DrawCrosshairIcon(ImDrawList* draw, const ImVec2& center, float room, const CrosshairProduct::Profile& profile);
// The crosshair as large as in game, in the middle of a background that is plain without a texture.
void DrawCrosshairPreview(ImDrawList* draw, const ImVec2& minimum, const ImVec2& maximum, const CrosshairProduct::Profile& profile, ImTextureID background);
// A crosshair of one of the older styles as squares that look the same on screen, for the canvas to go on from.
CrosshairProduct::Profile DrawnProfile(const CrosshairProduct::Profile& profile, float interfaceScale);
