#pragma once

#include <cstdint>

#include "src/Runtime/ProductExtension.h"

namespace CrosshairUi {
    std::uint32_t __cdecl RenderTab(ImGuiContext*, int, ImGuiMemAllocFunc, ImGuiMemFreeFunc, void*);
    void __cdecl RenderOverlay(ImGuiContext*, ImGuiMemAllocFunc, ImGuiMemFreeFunc, void*, bool);
    void __cdecl DrawGlyph(ImDrawList*, ImVec2, float, ImU32);
    bool __cdecl HandleWndProc(UINT message, WPARAM wParam, LPARAM lParam);
} // namespace CrosshairUi
