#include "CrosshairEditor.h"

#include <algorithm>
#include <array>
#include <cfloat>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <future>
#include <utility>
#include <vector>

#include "ext/imgui/imgui_internal.h"
#include "Features/CrosshairOverlay.h"
#include "src/ClipboardPicture.h"
#include "src/CrosshairHistory.h"
#include "src/EditorKeys.h"
#include "src/InputHints.h"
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
    // The first commands are the tools.
    using Tool = EditorKeys::Command;

    // Squares from the middle, as in Drawing.
    struct Cell {
        int x = 0;
        int y = 0;
    };

    constexpr double kPasteMessageSeconds = 2.5;
    // Squares from the middle that are in view up and down at each zoom.
    constexpr std::array kReachInView{Drawing::kReach, 21, 15, 10, 7};
    constexpr int kClosestZoom = static_cast<int>(kReachInView.size()) - 1;
    // A picture gets the whole canvas only where a square is a single pixel; larger squares would make it huge.
    constexpr int kPictureReach = 15;

    struct Editor {
        Tool tool = Tool::Draw;
        int color = 0;
        // Squares, less one.
        int brush = 0;
        int mirror = static_cast<int>(Mirror::Eighths);
        int zoom = 2;
        // How far the middle square is from the middle of the view, in squares.
        ImVec2 pan;
        // Turns of the wheel too small for a step so far.
        float wheel = 0.0f;
        double wheeledAt = -1.0;

        // What the canvas is held with: the left button for the tool, the right one to erase with any tool, the middle
        // one to move the view.
        ImGuiMouseButton button = ImGuiMouseButton_Left;
        Cell start;
        Cell last;

        // Whose drawing is on the canvas; empty until the first one opens.
        std::optional<std::string> champion;
        SharedDrawing shown;

        // How the drawing before the last new one was looked at, for undo to go back to.
        struct View {
            SharedDrawing drawing;
            int zoom = 0;
            ImVec2 pan;
            int mirror = 0;
        };
        View before;
        bool steppedInHistory = false;

        std::future<std::optional<Drawing>> paste;
        double pasteFailedAt = -kPasteMessageSeconds;
    };

    Editor g_editor;

    // ---- Tools -----------------------------------------------------------

    void Paint(Drawing& drawing, const Cell cell, const std::uint8_t square) {
        const int brush = g_editor.brush + 1;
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

    void PaintCircle(Drawing& drawing, const Cell middle, const Cell edge, const std::uint8_t square) {
        const float radius = std::round(std::hypot(static_cast<float>(edge.x - middle.x), static_cast<float>(edge.y - middle.y)));
        const int reach = (std::min)(static_cast<int>(radius), Drawing::kSide);
        for (int y = -reach; y <= reach; ++y) {
            for (int x = -reach; x <= reach; ++x) {
                if (std::fabs(std::hypot(static_cast<float>(x), static_cast<float>(y)) - radius) < 0.5f) Paint(drawing, {middle.x + x, middle.y + y}, square);
            }
        }
    }

    // Recolours a drawn part or fills a closed area. The open space around the drawing stays empty: filled, it would
    // cover the middle of the screen.
    void Fill(Drawing& drawing, const Cell from, const std::uint8_t square) {
        std::vector<Cell> open;
        CrosshairProduct::ForEachMirrored(from.x, from.y, static_cast<Mirror>(g_editor.mirror), [&](const int seedX, const int seedY) {
            const std::uint8_t replaced = drawing.At(seedX, seedY);
            if (replaced == square) return;
            Drawing filled = drawing;
            bool closed = true;
            const auto take = [&](const int x, const int y) {
                closed = closed && Drawing::Contains(x, y);
                if (!Drawing::Contains(x, y) || filled.At(x, y) != replaced) return;
                filled.Set(x, y, square);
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
            if (replaced || closed) drawing = filled;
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

    // What the tool leaves after a drag between two cells. Fill and PickColor act on the click instead.
    void Apply(Drawing& drawing, const Tool tool, const Cell from, const Cell to) {
        const auto square = static_cast<std::uint8_t>(g_editor.color + 1);
        switch (tool) {
            case Tool::Erase:
                PaintLine(drawing, from, to, 0);
                break;
            case Tool::Draw:
            case Tool::Line:
                PaintLine(drawing, from, to, square);
                break;
            case Tool::Box:
                PaintBox(drawing, from, to, square);
                break;
            case Tool::Circle:
                PaintCircle(drawing, from, to, square);
                break;
            case Tool::Move:
                Shift(drawing, from, to);
                break;
            default:
                break;
        }
    }

    // ---- Canvas ----------------------------------------------------------

    // The size of one pixel of the screen.
    float ScreenPixel() {
        return 1.0f / ImGui::GetIO().DisplayFramebufferScale.x;
    }

    float SnapToPixel(const float value) {
        return std::floor(value / ScreenPixel() + 0.01f) * ScreenPixel();
    }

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
        const int brush = g_editor.brush + 1;
        const ImVec2 minimum(middle.x + static_cast<float>(pointer.x - (brush - 1) / 2) * size, middle.y + static_cast<float>(pointer.y - (brush - 1) / 2) * size);
        const ImVec2 maximum(minimum.x + static_cast<float>(brush) * size, minimum.y + static_cast<float>(brush) * size);
        draw->AddRect(ImVec2(minimum.x - 1.0f, minimum.y - 1.0f), ImVec2(maximum.x + 1.0f, maximum.y + 1.0f), ImGui::GetColorU32(IM_COL32(0, 0, 0, 160)));
        draw->AddRect(minimum, maximum, ImGui::GetColorU32(IM_COL32(255, 255, 255, 220)));
    }

    // The wheel zooms over the canvas, unless it is scrolling the page and only passes by.
    void ZoomWithWheel() {
        if (!ImGui::IsItemHovered() || ImGui::GetCurrentContext()->WheelingWindow) return;
        ImGui::SetItemKeyOwner(ImGuiKey_MouseWheelY);
        g_editor.wheel += ImGui::GetIO().MouseWheel;
        if (ImGui::GetIO().MouseWheel != 0.0f) g_editor.wheeledAt = ImGui::GetTime();
        const int steps = static_cast<int>(g_editor.wheel);
        g_editor.wheel -= static_cast<float>(steps);
        g_editor.zoom = std::clamp(g_editor.zoom + steps, 0, kClosestZoom);
    }

    // Follows the pointer while the middle button is held. The canvas always fills the view, so there is nothing to move
    // while all of it is in view.
    void MoveView(const ImVec2 area, const float size, const bool panning) {
        ImVec2& pan = g_editor.pan;
        if (panning) pan += ImGui::GetIO().MouseDelta / size;
        const auto furthest = [&](const float length) { return (std::max)((static_cast<float>(Drawing::kSide) - length / size) * 0.5f, 0.0f); };
        const ImVec2 limit(furthest(area.x), furthest(area.y));
        pan = ImClamp(pan, limit * -1.0f, limit);
    }

    void Canvas(Profile& profile, const ImVec2 area) {
        SharedDrawing& drawing = profile.drawing;
        const ImVec2 corner = ImGui::GetCursorScreenPos();
        ImGui::InvisibleButton("##canvas", area, ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight | ImGuiButtonFlags_MouseButtonMiddle);
        if (ImGui::IsItemActivated()) g_editor.button = ImGui::GetCurrentContext()->ActiveIdMouseButton;
        const bool panning = ImGui::IsItemActive() && g_editor.button == ImGuiMouseButton_Middle;
        const bool drawn = g_editor.button != ImGuiMouseButton_Middle;
        const bool hovered = ImGui::IsItemHovered() && !panning;
        const bool pressed = ImGui::IsItemActivated() && drawn;
        const bool released = ImGui::IsItemDeactivated() && drawn;
        const bool dragging = (ImGui::IsItemActive() && drawn) || released;
        ZoomWithWheel();

        // Squares are whole screen pixels, or their edges would blur.
        const float size = (std::max)(SnapToPixel(area.y / static_cast<float>(kReachInView[g_editor.zoom] * 2 + 1)), ScreenPixel());
        MoveView(area, size, panning);
        const ImVec2 middle(SnapToPixel(corner.x + (area.x - size) * 0.5f + g_editor.pan.x * size), SnapToPixel(corner.y + (area.y - size) * 0.5f + g_editor.pan.y * size));
        const ImVec2 mouse = ImGui::GetIO().MousePos;
        const auto cellAt = [&](const float position, const float origin) { return static_cast<int>(std::floor(std::clamp((position - origin) / size, -2.0f * Drawing::kSide, 2.0f * Drawing::kSide))); };
        const Cell pointer{cellAt(mouse.x, middle.x), cellAt(mouse.y, middle.y)};
        if (pressed) {
            g_editor.start = pointer;
            g_editor.last = pointer;
        }
        const Tool tool = dragging && g_editor.button == ImGuiMouseButton_Right ? Tool::Erase : g_editor.tool;
        const bool freehand = tool == Tool::Draw || tool == Tool::Erase;

        Drawing shown = *drawing;
        bool finished = false;
        if (tool == Tool::Fill) {
            finished = pressed;
            if (pressed) Fill(shown, pointer, static_cast<std::uint8_t>(g_editor.color + 1));
        } else if (tool == Tool::PickColor) {
            const std::uint8_t square = drawing->At(pointer.x, pointer.y);
            if (dragging && square) g_editor.color = square - 1;
            if (released) g_editor.tool = Tool::Draw;
        } else if (dragging || hovered) {
            // The canvas always shows what letting go now would leave.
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
        // Zoomed all the way out, the view shows a little more than there is to draw on.
        draw->AddRectFilled(corner, corner + area, ImGui::GetColorU32(Palette::BoxBg), Metrics::ControlRounding);
        draw->AddRectFilled(minimum, maximum, ImGui::GetColorU32(Palette::Fill), Metrics::ControlRounding);
        draw->PushClipRect(minimum, maximum, true);
        DrawGrid(draw, middle, size, ScreenPixel());
        DrawMirrorLines(draw, middle, size);
        DrawDrawingOutline(draw, middle, size, profile);
        DrawSquares(draw, shown, middle, size);
        if (panning || ((hovered || dragging) && tool == Tool::Move))
            ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeAll);
        else if (hovered || dragging)
            DrawBrush(draw, middle, size, pointer);
        draw->PopClipRect();
    }

    void HintText(const ImVec2 position, const char* text) {
        ImGui::GetWindowDrawList()->AddText(ImVec2(position.x, std::floor(position.y + (InputHints::Height() - ImGui::GetFontSize()) * 0.5f)), ImGui::GetColorU32(Palette::TextMuted), text);
    }

    // What each part of the mouse does on the canvas with the chosen tool. Call right after the canvas.
    void MouseLegend(const ImVec2 position, const float width) {
        using InputHints::MousePart;
        static constexpr std::array<const char*, EditorKeys::kToolCount> tools{"Draw", "Erase", "Draw line", "Draw box", "Draw circle", "Fill", "Pick colour", "Move"};
        struct Hint {
            MousePart part;
            const char* text;
            bool lit;
            bool usable = true;
        };
        const bool held = ImGui::IsItemActive();
        const std::array<Hint, 4> hints{{
            {MousePart::Left, tools[static_cast<std::size_t>(g_editor.tool)], held && g_editor.button == ImGuiMouseButton_Left},
            {MousePart::Right, "Erase", held && g_editor.button == ImGuiMouseButton_Right},
            {MousePart::Wheel, "Zoom", ImGui::GetTime() < g_editor.wheeledAt + 0.2},
            {MousePart::Middle, "Move view", held && g_editor.button == ImGuiMouseButton_Middle, g_editor.zoom > 0},
        }};

        float widestTool = 0.0f;
        for (const char* tool : tools)
            widestTool = (std::max)(widestTool, ImGui::CalcTextSize(tool).x);
        const float font = ImGui::GetFontSize();
        const float iconGap = std::round(font * 0.35f);
        const auto hintWidth = [&](const Hint& hint) { return std::ceil(InputHints::MouseWidth(hint.part) + iconGap + (hint.part == MousePart::Left ? widestTool : ImGui::CalcTextSize(hint.text).x)); };
        float total = 0.0f;
        for (const Hint& hint : hints)
            total += hintWidth(hint);
        const float gap = std::floor((std::min)((width - total) / static_cast<float>(hints.size() - 1), font * 1.3f));

        // The tool's own hint stands at the left. The others end the line, where they hold still whatever its name.
        const float others = total - hintWidth(hints.front()) + gap * static_cast<float>(hints.size() - 2);
        ImVec2 at = position;
        for (const Hint& hint : hints) {
            ImGui::BeginDisabled(!hint.usable);
            InputHints::DrawMouse(ImGui::GetWindowDrawList(), at, hint.part, hint.lit);
            HintText(ImVec2(at.x + InputHints::MouseWidth(hint.part) + iconGap, at.y), hint.text);
            ImGui::EndDisabled();
            at.x = &hint == &hints.front() ? position.x + width - others : at.x + hintWidth(hint) + gap;
        }
    }

    // What Shift does with the chosen tool, where it does anything.
    void ShiftHint(const ImVec2 position) {
        const char* text = g_editor.tool == Tool::Line ? "Keep straight" : (g_editor.tool == Tool::Box ? "Keep square" : nullptr);
        if (!text) return;
        InputHints::DrawKeys(ImGui::GetWindowDrawList(), position, "Shift", ImGui::GetIO().KeyShift);
        HintText(ImVec2(position.x + InputHints::KeysWidth("Shift") + std::round(ImGui::GetFontSize() * 0.4f), position.y), text);
    }

    // ---- The list of tools ------------------------------------------------

    void DrawToolIcon(ImDrawList* draw, const ImVec2 center, const float size, const ImU32 color, const Tool tool) {
        constexpr float thickness = 1.8f;
        const auto at = [&](const float x, const float y) { return ImVec2(center.x + x * size, center.y + y * size); };
        // AddLine shifts its ends by half a pixel, which would set a line off from the shapes around it.
        const auto line = [&](const ImVec2 from, const ImVec2 to, const float width) {
            const ImVec2 ends[]{from, to};
            draw->AddPolyline(ends, IM_ARRAYSIZE(ends), color, 0, width);
        };
        switch (tool) {
            case Tool::Draw:
                draw->AddTriangleFilled(at(-1.0f, 1.0f), at(-0.8f, 0.3f), at(-0.3f, 0.8f), color);
                draw->AddQuadFilled(at(-0.65f, 0.15f), at(0.5f, -1.0f), at(1.0f, -0.5f), at(-0.15f, 0.65f), color);
                break;
            case Tool::Erase:
                draw->AddQuad(at(-1.0f, 0.35f), at(0.25f, -0.9f), at(1.0f, -0.15f), at(-0.25f, 1.1f), color, thickness);
                draw->AddQuadFilled(at(-1.0f, 0.35f), at(-0.4f, -0.25f), at(0.35f, 0.5f), at(-0.25f, 1.1f), color);
                break;
            case Tool::Line:
                line(at(-0.9f, 0.9f), at(0.9f, -0.9f), thickness);
                break;
            case Tool::Box:
                draw->AddRect(at(-0.9f, -0.9f), at(0.9f, 0.9f), color, 1.0f, 0, thickness);
                break;
            case Tool::Circle:
                draw->AddCircle(center, size, color, 28, thickness);
                break;
            case Tool::Fill:
                draw->AddTriangleFilled(at(0.0f, -1.15f), at(0.6f, 0.05f), at(-0.6f, 0.05f), color);
                draw->AddCircleFilled(at(0.0f, 0.35f), size * 0.68f, color, 24);
                break;
            case Tool::PickColor: {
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
            default:
                break;
        }
    }

    void DrawPictureIcon(ImDrawList* draw, const ImVec2 center, const float size, const ImU32 color) {
        const auto at = [&](const float x, const float y) { return ImVec2(center.x + x * size, center.y + y * size); };
        draw->AddRect(at(-1.1f, -0.9f), at(1.1f, 0.9f), color, 2.0f, 0, 1.6f);
        draw->AddTriangleFilled(at(-0.8f, 0.6f), at(-0.1f, -0.25f), at(0.6f, 0.6f), color);
        draw->AddCircleFilled(at(0.5f, -0.35f), size * 0.2f, color, 12);
    }

    struct Entry {
        const char* label;
        // Empty for one without a key.
        const char* keys;
        const char* help = nullptr;
        bool chosen = false;
        bool enabled = true;
    };

    // Middle of a row's icon, and where its name starts, from the row's left edge.
    float IconMiddle() {
        return std::round(ImGui::GetFontSize() * 0.9f);
    }

    float NameStart() {
        return std::round(ImGui::GetFontSize() * 1.9f);
    }

    // One line of the list: an icon, what it does, and the key that does it too. True when clicked.
    template<typename DrawEntryIcon>
    bool ListEntry(const char* strId, const Entry& entry, const ImVec2 size, const DrawEntryIcon& drawIcon) {
        ImGui::BeginDisabled(!entry.enabled);
        const ImVec2 minimum = ImGui::GetCursorScreenPos();
        const ImVec2 maximum(minimum.x + size.x, minimum.y + size.y);
        const bool clicked = ImGui::InvisibleButton(strId, size);
        const bool hovered = ImGui::IsItemHovered();
        if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (entry.help && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) UiWidgets::Tooltip(entry.help);

        ImDrawList* draw = ImGui::GetWindowDrawList();
        if (entry.chosen || hovered) draw->AddRectFilled(minimum, maximum, entry.chosen ? ImGui::GetColorU32(ImGuiCol_Header) : ImGui::GetColorU32(Palette::FillHover), Metrics::ControlRounding);
        const float font = ImGui::GetFontSize();
        const float middle = (minimum.y + maximum.y) * 0.5f;
        drawIcon(draw, ImVec2(minimum.x + IconMiddle(), middle), ImGui::GetColorU32(entry.chosen || hovered ? Palette::Text : Palette::IconIdle));
        draw->AddText(entry.chosen ? OverlayMenuTheme::StrongFont() : ImGui::GetFont(), font, ImVec2(minimum.x + NameStart(), std::floor(middle - font * 0.5f)), ImGui::GetColorU32(Palette::Text), entry.label);
        if (*entry.keys) InputHints::DrawKeys(draw, ImVec2(maximum.x - InputHints::KeysWidth(entry.keys) - 5.0f, std::floor(middle - InputHints::Height() * 0.5f)), entry.keys);
        ImGui::RenderNavCursor(ImRect(minimum, maximum), ImGui::GetItemID());
        ImGui::EndDisabled();
        return clicked;
    }

    void PastePicture(Profile& profile, const bool asked) {
        if (asked && !g_editor.paste.valid()) g_editor.paste = std::async(std::launch::async, CrosshairProduct::ClipboardPicture::Read, profile.drawingScale == 1 ? Drawing::kReach : kPictureReach);
        if (!g_editor.paste.valid() || g_editor.paste.wait_for(std::chrono::seconds(0)) != std::future_status::ready) return;
        if (const auto picture = g_editor.paste.get()) {
            profile.drawing = SharedDrawing(*picture);
            CrosshairEditor::AdaptTo(profile.drawing);
            g_editor.pasteFailedAt = -kPasteMessageSeconds;
        } else {
            g_editor.pasteFailedAt = ImGui::GetTime();
        }
    }

    void ColorEverything(Profile& profile) {
        Drawing colored = *profile.drawing;
        colored.ColorEverything(g_editor.color);
        profile.drawing = SharedDrawing(colored);
    }

    // The keys struck since the last frame.
    class StruckKeys {
    public:
        // One struck during a stroke is left out rather than changing the tool in the middle of it, and so is one
        // struck over a pop-up.
        StruckKeys() : commands(EditorKeys::TakePressed()) {
            if (ImGui::IsAnyItemActive() || ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopup)) commands = 0;
        }

        bool operator()(const EditorKeys::Command command) const {
            return (commands >> static_cast<int>(command) & 1u) != 0;
        }

    private:
        unsigned commands;
    };

    float ToolIconSize() {
        return ImGui::GetFontSize() * 0.4f;
    }

    void Tools(const StruckKeys& keyed, const ImVec2 size) {
        static constexpr std::array<Entry, EditorKeys::kToolCount> tools{{{"Draw", "1"}, {"Erase", "2"}, {"Line", "3"}, {"Box", "4"}, {"Circle", "5", "From its middle."}, {"Fill", "6", "Fills a closed area, or recolours a drawn part."}, {"Pick colour", "7", "Takes the colour of a square you click."}, {"Move", "8", "Moves the whole drawing."}}};
        for (std::size_t index = 0; index < tools.size(); ++index) {
            const auto tool = static_cast<Tool>(index);
            Entry entry = tools[index];
            entry.chosen = g_editor.tool == tool;
            const bool clicked = ListEntry(entry.label, entry, size, [&](ImDrawList* draw, const ImVec2 center, const ImU32 color) { DrawToolIcon(draw, center, ToolIconSize(), color, tool); });
            if (clicked || keyed(tool)) g_editor.tool = tool;
        }
    }

    // How wide the tools draw, as the last row of their list.
    void BrushRow(const ImVec2 size) {
        static constexpr const char* brushes[]{"1", "2", "3", "4", "5"};
        const float font = ImGui::GetFontSize();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float middle = origin.y + size.y * 0.5f;
        ImDrawList* draw = ImGui::GetWindowDrawList();
        const float half = std::round(font * 0.09f * static_cast<float>(g_editor.brush + 1));
        const ImVec2 icon(origin.x + IconMiddle(), std::round(middle));
        draw->AddRectFilled(ImVec2(icon.x - half, icon.y - half), ImVec2(icon.x + half, icon.y + half), ImGui::GetColorU32(Palette::IconIdle), 1.0f);
        draw->AddText(ImVec2(origin.x + NameStart(), std::floor(middle - font * 0.5f)), ImGui::GetColorU32(Palette::Text), "Brush");

        const float left = NameStart() + ImGui::CalcTextSize("Brush").x + std::round(font * 0.6f);
        const float height = (std::min)(size.y - 2.0f, ImGui::GetFrameHeight());
        ImGui::SetCursorScreenPos(ImVec2(origin.x + left, std::floor(middle - height * 0.5f)));
        UiWidgets::Segmented("brush", brushes, IM_ARRAYSIZE(brushes), &g_editor.brush, size.x - left, height);
        ImGui::SetCursorScreenPos(origin);
        ImGui::Dummy(size);
    }

    // Steps back and forth, and what replaces the whole drawing.
    void Changes(CrosshairEditor::Edit& edit, const StruckKeys& keyed, const ImVec2 size, const bool empty) {
        Profile& profile = edit.profile;
        const float glyph = ImGui::GetFontSize() * 1.75f;
        const auto widgetIcon = [&](const UiWidgets::Icon which) { return [=](ImDrawList* draw, const ImVec2 center, const ImU32 color) { UiWidgets::DrawIcon(draw, which, center, glyph, color); }; };
        if (ListEntry("undo", {"Undo", "Ctrl+Z", nullptr, false, CrosshairHistory::CanUndo()}, size, widgetIcon(UiWidgets::Icon::Undo)) || keyed(EditorKeys::Command::Undo)) edit.replacement = CrosshairHistory::Undo();
        if (ListEntry("redo", {"Redo", "Ctrl+Y", nullptr, false, CrosshairHistory::CanRedo()}, size, widgetIcon(UiWidgets::Icon::Redo)) || keyed(EditorKeys::Command::Redo)) edit.replacement = CrosshairHistory::Redo();
        g_editor.steppedInHistory = edit.replacement.has_value();
        const bool failed = ImGui::GetTime() < g_editor.pasteFailedAt + kPasteMessageSeconds;
        const bool paste = ListEntry("paste", {failed ? "None copied" : "Paste picture", "Ctrl+V", "Draws a picture or picture file you copied. It keeps the most detail at 1x size in game."}, size, [&](ImDrawList* draw, const ImVec2 center, const ImU32 color) { DrawPictureIcon(draw, center, ToolIconSize(), color); });
        PastePicture(profile, paste || keyed(EditorKeys::Command::Paste));
        if (ListEntry("clear", {"Clear", "Del", nullptr, false, !empty}, size, widgetIcon(UiWidgets::Icon::Delete)) || (keyed(EditorKeys::Command::Clear) && !empty)) {
            // The colours of a pasted picture go with it, the chosen one stays.
            Drawing cleared;
            g_editor.color = cleared.SquareFor(CrosshairEditor::Color(*profile.drawing)) - 1;
            profile.drawing = SharedDrawing(cleared);
        }
    }

    // ---- Colours ----------------------------------------------------------

    // Changes the chosen colour, and everything drawn in it with it.
    void EditColor(Profile& profile, const ImVec2 size) {
        const float font = ImGui::GetFontSize();
        const ImU32 color = profile.drawing->colors[g_editor.color];
        const auto drawColor = [&](ImDrawList* draw, const ImVec2 center, const ImU32) {
            const float half = std::round(font * 0.45f);
            const ImVec2 middle(std::round(center.x), std::round(center.y));
            const ImVec2 minimum(middle.x - half, middle.y - half);
            const ImVec2 maximum(middle.x + half, middle.y + half);
            ImGui::RenderColorRectWithAlphaCheckerboard(draw, minimum, maximum, ImGui::GetColorU32(color), half, ImVec2(0.0f, 0.0f), 3.0f);
            draw->AddRect(minimum, maximum, ImGui::GetColorU32(Palette::IconIdle), 3.0f);
        };
        if (ListEntry("editColor", {"Edit colour", "", "Everything drawn in this colour changes with it."}, size, drawColor)) ImGui::OpenPopup("##editColor");
        ImGui::SetNextWindowPos(ImVec2(ImGui::GetItemRectMax().x + 6.0f, ImGui::GetItemRectMin().y), ImGuiCond_Appearing, ImVec2(0.0f, 0.5f));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(12.0f, 12.0f));
        // The list packs its rows without spacing.
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10.0f, 8.0f));
        if (ImGui::BeginPopup("##editColor")) {
            // Fully see-through squares would be on the canvas without anyone seeing them.
            constexpr float leastOpacity = 0.05f;
            ImVec4 edited = ImGui::ColorConvertU32ToFloat4(color);
            ImGui::SetNextItemWidth(font * 13.0f);
            if (ImGui::ColorPicker4("##picker", &edited.x, ImGuiColorEditFlags_NoSidePreview | ImGuiColorEditFlags_PickerHueBar | ImGuiColorEditFlags_AlphaBar)) {
                edited.w = (std::max)(edited.w, leastOpacity);
                Drawing recolored = *profile.drawing;
                recolored.ChangeColor(g_editor.color, ImGui::ColorConvertFloat4ToU32(edited));
                profile.drawing = SharedDrawing(recolored);
            }
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar(2);
    }

    constexpr int kSwatchesInRow = 5;
    constexpr int kSwatchRows = (Drawing::kColorCount + kSwatchesInRow - 1) / kSwatchesInRow;
    constexpr float kSwatchGap = 5.0f;

    float SwatchStep() {
        return (CrosshairEditor::ToolsWidth() + kSwatchGap) / static_cast<float>(kSwatchesInRow);
    }

    // With the gap after them.
    float SwatchesHeight() {
        return std::floor(SwatchStep()) * static_cast<float>(kSwatchRows);
    }

    void ColorSwatches(const Drawing& drawing) {
        const float step = SwatchStep();
        const float size = std::floor(step - kSwatchGap);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        for (int index = 0; index < Drawing::kColorCount; ++index) {
            ImGui::PushID(index);
            const ImVec2 minimum(origin.x + std::floor(step * static_cast<float>(index % kSwatchesInRow)), origin.y + std::floor(step) * static_cast<float>(index / kSwatchesInRow));
            const ImVec2 maximum(minimum.x + size, minimum.y + size);
            ImGui::SetCursorScreenPos(minimum);
            const bool clicked = ImGui::InvisibleButton("##swatch", ImVec2(size, size));
            if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
            if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
            if (clicked) {
                g_editor.color = index;
                if (g_editor.tool == Tool::Erase || g_editor.tool == Tool::PickColor) g_editor.tool = Tool::Draw;
            }

            ImDrawList* draw = ImGui::GetWindowDrawList();
            const bool chosen = index == g_editor.color;
            const float inset = chosen ? 4.0f : 0.0f;
            const ImVec2 colorMinimum(minimum.x + inset, minimum.y + inset);
            const ImVec2 colorMaximum(maximum.x - inset, maximum.y - inset);
            const float rounding = Metrics::ControlRounding - 1.0f - inset;
            draw->AddRectFilled(colorMinimum, colorMaximum, ImGui::GetColorU32(drawing.colors[index]), rounding);
            draw->AddRect(colorMinimum, colorMaximum, ImGui::GetColorU32(Palette::Rim), rounding);
            if (chosen) draw->AddRect(ImVec2(minimum.x + 1.0f, minimum.y + 1.0f), ImVec2(maximum.x - 1.0f, maximum.y - 1.0f), ImGui::GetColorU32(ImGuiCol_SliderGrab), Metrics::ControlRounding - 2.0f, 0, 2.0f);
            ImGui::PopID();
        }
        ImGui::SetCursorScreenPos(origin);
        ImGui::Dummy(ImVec2(CrosshairEditor::ToolsWidth(), SwatchesHeight()));
    }

    void ColorRows(Profile& profile, const ImVec2 size, const bool empty) {
        ColorSwatches(*profile.drawing);
        EditColor(profile, size);
        // Its icon is a crosshair in the colour it gives.
        const bool colorAll = ListEntry("colorAll", {"Colour all", "", "Gives the whole crosshair the chosen colour.", false, !empty}, size, [&](ImDrawList* draw, const ImVec2 center, const ImU32) {
            const float reach = std::round(ToolIconSize() * 1.1f);
            const ImVec2 middle(std::round(center.x), std::round(center.y));
            const ImU32 color = ImGui::GetColorU32(profile.drawing->colors[g_editor.color] | IM_COL32_A_MASK);
            draw->AddRectFilled(ImVec2(middle.x - reach, middle.y - 1.5f), ImVec2(middle.x + reach, middle.y + 1.5f), color);
            draw->AddRectFilled(ImVec2(middle.x - 1.5f, middle.y - reach), ImVec2(middle.x + 1.5f, middle.y + reach), color);
        });
        if (colorAll) ColorEverything(profile);
    }

    // ---- The tools beside the canvas -----------------------------------------

    // The brush is a row among the tools, two follow the colours, and four change the whole drawing.
    constexpr int kToolRows = EditorKeys::kToolCount + 1;
    constexpr int kOtherRows = 6;
    constexpr float kLeastDivider = 13.0f;

    float LeastRow() {
        return std::round(ImGui::GetFontSize() * 1.4f);
    }

    float LeastListHeight() {
        return LeastRow() * static_cast<float>(kToolRows + kOtherRows) + SwatchesHeight() + kLeastDivider * 2.0f;
    }

    void ListDivider(const float height) {
        const float width = CrosshairEditor::ToolsWidth();
        const ImVec2 position = ImGui::GetCursorScreenPos();
        const float y = std::floor(position.y + height * 0.5f) + 0.5f;
        ImGui::GetWindowDrawList()->AddLine(ImVec2(position.x, y), ImVec2(position.x + width, y), ImGui::GetColorU32(Palette::Divider));
        ImGui::Dummy(ImVec2(width, height));
    }

    // Everything there is to do to the canvas, each with its key. One list ends where the canvas does.
    void ToolLists(CrosshairEditor::Edit& edit, const ImVec2 position, const CrosshairEditor::Layout& layout) {
        const float most = std::round(ImGui::GetFontSize() * 2.0f);
        const float width = CrosshairEditor::ToolsWidth();
        const float others = SwatchesHeight() + kLeastDivider;
        ImVec2 row(width, 0.0f);
        float divider = kLeastDivider;
        if (layout.twoLists) {
            row.y = std::floor((std::min)({layout.canvas / kToolRows, (layout.canvas - others) / kOtherRows, most}));
        } else {
            row.y = std::floor(std::clamp((layout.canvas - others - kLeastDivider) / (kToolRows + kOtherRows), LeastRow(), most));
            divider = std::floor((layout.canvas - SwatchesHeight() - row.y * (kToolRows + kOtherRows)) * 0.5f);
        }

        const auto& squares = edit.profile.drawing->squares;
        const bool empty = std::all_of(squares.begin(), squares.end(), [](const std::uint8_t square) { return square == 0; });
        const StruckKeys keyed;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(0.0f, 0.0f));
        UiWidgets::BeginRegion(position, width);
        Tools(keyed, row);
        BrushRow(row);
        if (layout.twoLists) {
            UiWidgets::EndRegion();
            UiWidgets::BeginRegion(ImVec2(position.x + width + CrosshairEditor::ToolsGap(), position.y), width);
        } else {
            ListDivider(divider);
        }
        ColorRows(edit.profile, row, empty);
        ListDivider(divider);
        Changes(edit, keyed, row, empty);
        UiWidgets::EndRegion();
        ImGui::PopStyleVar();
    }

    // ---- The line over the canvas ----------------------------------------------

    void DrawPlusOrMinus(ImDrawList* draw, const ImVec2 center, const float size, const ImU32 color, const int plus) {
        const float arm = size * 0.8f;
        draw->AddLine(ImVec2(center.x - arm, center.y), ImVec2(center.x + arm, center.y), color, 1.8f);
        if (plus) draw->AddLine(ImVec2(center.x, center.y - arm), ImVec2(center.x, center.y + arm), color, 1.8f);
    }

    float TitleWidth(const char* text) {
        return std::ceil(OverlayMenuTheme::StrongFont()->CalcTextSizeA(std::round(ImGui::GetFontSize() * 0.86f), FLT_MAX, 0.0f, text).x) + 1.0f;
    }

    // A title on a line as tall as the controls beside it.
    void LineTitle(const char* text, const ImVec2 position) {
        const float top = position.y + std::floor((ImGui::GetFrameHeight() - UiWidgets::TitleLineHeight()) * 0.5f);
        UiWidgets::BeginRegion(ImVec2(position.x, top), TitleWidth(text));
        UiWidgets::TitleLine(text);
        UiWidgets::EndRegion();
    }

    // What holds for the whole canvas, whatever the tool.
    void CanvasLine(const ImVec2 position, const float width) {
        static constexpr UiWidgets::Segment mirrors[]{{"Off", nullptr, true, "Draws only where you do."}, {"2", nullptr, true, "Repeats what you draw left and right."}, {"4", nullptr, true, "Repeats what you draw left, right, up and down."}, {"8", nullptr, true, "Repeats what you draw on every side and across the diagonals."}};
        const float font = ImGui::GetFontSize();
        const float height = ImGui::GetFrameHeight();
        const float gap = std::round(font * 0.4f);
        LineTitle("Mirror", position);
        ImGui::SetCursorScreenPos(ImVec2(position.x + TitleWidth("Mirror") + gap, position.y));
        UiWidgets::Segmented("mirror", mirrors, IM_ARRAYSIZE(mirrors), &g_editor.mirror, std::round(font * 8.8f));

        constexpr float spacing = 4.0f;
        const float buttons = position.x + width - height * 2.0f - spacing;
        LineTitle("Zoom", ImVec2(buttons - gap - TitleWidth("Zoom"), position.y));
        ImGui::SetCursorScreenPos(ImVec2(buttons, position.y));
        ImGui::BeginDisabled(g_editor.zoom == 0);
        if (UiWidgets::ChoiceTile("zoomOut", "Zoom out", false, ImVec2(height, height), DrawPlusOrMinus, 0)) --g_editor.zoom;
        ImGui::EndDisabled();
        ImGui::SameLine(0.0f, spacing);
        ImGui::BeginDisabled(g_editor.zoom == kClosestZoom);
        if (UiWidgets::ChoiceTile("zoomIn", "Zoom in", false, ImVec2(height, height), DrawPlusOrMinus, 1)) ++g_editor.zoom;
        ImGui::EndDisabled();
    }

    // The line over the canvas and the mouse's buttons under it.
    float AroundCanvas() {
        return ImGui::GetFrameHeightWithSpacing() + ImGui::GetStyle().ItemSpacing.y + InputHints::Height();
    }

    float ListsWidth(const bool twoLists) {
        return (CrosshairEditor::ToolsWidth() + CrosshairEditor::ToolsGap()) * (twoLists ? 2.0f : 1.0f);
    }
} // namespace

namespace CrosshairEditor {
    float ToolsWidth() {
        return std::round(ImGui::GetFontSize() * 11.0f);
    }

    float ToolsGap() {
        return UiWidgets::PageGrid().gap;
    }

    Layout Fit(const ImVec2& room) {
        // At least as wide as the lines above and below it need.
        const auto canvas = [&](const bool twoLists) { return std::floor((std::max)((std::min)(room.y - AroundCanvas(), room.x - ListsWidth(twoLists)), ImGui::GetFontSize() * 19.0f)); };
        if (canvas(false) >= LeastListHeight()) return {canvas(false), false};
        return {canvas(true), true};
    }

    ImVec2 Size(const Layout& layout) {
        return ImVec2(ListsWidth(layout.twoLists) + layout.canvas, layout.canvas + AroundCanvas());
    }

    void Render(const std::string& champion, Edit& edit, const Layout& layout) {
        if (g_editor.champion != champion) {
            g_editor.champion = champion;
            AdaptTo(edit.profile.drawing);
        }
        g_editor.shown = edit.profile.drawing;
        if (std::exchange(g_editor.steppedInHistory, false)) {
            if (g_editor.before.drawing == g_editor.shown) {
                g_editor.zoom = g_editor.before.zoom;
                g_editor.pan = g_editor.before.pan;
                g_editor.mirror = g_editor.before.mirror;
            }
            KeepInView(g_editor.shown);
        }
        EditorKeys::Listen(ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput);

        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float canvasLeft = origin.x + ListsWidth(layout.twoLists);
        LineTitle("Tools", origin);
        if (layout.twoLists) LineTitle("Colour", ImVec2(origin.x + ToolsWidth() + ToolsGap(), origin.y));
        CanvasLine(ImVec2(canvasLeft, origin.y), layout.canvas);

        const float top = origin.y + ImGui::GetFrameHeightWithSpacing();
        ToolLists(edit, ImVec2(origin.x, top), layout);
        ImGui::SetCursorScreenPos(ImVec2(canvasLeft, top));
        Canvas(edit.profile, ImVec2(layout.canvas, layout.canvas));
        const float legend = top + layout.canvas + ImGui::GetStyle().ItemSpacing.y;
        MouseLegend(ImVec2(canvasLeft, legend), layout.canvas);
        // Under the other keys.
        ShiftHint(ImVec2(origin.x, legend));
        ImGui::SetCursorScreenPos(origin);
        ImGui::Dummy(Size(layout));
    }

    void AdaptTo(const SharedDrawing& drawing) {
        if (!drawing) return;
        g_editor.before = {g_editor.shown, g_editor.zoom, g_editor.pan, g_editor.mirror};
        g_editor.pan = {};
        const Drawing::Extent reach = drawing->Reach();
        // Some room stays around the drawing to go on in.
        const int wanted = (std::max)(reach.x, reach.y) * 2;
        g_editor.zoom = 0;
        // An empty canvas is no reason to zoom in.
        for (int zoom = 1; zoom <= (wanted > 0 ? kClosestZoom : 2); ++zoom) {
            if (wanted <= kReachInView[zoom]) g_editor.zoom = zoom;
        }
        g_editor.mirror = static_cast<int>(drawing->Symmetry());
        g_editor.color = drawing->MainColorIndex();
    }

    void KeepInView(const SharedDrawing& drawing) {
        const Drawing::Extent reach = drawing->Reach();
        while (g_editor.zoom > 0 && (std::max)(reach.x, reach.y) > kReachInView[g_editor.zoom])
            --g_editor.zoom;
    }

    std::uint32_t Color(const Drawing& drawing) {
        return drawing.colors[g_editor.color];
    }
} // namespace CrosshairEditor
