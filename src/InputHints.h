#pragma once

#include "ext/imgui/imgui.h"

// Small pictures of keys and of the mouse that say what an action is on. Each lights up while it is held.
namespace InputHints {
    enum class MousePart {
        Left,
        Right,
        // Turning the wheel, and holding it down.
        Wheel,
        Middle,
    };

    float Height();
    // Keys pressed together are joined by a plus: "Ctrl+Z" is two caps side by side.
    float KeysWidth(const char* keys);
    void DrawKeys(ImDrawList* draw, ImVec2 minimum, const char* keys, bool lit = false);
    float MouseWidth(MousePart part);
    void DrawMouse(ImDrawList* draw, ImVec2 minimum, MousePart part, bool lit);
} // namespace InputHints
