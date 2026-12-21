#include "CrosshairOverlay.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

#include "src/CrosshairState.h"

namespace {
    constexpr float kPi = std::numbers::pi_v<float>;

    struct ScopedAntiAliasing {
        ImDrawList& draw;
        ImDrawListFlags previousFlags;

        explicit ScopedAntiAliasing(ImDrawList& target) : draw(target), previousFlags(target.Flags) {
            draw.Flags = (draw.Flags | ImDrawListFlags_AntiAliasedFill | ImDrawListFlags_AntiAliasedLines) & ~ImDrawListFlags_AntiAliasedLinesUseTex;
        }

        ~ScopedAntiAliasing() {
            draw.Flags = previousFlags;
        }
    };

    struct Segment {
        ImVec2 from;
        ImVec2 to;
        float thickness;
        ImVec4 color;
    };

    float Bounded(const float value, const float minimum, const float maximum, const float fallback) {
        return std::isfinite(value) ? std::clamp(value, minimum, maximum) : fallback;
    }

    ImVec4 Color(const std::array<float, 4>& color) {
        return ImVec4(Bounded(color[0], 0.0f, 1.0f, 1.0f), Bounded(color[1], 0.0f, 1.0f, 1.0f), Bounded(color[2], 0.0f, 1.0f, 1.0f), Bounded(color[3], 0.0f, 1.0f, 1.0f));
    }

    // Grow every side, including the ends, so outlines wrap the complete arm.
    void DrawSegment(ImDrawList* draw, const ImVec2& origin, const Segment& segment, const float grow, const ImU32 color) {
        const ImVec2 delta = segment.to - segment.from;
        const float length = std::sqrt(delta.x * delta.x + delta.y * delta.y);
        if (length <= 0.0f) return;

        const ImVec2 along(delta.x / length * grow, delta.y / length * grow);
        const float halfWidth = segment.thickness * 0.5f + grow;
        const ImVec2 across(-delta.y / length * halfWidth, delta.x / length * halfWidth);
        const ImVec2 start = origin + segment.from - along;
        const ImVec2 end = origin + segment.to + along;
        // ImGui requires clockwise winding so the transparent AA fringe faces outward.
        draw->AddQuadFilled(start - across, end - across, end + across, start + across, color);
    }

    void DrawDot(ImDrawList* draw, const ImVec2 origin, const float radius, const bool square, const ImU32 color) {
        if (square) {
            draw->AddQuadFilled(origin + ImVec2(-radius, -radius), origin + ImVec2(radius, -radius), origin + ImVec2(radius, radius), origin + ImVec2(-radius, radius), color);
        } else {
            draw->AddCircleFilled(origin, radius, color, 24);
        }
    }

    // The parts a profile is made of, placed around the middle of the crosshair.
    struct Shapes {
        std::array<Segment, 8> segments;
        int segmentCount = 0;
        bool circle = false;
        float circleRadius = 0.0f;
        float circleThickness = 0.0f;
        ImVec4 circleColor;
        bool dot = false;
        float dotRadius = 0.0f;
        ImVec4 dotColor;
    };

    Shapes BuildShapes(const CrosshairProduct::Profile& profile) {
        using CrosshairProduct::Style;
        const float size = Bounded(profile.size, 1.0f, 30.0f, 7.0f);
        const float gap = Bounded(profile.gap, 0.0f, 20.0f, 3.0f);
        const float thickness = Bounded(profile.thickness, 1.0f, 8.0f, 2.0f);
        const ImVec4 color = Color(profile.color);

        Shapes shapes;
        const auto addSegment = [&](const Segment& segment) { shapes.segments[shapes.segmentCount++] = segment; };
        const auto addArms = [&](const std::array<bool, 4>& arms, const float armSize, const float armGap, const float width, const ImVec4 tint, const float angle) {
            for (int arm = 0; arm < 4; ++arm) {
                if (!arms[arm]) continue;
                const float direction = angle + static_cast<float>(arm) * kPi * 0.5f;
                const ImVec2 unit(std::cos(direction), std::sin(direction));
                addSegment({ImVec2(unit.x * armGap, unit.y * armGap), ImVec2(unit.x * (armGap + armSize), unit.y * (armGap + armSize)), width, tint});
            }
        };

        if (profile.innerLines && profile.style != Style::Dot && profile.style != Style::Circle) {
            if (profile.style == Style::Chevron) {
                constexpr float kDiagonal = 0.70710678f;
                const float inner = gap * kDiagonal;
                const float outer = (gap + size) * kDiagonal;
                addSegment({ImVec2(-inner, inner), ImVec2(-outer, -outer), thickness, color});
                addSegment({ImVec2(inner, inner), ImVec2(outer, -outer), thickness, color});
            } else {
                addArms(profile.arms, size, gap, thickness, color, profile.style == Style::XShape ? kPi * 0.25f : 0.0f);
            }
        }

        if (profile.outer.enabled) {
            const auto& outer = profile.outer;
            addArms(outer.arms, Bounded(outer.size, 1.0f, 30.0f, 4.0f), Bounded(outer.gap, 0.0f, 40.0f, 12.0f), Bounded(outer.thickness, 1.0f, 8.0f, 2.0f), Color(outer.color), 0.0f);
        }

        shapes.circle = profile.innerLines && profile.style == Style::Circle;
        shapes.circleRadius = gap + size;
        shapes.circleThickness = thickness;
        shapes.circleColor = color;
        shapes.dot = profile.centerDot || profile.style == Style::Dot;
        shapes.dotRadius = Bounded(profile.dotSize, 1.0f, 8.0f, 2.0f);
        shapes.dotColor = profile.customDotColor ? Color(profile.dotColor) : color;
        return shapes;
    }

    bool SegmentCovers(const Segment& segment, const ImVec2 point) {
        const ImVec2 delta = segment.to - segment.from;
        const float length = std::sqrt(delta.x * delta.x + delta.y * delta.y);
        if (length <= 0.0f) return false;
        const ImVec2 offset = point - segment.from;
        const float along = (offset.x * delta.x + offset.y * delta.y) / length;
        const float across = (offset.y * delta.x - offset.x * delta.y) / length;
        // Rounding must not give points right on an edge to one side only.
        constexpr float edge = 0.01f;
        return along > -edge && along < length - edge && std::fabs(across) < segment.thickness * 0.5f - edge;
    }
} // namespace

CrosshairProduct::Drawing DrawingFromShapes(const CrosshairProduct::Profile& profile) {
    using CrosshairProduct::Drawing;
    const Shapes shapes = BuildShapes(profile);
    Drawing drawing;
    // Parts land on the sheet in the order they are drawn, so a later one covers an earlier one.
    const auto fill = [&](const ImVec4& color, const auto& covers) {
        std::uint8_t square = 0;
        for (int y = -Drawing::kReach; y <= Drawing::kReach; ++y) {
            for (int x = -Drawing::kReach; x <= Drawing::kReach; ++x) {
                if (!covers(ImVec2(static_cast<float>(x), static_cast<float>(y)))) continue;
                if (!square) square = drawing.SquareFor(ImGui::ColorConvertFloat4ToU32(color));
                drawing.Set(x, y, square);
            }
        }
    };
    for (int index = 0; index < shapes.segmentCount; ++index)
        fill(shapes.segments[index].color, [&](const ImVec2 point) { return SegmentCovers(shapes.segments[index], point); });
    if (shapes.circle) fill(shapes.circleColor, [&](const ImVec2 point) { return std::fabs(std::hypot(point.x, point.y) - shapes.circleRadius) < (std::max)(shapes.circleThickness, 1.0f) * 0.5f; });
    if (shapes.dot) fill(shapes.dotColor, [&](const ImVec2 point) { return (profile.squareDot ? (std::max)(std::fabs(point.x), std::fabs(point.y)) : std::hypot(point.x, point.y)) < shapes.dotRadius; });
    return drawing;
}

void DrawConfiguredCrosshair(ImDrawList* draw, const ImVec2& center, const CrosshairProduct::Profile& profile) {
    if (profile.style == CrosshairProduct::Style::Drawn) {
        DrawDrawing(draw, center, profile);
        return;
    }
    const ScopedAntiAliasing antialiasing(*draw);
    const ImVec2 origin(center.x + 0.5f, center.y + 0.5f);
    const Shapes shapes = BuildShapes(profile);

    // Put every outline down before any fill so it cannot cover a neighboring arm.
    if (profile.outline) {
        const float outlineThickness = Bounded(profile.outlineThickness, 0.5f, 4.0f, 1.0f);
        const ImVec4 outline = Color(profile.outlineColor);
        const int layers = profile.softOutline ? 3 : 1;
        const auto outlineColor = [&](const float alpha) { return ImGui::ColorConvertFloat4ToU32(ImVec4(outline.x, outline.y, outline.z, outline.w * alpha * (profile.softOutline ? 0.3f : 1.0f))); };
        for (int layer = 1; layer <= layers; ++layer) {
            const float grow = outlineThickness * static_cast<float>(layer) / static_cast<float>(layers);
            for (int index = 0; index < shapes.segmentCount; ++index) {
                DrawSegment(draw, origin, shapes.segments[index], grow, outlineColor(shapes.segments[index].color.w));
            }
            if (shapes.circle) draw->AddCircle(origin, shapes.circleRadius, outlineColor(shapes.circleColor.w), 48, shapes.circleThickness + grow * 2.0f);
            if (shapes.dot) DrawDot(draw, origin, shapes.dotRadius + grow, profile.squareDot, outlineColor(shapes.dotColor.w));
        }
    }

    for (int index = 0; index < shapes.segmentCount; ++index) {
        DrawSegment(draw, origin, shapes.segments[index], 0.0f, ImGui::ColorConvertFloat4ToU32(shapes.segments[index].color));
    }
    if (shapes.circle) draw->AddCircle(origin, shapes.circleRadius, ImGui::ColorConvertFloat4ToU32(shapes.circleColor), 48, shapes.circleThickness);
    if (shapes.dot) DrawDot(draw, origin, shapes.dotRadius, profile.squareDot, ImGui::ColorConvertFloat4ToU32(shapes.dotColor));
}

void DrawCrosshairIcon(ImDrawList* draw, const ImVec2& center, const float room, const CrosshairProduct::Profile& profile) {
    if (profile.style == CrosshairProduct::Style::Drawn) {
        DrawDrawingIcon(draw, center, room, profile.drawing, profile.smoothDrawing);
        return;
    }
    const Shapes shapes = BuildShapes(profile);
    float reach = shapes.dot ? shapes.dotRadius : 1.0f;
    if (shapes.circle) reach = (std::max)(reach, shapes.circleRadius + shapes.circleThickness * 0.5f);
    for (int index = 0; index < shapes.segmentCount; ++index)
        reach = (std::max)(reach, std::hypot(shapes.segments[index].to.x, shapes.segments[index].to.y));

    CrosshairProduct::Profile icon = profile;
    const float shrink = (std::min)(room / reach, 1.0f);
    for (float* const length : {&icon.size, &icon.gap, &icon.thickness, &icon.dotSize, &icon.outlineThickness, &icon.outer.size, &icon.outer.gap, &icon.outer.thickness})
        *length *= shrink;
    DrawConfiguredCrosshair(draw, center, icon);
}

void DrawChargeIndicator(ImDrawList* draw, const ImVec2& center, const float displayHeight, const CrosshairProduct::Profile& profile, const CrosshairProduct::ChargeSettings& settings, const CrosshairProduct::ChargeReading charge) {
    if (!draw || !settings.enabled || charge.style == CrosshairProduct::ChargeStyle::None || !std::isfinite(charge.progress) || charge.progress <= 0.0f) return;

    const bool atlas = charge.style == CrosshairProduct::ChargeStyle::Atlas;
    const float stageScale = atlas ? 1.5f : 1.0f;
    const float fadeEnd = atlas ? 0.49f : 0.39f;
    const float t = std::clamp(charge.progress, 0.0f, 1.0f);
    const float baseThickness = Bounded(settings.thickness, 1.0f, 8.0f, 2.0f);

    // Piecewise curve matching the game's 100-frame ShaLinDraw / AtlasDraw morphs (1080p stage).
    float stageRadius = 2.0f;
    float stageThickness = baseThickness;
    float fade = 1.0f;
    if (t <= fadeEnd) {
        const float u = t / fadeEnd;
        stageRadius = std::lerp(30.0f, 18.4f, u);
        fade = u;
    } else if (t <= 0.89f) {
        const float u = (t - fadeEnd) / (0.89f - fadeEnd);
        stageRadius = std::lerp(18.4f, 4.7f, u);
    } else {
        const float u = (t - 0.89f) / 0.11f;
        stageRadius = std::lerp(4.7f, 2.0f, u);
        stageThickness = std::lerp(baseThickness, (std::min)(baseThickness * 2.0f, baseThickness + 2.0f), u);
    }

    ImVec4 tint = Color(profile.color);
    if (settings.customColor) {
        tint = Color(settings.color);
    } else if (profile.style == CrosshairProduct::Style::Drawn && profile.drawing) {
        tint = ImGui::ColorConvertU32ToFloat4(profile.drawing->MainColor());
    }
    tint.w *= fade * (charge.releasing ? 0.75f : 1.0f);
    if (tint.w <= 0.001f) return;

    const float scale = (std::max)(displayHeight / 1080.0f, 0.5f) * stageScale;
    const float radius = stageRadius * scale;
    const float thickness = stageThickness * scale;
    const ImVec2 origin(center.x + 0.5f, center.y + 0.5f);

    const ScopedAntiAliasing antialiasing(*draw);
    if (profile.outline) {
        const float outlineThickness = Bounded(profile.outlineThickness, 0.5f, 4.0f, 1.0f);
        const ImVec4 outline = Color(profile.outlineColor);
        const int layers = profile.softOutline ? 3 : 1;
        const ImU32 outlineColor = ImGui::ColorConvertFloat4ToU32(ImVec4(outline.x, outline.y, outline.z, outline.w * tint.w * (profile.softOutline ? 0.3f : 1.0f)));
        for (int layer = 1; layer <= layers; ++layer) {
            const float grow = outlineThickness * static_cast<float>(layer) / static_cast<float>(layers);
            draw->AddCircle(origin, radius, outlineColor, 48, thickness + grow * 2.0f);
        }
    }
    draw->AddCircle(origin, radius, ImGui::ColorConvertFloat4ToU32(tint), 48, thickness);
}
