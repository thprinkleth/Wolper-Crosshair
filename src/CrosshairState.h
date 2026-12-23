#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "Drawing.h"

namespace CrosshairProduct {
    enum class Style : int {
        Cross = 0,
        Dot = 1,
        Circle = 2,
        // Value 3 is reserved for legacy T-shape settings and share codes.
        XShape = 4,
        Chevron = 5,
        Drawn = 6,
    };

    struct OuterLines {
        bool enabled = false;
        float size = 4.0f;
        float gap = 12.0f;
        float thickness = 2.0f;
        // Right, bottom, left, top.
        std::array<bool, 4> arms{true, true, true, true};
        std::array<float, 4> color{1.0f, 1.0f, 1.0f, 1.0f};

        bool operator==(const OuterLines&) const = default;
    };

    struct Profile {
        Style style = Style::Cross;
        float size = 7.0f;
        float gap = 3.0f;
        float thickness = 2.0f;
        bool centerDot = false;
        float dotSize = 2.0f;
        bool outline = true;
        float outlineThickness = 1.0f;
        std::array<float, 4> color{1.0f, 1.0f, 1.0f, 1.0f};
        bool innerLines = true;
        // Right, bottom, left, top, before the X style's 45-degree angle.
        std::array<bool, 4> arms{true, true, true, true};
        OuterLines outer;
        bool squareDot = false;
        bool customDotColor = false;
        std::array<float, 4> dotColor{1.0f, 1.0f, 1.0f, 1.0f};
        bool softOutline = true;
        std::array<float, 4> outlineColor{0.0f, 0.0f, 0.0f, 1.0f};
        // Always set for the drawn style, and kept while another style is chosen.
        SharedDrawing drawing;
        // Screen pixels along each side of a drawn square.
        int drawingScale = 1;
        // Rounds off the steps between squares once they are larger than a pixel.
        bool smoothDrawing = true;

        static constexpr int kLargestDrawingScale = 4;

        bool operator==(const Profile&) const = default;
    };

    enum class ChargeStyle : std::uint8_t {
        None = 0,
        ShaLin = 1,
        Atlas = 2,
    };

    struct ChargeReading {
        ChargeStyle style = ChargeStyle::None;
        float progress = 0.0f;
        bool releasing = false;
    };

    struct ChargeSettings {
        bool enabled = true;
        float thickness = 2.0f;
        bool customColor = false;
        std::array<float, 4> color{1.0f, 1.0f, 1.0f, 1.0f};

        bool operator==(const ChargeSettings&) const = default;
    };

    struct ActiveRenderState {
        Profile profile;
        ChargeSettings charge;
    };

    struct ChampionCrosshair {
        Profile profile;
        // The game's own crosshair stays on for this champion; `profile` is kept for when it no longer does.
        bool useGame = false;

        bool operator==(const ChampionCrosshair&) const = default;
    };

    struct Configuration {
        bool enabled = false;
        ChargeSettings charge;
        Profile general;
        std::map<std::string, ChampionCrosshair, std::less<>> champions;
        // Share codes of the crosshairs the player keeps to choose from.
        std::vector<std::string> saved;
        // Map key shown behind the menu preview; empty for the plain card.
        std::string previewBackground;

        bool operator==(const Configuration&) const = default;
    };

    struct State {
        std::atomic_bool obscured{false};
        // Wolper's crosshair replaces the game's for the champion in play.
        std::atomic_bool enabled{false};
        std::atomic_bool chargeIndicator{true};
        // Packed ChargeReading: low 32 bits are progress float bits, high 32 bits are style | (releasing << 8).
        std::atomic<std::uint64_t> charge{0};
        // Points only to a name in the static ChampionNames table, never an engine object.
        std::atomic<const char*> activeChampion{nullptr};
    };

    extern State state;

    const std::vector<std::string>& Champions();
    Configuration GetConfiguration();
    void SetConfiguration(Configuration configuration);
    void SetActiveChampion(const char* champion);
    Profile ResolveProfile(const Configuration& configuration, std::string_view champion);
    Profile ActiveProfile();
    ActiveRenderState ActiveRender();
    void SetCharge(ChargeReading reading);
    ChargeReading ActiveCharge();
} // namespace CrosshairProduct
