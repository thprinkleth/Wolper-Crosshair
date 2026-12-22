#include "Presets.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <numbers>

#include "ext/imgui/imgui.h"
#include "CrosshairState.h"

namespace {
    using CrosshairProduct::Drawing;
    using CrosshairProduct::Preset;
    using CrosshairProduct::Profile;
    using CrosshairProduct::Shape;
    using CrosshairProduct::ShapeKind;
    using CrosshairProduct::Style;

    constexpr std::array<Preset, 10> kPresets{{
        {"Cross", {ShapeKind::Cross, 4, 2, 1, 0}},
        {"T", {ShapeKind::TShape, 4, 2, 1, 0}},
        {"Double cross", {ShapeKind::DoubleCross, 3, 2, 1, 0}},
        {"X", {ShapeKind::XShape, 3, 2, 1, 0}},
        {"Dot", {ShapeKind::Dot, 4, 2, 1, 3}},
        {"Circle", {ShapeKind::Circle, 6, 0, 1, 1}},
        {"Brackets", {ShapeKind::Brackets, 6, 3, 1, 1}},
        {"Corners", {ShapeKind::Corners, 3, 2, 1, 1}},
        {"Arrow", {ShapeKind::Arrow, 5, 0, 1, 0}},
        {"Chevron", {ShapeKind::Chevron, 5, 0, 1, 0}},
    }};

    constexpr std::array kDotWidths{0, 1, 3, 5, 7, 9};
    static_assert(kDotWidths.back() == Shape::kMostDot);

    bool LinesCover(const Shape& shape, const int x, const int y) {
        const int across = std::abs(x);
        const int along = std::abs(y);
        const int nearer = (std::min)(across, along);
        const int farther = (std::max)(across, along);
        const int half = shape.thickness / 2;
        const int end = shape.gap + shape.length;
        const auto onArm = [&] { return nearer <= half && farther >= shape.gap && farther < end; };
        const auto onRing = [&] {
            const int inner = shape.length * 2 - shape.thickness;
            const int outer = shape.length * 2 + shape.thickness;
            const int distance = (x * x + y * y) * 4;
            return distance < outer * outer && (inner < 0 || distance > inner * inner);
        };
        // A band below the slope, a square higher than its thickness so that thin diagonals hold together.
        const auto onSlope = [&](const int down) { return down >= shape.gap + across && down <= shape.gap + across + shape.thickness && across < shape.length; };
        switch (shape.kind) {
            case ShapeKind::Cross:
                return onArm();
            case ShapeKind::TShape:
                return onArm() && !(y < 0 && along > across);
            case ShapeKind::DoubleCross: {
                const int second = end + (std::max)(shape.gap, 2);
                return onArm() || (nearer <= half && farther >= second && farther < second + (shape.length + 1) / 2);
            }
            case ShapeKind::XShape:
                return farther - nearer <= half && across + along >= shape.gap * 2 && across + along <= (end - 1) * 2;
            case ShapeKind::Dot:
                return false;
            case ShapeKind::Circle:
                return onRing() && nearer >= shape.gap;
            case ShapeKind::Brackets:
                return onRing() && across >= shape.gap;
            case ShapeKind::Corners:
                return std::abs(farther - (end - 1)) <= half && nearer >= shape.gap;
            case ShapeKind::Arrow:
                return onSlope(y);
            case ShapeKind::Chevron:
                return onSlope(-y);
        }
        return false;
    }

    // Round from a width of 5 on.
    bool DotCovers(const Shape& shape, const int x, const int y) {
        const int reach = shape.dot * 5 + 1;
        return shape.dot > 0 && (x * x + y * y) * 100 < reach * reach;
    }

    bool Matches(const Drawing& drawing, const Shape& shape, const std::uint8_t line, const std::uint8_t dot) {
        const auto matches = [&](const int x, const int y) { return drawing.At(x, y) == (DotCovers(shape, x, y) ? dot : (LinesCover(shape, x, y) ? line : 0)); };
        // Shapes differ most along the middle row, the middle column and the diagonals.
        for (int step = 0; step <= Drawing::kReach; ++step) {
            if (!matches(step, 0) || !matches(0, step) || !matches(0, -step) || !matches(step, step) || !matches(step, -step)) return false;
        }
        for (int y = -Drawing::kReach; y <= Drawing::kReach; ++y) {
            for (int x = -Drawing::kReach; x <= Drawing::kReach; ++x) {
                if (!matches(x, y)) return false;
            }
        }
        return true;
    }

    int OddWidth(const float width, const int most) {
        return std::clamp(static_cast<int>(std::lround((width - 1.0f) * 0.5f)) * 2 + 1, 1, most);
    }
} // namespace

namespace CrosshairProduct {
    std::span<const Preset> Presets() {
        return kPresets;
    }

    Drawing DrawShape(const Shape& shape, const Drawing::Colors& palette) {
        Drawing drawing;
        drawing.colors = palette;
        const auto fill = [&](const std::uint32_t color, const auto& covers) {
            const std::uint8_t square = drawing.SquareFor(color);
            for (int y = -Drawing::kReach; y <= Drawing::kReach; ++y) {
                for (int x = -Drawing::kReach; x <= Drawing::kReach; ++x) {
                    if (covers(shape, x, y)) drawing.Set(x, y, square);
                }
            }
        };
        if (shape.kind != ShapeKind::Dot) fill(shape.color, LinesCover);
        if (shape.dot > 0) fill(shape.dotColor, DotCovers);
        return drawing;
    }

    std::optional<Shape> RecognizeShape(const Drawing& drawing) {
        const auto used = drawing.UsedColors();
        const auto colorCount = std::count(used.begin(), used.end(), true);
        if (colorCount < 1 || colorCount > 2) return std::nullopt;
        const std::uint8_t middle = drawing.At(0, 0);

        const auto find = [&](const ShapeKind kind, const int length, const int gap, const int thickness) -> std::optional<Shape> {
            for (const int dot : kDotWidths) {
                if (dot > 0 ? !middle : (colorCount == 2 || kind == ShapeKind::Dot)) continue;
                std::uint8_t line = dot > 0 ? middle : 0;
                for (std::size_t index = 0; index < used.size(); ++index) {
                    if (used[index] && (colorCount == 1 || index + 1 != middle)) line = static_cast<std::uint8_t>(index + 1);
                }
                Shape shape{kind, length, gap, thickness, dot, drawing.colors[line - 1], drawing.colors[(dot > 0 ? middle : line) - 1]};
                if (Matches(drawing, shape, line, middle)) return shape;
            }
            return std::nullopt;
        };
        const Shape defaults;
        if (const auto dot = find(ShapeKind::Dot, defaults.length, defaults.gap, defaults.thickness)) return dot;
        for (const Preset& preset : kPresets) {
            if (preset.shape.kind == ShapeKind::Dot) continue;
            for (int thickness = 1; thickness <= Shape::kMostThickness; thickness += 2) {
                for (int gap = 0; gap <= Shape::kMostGap; ++gap) {
                    for (int length = 1; length <= Shape::kMostLength; ++length) {
                        if (const auto shape = find(preset.shape.kind, length, gap, thickness)) return shape;
                    }
                }
            }
        }
        return std::nullopt;
    }

    std::optional<Shape> ShapeOfStyle(const Profile& profile, const float interfaceScale) {
        constexpr std::array all{true, true, true, true};
        constexpr std::array withoutTop{true, true, true, false};
        // The slanted styles measure along their lines, squares count along the axes.
        constexpr float diagonal = std::numbers::sqrt2_v<float>;
        const bool slanted = profile.style == Style::XShape || profile.style == Style::Chevron;
        const float along = slanted ? interfaceScale / diagonal : interfaceScale;
        const auto squares = [](const float length, const int least, const int most) { return std::clamp(static_cast<int>(std::lround(length)), least, most); };

        Shape shape;
        shape.length = squares(profile.size * along, 1, Shape::kMostLength);
        shape.gap = squares(profile.gap * along, 0, Shape::kMostGap);
        shape.thickness = OddWidth(profile.thickness * interfaceScale * (slanted ? diagonal : 1.0f), Shape::kMostThickness);
        shape.color = ImGui::ColorConvertFloat4ToU32(ImVec4(profile.color[0], profile.color[1], profile.color[2], profile.color[3]));
        shape.dotColor = profile.customDotColor ? ImGui::ColorConvertFloat4ToU32(ImVec4(profile.dotColor[0], profile.dotColor[1], profile.dotColor[2], profile.dotColor[3])) : shape.color;
        if (profile.centerDot || profile.style == Style::Dot) shape.dot = OddWidth(profile.dotSize * 2.0f * interfaceScale, Shape::kMostDot);

        if (profile.outer.enabled && (profile.style != Style::Cross || profile.outer.arms != all)) return std::nullopt;
        if (profile.style == Style::Dot || !profile.innerLines) {
            shape.kind = ShapeKind::Dot;
            return shape.dot > 0 && !profile.outer.enabled ? std::optional(shape) : std::nullopt;
        }
        switch (profile.style) {
            case Style::Cross:
                shape.kind = profile.outer.enabled ? ShapeKind::DoubleCross : (profile.arms == withoutTop ? ShapeKind::TShape : ShapeKind::Cross);
                return profile.arms == all || shape.kind == ShapeKind::TShape ? std::optional(shape) : std::nullopt;
            case Style::XShape:
                shape.kind = ShapeKind::XShape;
                return profile.arms == all ? std::optional(shape) : std::nullopt;
            case Style::Circle:
                shape.kind = ShapeKind::Circle;
                shape.length = squares((profile.size + profile.gap) * interfaceScale, 1, Shape::kMostLength);
                shape.gap = 0;
                return shape;
            case Style::Chevron:
                shape.kind = ShapeKind::Chevron;
                return shape;
            default:
                return std::nullopt;
        }
    }

    Profile DefaultProfile() {
        Profile profile;
        profile.style = Style::Drawn;
        profile.drawing = SharedDrawing(DrawShape(kPresets.front().shape));
        profile.drawingScale = kPresetScale;
        return profile;
    }
} // namespace CrosshairProduct
