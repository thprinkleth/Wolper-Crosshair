#pragma once

#include <string>

#include "ext/imgui/imgui.h"

namespace CrosshairProduct {
    struct Profile;
    struct SharedDrawing;
} // namespace CrosshairProduct

namespace CrosshairEditor {
    // The section for the drawn style: the sheet with its tools and colours. The general profile has no `champion`.
    void Render(const std::string& champion, CrosshairProduct::Profile& profile);
    // Call after replacing the edited drawing. Sets the zoom to show all of it, and the mirror to go on as it was
    // drawn.
    void AdaptTo(const CrosshairProduct::SharedDrawing& drawing);
    void DrawPencil(ImDrawList* draw, ImVec2 center, float size, ImU32 color);
} // namespace CrosshairEditor
