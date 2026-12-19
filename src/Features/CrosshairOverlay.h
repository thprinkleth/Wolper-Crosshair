#pragma once

#include "ext/imgui/imgui.h"

namespace CrosshairProduct {
    struct ChargeReading;
    struct ChargeSettings;
    struct Profile;
} // namespace CrosshairProduct

void DrawCrosshair();
void DrawChargeIndicator(ImDrawList* draw, const ImVec2& center, float displayHeight, const CrosshairProduct::Profile& profile, const CrosshairProduct::ChargeSettings& settings, CrosshairProduct::ChargeReading charge);
void DrawConfiguredCrosshair(ImDrawList* draw, const ImVec2& center, const CrosshairProduct::Profile& profile);
void DrawCrosshairPreview(const ImVec2& size, const CrosshairProduct::Profile& profile, ImTextureID background = ImTextureID{});
