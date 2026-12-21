#include "CrosshairEditor.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <future>
#include <optional>
#include <vector>

#include "Features/CrosshairOverlay.h"
#include "src/ClipboardPicture.h"
#include "src/CrosshairState.h"
#include "src/CrosshairUi.h"
#include "src/DrawingTemplates.h"
#include "src/Overlay/OverlayMenuTheme.h"
#include "src/Overlay/UiFeedback.h"
#include "src/Overlay/UiWidgets.h"

namespace {
    namespace Metrics = OverlayMenuTheme::Metrics;
    namespace Palette = OverlayMenuTheme::Palette;
    using CrosshairProduct::Drawing;
    using CrosshairProduct::Mirror;
    using CrosshairProduct::Profile;
    using CrosshairProduct::SharedDrawing;

    enum class Tool : int {
        Pencil,
        Eraser,
        Line,
        Box,
        Ring,
        Fill,
        Pick,
        Move,
    };

    // Squares from the middle, as in Drawing.
    struct Cell {
        int x = 0;
        int y = 0;
    };

    constexpr double kPasteMessageSeconds = 2.5;
    // Squares from the middle that are in view up and down at each zoom.
    constexpr std::array<int, 3> kReachInView{Drawing::kReach, 15, 7};

    struct Editor {
        Tool tool = Tool::Pencil;
        int color = 0;
        float brush = 1.0f;
        int mirror = static_cast<int>(Mirror::Eighths);
        int zoom = 1;

        // The stroke in progress. The right mouse button erases with any tool.
        bool erasing = false;
        Cell start;
        Cell last;

        // Whose drawing is on the sheet; empty until the first one opens.
        std::optional<std::string> champion;

        std::future<std::optional<Drawing>> paste;
        double pasteFailedAt = -kPasteMessageSeconds;
    };

    Editor g_editor;

    // ---- Tools -----------------------------------------------------------

    void Paint(Drawing& drawing, const Cell cell, const std::uint8_t square) {
        const int brush = static_cast<int>(std::lround(g_editor.brush));
        for (int y = -(brush - 1) / 2; y <= brush / 2; ++y) {
            for (int x = -(brush - 1) / 2; x <= brush / 2; ++x)
                CrosshairProduct::ForEachMirrored(cell.x + x, cell.y + y, static_cast<Mirror>(g_editor.mirror), [&](const int copyX, const int copyY) { drawing.Set(copyX, copyY, square); });
        }
    }

    void PaintLine(Drawing& drawing, const Cell from, const Cell to, const std::uint8_t square) {
        const int steps = (std::max)(std::abs(to.x - from.x), std::abs(to.y - from.y));
        for (int step = 0; step <= steps; ++step) {
            const float amount = steps > 0 ? static_cast<float>(step) / static_cast<float>(steps) : 0.0f;
            const auto along = [&](const int first, const int last) { return static_cast<int>(std::lround(std::lerp(static_cast<float>(first), static_cast<float>(last), amount))); };
            Paint(drawing, {along(from.x, to.x), along(from.y, to.y)}, square);
        }
    }

    void PaintBox(Drawing& drawing, const Cell from, const Cell to, const std::uint8_t square) {
        PaintLine(drawing, from, {to.x, from.y}, square);
        PaintLine(drawing, {to.x, from.y}, to, square);
        PaintLine(drawing, to, {from.x, to.y}, square);
        PaintLine(drawing, {from.x, to.y}, from, square);
    }

    void PaintRing(Drawing& drawing, const Cell middle, const Cell edge, const std::uint8_t square) {
        const float radius = std::round(std::hypot(static_cast<float>(edge.x - middle.x), static_cast<float>(edge.y - middle.y)));
        const int reach = (std::min)(static_cast<int>(radius), Drawing::kSide);
        for (int y = -reach; y <= reach; ++y) {
            for (int x = -reach; x <= reach; ++x) {
                if (std::fabs(std::hypot(static_cast<float>(x), static_cast<float>(y)) - radius) < 0.5f) Paint(drawing, {middle.x + x, middle.y + y}, square);
            }
        }
    }

    void Fill(Drawing& drawing, const Cell from, const std::uint8_t square) {
        std::vector<Cell> open;
        CrosshairProduct::ForEachMirrored(from.x, from.y, static_cast<Mirror>(g_editor.mirror), [&](const int seedX, const int seedY) {
            const std::uint8_t replaced = drawing.At(seedX, seedY);
            if (replaced == square) return;
            const auto take = [&](const int x, const int y) {
                if (!Drawing::Contains(x, y) || drawing.At(x, y) != replaced) return;
                drawing.Set(x, y, square);
                open.push_back({x, y});
            };
            take(seedX, seedY);
            while (!open.empty()) {
                const Cell cell = open.back();
                open.pop_back();
                take(cell.x - 1, cell.y);
                take(cell.x + 1, cell.y);
                take(cell.x, cell.y - 1);
                take(cell.x, cell.y + 1);
            }
        });
    }

    void Shift(Drawing& drawing, const Cell from, const Cell to) {
        const Drawing before = drawing;
        for (int y = -Drawing::kReach; y <= Drawing::kReach; ++y) {
            for (int x = -Drawing::kReach; x <= Drawing::kReach; ++x)
                drawing.Set(x, y, before.At(x - to.x + from.x, y - to.y + from.y));
        }
    }

    // Where a drag ends while Shift is held: level, upright or diagonal for a line, square for a box.
    Cell Straighten(const Tool tool, const Cell from, const Cell to) {
        const int across = std::abs(to.x - from.x);
        const int along = std::abs(to.y - from.y);
        if (tool == Tool::Line && across > along * 2) return {to.x, from.y};
        if (tool == Tool::Line && along > across * 2) return {from.x, to.y};
        if (tool != Tool::Line && tool != Tool::Box) return to;
        const int side = (std::max)(across, along);
        return {from.x + (to.x < from.x ? -side : side), from.y + (to.y < from.y ? -side : side)};
    }

    // What the tool leaves after a drag between two cells. Fill and Pick act on the click instead.
    void Apply(Drawing& drawing, const Tool tool, const Cell from, const Cell to) {
        const auto square = static_cast<std::uint8_t>(g_editor.color + 1);
        switch (tool) {
            case Tool::Eraser:
                PaintLine(drawing, from, to, 0);
                break;
            case Tool::Pencil:
            case Tool::Line:
                PaintLine(drawing, from, to, square);
                break;
            case Tool::Box:
                PaintBox(drawing, from, to, square);
                break;
            case Tool::Ring:
                PaintRing(drawing, from, to, square);
                break;
            case Tool::Move:
                Shift(drawing, from, to);
                break;
            case Tool::Fill:
            case Tool::Pick:
                break;
        }
    }

    void DrawToolIcon(ImDrawList* draw, const ImVec2 center, const float size, const ImU32 color, const int tool) {
        constexpr float thickness = 1.8f;
        const auto at = [&](const float x, const float y) { return ImVec2(center.x + x * size, center.y + y * size); };
        // AddLine shifts its ends by half a pixel, which would set a line off from the shapes around it.
        const auto line = [&](const ImVec2 from, const ImVec2 to, const float width) {
            const ImVec2 ends[]{from, to};
            draw->AddPolyline(ends, IM_ARRAYSIZE(ends), color, 0, width);
        };
        switch (static_cast<Tool>(tool)) {
            case Tool::Pencil:
                CrosshairEditor::DrawPencil(draw, center, size, color);
                break;
            case Tool::Eraser:
                draw->AddQuad(at(-1.0f, 0.35f), at(0.25f, -0.9f), at(1.0f, -0.15f), at(-0.25f, 1.1f), color, thickness);
                draw->AddQuadFilled(at(-1.0f, 0.35f), at(-0.4f, -0.25f), at(0.35f, 0.5f), at(-0.25f, 1.1f), color);
                break;
            case Tool::Line:
                line(at(-0.9f, 0.9f), at(0.9f, -0.9f), thickness);
                break;
            case Tool::Box:
                draw->AddRect(at(-0.9f, -0.9f), at(0.9f, 0.9f), color, 1.0f, 0, thickness);
                break;
            case Tool::Ring:
                draw->AddCircle(center, size, color, 28, thickness);
                break;
            case Tool::Fill:
                draw->AddTriangleFilled(at(0.0f, -1.15f), at(0.6f, 0.05f), at(-0.6f, 0.05f), color);
                draw->AddCircleFilled(at(0.0f, 0.35f), size * 0.68f, color, 24);
                break;
            case Tool::Pick: {
                // A pipette: a hollow glass tube, a collar and a rubber bulb. Points run along it from the middle to
                // the bulb, and across it.
                const auto on = [&](const float along, const float across) { return at((along + across) * 0.7071f, (across - along) * 0.7071f); };
                const ImVec2 tube[]{on(0.3f, -0.34f), on(-0.9f, -0.34f), on(-1.35f, 0.0f), on(-0.9f, 0.34f), on(0.3f, 0.34f)};
                draw->AddPolyline(tube, IM_ARRAYSIZE(tube), color, 0, 1.5f);
                line(on(0.3f, -0.72f), on(0.3f, 0.72f), thickness);
                draw->AddQuadFilled(on(0.3f, -0.4f), on(0.95f, -0.4f), on(0.95f, 0.4f), on(0.3f, 0.4f), color);
                draw->AddCircleFilled(on(0.95f, 0.0f), size * 0.4f, color, 16);
                break;
            }
            case Tool::Move:
                line(at(-1.1f, 0.0f), at(1.1f, 0.0f), 1.5f);
                line(at(0.0f, -1.1f), at(0.0f, 1.1f), 1.5f);
                for (const ImVec2 way : {ImVec2(0.0f, -1.0f), ImVec2(1.0f, 0.0f), ImVec2(0.0f, 1.0f), ImVec2(-1.0f, 0.0f)}) {
                    const ImVec2 head[]{at(way.x * 0.78f - way.y * 0.4f, way.y * 0.78f + way.x * 0.4f), at(way.x * 1.18f, way.y * 1.18f), at(way.x * 0.78f + way.y * 0.4f, way.y * 0.78f - way.x * 0.4f)};
                    draw->AddPolyline(head, IM_ARRAYSIZE(head), color, 0, 1.5f);
                }
                break;
        }
    }

    // ---- Sheet -----------------------------------------------------------

    // Draws the squares with neighbours of one colour joined; `middle` is the corner of the middle square.
    void DrawSquares(ImDrawList* draw, const Drawing& drawing, const ImVec2 middle, const float size) {
        for (int y = -Drawing::kReach; y <= Drawing::kReach; ++y) {
            for (int x = -Drawing::kReach; x <= Drawing::kReach;) {
                const std::uint8_t square = drawing.At(x, y);
                int end = x + 1;
                while (end <= Drawing::kReach && drawing.At(end, y) == square)
                    ++end;
                if (square) draw->AddRectFilled(ImVec2(middle.x + static_cast<float>(x) * size, middle.y + static_cast<float>(y) * size), ImVec2(middle.x + static_cast<float>(end) * size, middle.y + static_cast<float>(y + 1) * size), ImGui::GetColorU32(drawing.colors[square - 1]));
                x = end;
            }
        }
    }

    void DrawGrid(ImDrawList* draw, const ImVec2 middle, const float size, const float pixel) {
        const float before = static_cast<float>(Drawing::kReach) * size;
        const float after = before + size;
        const ImU32 line = ImGui::GetColorU32(IM_COL32(255, 255, 255, 12));
        for (int index = -Drawing::kReach + 1; index <= Drawing::kReach; ++index) {
            const float offset = static_cast<float>(index) * size;
            draw->AddRectFilled(ImVec2(middle.x + offset, middle.y - before), ImVec2(middle.x + offset + pixel, middle.y + after), line);
            draw->AddRectFilled(ImVec2(middle.x - before, middle.y + offset), ImVec2(middle.x + after, middle.y + offset + pixel), line);
        }
        // The middle row and column show where the crosshair's middle is.
        const ImU32 band = ImGui::GetColorU32(IM_COL32(255, 255, 255, 14));
        draw->AddRectFilled(ImVec2(middle.x, middle.y - before), ImVec2(middle.x + size, middle.y + after), band);
        draw->AddRectFilled(ImVec2(middle.x - before, middle.y), ImVec2(middle.x + after, middle.y + size), band);
    }

    void DrawMirrorLines(ImDrawList* draw, const ImVec2 middle, const float size) {
        const Mirror mirror = static_cast<Mirror>(g_editor.mirror);
        const ImVec2 center(middle.x + size * 0.5f, middle.y + size * 0.5f);
        const float reach = (static_cast<float>(Drawing::kReach) + 0.5f) * size;
        const ImU32 color = ImGui::GetColorU32(ImGuiCol_SliderGrab, 0.45f);
        const auto line = [&](const float x, const float y) { draw->AddLine(ImVec2(center.x - x * reach, center.y - y * reach), ImVec2(center.x + x * reach, center.y + y * reach), color); };
        if (mirror >= Mirror::Sides) line(0.0f, 1.0f);
        if (mirror >= Mirror::Quarters) line(1.0f, 0.0f);
        if (mirror >= Mirror::Eighths) {
            line(1.0f, 1.0f);
            line(1.0f, -1.0f);
        }
    }

    // The squares the brush covers under the pointer.
    void DrawBrush(ImDrawList* draw, const ImVec2 middle, const float size, const Cell pointer) {
        const int brush = static_cast<int>(std::lround(g_editor.brush));
        const ImVec2 minimum(middle.x + static_cast<float>(pointer.x - (brush - 1) / 2) * size, middle.y + static_cast<float>(pointer.y - (brush - 1) / 2) * size);
        const ImVec2 maximum(minimum.x + static_cast<float>(brush) * size, minimum.y + static_cast<float>(brush) * size);
        draw->AddRect(ImVec2(minimum.x - 1.0f, minimum.y - 1.0f), ImVec2(maximum.x + 1.0f, maximum.y + 1.0f), ImGui::GetColorU32(IM_COL32(0, 0, 0, 160)));
        draw->AddRect(minimum, maximum, ImGui::GetColorU32(IM_COL32(255, 255, 255, 220)));
    }

    void SheetArea(SharedDrawing& drawing) {
        // Squares are whole screen pixels, or their edges would blur.
        const float pixel = 1.0f / ImGui::GetIO().DisplayFramebufferScale.x;
        const auto snap = [&](const float value) { return std::floor(value / pixel + 0.01f) * pixel; };
        const float smallest = snap(ImGui::GetFontSize() * 0.4f);
        const float size = smallest * static_cast<float>(1 << g_editor.zoom);
        const ImVec2 area(ImGui::GetContentRegionAvail().x, smallest * static_cast<float>(Drawing::kSide));
        const ImVec2 corner = ImGui::GetCursorScreenPos();
        const ImVec2 middle(snap(corner.x + (area.x - size) * 0.5f), snap(corner.y + (area.y - size) * 0.5f));

        ImGui::InvisibleButton("##sheet", area, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
        const bool hovered = ImGui::IsItemHovered();
        const bool pressed = ImGui::IsItemActivated();
        const bool released = ImGui::IsItemDeactivated();
        const bool dragging = ImGui::IsItemActive() || released;
        // Ctrl and the wheel zoom the sheet instead of scrolling the page.
        if (hovered && ImGui::GetIO().KeyCtrl) {
            ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
            const float wheel = ImGui::GetIO().MouseWheel;
            if (wheel != 0.0f) g_editor.zoom = std::clamp(g_editor.zoom + (wheel > 0.0f ? 1 : -1), 0, static_cast<int>(kReachInView.size()) - 1);
        }

        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const auto cellAt = [&](const float position, const float origin) { return static_cast<int>(std::floor(std::clamp((position - origin) / size, -2.0f * Drawing::kSide, 2.0f * Drawing::kSide))); };
        const Cell pointer{cellAt(mouse.x, middle.x), cellAt(mouse.y, middle.y)};
        if (pressed) {
            g_editor.erasing = ImGui::IsMouseDown(ImGuiMouseButton_Right);
            g_editor.start = pointer;
            g_editor.last = pointer;
        }
        const Tool tool = dragging && g_editor.erasing ? Tool::Eraser : g_editor.tool;
        const bool freehand = tool == Tool::Pencil || tool == Tool::Eraser;

        Drawing shown = *drawing;
        bool finished = false;
        if (tool == Tool::Fill) {
            finished = pressed;
            if (pressed) Fill(shown, pointer, static_cast<std::uint8_t>(g_editor.color + 1));
        } else if (tool == Tool::Pick) {
            const std::uint8_t square = drawing->At(pointer.x, pointer.y);
            if (dragging && square) g_editor.color = square - 1;
            if (released) g_editor.tool = Tool::Pencil;
        } else if (dragging || hovered) {
            // The sheet always shows what letting go now would leave.
            const Cell from = !dragging ? pointer : (freehand ? g_editor.last : g_editor.start);
            Apply(shown, tool, from, ImGui::GetIO().KeyShift ? Straighten(tool, from, pointer) : pointer);
            finished = freehand ? dragging : released;
        }
        if (finished && shown != *drawing) drawing = SharedDrawing(shown);
        g_editor.last = pointer;

        ImDrawList* draw = ImGui::GetWindowDrawList();
        const float before = static_cast<float>(Drawing::kReach) * size;
        const ImVec2 minimum((std::max)(corner.x, middle.x - before), (std::max)(corner.y, middle.y - before));
        const ImVec2 maximum((std::min)(corner.x + area.x, middle.x + before + size), (std::min)(corner.y + area.y, middle.y + before + size));
        draw->AddRectFilled(minimum, maximum, ImGui::GetColorU32(Palette::Fill), Metrics::ControlRounding);
        draw->PushClipRect(minimum, maximum, true);
        DrawGrid(draw, middle, size, pixel);
        DrawMirrorLines(draw, middle, size);
        DrawSquares(draw, shown, middle, size);
        if (tool == Tool::Move) {
            if (hovered || dragging) ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        } else if (hovered || dragging) {
            DrawBrush(draw, middle, size, pointer);
        }
        draw->PopClipRect();
    }

    // ---- Controls --------------------------------------------------------

    constexpr const char* kPasteLabel = "Paste picture";
    constexpr const char* kPasteFailedLabel = "No picture copied";

    // Wide enough for both labels, so the buttons beside it stay put.
    float PasteButtonWidth() {
        return (std::max)(UiWidgets::ButtonWidth(kPasteLabel), UiWidgets::ButtonWidth(kPasteFailedLabel));
    }

    void PasteButton(SharedDrawing& drawing) {
        const bool pasteKey = CrosshairUi::ShortcutPressed(ImGuiMod_Ctrl | ImGuiKey_V);
        const bool failed = ImGui::GetTime() < g_editor.pasteFailedAt + kPasteMessageSeconds;
        const bool pressed = UiWidgets::Button(failed ? kPasteFailedLabel : kPasteLabel, ImVec2(PasteButtonWidth(), 0.0f));
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) UiWidgets::Tooltip("Draws a picture or picture file you copied (Ctrl+V). At 1x zoom it keeps more detail.");
        // At 4x zoom only a few squares are in view, too few for a picture.
        const int reach = kReachInView[(std::min)(g_editor.zoom, 1)];
        if ((pressed || pasteKey) && !g_editor.paste.valid()) g_editor.paste = std::async(std::launch::async, CrosshairProduct::ClipboardPicture::Read, reach);

        if (!g_editor.paste.valid() || g_editor.paste.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        if (const auto picture = g_editor.paste.get()) {
            drawing = SharedDrawing(*picture);
            CrosshairEditor::AdaptTo(drawing);
            g_editor.pasteFailedAt = -kPasteMessageSeconds;
        } else {
            g_editor.pasteFailedAt = ImGui::GetTime();
        }
    }

    void Toolbar(SharedDrawing& drawing) {
        static constexpr std::array names{"Draw", "Erase, also with the right mouse button", "Line, straight while Shift is held", "Box, square while Shift is held", "Circle, from its middle", "Fill", "Pick a colour from the sheet", "Move the whole drawing"};
        constexpr float spacing = 4.0f;
        const float buttonSize = ImGui::GetFrameHeight();
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        for (int index = 0; index < static_cast<int>(names.size()); ++index) {
            if (index > 0) ImGui::SameLine(0.0f, spacing);
            if (UiWidgets::ChoiceTile(names[index], names[index], static_cast<int>(g_editor.tool) == index, ImVec2(buttonSize, buttonSize), DrawToolIcon, index)) g_editor.tool = static_cast<Tool>(index);
        }

        ImGui::SameLine();
        ImGui::SetCursorScreenPos(ImVec2(right - buttonSize - spacing - PasteButtonWidth(), ImGui::GetCursorScreenPos().y));
        PasteButton(drawing);
        ImGui::SameLine(0.0f, spacing);
        if (UiWidgets::IconButton("clear", UiWidgets::Icon::Delete, "Start over with an empty sheet")) {
            drawing = SharedDrawing(Drawing{});
            CrosshairEditor::AdaptTo(drawing);
        }
    }

    void ColorSwatches(const Drawing& drawing) {
        constexpr float spacing = 5.0f;
        const float available = ImGui::GetContentRegionAvail().x;
        const float size = std::floor((std::min)(ImGui::GetFrameHeight(), (available + spacing) / Drawing::kColorCount - spacing));
        for (int index = 0; index < Drawing::kColorCount; ++index) {
            ImGui::PushID(index);
            if (index > 0) ImGui::SameLine(0.0f, spacing);
            const ImVec2 minimum = ImGui::GetCursorScreenPos();
            const ImVec2 maximum(minimum.x + size, minimum.y + size);
            const bool clicked = ImGui::InvisibleButton("##swatch", ImVec2(size, size));
            if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
            if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (clicked) {
                g_editor.color = index;
                if (g_editor.tool == Tool::Eraser || g_editor.tool == Tool::Pick) g_editor.tool = Tool::Pencil;
            }

            ImDrawList* draw = ImGui::GetWindowDrawList();
            const bool chosen = index == g_editor.color;
            const float inset = chosen ? 4.0f : 0.0f;
            const ImVec2 colorMinimum(minimum.x + inset, minimum.y + inset);
            const ImVec2 colorMaximum(maximum.x - inset, maximum.y - inset);
            const float rounding = Metrics::ControlRounding - inset;
            draw->AddRectFilled(colorMinimum, colorMaximum, ImGui::GetColorU32(drawing.colors[index]), rounding);
            draw->AddRect(colorMinimum, colorMaximum, ImGui::GetColorU32(Palette::Rim), rounding);
            if (chosen) draw->AddRect(ImVec2(minimum.x + 1.0f, minimum.y + 1.0f), ImVec2(maximum.x - 1.0f, maximum.y - 1.0f), ImGui::GetColorU32(ImGuiCol_SliderGrab), Metrics::ControlRounding - 1.0f, 0, 2.0f);
            ImGui::PopID();
        }
    }

    void ColorRows(SharedDrawing& drawing) {
        ImVec4 color = ImGui::ColorConvertU32ToFloat4(drawing->colors[g_editor.color]);
        float opacity = color.w * 100.0f;
        const bool colorChanged = UiWidgets::ColorRow("color", "Colour", &color.x, false);
        const bool opacityChanged = UiWidgets::SliderRow("opacity", "Opacity", &opacity, 5.0f, 100.0f, "%.0f%%");
        if (!colorChanged && !opacityChanged) return;
        color.w = opacity * 0.01f;
        Drawing recolored = *drawing;
        recolored.colors[g_editor.color] = ImGui::ColorConvertFloat4ToU32(color);
        drawing = SharedDrawing(recolored);
    }

    void DrawTemplateIcon(ImDrawList* draw, const ImVec2 center, const float size, const ImU32, const int index) {
        DrawDrawingIcon(draw, center, size * 1.5f, CrosshairProduct::DrawingTemplates()[static_cast<std::size_t>(index)].drawing, false);
    }

    void TemplateRow(SharedDrawing& drawing) {
        constexpr float spacing = 6.0f;
        const auto templates = CrosshairProduct::DrawingTemplates();
        const auto count = static_cast<float>(templates.size());
        const float box = std::round(ImGui::GetFrameHeight() * 1.2f);
        UiWidgets::BeginRow("Start from", nullptr, box * count + spacing * (count - 1.0f), box);
        for (std::size_t index = 0; index < templates.size(); ++index) {
            if (index > 0) ImGui::SameLine(0.0f, spacing);
            if (!UiWidgets::ChoiceTile(templates[index].name, templates[index].name, false, ImVec2(box, box), DrawTemplateIcon, static_cast<int>(index))) continue;
            drawing = templates[index].drawing;
            CrosshairEditor::AdaptTo(drawing);
        }
        UiWidgets::EndRow();
    }

    void SizeRows(Profile& profile) {
        static constexpr const char* scales[]{"1x", "2x", "3x", "4x"};
        static_assert(std::size(scales) == Profile::kLargestDrawingScale);
        int scale = profile.drawingScale - 1;
        if (UiWidgets::SegmentedRow("scale", "Size in game", scales, IM_ARRAYSIZE(scales), &scale, "At 1x every square is one pixel of your screen.")) profile.drawingScale = scale + 1;

        static constexpr const char* edges[]{"Smooth", "Sharp"};
        int edge = profile.smoothDrawing ? 0 : 1;
        ImGui::Indent(Metrics::RevealIndent);
        ImGui::BeginDisabled(profile.drawingScale == 1);
        if (UiWidgets::SegmentedRow("edges", "Edges", edges, IM_ARRAYSIZE(edges), &edge, "Smooth rounds off the steps between squares from 2x up.")) profile.smoothDrawing = edge == 0;
        ImGui::EndDisabled();
        ImGui::Unindent(Metrics::RevealIndent);
    }
} // namespace

namespace CrosshairEditor {
    void Render(const std::string& champion, Profile& profile) {
        if (!profile.drawing) return;
        if (g_editor.champion != champion) {
            g_editor.champion = champion;
            AdaptTo(profile.drawing);
        }

        static constexpr const char* mirrors[]{"Off", "2 ways", "4 ways", "8 ways"};
        static constexpr const char* zooms[]{"1x", "2x", "4x"};

        ImGui::PushID("drawing");
        UiWidgets::BeginSection("Drawing");
        TemplateRow(profile.drawing);
        if (!UiWidgets::ReadingForSearch()) {
            UiWidgets::BeginBlock();
            Toolbar(profile.drawing);
            SheetArea(profile.drawing);
            ColorSwatches(*profile.drawing);
            UiWidgets::EndBlock();
        }
        ColorRows(profile.drawing);
        UiWidgets::SliderRow("brush", "Brush size", &g_editor.brush, 1.0f, 5.0f, "%.0f");
        UiWidgets::SegmentedRow("mirror", "Mirror", mirrors, IM_ARRAYSIZE(mirrors), &g_editor.mirror, "Repeats what you draw around the middle.");
        UiWidgets::SegmentedRow("zoom", "Zoom", zooms, IM_ARRAYSIZE(zooms), &g_editor.zoom, "Ctrl and the mouse wheel zoom the sheet too.");
        SizeRows(profile);
        UiWidgets::EndSection();
        ImGui::PopID();
    }

    void AdaptTo(const SharedDrawing& drawing) {
        if (!drawing) return;
        const Drawing::Extent reach = drawing->Reach();
        const int farthest = (std::max)(reach.x, reach.y);
        g_editor.zoom = 0;
        // An empty sheet is no reason to zoom in.
        const int closest = farthest > 0 ? static_cast<int>(kReachInView.size()) - 1 : 1;
        for (int zoom = 1; zoom <= closest; ++zoom) {
            if (farthest <= kReachInView[zoom]) g_editor.zoom = zoom;
        }
        g_editor.mirror = static_cast<int>(drawing->Symmetry());
    }

    void DrawPencil(ImDrawList* draw, const ImVec2 center, const float size, const ImU32 color) {
        const auto at = [&](const float x, const float y) { return ImVec2(center.x + x * size, center.y + y * size); };
        draw->AddTriangleFilled(at(-1.0f, 1.0f), at(-0.8f, 0.3f), at(-0.3f, 0.8f), color);
        draw->AddQuadFilled(at(-0.65f, 0.15f), at(0.5f, -1.0f), at(1.0f, -0.5f), at(-0.15f, 0.65f), color);
    }
} // namespace CrosshairEditor
