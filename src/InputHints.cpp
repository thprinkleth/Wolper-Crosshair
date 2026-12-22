#include "InputHints.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <string_view>

#include "src/Overlay/OverlayMenuTheme.h"

namespace {
    namespace Palette = OverlayMenuTheme::Palette;

    constexpr float kCapGap = 3.0f;

    float TextSize() {
        return std::round(ImGui::GetFontSize() * 0.76f);
    }

    float TextWidth(const std::string_view text) {
        return OverlayMenuTheme::StrongFont()->CalcTextSizeA(TextSize(), FLT_MAX, 0.0f, text.data(), text.data() + text.size()).x;
    }

    float CapWidth(const std::string_view key) {
        return (std::max)(InputHints::Height(), std::ceil(TextWidth(key)) + std::round(ImGui::GetFontSize() * 0.65f));
    }

    constexpr float kArrowGap = 3.0f;

    float BodyWidth() {
        return std::round(InputHints::Height() * 0.72f);
    }

    float ArrowWidth() {
        return std::round(InputHints::Height() * 0.36f);
    }

    template<typename Visit>
    void ForEachKey(std::string_view keys, Visit&& visit) {
        while (!keys.empty()) {
            const std::size_t end = (std::min)(keys.find('+'), keys.size());
            visit(keys.substr(0, end));
            keys.remove_prefix((std::min)(end + 1, keys.size()));
        }
    }
} // namespace

namespace InputHints {
    float Height() {
        return std::round(ImGui::GetFontSize() * 1.15f);
    }

    float KeysWidth(const char* keys) {
        float width = -kCapGap;
        ForEachKey(keys, [&](const std::string_view key) { width += CapWidth(key) + kCapGap; });
        return width;
    }

    void DrawKeys(ImDrawList* draw, ImVec2 minimum, const char* keys, const bool lit) {
        constexpr float edge = 2.0f;
        constexpr float rounding = 4.0f;
        const float size = TextSize();
        ForEachKey(keys, [&](const std::string_view key) {
            const ImVec2 maximum(minimum.x + CapWidth(key), minimum.y + Height());
            draw->AddRectFilled(ImVec2(minimum.x, minimum.y + edge), maximum, ImGui::GetColorU32(Palette::KeyEdge), rounding);
            draw->AddRectFilled(minimum, ImVec2(maximum.x, maximum.y - edge), lit ? ImGui::GetColorU32(ImGuiCol_SliderGrab) : ImGui::GetColorU32(Palette::FillHover), rounding);
            const ImVec2 text(std::floor((minimum.x + maximum.x - TextWidth(key)) * 0.5f), std::floor((minimum.y + maximum.y - edge - size) * 0.5f));
            draw->AddText(OverlayMenuTheme::StrongFont(), size, text, ImGui::GetColorU32(lit ? Palette::OnAccent : Palette::Text), key.data(), key.data() + key.size());
            minimum.x = maximum.x + kCapGap;
        });
    }

    float MouseWidth(const MousePart part) {
        return BodyWidth() + (part == MousePart::Wheel ? ArrowWidth() + kArrowGap : 0.0f);
    }

    void DrawMouse(ImDrawList* draw, const ImVec2 minimum, const MousePart part, const bool lit) {
        const ImVec2 maximum(minimum.x + BodyWidth(), minimum.y + Height());
        const float middle = (minimum.x + maximum.x) * 0.5f;
        const float buttons = std::round(minimum.y + Height() * 0.46f);
        const float rounding = BodyWidth() * 0.48f;
        const ImU32 body = ImGui::GetColorU32(Palette::IconIdle);
        const ImU32 filled = lit ? ImGui::GetColorU32(ImGuiCol_SliderGrab) : ImGui::GetColorU32(Palette::Text);
        if (part == MousePart::Left) draw->AddRectFilled(minimum, ImVec2(middle, buttons), filled, rounding, ImDrawFlags_RoundCornersTopLeft);
        if (part == MousePart::Right) draw->AddRectFilled(ImVec2(middle, minimum.y), ImVec2(maximum.x, buttons), filled, rounding, ImDrawFlags_RoundCornersTopRight);
        draw->AddRect(ImVec2(minimum.x + 0.5f, minimum.y + 0.5f), ImVec2(maximum.x - 0.5f, maximum.y - 0.5f), body, rounding, 0, 1.3f);
        if (part == MousePart::Left || part == MousePart::Right) {
            draw->AddRectFilled(ImVec2(minimum.x, buttons - 0.5f), ImVec2(maximum.x, buttons + 0.7f), body);
            return;
        }
        const float half = std::round(Height() * 0.09f) + 0.5f;
        draw->AddRectFilled(ImVec2(middle - half, minimum.y + Height() * 0.17f), ImVec2(middle + half, minimum.y + Height() * 0.53f), filled, half);
        if (part != MousePart::Wheel) return;
        // Arrows up and down beside the mouse tell turning the wheel from pressing it.
        const float left = maximum.x + kArrowGap;
        const float right = left + ArrowWidth();
        const float center = (minimum.y + maximum.y) * 0.5f;
        const float height = ArrowWidth() * 0.6f;
        draw->AddTriangleFilled(ImVec2(left, center - 2.0f), ImVec2((left + right) * 0.5f, center - 2.0f - height), ImVec2(right, center - 2.0f), filled);
        draw->AddTriangleFilled(ImVec2(left, center + 2.0f), ImVec2(right, center + 2.0f), ImVec2((left + right) * 0.5f, center + 2.0f + height), filled);
    }
} // namespace InputHints
