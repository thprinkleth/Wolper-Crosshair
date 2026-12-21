#pragma once

#include "ext/imgui/imgui.h"

namespace CrosshairProduct {
    struct ChargeReading;
    struct ChargeSettings;
    struct Drawing;
    struct Profile;
    struct SharedDrawing;
} // namespace CrosshairProduct

void DrawCrosshair();
void DrawChargeIndicator(ImDrawList* draw, const ImVec2& center, float displayHeight, const CrosshairProduct::Profile& profile, const CrosshairProduct::ChargeSettings& settings, CrosshairProduct::ChargeReading charge);
void DrawConfiguredCrosshair(ImDrawList* draw, const ImVec2& center, const CrosshairProduct::Profile& profile);
// The drawn style's crosshair. Its picture is made when the profile changes and drawn as one image after that.
// Presentation thread.
void DrawDrawing(ImDrawList* draw, const ImVec2& center, const CrosshairProduct::Profile& profile);
// Icons stay within `room` of their center.
void DrawDrawingIcon(ImDrawList* draw, const ImVec2& center, float room, const CrosshairProduct::SharedDrawing& drawing, bool smooth);
void DrawCrosshairIcon(ImDrawList* draw, const ImVec2& center, float room, const CrosshairProduct::Profile& profile);
void DrawCrosshairPreview(const ImVec2& size, const CrosshairProduct::Profile& profile, ImTextureID background = ImTextureID{});
// The profile's lines, circle and dot as a drawing to go on from.
CrosshairProduct::Drawing DrawingFromShapes(const CrosshairProduct::Profile& profile);
