#pragma once

#include <optional>
#include <string>

#include "ext/imgui/imgui.h"
#include "CrosshairState.h"

// The canvas: the crosshair in squares, with its tools, colours and keys. Presentation thread.
namespace CrosshairEditor {
    // One frame's changes to a crosshair.
    struct Edit {
        // In squares, whatever style the crosshair is stored in. Change it in place.
        CrosshairProduct::Profile profile;
        // Another crosshair to put in its place once the page is drawn.
        std::optional<CrosshairProduct::Profile> replacement;
    };

    struct Layout {
        // The side of the square the canvas is.
        float canvas = 0.0f;
        // For the tools beside it, where one list would be taller than the canvas.
        bool twoLists = false;
    };
    // The largest canvas that fits into `room` with its tools and titles.
    Layout Fit(const ImVec2& room);
    ImVec2 Size(const Layout& layout);
    // Of one list of tools.
    float ToolsWidth();
    float ToolsGap();

    // The general profile has no `champion`.
    void Render(const std::string& champion, Edit& edit, const Layout& layout);
    // Call after putting another drawing on the canvas. Sets the zoom to show all of it, and the mirror and colour to
    // go on as it was drawn.
    void AdaptTo(const CrosshairProduct::SharedDrawing& drawing);
    // Zooms out when a drawing has outgrown the view.
    void KeepInView(const CrosshairProduct::SharedDrawing& drawing);
    // The colour to draw with.
    std::uint32_t Color(const CrosshairProduct::Drawing& drawing);
} // namespace CrosshairEditor
