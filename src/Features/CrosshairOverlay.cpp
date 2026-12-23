#include "CrosshairOverlay.h"

#include <algorithm>

#include "ext/imgui/imgui.h"
#include "src/Overlay/OverlayMenuTheme.h"
#include "src/Overlay/UiColor.h"
#include "src/Game/GameContext.h"
#include "src/Runtime/ProductExtension.h"
#include "src/CrosshairState.h"

void DrawCrosshair() {
    if (!CrosshairProduct::state.enabled || !GameContext::isInGame.load(std::memory_order_acquire) || CrosshairProduct::state.obscured.load(std::memory_order_acquire) || ProductExtension::IsWorldViewReplaced()) {
        return;
    }

    const ImVec2 display = ImGui::GetIO().DisplaySize;
    ImDrawList* const draw = ImGui::GetBackgroundDrawList();
    const ImVec2 center(display.x * 0.5f, display.y * 0.5f);
    const CrosshairProduct::ActiveRenderState active = CrosshairProduct::ActiveRender();
    if (active.charge.enabled) {
        const CrosshairProduct::ChargeReading charge = CrosshairProduct::ActiveCharge();
        if (charge.style != CrosshairProduct::ChargeStyle::None && charge.progress > 0.0f) {
            DrawChargeIndicator(draw, center, display.y, active.profile, active.charge, charge);
        }
    }
    DrawConfiguredCrosshair(draw, center, active.profile);
}

void DrawCrosshairPreview(const ImVec2& requestedSize, const CrosshairProduct::Profile& profile, const ImTextureID background) {
    const ImVec2 size(requestedSize.x > 0.0f ? requestedSize.x : ImGui::GetContentRegionAvail().x, requestedSize.y);
    ImGui::InvisibleButton("##crosshairPreview", size);

    const ImVec2 minimum = ImGui::GetItemRectMin();
    const ImVec2 maximum = ImGui::GetItemRectMax();
    const ImVec2 center((minimum.x + maximum.x) * 0.5f, (minimum.y + maximum.y) * 0.5f);
    ImDrawList* draw = ImGui::GetWindowDrawList();
    const float alpha = ImGui::GetStyle().Alpha;
    constexpr float rounding = OverlayMenuTheme::Metrics::ControlRounding + 1.0f;
    draw->AddRectFilled(minimum, maximum, UiColor::ScaleAlpha(OverlayMenuTheme::Palette::WindowBg, alpha), rounding);
    if (background) {
        // Crop the 16:9 image around its center so it covers the preview without stretching.
        constexpr float kImageAspect = 16.0f / 9.0f;
        const float boxAspect = (maximum.x - minimum.x) / (std::max)(maximum.y - minimum.y, 1.0f);
        const ImVec2 visible(std::clamp(boxAspect / kImageAspect, 0.0f, 1.0f), std::clamp(kImageAspect / boxAspect, 0.0f, 1.0f));
        const ImVec2 uvMin((1.0f - visible.x) * 0.5f, (1.0f - visible.y) * 0.5f);
        draw->AddImageRounded(ImTextureRef(background), minimum, maximum, uvMin, ImVec2(uvMin.x + visible.x, uvMin.y + visible.y), UiColor::ScaleAlpha(IM_COL32_WHITE, alpha), rounding);
    }
    draw->PushClipRect(minimum, maximum, true);
    DrawConfiguredCrosshair(draw, center, profile);
    draw->PopClipRect();
}
