#pragma once

#include <cstdint>

#include "src/Runtime/ProductExtension.h"

namespace CrosshairUi {
    std::uint32_t __cdecl RenderTab(ImGuiContext*, int, ImGuiMemAllocFunc, ImGuiMemFreeFunc, void*);
    void __cdecl RenderOverlay(ImGuiContext*, ImGuiMemAllocFunc, ImGuiMemFreeFunc, void*, bool);
    void __cdecl DrawGlyph(ImDrawList*, ImVec2, float, ImU32);
    // True when the page has the keyboard and nothing is typed or held.
    bool ShortcutPressed(ImGuiKeyChord chord);
} // namespace CrosshairUi
