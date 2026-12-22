#include "CrosshairUi.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "ext/imgui/imgui_internal.h"
#include "Features/CrosshairOverlay.h"
#include "src/CrosshairBackgrounds.h"
#include "src/CrosshairEditor.h"
#include "src/CrosshairHistory.h"
#include "src/CrosshairState.h"
#include "src/CrosshairShareCode.h"
#include "src/EditorKeys.h"
#include "src/Overlay/ChampionPortraits.h"
#include "src/Overlay/OverlayMenuTheme.h"
#include "src/Overlay/UiFeedback.h"
#include "src/Overlay/UiWidgets.h"
#include "src/Presets.h"
#include "src/Runtime/ProductUiSupport.h"

namespace {
    namespace Metrics = OverlayMenuTheme::Metrics;
    namespace Palette = OverlayMenuTheme::Palette;
    using CrosshairEditor::Edit;
    using CrosshairProduct::Profile;
    using CrosshairProduct::Shape;
    using CrosshairProduct::ShapeKind;

    constexpr float kListIconSize = 24.0f;
    constexpr float kTileSpacing = 6.0f;

    std::string g_selectedChampion;
    char g_championSearch[64]{};

    constexpr int kMostSaved = 23;

    struct SavedCrosshair {
        std::string code;
        // Empty when a newer version wrote the code.
        std::optional<Profile> profile;
    };

    // The saved codes, read once.
    std::vector<SavedCrosshair> g_saved;

    // ---- Champions --------------------------------------------------------

    const char* ProfileName(const std::string& champion) {
        return champion.empty() ? "Default" : champion.c_str();
    }

    // Champion portrait, or the crosshair glyph for the general profile.
    void DrawProfileIcon(ImDrawList* draw, const ImVec2 minimum, const float size, const std::string& champion) {
        const ImVec2 maximum(minimum.x + size, minimum.y + size);
        if (!champion.empty()) {
            if (const ImTextureID portrait = ChampionPortraits::Get(champion)) {
                draw->AddImageRounded(ImTextureRef(portrait), minimum, maximum, ImVec2(0, 0), ImVec2(1, 1), ImGui::GetColorU32(ImVec4(1, 1, 1, 1)), Metrics::ControlRounding);
                return;
            }
        }
        draw->AddRectFilled(minimum, maximum, ImGui::GetColorU32(Palette::Raised), Metrics::ControlRounding);
        const ImVec2 center(minimum.x + size * 0.5f, minimum.y + size * 0.5f);
        if (champion.empty()) {
            CrosshairUi::DrawGlyph(draw, center, size * 0.34f, ImGui::GetColorU32(Palette::IconIdle));
            return;
        }
        // Keep the list usable if the graphics device is temporarily unavailable.
        const char initial[2]{champion.front(), '\0'};
        const ImVec2 textSize = ImGui::CalcTextSize(initial);
        draw->AddText(ImVec2(center.x - textSize.x * 0.5f, center.y - textSize.y * 0.5f), ImGui::GetColorU32(Palette::TextMuted), initial);
    }

    // Full-width list row: icon, name, and an optional muted note on the right.
    // With `removed`, hovering the row shows a delete button at its right end.
    bool ProfileRow(const std::string& champion, const bool selected, const char* note, const char* hoverNote = nullptr, bool* removed = nullptr) {
        ImGui::PushID(champion.empty() ? "##general" : champion.c_str());
        const float height = kListIconSize + 8.0f;
        const ImVec2 position = ImGui::GetCursorScreenPos();
        const ImVec2 size(ImGui::GetContentRegionAvail().x, height);
        const ImVec2 maximum(position.x + size.x, position.y + size.y);
        if (removed) ImGui::SetNextItemAllowOverlap();
        const bool clicked = ImGui::InvisibleButton("##row", size);
        // Test the rectangle so the row stays highlighted while the delete
        // button on top of it takes the hover. Allow an active item, or
        // pressing the delete button (or typing in the search field) would
        // hide it before the click completes.
        const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(position, maximum);
        if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
        if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const bool showRemove = removed && hovered;
        const float removeSize = ImGui::GetFrameHeight();

        if (ImGui::IsItemVisible()) {
            ImDrawList* draw = ImGui::GetWindowDrawList();
            if (selected || hovered) draw->AddRectFilled(position, maximum, selected ? ImGui::GetColorU32(ImGuiCol_Header) : ImGui::GetColorU32(Palette::FillHover), Metrics::ControlRounding);
            DrawProfileIcon(draw, ImVec2(position.x + 4.0f, position.y + 4.0f), kListIconSize, champion);

            const float textY = position.y + (height - ImGui::GetTextLineHeight()) * 0.5f;
            float nameRight = maximum.x - (showRemove ? removeSize + 12.0f : 8.0f);
            if (const char* trailing = hovered && hoverNote ? hoverNote : note) {
                const float width = ImGui::CalcTextSize(trailing).x;
                draw->AddText(ImVec2(nameRight - width, textY), ImGui::GetColorU32(Palette::TextFaint), trailing);
                nameRight -= width + 8.0f;
            }
            draw->PushClipRect(position, ImVec2(nameRight, maximum.y), true);
            draw->AddText(selected ? OverlayMenuTheme::StrongFont() : ImGui::GetFont(), ImGui::GetFontSize(), ImVec2(position.x + kListIconSize + 14.0f, textY), ImGui::GetColorU32(Palette::Text), ProfileName(champion));
            draw->PopClipRect();
        }
        if (showRemove) {
            ImGui::SameLine();
            ImGui::SetCursorScreenPos(ImVec2(maximum.x - removeSize - 4.0f, position.y + (height - removeSize) * 0.5f));
            const std::string tooltip = std::string("Remove ") + champion;
            if (UiWidgets::IconButton("remove", UiWidgets::Icon::Delete, tooltip.c_str(), UiWidgets::ButtonKind::Danger)) *removed = true;
        }
        ImGui::PopID();
        return clicked;
    }

    // A pop-up button that says whose crosshair the page changes: the profile's portrait, its name, and a chevron.
    bool ProfileButton(const std::string& champion, const ImVec2 size) {
        const float font = ImGui::GetFontSize();
        constexpr float inset = 5.0f;
        constexpr float chevron = 8.0f;
        const float icon = size.y - inset * 2.0f;

        const ImVec2 position = ImGui::GetCursorScreenPos();
        const ImGuiID id = ImGui::GetID("##profileButton");
        const bool clicked = ImGui::InvisibleButton("##profileButton", size);
        const bool hovered = ImGui::IsItemHovered();
        const bool held = ImGui::IsItemActive();
        const bool open = ImGui::IsPopupOpen("profilePicker");
        if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) UiWidgets::Tooltip("Champions without their own crosshair use the Default one.");

        const float scale = OverlayMenuTheme::InteractionScale(id, held);
        const ImVec2 center(position.x + size.x * 0.5f, position.y + size.y * 0.5f);
        const ImVec2 minimum(center.x - size.x * 0.5f * scale, center.y - size.y * 0.5f * scale);
        const ImVec2 maximum(center.x + size.x * 0.5f * scale, center.y + size.y * 0.5f * scale);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(minimum, maximum, ImGui::GetColorU32(held ? Palette::Raised : (hovered || open ? Palette::FillHover : Palette::Fill)), Metrics::ControlRounding + 1.0f);
        DrawProfileIcon(draw, ImVec2(position.x + inset, position.y + inset), icon, champion);

        const ImVec2 mark(position.x + size.x - ImGui::GetStyle().FramePadding.x - chevron * 0.5f, center.y);
        const ImU32 markColor = ImGui::GetColorU32(hovered || open ? Palette::Text : Palette::IconIdle);
        draw->AddLine(ImVec2(mark.x - chevron * 0.5f, mark.y - 2.0f), ImVec2(mark.x, mark.y + 2.0f), markColor, 1.6f);
        draw->AddLine(ImVec2(mark.x, mark.y + 2.0f), ImVec2(mark.x + chevron * 0.5f, mark.y - 2.0f), markColor, 1.6f);

        const float caption = std::round(font * 0.76f);
        const float left = position.x + inset + icon + 9.0f;
        const float top = position.y + std::floor((size.y - caption - font - 1.0f) * 0.5f);
        draw->AddText(ImGui::GetFont(), caption, ImVec2(left, top), ImGui::GetColorU32(Palette::TextMuted), "Crosshair for");
        const float right = mark.x - chevron;
        ImGui::PushFont(OverlayMenuTheme::StrongFont(), font);
        ImGui::RenderTextEllipsis(draw, ImVec2(left, top + caption + 1.0f), ImVec2(right, maximum.y), right, ProfileName(champion), nullptr, nullptr);
        ImGui::PopFont();
        return clicked;
    }

    void ProfilePicker(CrosshairProduct::Configuration& configuration) {
        ImGui::SetNextWindowPos(ImVec2(ImGui::GetItemRectMin().x, ImGui::GetItemRectMax().y + 4.0f), ImGuiCond_Appearing);
        ImGui::SetNextWindowSize(ImVec2((std::min)(300.0f, ImGui::GetIO().DisplaySize.x - 32.0f), 0.0f));
        if (!ImGui::BeginPopup("profilePicker")) return;
        // The list it opens from packs its rows without spacing.
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10.0f, 8.0f));

        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        UiWidgets::SearchField("profileSearch", "Search champions", g_championSearch, sizeof(g_championSearch));
        ImGuiTextFilter filter(g_championSearch);
        UiWidgets::PrepareSmoothScroll("profileList");
        ImGui::BeginChild("profileList", ImVec2(0.0f, (std::min)(360.0f, ImGui::GetIO().DisplaySize.y * 0.45f)));
        UiWidgets::FinishSmoothScroll();
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(ImGui::GetStyle().ItemSpacing.x, 2.0f));

        const char* active = configuration.enabled ? CrosshairProduct::state.activeChampion.load(std::memory_order_acquire) : nullptr;
        const bool activeHasProfile = active && configuration.champions.contains(active);
        int matches = 0;
        if (filter.PassFilter("Default")) {
            ++matches;
            if (ProfileRow(std::string{}, g_selectedChampion.empty(), active && !activeHasProfile ? "In game" : nullptr)) {
                g_selectedChampion.clear();
                ImGui::CloseCurrentPopup();
            }
        }
        std::string removal;
        for (const auto& [champion, profile] : configuration.champions) {
            if (!filter.PassFilter(champion.c_str())) continue;
            ++matches;
            bool removed = false;
            if (ProfileRow(champion, champion == g_selectedChampion, activeHasProfile && champion == active ? "In game" : nullptr, nullptr, &removed)) {
                g_selectedChampion = champion;
                ImGui::CloseCurrentPopup();
            }
            if (removed) removal = champion;
        }
        // Erase after the loop so the map is not modified while iterating it.
        if (!removal.empty()) {
            configuration.champions.erase(removal);
            if (g_selectedChampion == removal) g_selectedChampion.clear();
        }

        bool labelled = false;
        for (const auto& champion : CrosshairProduct::Champions()) {
            if (configuration.champions.contains(champion) || !filter.PassFilter(champion.c_str())) continue;
            if (!labelled) {
                ImGui::Dummy(ImVec2(0.0f, 8.0f));
                UiWidgets::SubHeader("Add a champion");
                ImGui::Dummy(ImVec2(0.0f, 2.0f));
                labelled = true;
            }
            ++matches;
            if (ProfileRow(champion, false, nullptr, "Add")) {
                configuration.champions.emplace(champion, configuration.general);
                g_selectedChampion = champion;
                ImGui::CloseCurrentPopup();
            }
        }
        if (matches == 0) UiWidgets::Caption("No matching champions.");
        if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();

        ImGui::PopStyleVar();
        UiWidgets::ScrollAffordance(0.0f, Palette::Popup);
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::EndPopup();
    }

    // ---- The crosshair being edited ----------------------------------------

    Profile& SelectedProfile(CrosshairProduct::Configuration& configuration) {
        return g_selectedChampion.empty() ? configuration.general : configuration.champions.at(g_selectedChampion);
    }

    // The crosshair in squares. One of the older styles stays as it is stored until something changes on the canvas.
    Profile OnCanvas(const Profile& profile) {
        if (profile.style == CrosshairProduct::Style::Drawn) return profile;
        static Profile known;
        static Profile drawn;
        static float drawnScale = 0.0f;
        const float scale = ImGui::GetIO().DisplayFramebufferScale.x;
        if (drawnScale != scale || profile != known) {
            known = profile;
            drawn = DrawnProfile(profile, scale);
            drawnScale = scale;
        }
        return drawn;
    }

    void Replace(Edit& edit, const Profile& chosen) {
        edit.replacement = chosen;
        CrosshairEditor::AdaptTo(OnCanvas(chosen).drawing);
    }

    // What the measures under Shape show. They go on from the last shape while the canvas has something else.
    struct ShapeOnCanvas {
        Shape shape = CrosshairProduct::Presets().front().shape;
        CrosshairProduct::SharedDrawing drawing;
        bool known = false;
    };

    ShapeOnCanvas g_shape;

    void ReadShape(const Profile& stored, const Edit& edit) {
        // A stroke is read once it is finished.
        if (g_shape.drawing == edit.profile.drawing || (g_shape.drawing && ImGui::IsAnyItemActive())) return;
        const bool drawn = stored.style == CrosshairProduct::Style::Drawn;
        const auto shape = drawn ? CrosshairProduct::RecognizeShape(*edit.profile.drawing) : CrosshairProduct::ShapeOfStyle(stored, ImGui::GetIO().DisplayFramebufferScale.x);
        g_shape.known = shape.has_value();
        g_shape.drawing = edit.profile.drawing;
        if (shape) g_shape.shape = *shape;
    }

    // Puts `shape` on the canvas in place of what is there.
    void DrawOnCanvas(Edit& edit, const Shape& shape, const CrosshairProduct::Drawing::Colors& palette) {
        edit.profile.drawing = CrosshairProduct::SharedDrawing(CrosshairProduct::DrawShape(shape, palette));
        g_shape = {shape, edit.profile.drawing, true};
    }

    void ChoosePreset(const Profile& stored, Edit& edit, Shape shape) {
        shape.color = CrosshairEditor::Color(*edit.profile.drawing);
        shape.dotColor = shape.color;
        DrawOnCanvas(edit, shape, CrosshairProduct::Drawing::kDefaultColors);
        if (stored.style != CrosshairProduct::Style::Drawn) {
            edit.profile.drawingScale = CrosshairProduct::kPresetScale;
            edit.profile.smoothDrawing = true;
        }
        CrosshairEditor::AdaptTo(edit.profile.drawing);
    }

    // The crosshair's share code. A large drawing's takes long to work out, so it waits until a change is finished.
    const std::string& CurrentCode(const Profile& profile) {
        static Profile known;
        static std::string code;
        if (code.empty() || (profile != known && !ImGui::IsAnyItemActive())) {
            code = CrosshairProduct::ShareCode::Encode(profile);
            known = profile;
        }
        return code;
    }

    // ---- What to put on the canvas -------------------------------------------

    float TileSize() {
        return std::round(ImGui::GetFontSize() * 2.35f);
    }

    // Which crosshair the page changes. As wide as the tools under it.
    void ChampionPicker(CrosshairProduct::Configuration& configuration) {
        if (ProfileButton(g_selectedChampion, ImVec2(CrosshairEditor::ToolsWidth(), TileSize()))) {
            g_championSearch[0] = '\0';
            ImGui::OpenPopup("profilePicker");
        }
        ProfilePicker(configuration);
    }

    void ReadSaved(const std::vector<std::string>& codes) {
        if (std::equal(codes.begin(), codes.end(), g_saved.begin(), g_saved.end(), [](const std::string& code, const SavedCrosshair& saved) { return code == saved.code; })) return;
        g_saved.clear();
        for (const std::string& code : codes) {
            auto decoded = CrosshairProduct::ShareCode::Decode(code);
            g_saved.push_back({code, decoded ? std::optional(std::move(decoded.profile)) : std::nullopt});
        }
    }

    void DrawPresetIcon(ImDrawList* draw, const ImVec2 center, const float size, const ImU32, const int index) {
        static const std::vector<CrosshairProduct::SharedDrawing> drawings = [] {
            std::vector<CrosshairProduct::SharedDrawing> result;
            for (const auto& preset : CrosshairProduct::Presets())
                result.emplace_back(CrosshairProduct::DrawShape(preset.shape));
            return result;
        }();
        DrawDrawingIcon(draw, center, size * 1.6f, drawings[static_cast<std::size_t>(index)], false);
    }

    void DrawSavedIcon(ImDrawList* draw, const ImVec2 center, const float size, const ImU32, const int index) {
        DrawCrosshairIcon(draw, center, size * 1.7f, *g_saved[static_cast<std::size_t>(index)].profile);
    }

    constexpr const char* kSavePreset = "Save as preset";
    constexpr const char* kRemovePreset = "Remove preset";
    constexpr const char* kResetChampion = "Reset to Default";
    constexpr float kButtonSpacing = 8.0f;

    float SaveButtonWidth() {
        return (std::max)(UiWidgets::ButtonWidth(kSavePreset), UiWidgets::ButtonWidth(kRemovePreset));
    }

    // Gives the chosen champion the Default crosshair again. Default itself has no use for it.
    void ResetButton(CrosshairProduct::Configuration& configuration) {
        ImGui::BeginDisabled(configuration.champions.at(g_selectedChampion) == configuration.general);
        if (UiWidgets::Button(kResetChampion)) {
            configuration.champions.at(g_selectedChampion) = configuration.general;
            CrosshairEditor::AdaptTo(OnCanvas(configuration.general).drawing);
        }
        ImGui::EndDisabled();
    }

    // Adds the crosshair on the canvas to the presets, or takes it off again. It stays on the canvas either way, so
    // nothing is lost.
    void SaveButton(std::vector<std::string>& codes, const std::string& current) {
        const auto listed = std::find(codes.begin(), codes.end(), current);
        const bool saved = listed != codes.end();
        const bool full = !saved && static_cast<int>(codes.size()) >= kMostSaved;
        ImGui::BeginDisabled(full);
        if (UiWidgets::Button(saved ? kRemovePreset : kSavePreset, ImVec2(SaveButtonWidth(), 0.0f))) {
            if (saved)
                codes.erase(listed);
            else
                codes.push_back(current);
        }
        ImGui::EndDisabled();
        if (full && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) UiWidgets::Tooltip("There is room for 23. Remove one first.");
    }

    // Everything that can be put on the canvas with a click: the plain shapes, then the player's own. Returns their
    // bottom edge.
    float PresetTiles(const std::vector<std::string>& codes, const std::string& current, const Profile& stored, Edit& edit) {
        const float side = TileSize();
        const ImVec2 size(side, side);
        const float right = ImGui::GetCursorScreenPos().x + ImGui::GetContentRegionAvail().x;
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(kTileSpacing, kTileSpacing));
        // Goes on in the next line when the tile would not fit.
        const auto next = [&](const float gap) {
            const float start = ImGui::GetItemRectMax().x + gap;
            if (start + side <= right) ImGui::SameLine(0.0f, gap);
            return start + side <= right;
        };

        const bool ownChosen = std::find(codes.begin(), codes.end(), current) != codes.end();
        const auto presets = CrosshairProduct::Presets();
        for (std::size_t index = 0; index < presets.size(); ++index) {
            if (index > 0) next(kTileSpacing);
            const bool chosen = g_shape.known && !ownChosen && g_shape.shape.kind == presets[index].shape.kind;
            if (UiWidgets::ChoiceTile(presets[index].name, presets[index].name, chosen, size, DrawPresetIcon, static_cast<int>(index))) ChoosePreset(stored, edit, presets[index].shape);
        }
        constexpr float groupGap = 21.0f;
        bool first = true;
        for (std::size_t index = 0; index < g_saved.size(); ++index) {
            const SavedCrosshair& saved = g_saved[index];
            if (!saved.profile) continue;
            const ImVec2 before(ImGui::GetItemRectMax().x + std::floor(groupGap * 0.5f), ImGui::GetItemRectMin().y);
            if (next(first ? groupGap : kTileSpacing) && first) ImGui::GetWindowDrawList()->AddRectFilled(ImVec2(before.x, before.y + 8.0f), ImVec2(before.x + 1.0f, before.y + side - 8.0f), ImGui::GetColorU32(Palette::BorderStrong));
            first = false;
            if (UiWidgets::ChoiceTile(saved.code.c_str(), nullptr, saved.code == current, size, DrawSavedIcon, static_cast<int>(index))) Replace(edit, *saved.profile);
        }
        ImGui::PopStyleVar();
        return ImGui::GetItemRectMax().y;
    }

    // The page's first line: whose crosshair it is, what it can start from, and what to do with it as a whole.
    void StartLine(CrosshairProduct::Configuration& configuration, const Profile& stored, Edit& edit) {
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        const float gap = CrosshairEditor::ToolsGap();
        const float left = CrosshairEditor::ToolsWidth() + gap;
        const bool champion = !g_selectedChampion.empty();
        const float buttons = SaveButtonWidth() + (champion ? UiWidgets::ButtonWidth(kResetChampion) + kButtonSpacing : 0.0f);
        const std::string current = CurrentCode(stored);

        ReadSaved(configuration.saved);
        const float middle = width - left - gap - buttons;
        const float tiles = static_cast<float>(CrosshairProduct::Presets().size() + g_saved.size()) * (TileSize() + kTileSpacing);
        // More than two lines of them between the buttons take less height across the whole page.
        const bool across = tiles > middle * 2.0f;
        UiWidgets::BeginRegion(across ? ImVec2(origin.x, origin.y + TileSize() + kTileSpacing * 2.0f) : ImVec2(origin.x + left, origin.y), across ? width : middle);
        const float bottom = PresetTiles(configuration.saved, current, stored, edit);
        UiWidgets::EndRegion();

        ImGui::SetCursorScreenPos(ImVec2(origin.x + width - buttons, origin.y + std::floor((TileSize() - ImGui::GetFrameHeight()) * 0.5f)));
        if (champion) {
            ResetButton(configuration);
            ImGui::SameLine(0.0f, kButtonSpacing);
        }
        SaveButton(configuration.saved, current);
        ImGui::SetCursorScreenPos(origin);
        ImGui::Dummy(ImVec2(width, bottom - origin.y));
    }

    // ---- Preview -------------------------------------------------------------

    // Two opposite corners joined, for having none.
    void DrawNone(ImDrawList* draw, const ImVec2 minimum, const ImVec2 maximum, const ImU32 color) {
        const float inset = std::round((maximum.y - minimum.y) * 0.28f);
        draw->AddLine(ImVec2(minimum.x + inset, maximum.y - inset), ImVec2(maximum.x - inset, minimum.y + inset), color, 1.6f);
    }

    // One preview background choice: a map thumbnail, or a plain one when `texture` is invalid.
    bool BackgroundTile(const char* strId, const char* name, const ImTextureID texture, const bool selected, const ImVec2 size) {
        ImGui::PushID(strId);
        const ImVec2 position = ImGui::GetCursorScreenPos();
        const ImGuiID id = ImGui::GetID("##background");
        const bool clicked = ImGui::InvisibleButton("##background", size);
        const bool hovered = ImGui::IsItemHovered();
        const bool held = ImGui::IsItemActive();
        if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

        const float scale = OverlayMenuTheme::InteractionScale(id, held);
        const ImVec2 center(position.x + size.x * 0.5f, position.y + size.y * 0.5f);
        const ImVec2 minimum(center.x - size.x * 0.5f * scale, center.y - size.y * 0.5f * scale);
        const ImVec2 maximum(center.x + size.x * 0.5f * scale, center.y + size.y * 0.5f * scale);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        if (texture) {
            // A tile narrower than the picture shows its middle.
            const float cut = std::clamp((1.0f - size.x / size.y * 9.0f / 16.0f) * 0.5f, 0.0f, 0.5f);
            draw->AddImageRounded(ImTextureRef(texture), minimum, maximum, ImVec2(cut, 0.0f), ImVec2(1.0f - cut, 1.0f), ImGui::GetColorU32(ImVec4(1.0f, 1.0f, 1.0f, 1.0f)), Metrics::ControlRounding);
            if (hovered && !selected) draw->AddRect(minimum, maximum, ImGui::GetColorU32(Palette::TextFaint), Metrics::ControlRounding);
        } else {
            draw->AddRectFilled(minimum, maximum, ImGui::GetColorU32(hovered ? Palette::FillHover : Palette::Fill), Metrics::ControlRounding);
            DrawNone(draw, minimum, maximum, ImGui::GetColorU32(selected || hovered ? Palette::Text : Palette::IconIdle));
        }
        // The chosen background takes the accent ring of a chosen tile.
        if (selected) draw->AddRect(ImVec2(minimum.x + 1.0f, minimum.y + 1.0f), ImVec2(maximum.x - 1.0f, maximum.y - 1.0f), ImGui::GetColorU32(ImGuiCol_SliderGrab), Metrics::ControlRounding - 1.0f, 0, 2.0f);
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) UiWidgets::Tooltip(name);
        ImGui::PopID();
        return clicked;
    }

    // The preview's title, and the maps it can stand over at the other end of the line.
    void PreviewLine(std::string& background) {
        std::vector<const CrosshairBackgrounds::Map*> maps;
        for (const auto& map : CrosshairBackgrounds::Maps()) {
            if (CrosshairBackgrounds::Available(map.key)) maps.push_back(&map);
        }
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float width = ImGui::GetContentRegionAvail().x;
        const float height = ImGui::GetFrameHeight();
        const float title = std::round(ImGui::GetFontSize() * 4.4f);
        const auto count = static_cast<float>(maps.size() + 1);
        const float tile = std::floor((std::min)((width - title - kTileSpacing * (count - 1.0f)) / count, height * 16.0f / 9.0f));
        const float tiles = tile * count + kTileSpacing * (count - 1.0f);

        UiWidgets::BeginRegion(ImVec2(origin.x, origin.y + std::floor((height - UiWidgets::TitleLineHeight()) * 0.5f)), title);
        UiWidgets::TitleLine("In game");
        UiWidgets::EndRegion();
        if (!maps.empty()) {
            ImGui::SetCursorScreenPos(ImVec2(origin.x + width - tiles, origin.y));
            if (BackgroundTile("none", "No background", ImTextureID_Invalid, background.empty(), ImVec2(tile, height))) background.clear();
            for (const auto* map : maps) {
                ImGui::SameLine(0.0f, kTileSpacing);
                if (BackgroundTile(map->key, map->name, CrosshairBackgrounds::Thumbnail(map->key), background == map->key, ImVec2(tile, height))) background = map->key;
            }
        }
        ImGui::SetCursorScreenPos(origin);
        ImGui::Dummy(ImVec2(width, height));
    }

    struct Preview {
        ImRect area;
        ImTextureID background = ImTextureID_Invalid;
    };

    Preview ShowPreview(const std::string& background, const Profile& stored, const float height) {
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 size(ImGui::GetContentRegionAvail().x, height);
        const Preview preview{ImRect(origin, origin + size), background.empty() ? ImTextureID_Invalid : CrosshairBackgrounds::Get(background)};
        DrawCrosshairPreview(ImGui::GetWindowDrawList(), preview.area.Min, preview.area.Max, stored, preview.background);
        ImGui::Dummy(size);
        return preview;
    }

    // ---- Settings ------------------------------------------------------------

    // The dial of one of the preview's settings, while it is open.
    ImGuiWindow* g_openDial = nullptr;

    // A dial dims the page it opens over, and with it what it changes. The preview stays lit, as far as the dial leaves
    // it free.
    void KeepLit(const Preview& preview, const Profile& stored) {
        const ImGuiWindow* dial = g_openDial;
        if (!dial) return;
        // The dial is square, and the last thing in its window.
        const ImVec2 corner = dial->DC.CursorMaxPos;
        const float side = corner.y - dial->DC.CursorPosPrevLine.y;
        const float air = std::round(ImGui::GetFontSize() * 0.6f);
        const ImRect covered(corner.x - side - air, corner.y - side - air, corner.x + air, corner.y + air);
        ImRect lit = preview.area;
        if (lit.Overlaps(covered)) {
            // Beside or above the dial, wherever more of the preview is left.
            const std::array<ImRect, 3> parts{{{covered.Max.x, lit.Min.y, lit.Max.x, lit.Max.y}, {lit.Min.x, lit.Min.y, covered.Min.x, lit.Max.y}, {lit.Min.x, lit.Min.y, lit.Max.x, covered.Min.y}}};
            const auto area = [](const ImRect& part) { return (std::max)(part.GetWidth(), 0.0f) * (std::max)(part.GetHeight(), 0.0f); };
            lit = *std::max_element(parts.begin(), parts.end(), [&](const ImRect& first, const ImRect& second) { return area(first) < area(second); });
        }
        if (lit.GetWidth() <= 0.0f || lit.GetHeight() <= 0.0f) return;
        dial->DrawList->PushClipRect(lit.Min, lit.Max);
        DrawCrosshairPreview(dial->DrawList, preview.area.Min, preview.area.Max, stored, preview.background);
        dial->DrawList->PopClipRect();
    }

    // An amount the preview shows.
    bool SeenAmount(const char* strId, const char* label, float* value, const float minimum, const float maximum, const UiWidgets::SliderTextFn valueText) {
        const bool changed = UiWidgets::RingAmount(strId, label, value, minimum, maximum, valueText);
        ImGui::PushID(strId);
        if (ImGui::IsPopupOpen(ImGui::GetID("##amount"), ImGuiPopupFlags_None)) g_openDial = ImGui::GetCurrentContext()->OpenPopupStack.back().Window;
        ImGui::PopID();
        return changed;
    }

    void WriteWhole(const float value, char* buffer, const std::size_t size) {
        std::snprintf(buffer, size, "%d", static_cast<int>(std::lround(value)));
    }

    void WritePixels(const float value, char* buffer, const std::size_t size) {
        std::snprintf(buffer, size, "%.1f px", value);
    }

    bool WholeAmount(const char* strId, const char* label, int* value, const int minimum, const int maximum) {
        // A dial can turn by less than one, which adds up only here.
        static ImGuiID turned = 0;
        static float turnedTo = 0.0f;
        const ImGuiID id = ImGui::GetID(strId);
        float amount = turned == id && std::lround(turnedTo) == *value ? turnedTo : static_cast<float>(*value);
        if (!SeenAmount(strId, label, &amount, static_cast<float>(minimum), static_cast<float>(maximum), WriteWhole)) return false;
        turned = id;
        turnedTo = amount;
        const int whole = static_cast<int>(std::lround(amount));
        return std::exchange(*value, whole) != whole;
    }

    // The letters of a group's title.
    float TitleSize() {
        return std::round(ImGui::GetFontSize() * 0.86f);
    }

    // Settings that depend on the one above them stand further in, and grey out while it is off.
    void BeginDependent(const bool available) {
        ImGui::Indent(UiWidgets::RingIndent());
        ImGui::BeginDisabled(!available);
    }

    void EndDependent() {
        ImGui::EndDisabled();
        ImGui::Unindent(UiWidgets::RingIndent());
    }

    // The measures of the shape on the canvas, whether it came from a preset or was drawn.
    void ShapeRings(Edit& edit) {
        static constexpr UiWidgets::Segment thicknesses[]{{"1"}, {"3"}, {"5"}, {"7"}};
        static_assert(std::size(thicknesses) * 2 - 1 == Shape::kMostThickness);
        Shape shape = g_shape.shape;
        const bool ring = shape.kind == ShapeKind::Circle || shape.kind == ShapeKind::Brackets;
        const bool onlyDot = shape.kind == ShapeKind::Dot;
        const UiWidgets::Segment dots[]{{"Off", nullptr, !onlyDot}, {"1"}, {"3"}, {"5"}, {"7"}, {"9"}};
        static_assert(std::size(dots) * 2 - 3 == Shape::kMostDot);
        int thickness = shape.thickness / 2;
        int dot = (shape.dot + 1) / 2;
        bool changed = false;

        UiWidgets::BeginRings("Shape", "In squares of the canvas. These work while it shows one of the plain presets.");
        ImGui::BeginDisabled(!g_shape.known);
        ImGui::BeginDisabled(onlyDot);
        changed |= WholeAmount("length", ring ? "Radius" : "Length", &shape.length, 1, Shape::kMostLength);
        changed |= WholeAmount("gap", "Gap", &shape.gap, 0, Shape::kMostGap);
        if (UiWidgets::RingChoice("thickness", "Thickness", thicknesses, IM_ARRAYSIZE(thicknesses), &thickness)) {
            shape.thickness = thickness * 2 + 1;
            changed = true;
        }
        ImGui::EndDisabled();
        if (UiWidgets::RingChoice("dot", "Centre dot", dots, IM_ARRAYSIZE(dots), &dot)) {
            // The dot comes back in the colour of the lines.
            if (shape.dot == 0) shape.dotColor = shape.color;
            shape.dot = (std::max)(dot * 2 - 1, 0);
            changed = true;
        }
        ImGui::EndDisabled();
        UiWidgets::EndRings();
        if (!changed) return;
        DrawOnCanvas(edit, shape, edit.profile.drawing->colors);
        CrosshairEditor::KeepInView(edit.profile.drawing);
    }

    void LookRings(Profile& profile) {
        static constexpr UiWidgets::Segment scales[]{{"1x"}, {"2x"}, {"3x"}, {"4x"}};
        static_assert(std::size(scales) == Profile::kLargestDrawingScale);
        int scale = profile.drawingScale - 1;
        UiWidgets::BeginRings("Look");
        if (UiWidgets::RingChoice("scale", "Size", scales, IM_ARRAYSIZE(scales), &scale, "At 1x every square of the canvas is one pixel of your screen.")) profile.drawingScale = scale + 1;
        ImGui::BeginDisabled(profile.drawingScale == 1);
        UiWidgets::RingSwitch("Smooth edges", &profile.smoothDrawing, "Rounds off the steps between squares from 2x up.");
        ImGui::EndDisabled();
        UiWidgets::RingSwitch("Outline", &profile.outline);
        BeginDependent(profile.outline);
        UiWidgets::RingSwitch("Soft", &profile.softOutline);
        SeenAmount("outlineThickness", "Thickness", &profile.outlineThickness, 0.5f, 4.0f, WritePixels);
        UiWidgets::RingColor("outlineColor", "Colour", profile.outlineColor.data(), true);
        EndDependent();
        UiWidgets::EndRings();
    }

    void ChargeRings(CrosshairProduct::ChargeSettings& charge) {
        UiWidgets::BeginRings("All crosshairs");
        UiWidgets::RingSwitch("Charge ring", &charge.enabled, "Shows the shrinking ring while charging shots on Sha Lin, Atlas, and Imani's fire stance.");
        BeginDependent(charge.enabled);
        UiWidgets::RingAmount("chargeThickness", "Thickness", &charge.thickness, 1.0f, 8.0f, WritePixels);
        UiWidgets::RingSwitch("Own colour", &charge.customColor);
        BeginDependent(charge.customColor);
        UiWidgets::RingColor("chargeColor", "Colour", charge.color.data(), true);
        EndDependent();
        EndDependent();
        UiWidgets::EndRings();
    }

    // ---- Sharing ---------------------------------------------------------------

    constexpr double kCopiedSeconds = 1.5;
    double g_copiedAt = -kCopiedSeconds;
    char g_codeText[CrosshairProduct::ShareCode::kMaxLength + 1]{};
    const char* g_codeError = nullptr;

    bool UseCode(const char* code, Edit& edit) {
        const auto decoded = CrosshairProduct::ShareCode::Decode(code);
        g_codeError = decoded ? nullptr : decoded.error;
        if (decoded) Replace(edit, decoded.profile);
        return static_cast<bool>(decoded);
    }

    // Where a code goes that was not copied, or is damaged.
    void CodePopup(const ImRect& button, Edit& edit) {
        ImGui::SetNextWindowPos(ImVec2(button.Max.x, button.Min.y - 6.0f), ImGuiCond_Appearing, ImVec2(1.0f, 1.0f));
        ImGui::SetNextWindowSize(ImVec2(std::round(ImGui::GetFontSize() * 24.0f), 0.0f));
        // The group it opens from packs its rows without spacing.
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10.0f, 8.0f));
        if (ImGui::BeginPopup("##shareCode")) {
            UiWidgets::SubHeader("Share code");
            if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
            if (UiWidgets::TextField("##code", "WOLPER-...", g_codeText, sizeof(g_codeText)) && *g_codeText && UseCode(g_codeText, edit)) ImGui::CloseCurrentPopup();
            // The first one would only leave the field.
            if (ImGui::IsKeyPressed(ImGuiKey_Escape, false)) ImGui::CloseCurrentPopup();
            const bool failed = *g_codeText && g_codeError;
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(failed ? Palette::Warning : Palette::TextMuted));
            ImGui::TextUnformatted(failed ? g_codeError : "No crosshair code is copied.");
            ImGui::PopStyleColor();
            ImGui::EndPopup();
        }
        ImGui::PopStyleVar();
    }

    void Share(const Profile& stored, Edit& edit) {
        constexpr float spacing = 6.0f;
        const char* copy = ImGui::GetTime() < g_copiedAt + kCopiedSeconds ? "Copied###copy" : "Copy###copy";
        const float copyRoom = (std::max)(UiWidgets::SmallButtonWidth("Copy"), UiWidgets::SmallButtonWidth("Copied"));
        const float pasteWidth = UiWidgets::SmallButtonWidth("Paste");

        UiWidgets::BeginRings("");
        // The title stands where those of the other groups do.
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const float right = origin.x + ImGui::GetContentRegionAvail().x;
        const float top = origin.y - std::floor((UiWidgets::TitleLineHeight() - TitleSize()) * 0.5f);
        ImGui::SetCursorScreenPos(ImVec2(origin.x, top));
        UiWidgets::TitleLine(right - origin.x > ImGui::GetFontSize() * 12.0f ? "Share code" : "Share", copyRoom + spacing + pasteWidth);
        ImGui::SetCursorScreenPos(ImVec2(right - pasteWidth - spacing - UiWidgets::SmallButtonWidth(copy), top));
        if (UiWidgets::SmallButton(copy)) {
            ImGui::SetClipboardText(CurrentCode(stored).c_str());
            g_copiedAt = ImGui::GetTime();
        }
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) UiWidgets::Tooltip("Copies a code that gives someone else this crosshair.");
        ImGui::SetCursorScreenPos(ImVec2(right - pasteWidth, top));
        const bool paste = UiWidgets::SmallButton("Paste");
        const ImRect button(ImGui::GetItemRectMin(), ImGui::GetItemRectMax());
        if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) UiWidgets::Tooltip("Uses the crosshair whose code you copied.");
        if (paste) {
            const char* text = ImGui::GetClipboardText();
            const std::string code = text ? text : "";
            if (!UseCode(code.c_str(), edit)) {
                // A damaged code stays to be mended; anything else that is copied is not one.
                std::snprintf(g_codeText, sizeof(g_codeText), "%s", code.starts_with("WOLPER-") ? code.c_str() : "");
                ImGui::OpenPopup("##shareCode");
            }
        }
        CodePopup(button, edit);
        UiWidgets::EndRings();
    }

    // ---- Page ------------------------------------------------------------------

    constexpr int kMostGroups = 4;
    // The narrowest column for a group of rings, in letter heights.
    constexpr float kGroupWidth = 9.8f;

    // How tall the groups are together in `width`, which leaves the preview the rest.
    float GroupsHeight(const float width) {
        static constexpr std::array<float, kMostGroups> heights{33.4f, 17.8f, 11.8f, 11.8f};
        UiWidgets::BeginRegion(ImGui::GetCursorScreenPos(), width);
        const int columns = UiWidgets::PageGrid(kMostGroups, ImGui::GetFontSize() * kGroupWidth).columns;
        UiWidgets::EndRegion();
        return std::round(ImGui::GetFontSize() * heights[static_cast<std::size_t>(columns - 1)]);
    }

    void SettingRings(CrosshairProduct::Configuration& configuration, Edit& edit) {
        ShapeRings(edit);
        LookRings(edit.profile);
        ChargeRings(configuration.charge);
    }

    // What `preview` shows the changes of.
    void SettingGroups(CrosshairProduct::Configuration& configuration, const Profile& stored, Edit& edit, const Preview& preview) {
        g_openDial = nullptr;
        UiWidgets::BeginGroups(kMostGroups, ImGui::GetFontSize() * kGroupWidth);
        SettingRings(configuration, edit);
        Share(stored, edit);
        UiWidgets::EndGroups();
        KeepLit(preview, stored);
    }

    // The gap from one part of the page to the next under it.
    void PageGap() {
        ImGui::Dummy(ImVec2(0.0f, CrosshairEditor::ToolsGap() - ImGui::GetStyle().ItemSpacing.y * 2.0f));
    }

    // How the crosshair looks in game, and under it what changes that. The preview takes the height the rest leaves.
    void SettingsBeside(CrosshairProduct::Configuration& configuration, const Profile& stored, Edit& edit, const float height) {
        PreviewLine(configuration.previewBackground);
        const float room = height - ImGui::GetFrameHeightWithSpacing() - CrosshairEditor::ToolsGap() - GroupsHeight(ImGui::GetContentRegionAvail().x);
        const Preview preview = ShowPreview(configuration.previewBackground, stored, (std::max)(room, std::round(ImGui::GetFontSize() * 9.0f)));
        PageGap();
        SettingGroups(configuration, stored, edit, preview);
    }

    // The same under the canvas, where there is width for both side by side.
    void SettingsBelow(CrosshairProduct::Configuration& configuration, const Profile& stored, Edit& edit) {
        const UiWidgets::Grid grid = UiWidgets::PageGrid(2);
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        // Level with the preview's title.
        const float lead = std::floor((ImGui::GetFrameHeight() - TitleSize()) * 0.5f);
        const float height = lead + GroupsHeight(grid.column);

        UiWidgets::BeginRegion(origin, grid.column);
        PreviewLine(configuration.previewBackground);
        const Preview preview = ShowPreview(configuration.previewBackground, stored, height - ImGui::GetFrameHeightWithSpacing());
        UiWidgets::EndRegion();
        UiWidgets::BeginRegion(ImVec2(origin.x + grid.column + grid.gap, origin.y + lead), grid.column);
        SettingGroups(configuration, stored, edit, preview);
        UiWidgets::EndRegion();
        ImGui::SetCursorScreenPos(origin);
        ImGui::Dummy(ImVec2(grid.Span(2), height));
    }

    // The canvas as large as the page's height allows and the settings beside it, or under it where the page is narrow.
    void EditorAndSettings(CrosshairProduct::Configuration& configuration, const Profile& stored, Edit& edit) {
        const float font = ImGui::GetFontSize();
        const float gap = CrosshairEditor::ToolsGap();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        const ImVec2 room(ImGui::GetContentRegionAvail().x, UiWidgets::PageRoom());
        const float leastSettings = std::ceil(font * kGroupWidth * 2.0f + gap);
        const CrosshairEditor::Layout alone = CrosshairEditor::Fit(room);
        const CrosshairEditor::Layout beside = CrosshairEditor::Fit(ImVec2(room.x - leastSettings - gap, room.y));
        const bool fits = CrosshairEditor::Size(beside).x + gap + leastSettings <= room.x;
        if (!fits || beside.canvas < (std::min)(font * 22.0f, alone.canvas)) {
            CrosshairEditor::Render(g_selectedChampion, edit, alone);
            PageGap();
            SettingsBelow(configuration, stored, edit);
            return;
        }

        CrosshairEditor::Render(g_selectedChampion, edit, beside);
        const ImVec2 editor = CrosshairEditor::Size(beside);
        UiWidgets::BeginRegion(ImVec2(origin.x + editor.x + gap, origin.y), room.x - editor.x - gap);
        SettingsBeside(configuration, stored, edit, ImGui::GetFrameHeightWithSpacing() + beside.canvas);
        const float bottom = UiWidgets::EndRegion();
        ImGui::SetCursorScreenPos(origin);
        ImGui::Dummy(ImVec2(room.x, (std::max)(editor.y, bottom - origin.y)));
    }

    void RenderSection() {
        const auto saved = CrosshairProduct::GetConfiguration();
        auto configuration = saved;
        if (!g_selectedChampion.empty() && !configuration.champions.contains(g_selectedChampion)) g_selectedChampion.clear();
        UiWidgets::PageHeader("Crosshair", &configuration.enabled);

        const bool reading = UiWidgets::ReadingForSearch();
        const ImVec2 origin = ImGui::GetCursorScreenPos();
        if (!reading) ChampionPicker(configuration);
        ImGui::SetCursorScreenPos(origin);
        Profile& stored = SelectedProfile(configuration);
        CrosshairHistory::Open(g_selectedChampion, stored);
        ImGui::PushID(g_selectedChampion.empty() ? "generalProfile" : g_selectedChampion.c_str());
        const Profile opened = OnCanvas(stored);
        Edit edit{opened, std::nullopt};
        ReadShape(stored, edit);
        if (reading) {
            // A search result can't show a setting that stands right at the page's edge.
            ImGui::Indent(UiWidgets::RingIndent());
            SettingRings(configuration, edit);
            ImGui::Unindent(UiWidgets::RingIndent());
        } else {
            StartLine(configuration, stored, edit);
            PageGap();
            EditorAndSettings(configuration, stored, edit);
        }
        ImGui::PopID();

        if (edit.replacement)
            stored = std::move(*edit.replacement);
        else if (edit.profile != opened)
            stored = std::move(edit.profile);
        CrosshairHistory::Keep(stored);
        if (configuration != saved) CrosshairProduct::SetConfiguration(std::move(configuration));
    }
} // namespace

namespace CrosshairUi {
    std::uint32_t __cdecl RenderTab(ImGuiContext* context, const int accent, ImGuiMemAllocFunc allocate, ImGuiMemFreeFunc free, void* userData) {
        if (!context) return 0;
        ProductUiSupport::ImGuiHostContext host(context, accent, allocate, free, userData);
        ImGui::PushID("Crosshair");
        RenderSection();
        ImGui::PopID();
        return ProductExtension::Rendered;
    }

    void __cdecl RenderOverlay(ImGuiContext* context, ImGuiMemAllocFunc allocate, ImGuiMemFreeFunc free, void* userData, bool) {
        if (!context) return;
        ProductUiSupport::ImGuiHostContext host(context, allocate, free, userData);
        DrawCrosshair();
    }

    bool __cdecl HandleWndProc(const UINT message, const WPARAM wParam, LPARAM) {
        return EditorKeys::HandleMessage(message, wParam);
    }

    void __cdecl DrawGlyph(ImDrawList* draw, const ImVec2 center, const float size, const ImU32 color) {
        if (!draw) return;
        draw->AddCircle(center, size * 0.72f, color, 32, 2.0f);
        const float gap = size * 0.34f;
        const float length = size * 1.05f;
        draw->AddLine(ImVec2(center.x - length, center.y), ImVec2(center.x - gap, center.y), color, 2.0f);
        draw->AddLine(ImVec2(center.x + gap, center.y), ImVec2(center.x + length, center.y), color, 2.0f);
        draw->AddLine(ImVec2(center.x, center.y - length), ImVec2(center.x, center.y - gap), color, 2.0f);
        draw->AddLine(ImVec2(center.x, center.y + gap), ImVec2(center.x, center.y + length), color, 2.0f);
        draw->AddCircleFilled(center, size * 0.12f, color, 12);
    }
} // namespace CrosshairUi
