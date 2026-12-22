#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace CrosshairProduct {
    // How strokes repeat around the middle of the sheet. Each choice includes the copies of the one before.
    enum class Mirror : int {
        Off = 0,
        Sides = 1,
        Quarters = 2,
        Eighths = 3,
    };

    // A crosshair drawn square by square. Positions count from the middle square, which sits on the middle of the
    // screen; x grows to the right and y down.
    struct Drawing {
        static constexpr int kReach = 32;
        static constexpr int kSide = kReach * 2 + 1;
        static constexpr int kColorCount = 15;
        using Colors = std::array<std::uint32_t, kColorCount>;

        // Red in the lowest byte and alpha in the highest, like ImU32.
        static const Colors kDefaultColors;

        Colors colors = kDefaultColors;
        // 0 for an empty square, otherwise a colour's index plus one.
        std::array<std::uint8_t, kSide * kSide> squares{};

        static bool Contains(int x, int y);
        // Empty outside the sheet.
        std::uint8_t At(int x, int y) const;
        // Does nothing outside the sheet.
        void Set(int x, int y, std::uint8_t square);

        // How far the drawn squares go from the middle, sideways and up or down.
        struct Extent {
            int x = 0;
            int y = 0;
        };
        Extent Reach() const;
        // The most mirroring that would leave the drawing as it is.
        Mirror Symmetry() const;
        std::array<bool, kColorCount> UsedColors() const;
        // The index of the colour most squares have, counting see-through ones less, or 0 for an empty drawing.
        int MainColorIndex() const;
        // The square for this colour. A new colour takes the place of the last unused one.
        std::uint8_t SquareFor(std::uint32_t color);
        // Both take soft edges along: squares in the same colour with less opacity keep their share of it.
        void ChangeColor(int index, std::uint32_t color);
        void ColorEverything(int index);

        // One text per row, centred on the sheet: '.' for an empty square and the hexadecimal digits 1 to F for the
        // colours. Row count and length are odd.
        static std::optional<Drawing> FromRows(std::span<const std::string_view> rows);
        std::vector<std::string> ToRows() const;

        bool operator==(const Drawing&) const = default;
    };

    // Calls `visit(x, y)` for a square and its mirrored copies. Copies that fall on each other are visited again.
    template<typename Visit>
    void ForEachMirrored(const int x, const int y, const Mirror mirror, Visit&& visit) {
        visit(x, y);
        if (mirror == Mirror::Off) return;
        visit(-x, y);
        if (mirror == Mirror::Sides) return;
        visit(x, -y);
        visit(-x, -y);
        if (mirror == Mirror::Quarters) return;
        visit(y, x);
        visit(-y, x);
        visit(y, -x);
        visit(-y, -x);
    }

    // A drawing that never changes once set, so copying a profile every frame copies only a pointer.
    struct SharedDrawing {
        std::shared_ptr<const Drawing> value;

        SharedDrawing() = default;
        explicit SharedDrawing(const Drawing& drawing) : value(std::make_shared<const Drawing>(drawing)) {}

        explicit operator bool() const {
            return value != nullptr;
        }
        const Drawing& operator*() const {
            return *value;
        }
        const Drawing* operator->() const {
            return value.get();
        }
        bool operator==(const SharedDrawing& other) const {
            return value == other.value || (value && other.value && *value == *other.value);
        }
    };
} // namespace CrosshairProduct
