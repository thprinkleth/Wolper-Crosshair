#pragma once

#include <cstdint>
#include <optional>
#include <span>

#include "Drawing.h"

namespace CrosshairProduct {
    struct Profile;

    enum class ShapeKind : int {
        Cross,
        TShape,
        DoubleCross,
        XShape,
        Dot,
        Circle,
        Brackets,
        Corners,
        Arrow,
        Chevron,
    };

    // A plain crosshair by its measures, in squares.
    struct Shape {
        static constexpr int kMostLength = 16;
        static constexpr int kMostGap = 16;
        static constexpr int kMostThickness = 7;
        static constexpr int kMostDot = 9;

        ShapeKind kind = ShapeKind::Cross;
        // Of each line, or the radius of a circle and brackets.
        int length = 4;
        // From the middle to the lines, or half of the opening in a circle and brackets.
        int gap = 2;
        // Odd, or a line would not sit on the middle square.
        int thickness = 1;
        // Width of the centre dot: odd, or 0 for none.
        int dot = 0;
        std::uint32_t color = 0xFFFFFFFFu;
        std::uint32_t dotColor = 0xFFFFFFFFu;
    };

    struct Preset {
        const char* name;
        Shape shape;
    };

    // Screen pixels along each side of a preset's squares, where the player has not chosen a size.
    inline constexpr int kPresetScale = 2;

    std::span<const Preset> Presets();
    Drawing DrawShape(const Shape& shape, const Drawing::Colors& palette = Drawing::kDefaultColors);
    // The shape a drawing is, whoever drew it, or nothing when it is no plain one.
    std::optional<Shape> RecognizeShape(const Drawing& drawing);
    // The shape nearest to a crosshair of one of the older styles, in screen pixels.
    std::optional<Shape> ShapeOfStyle(const Profile& profile, float interfaceScale);

    // The crosshair of a player who has not made one yet.
    Profile DefaultProfile();
} // namespace CrosshairProduct
