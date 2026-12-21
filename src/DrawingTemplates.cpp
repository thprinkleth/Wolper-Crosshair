#include "DrawingTemplates.h"

#include <array>
#include <string_view>

// All in the first colour, so changing that one recolours the whole crosshair.
namespace {
    using CrosshairProduct::Drawing;
    using CrosshairProduct::SharedDrawing;

    // clang-format off
    constexpr std::array<std::string_view, 17> kCross{
        "........1........",
        "........1........",
        "........1........",
        "........1........",
        "........1........",
        ".................",
        ".................",
        ".................",
        "11111...1...11111",
        ".................",
        ".................",
        ".................",
        "........1........",
        "........1........",
        "........1........",
        "........1........",
        "........1........",
    };

    constexpr std::array<std::string_view, 17> kTShape{
        ".................",
        ".................",
        ".................",
        ".................",
        ".................",
        ".................",
        ".................",
        ".................",
        "11111...1...11111",
        ".................",
        ".................",
        ".................",
        "........1........",
        "........1........",
        "........1........",
        "........1........",
        "........1........",
    };

    constexpr std::array<std::string_view, 13> kCorners{
        "1111.....1111",
        "1...........1",
        "1...........1",
        "1...........1",
        ".............",
        ".............",
        "......1......",
        ".............",
        ".............",
        "1...........1",
        "1...........1",
        "1...........1",
        "1111.....1111",
    };

    constexpr std::array<std::string_view, 11> kBrackets{
        "..11.......11..",
        ".1...........1.",
        ".1...........1.",
        "1.............1",
        "1.............1",
        "1......1......1",
        "1.............1",
        "1.............1",
        ".1...........1.",
        ".1...........1.",
        "..11.......11..",
    };

    constexpr std::array<std::string_view, 13> kRing{
        "....11111....",
        "..11.....11..",
        ".1.........1.",
        ".1.........1.",
        "1...........1",
        "1...........1",
        "1.....1.....1",
        "1...........1",
        "1...........1",
        ".1.........1.",
        ".1.........1.",
        "..11.....11..",
        "....11111....",
    };

    constexpr std::array<std::string_view, 13> kArrow{
        ".............",
        ".............",
        ".............",
        ".............",
        ".............",
        ".............",
        "......1......",
        ".....111.....",
        "....11.11....",
        "...11...11...",
        "..11.....11..",
        ".11.......11.",
        "11.........11",
    };
    // clang-format on

    SharedDrawing FromRows(const std::span<const std::string_view> rows) {
        return SharedDrawing(Drawing::FromRows(rows).value());
    }
} // namespace

namespace CrosshairProduct {
    std::span<const DrawingTemplate> DrawingTemplates() {
        static const std::array<DrawingTemplate, 6> templates{{
            {"Cross", FromRows(kCross)},
            {"T", FromRows(kTShape)},
            {"Corners", FromRows(kCorners)},
            {"Brackets", FromRows(kBrackets)},
            {"Ring", FromRows(kRing)},
            {"Arrow", FromRows(kArrow)},
        }};
        return templates;
    }
} // namespace CrosshairProduct
