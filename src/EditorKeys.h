#pragma once

#include <windows.h>

// The keys that work the canvas. They are taken from the window's messages rather than from ImGui: that way the game
// does not act on them as well, and Ctrl+V arrives, which the shared window hook otherwise turns into typed text.
namespace EditorKeys {
    // The tools come first, in the order of the number keys.
    enum class Command : int {
        Draw,
        Erase,
        Line,
        Box,
        Circle,
        Fill,
        PickColor,
        Move,
        Undo,
        Redo,
        Paste,
        Clear,
    };

    inline constexpr int kToolCount = static_cast<int>(Command::Move) + 1;
    inline constexpr int kCommandCount = static_cast<int>(Command::Clear) + 1;

    // Call every frame the page is drawn; the keys are the game's again shortly after the last call.
    void Listen(bool listening);
    // Window thread. True for a key of the canvas, which then goes no further.
    bool HandleMessage(UINT message, WPARAM key);
    // The commands whose keys were pressed since the last call, one bit for each.
    unsigned TakePressed();
} // namespace EditorKeys
