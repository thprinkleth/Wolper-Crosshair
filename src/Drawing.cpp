#include "Drawing.h"

#include <algorithm>
#include <cstdlib>

namespace {
    using CrosshairProduct::Drawing;

    constexpr std::uint32_t Rgb(const std::uint32_t red, const std::uint32_t green, const std::uint32_t blue) {
        return red | green << 8 | blue << 16 | 0xFF000000u;
    }

    constexpr std::size_t Index(const int x, const int y) {
        return static_cast<std::size_t>((y + Drawing::kReach) * Drawing::kSide + x + Drawing::kReach);
    }

    constexpr std::string_view kDigits = ".123456789ABCDEF";

    bool FitsSheet(const std::size_t count) {
        return count % 2 == 1 && count <= Drawing::kSide;
    }
} // namespace

namespace CrosshairProduct {
    const Drawing::Colors Drawing::kDefaultColors{
        Rgb(255, 255, 255), Rgb(0, 0, 0), Rgb(150, 150, 158), Rgb(255, 59, 48), Rgb(255, 138, 30), Rgb(255, 214, 10), Rgb(57, 255, 20), Rgb(31, 168, 74), Rgb(0, 255, 255), Rgb(47, 123, 255), Rgb(122, 77, 255), Rgb(255, 43, 214), Rgb(255, 158, 196), Rgb(138, 90, 50), Rgb(255, 217, 168),
    };

    bool Drawing::Contains(const int x, const int y) {
        return std::abs(x) <= kReach && std::abs(y) <= kReach;
    }

    std::uint8_t Drawing::At(const int x, const int y) const {
        return Contains(x, y) ? squares[Index(x, y)] : 0;
    }

    void Drawing::Set(const int x, const int y, const std::uint8_t square) {
        if (Contains(x, y)) squares[Index(x, y)] = square;
    }

    Drawing::Extent Drawing::Reach() const {
        Extent reach;
        for (int y = -kReach; y <= kReach; ++y) {
            for (int x = -kReach; x <= kReach; ++x) {
                if (!At(x, y)) continue;
                reach.x = (std::max)(reach.x, std::abs(x));
                reach.y = (std::max)(reach.y, std::abs(y));
            }
        }
        return reach;
    }

    Mirror Drawing::Symmetry() const {
        for (const Mirror mirror : {Mirror::Eighths, Mirror::Quarters, Mirror::Sides}) {
            bool mirrored = true;
            for (int y = -kReach; y <= kReach; ++y) {
                for (int x = -kReach; x <= kReach; ++x)
                    ForEachMirrored(x, y, mirror, [&](const int copyX, const int copyY) { mirrored = mirrored && At(copyX, copyY) == At(x, y); });
            }
            if (mirrored) return mirror;
        }
        return Mirror::Off;
    }

    std::array<bool, Drawing::kColorCount> Drawing::UsedColors() const {
        std::array<bool, kColorCount> used{};
        for (const std::uint8_t square : squares) {
            if (square) used[square - 1] = true;
        }
        return used;
    }

    std::uint32_t Drawing::MainColor() const {
        std::array<int, kColorCount + 1> counts{};
        for (const std::uint8_t square : squares)
            ++counts[square];
        const auto most = std::max_element(counts.begin() + 1, counts.end());
        return *most > 0 ? colors[static_cast<std::size_t>(most - counts.begin() - 1)] : Rgb(255, 255, 255);
    }

    std::uint8_t Drawing::SquareFor(const std::uint32_t color) {
        const auto found = std::find(colors.begin(), colors.end(), color);
        if (found != colors.end()) return static_cast<std::uint8_t>(found - colors.begin() + 1);
        const auto used = UsedColors();
        for (int index = kColorCount - 1; index >= 0; --index) {
            if (used[index]) continue;
            colors[index] = color;
            return static_cast<std::uint8_t>(index + 1);
        }
        return 1;
    }

    std::optional<Drawing> Drawing::FromRows(const std::span<const std::string_view> rows) {
        if (!FitsSheet(rows.size()) || !FitsSheet(rows.front().size())) return std::nullopt;
        const int reachX = static_cast<int>(rows.front().size() / 2);
        const int reachY = static_cast<int>(rows.size() / 2);
        Drawing drawing;
        for (int y = -reachY; y <= reachY; ++y) {
            const std::string_view row = rows[static_cast<std::size_t>(y + reachY)];
            if (row.size() != rows.front().size()) return std::nullopt;
            for (int x = -reachX; x <= reachX; ++x) {
                const std::size_t digit = kDigits.find(row[static_cast<std::size_t>(x + reachX)]);
                if (digit == std::string_view::npos) return std::nullopt;
                drawing.Set(x, y, static_cast<std::uint8_t>(digit));
            }
        }
        return drawing;
    }

    std::vector<std::string> Drawing::ToRows() const {
        const Extent reach = Reach();
        std::vector<std::string> rows;
        for (int y = -reach.y; y <= reach.y; ++y) {
            std::string& row = rows.emplace_back();
            for (int x = -reach.x; x <= reach.x; ++x)
                row += kDigits[At(x, y)];
        }
        return rows;
    }
} // namespace CrosshairProduct
