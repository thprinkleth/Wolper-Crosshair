#include "CrosshairUi.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "ext/imgui/imgui.h"
#include "Features/CrosshairOverlay.h"
#include "src/CrosshairBackgrounds.h"
#include "src/CrosshairEditor.h"
#include "src/CrosshairHistory.h"
#include "src/CrosshairState.h"
#include "src/CrosshairShareCode.h"
#include "src/EditorKeys.h"
#include "src/Overlay/ChampionPortraits.h"
#include "src/Overlay/OverlayMenuTheme.h"
#include "src/Overlay/SavedData.h"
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
    using UiWidgets::SliderRow;
    using UiWidgets::SwitchRow;

    constexpr float kListIconSize = 24.0f;
    constexpr float kListIconInset = 4.0f;
    constexpr float kTileSpacing = 6.0f;

    std::string g_selectedChampion;
    char g_championSearch[64]{};
    char g_codeText[CrosshairProduct::ShareCode::kMaxLength + 1]{};
    const char* g_codeError = nullptr;
    bool g_codeEditing = false;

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
    // With `removed`, hovering the row shows a button at its right end to hold for removing it.
    bool ProfileRow(const std::string& champion, const bool selected, const char* note, const char* hoverNote = nullptr, bool* removed = nullptr) {
        constexpr float removeSeconds = 0.2f;
        ImGui::PushID(champion.empty() ? "##general" : champion.c_str());
        const float height = kListIconSize + kListIconInset * 2.0f;
        const ImVec2 position = ImGui::GetCursorScreenPos();
        const ImVec2 size(ImGui::GetContentRegionAvail().x, height);
        const ImVec2 maximum(position.x + size.x, position.y + size.y);
        if (removed) ImGui::SetNextItemAllowOverlap();
        const bool clicked = ImGui::InvisibleButton("##row", size);
        // Test the rectangle so the row stays highlighted while the remove
        // button on top of it takes the hover. Allow an active item, or
        // holding the remove button (or typing in the search field) would
        // hide it.
        const bool hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_AllowWhenBlockedByActiveItem) && ImGui::IsMouseHoveringRect(position, maximum);
        if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
        if (ImGui::IsItemHovered()) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const bool showRemove = removed && hovered;

        if (ImGui::IsItemVisible()) {
            ImDrawList* draw = ImGui::GetWindowDrawList();
            if (selected || hovered) draw->AddRectFilled(position, maximum, selected ? ImGui::GetColorU32(ImGuiCol_Header) : ImGui::GetColorU32(Palette::FillHover), Metrics::ControlRounding);
            DrawProfileIcon(draw, ImVec2(position.x + kListIconInset, position.y + kListIconInset), kListIconSize, champion);

            const float textY = position.y + (height - ImGui::GetTextLineHeight()) * 0.5f;
            float nameRight = maximum.x - (showRemove ? kListIconSize + kListIconInset : 0.0f) - 8.0f;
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
            ImGui::SetCursorScreenPos(ImVec2(maximum.x - kListIconSize - kListIconInset, position.y + kListIconInset));
            const std::string tooltip = "Hold to remove " + champion;
            // As large as the portrait at the row's other end.
            ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(0.0f, (kListIconSize - ImGui::GetFontSize()) * 0.5f));
            *removed = UiWidgets::HoldButton("remove", UiWidgets::Icon::Close, removeSeconds, tooltip.c_str());
            ImGui::PopStyleVar();
        }
        ImGui::PopID();
        return clicked;
    }

    float ProfileButtonWidth(const std::string& champion) {
        const float icon = ImGui::GetFrameHeight() - 8.0f;
        return 4.0f + icon + 8.0f + ImGui::CalcTextSize(ProfileName(champion)).x + 14.0f + 8.0f + ImGui::GetStyle().FramePadding.x;
    }

    // A pop-up button: the profile's portrait and name, and a chevron.
    bool ProfileButton(const std::string& champion) {
        const char* name = ProfileName(champion);
        const float height = ImGui::GetFrameHeight();
        const float icon = height - 8.0f;
        constexpr float chevron = 8.0f;
        const float width = ProfileButtonWidth(champion);

        const ImVec2 position = ImGui::GetCursorScreenPos();
        const ImGuiID id = ImGui::GetID("##profileButton");
        const bool clicked = ImGui::InvisibleButton("##profileButton", ImVec2(width, height));
        const bool hovered = ImGui::IsItemHovered();
        const bool held = ImGui::IsItemActive();
        const bool open = ImGui::IsPopupOpen("profilePicker");
        if (ImGui::IsItemActivated()) UiFeedback::Play(UiFeedback::Sound::Click);
        if (hovered) ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);

        const float scale = OverlayMenuTheme::InteractionScale(id, held);
        const ImVec2 center(position.x + width * 0.5f, position.y + height * 0.5f);
        const ImVec2 minimum(center.x - width * 0.5f * scale, center.y - height * 0.5f * scale);
        const ImVec2 maximum(center.x + width * 0.5f * scale, center.y + height * 0.5f * scale);
        ImDrawList* draw = ImGui::GetWindowDrawList();
        draw->AddRectFilled(minimum, maximum, ImGui::GetColorU32(held ? Palette::Raised : (hovered || open ? Palette::FillHover : Palette::Fill)), Metrics::ControlRounding);
        DrawProfileIcon(draw, ImVec2(position.x + 4.0f, position.y + 4.0f), icon, champion);
        draw->AddText(ImVec2(position.x + 4.0f + icon + 8.0f, position.y + (height - ImGui::GetTextLineHeight()) * 0.5f), ImGui::GetColorU32(Palette::Text), name);

        const ImVec2 mark(position.x + width - ImGui::GetStyle().FramePadding.x - chevron * 0.5f, center.y);
        const ImU32 markColor = ImGui::GetColorU32(hovered || open ? Palette::Text : Palette::IconIdle);
        draw->AddLine(ImVec2(mark.x - chevron * 0.5f, mark.y - 2.0f), ImVec2(mark.x, mark.y + 2.0f), markColor, 1.6f);
        draw->AddLine(ImVec2(mark.x, mark.y + 2.0f), ImVec2(mark.x + chevron * 0.5f, mark.y - 2.0f), markColor, 1.6f);
        return clicked;
    }

    void ProfilePicker(CrosshairProduct::Configuration& configuration) {
        const ImVec2 anchor(ImGui::GetItemRectMax().x, ImGui::GetItemRectMax().y + 4.0f);
        ImGui::SetNextWindowPos(anchor, ImGuiCond_Appearing, ImVec2(1.0f, 0.0f));
        const float width = (std::min)(300.0f, ImGui::GetIO().DisplaySize.x - 32.0f);
        ImGui::SetNextWindowSize(ImVec2(width, 0.0f));
        // The list spans the pop-up and pads its rows itself, so its scroll bar stands in the padding beside them.
        const ImVec2 padding = ImGui::GetStyle().WindowPadding;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, padding.y));
        const bool open = ImGui::BeginPopup("profilePicker");
        ImGui::PopStyleVar();
        if (!open) return;
        // The list it opens from packs its rows without spacing.
        ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(10.0f, 8.0f));

        if (ImGui::IsWindowAppearing()) ImGui::SetKeyboardFocusHere();
        ImGui::SetCursorPosX(padding.x);
        UiWidgets::SearchField("profileSearch", "Search champions", g_championSearch, sizeof(g_championSearch), width - padding.x * 2.0f);
        ImGuiTextFilter filter(g_championSearch);
        UiWidgets::PrepareSmoothScroll("profileList");
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(padding.x, 0.0f));
        ImGui::BeginChild("profileList", ImVec2(0.0f, (std::min)(360.0f, ImGui::GetIO().DisplaySize.y * 0.45f)), ImGuiChildFlags_AlwaysUseWindowPadding, ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar);
        ImGui::PopStyleVar();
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
        for (const auto& [champion, own] : configuration.champions) {
            if (!filter.PassFilter(champion.c_str())) continue;
            ++matches;
            bool removed = false;
            const char* note = own.useGame ? "Game's crosshair" : nullptr;
            if (activeHasProfile && champion == active) note = "In game";
            if (ProfileRow(champion, champion == g_selectedChampion, note, nullptr, &removed)) {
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
                ImGui::Indent(kListIconInset);
                UiWidgets::SectionHeader("Add a champion");
                ImGui::Unindent(kListIconInset);
                ImGui::Dummy(ImVec2(0.0f, 2.0f));
                labelled = true;
            }
            ++matches;
            if (ProfileRow(champion, false, nullptr, "Add")) {
                configuration.champions.emplace(champion, CrosshairProduct::ChampionCrosshair{configuration.general});
                g_selectedChampion = champion;
                ImGui::CloseCurrentPopup();
            }
        }
        if (matches == 0) UiWidgets::Caption("No matching champions.");

        ImGui::PopStyleVar();
        UiWidgets::ScrollAffordance(0.0f, Palette::Popup);
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::EndPopup();
    }

    // ---- The crosshair being edited ----------------------------------------

    Profile& SelectedProfile(CrosshairProduct::Configuration& configuration) {
        return g_selectedChampion.empty() ? configuration.general : configuration.champions.at(g_selectedChampion).profile;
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

    // Which crosshair the page changes, and a way back to Default.
    void ChampionRow(CrosshairProduct::Configuration& configuration) {
        constexpr const char* reset = "Reset to Default";
        constexpr float spacing = 8.0f;
        CrosshairProduct::ChampionCrosshair* const own = g_selectedChampion.empty() ? nullptr : &configuration.champions.at(g_selectedChampion);
        const bool differs = own && !own->useGame && own->profile != configuration.general;
        const float resetWidth = differs ? UiWidgets::ButtonWidth(reset) + spacing : 0.0f;
        UiWidgets::BeginRow("Crosshair for", "Champions without their own crosshair use the Default one.", resetWidth + ProfileButtonWidth(g_selectedChampion));
        if (differs) {
            if (UiWidgets::Button(reset)) {
                own->profile = configuration.general;
                CrosshairEditor::AdaptTo(OnCanvas(configuration.general).drawing);
            }
            ImGui::SameLine(0.0f, spacing);
        }
        if (ProfileButton(g_selectedChampion)) {
            g_championSearch[0] = '\0';
            ImGui::OpenPopup("profilePicker");
        }
        ProfilePicker(configuration);
        UiWidgets::EndRow();
    }

    // Lets the chosen champion keep the game's crosshair. True while it does.
    bool GameCrosshairRow(CrosshairProduct::Configuration& configuration) {
        if (g_selectedChampion.empty()) return false;
        bool& useGame = configuration.champions.at(g_selectedChampion).useGame;
        SwitchRow("Use the game's crosshair", &useGame, "Turns off Wolper's crosshair and charge ring on this champion.");
        return useGame;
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

    // At the right end of the title before it: adds the crosshair on the canvas to the presets, or takes it off again.
    // It stays on the canvas either way, so nothing is lost.
    void SaveButton(std::vector<std::string>& codes, const std::string& current) {
        constexpr const char* save = "Save as preset";
        constexpr const char* remove = "Remove preset";
        const auto listed = std::find(codes.begin(), codes.end(), current);
        const bool saved = listed != codes.end();
        const bool full = !saved && static_cast<int>(codes.size()) >= kMostSaved;
        const ImVec2 below = ImGui::GetCursorScreenPos();
        const float titleTop = ImGui::GetItemRectMin().y;
        const float width = (std::max)(UiWidgets::ButtonWidth(save), UiWidgets::ButtonWidth(remove));
        ImGui::SetCursorScreenPos(ImVec2(below.x + ImGui::GetContentRegionAvail().x - width, titleTop - 2.0f));
        ImGui::BeginDisabled(full);
        if (UiWidgets::Button(saved ? remove : save, ImVec2(width, 0.0f))) {
            if (saved)
                codes.erase(listed);
            else
                codes.push_back(current);
        }
        ImGui::EndDisabled();
        if (full && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort | ImGuiHoveredFlags_AllowWhenDisabled)) UiWidgets::Tooltip("There is room for 23. Remove one first.");
        ImGui::SetCursorScreenPos(below);
    }

    // Everything that can be put on the canvas with a click: the plain shapes, then the player's own.
    void PresetTiles(std::vector<std::string>& codes, const Profile& stored, Edit& edit) {
        const std::string current = CurrentCode(stored);
        ReadSaved(codes);
        UiWidgets::BeginBlock();
        UiWidgets::SubHeader("Presets");
        SaveButton(codes, current);

        const float side = std::round(ImGui::GetFontSize() * 2.7f);
        const ImVec2 size(side, side);
        const float left = ImGui::GetCursorScreenPos().x;
        // The save button above keeps its column.
        const float right = left + ImGui::GetContentRegionAvail().x - UiWidgets::ButtonWidth("Save as preset") - kTileSpacing * 2.0f;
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
        UiWidgets::EndBlock();
    }

    // ---- Preview -------------------------------------------------------------

    // One preview background choice: a map thumbnail, or the plain card when `texture` is invalid.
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
            draw->AddImageRounded(ImTextureRef(texture), minimum, maximum, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), ImGui::GetColorU32(ImVec4(1.0f, 1.0f, 1.0f, 1.0f)), Metrics::ControlRounding);
        } else {
            draw->AddRectFilled(minimum, maximum, ImGui::GetColorU32(hovered ? Palette::FillHover : Palette::Fill), Metrics::ControlRounding);
            const ImVec2 textSize = ImGui::CalcTextSize(name);
            draw->PushClipRect(minimum, maximum, true);
            draw->AddText(ImVec2(center.x - textSize.x * 0.5f, center.y - textSize.y * 0.5f), ImGui::GetColorU32(selected ? Palette::Text : Palette::TextMuted), name);
            draw->PopClipRect();
        }
        // The chosen background takes the accent ring of a chosen tile.
        if (selected) draw->AddRect(ImVec2(minimum.x + 1.0f, minimum.y + 1.0f), ImVec2(maximum.x - 1.0f, maximum.y - 1.0f), ImGui::GetColorU32(ImGuiCol_SliderGrab), Metrics::ControlRounding - 1.0f, 0, 2.0f);
        ImGui::PopID();
        return clicked;
    }

    // One line of thumbnails of the maps built into this module, led by the plain card.
    void BackgroundSelector(std::string& selected) {
        std::vector<const CrosshairBackgrounds::Map*> maps;
        for (const auto& map : CrosshairBackgrounds::Maps()) {
            if (CrosshairBackgrounds::Available(map.key)) maps.push_back(&map);
        }
        if (maps.empty()) return;

        const auto count = static_cast<float>(maps.size() + 1);
        const float width = std::floor((std::min)((ImGui::GetContentRegionAvail().x - kTileSpacing * (count - 1.0f)) / count, 72.0f));
        const ImVec2 size(width, std::round(width * 9.0f / 16.0f));
        if (BackgroundTile("none", "None", ImTextureID_Invalid, selected.empty(), size)) selected.clear();
        for (const auto* map : maps) {
            ImGui::SameLine(0.0f, kTileSpacing);
            if (BackgroundTile(map->key, map->name, CrosshairBackgrounds::Thumbnail(map->key), selected == map->key, size)) selected = map->key;
        }
    }

    // The crosshair as large as in game, over a map to choose.
    void PreviewCard(std::string& background, const Profile& stored) {
        UiWidgets::BeginCard("preview");
        const ImTextureID texture = background.empty() ? ImTextureID_Invalid : CrosshairBackgrounds::Get(background);
        DrawCrosshairPreview(ImVec2(-1.0f, std::round(ImGui::GetFontSize() * 11.5f)), stored, texture);
        BackgroundSelector(background);
        UiWidgets::EndCard();
    }

    // ---- Settings ------------------------------------------------------------

    int NearestOdd(const float value) {
        return static_cast<int>(std::lround((value - 1.0f) * 0.5f)) * 2 + 1;
    }

    int DotWidth(const float value) {
        return value < 0.5f ? 0 : NearestOdd(value);
    }

    void WriteOdd(const float value, char* buffer, const std::size_t size) {
        std::snprintf(buffer, size, "%d", NearestOdd(value));
    }

    void WriteDotWidth(const float value, char* buffer, const std::size_t size) {
        if (const int width = DotWidth(value))
            std::snprintf(buffer, size, "%d", width);
        else
            std::snprintf(buffer, size, "Off");
    }

    // The measures of the shape on the canvas, whether it came from a preset or was drawn.
    void ShapeSection(Edit& edit) {
        UiWidgets::BeginSection("Shape", "In squares of the canvas. These work while it shows one of the plain presets.");
        Shape shape = g_shape.shape;
        const bool ring = shape.kind == ShapeKind::Circle || shape.kind == ShapeKind::Brackets;
        auto length = static_cast<float>(shape.length);
        auto gap = static_cast<float>(shape.gap);
        auto thickness = static_cast<float>(shape.thickness);
        auto dot = static_cast<float>(shape.dot);
        bool changed = false;
        ImGui::BeginDisabled(!g_shape.known);
        ImGui::BeginDisabled(shape.kind == ShapeKind::Dot);
        changed |= SliderRow("length", ring ? "Radius" : "Length", &length, 1.0f, static_cast<float>(Shape::kMostLength), "%.0f");
        changed |= SliderRow("gap", "Gap", &gap, 0.0f, static_cast<float>(Shape::kMostGap), "%.0f");
        changed |= SliderRow("thickness", "Thickness", &thickness, 1.0f, static_cast<float>(Shape::kMostThickness), WriteOdd);
        ImGui::EndDisabled();
        // A dot on its own cannot be turned off.
        changed |= SliderRow("dot", "Centre dot", &dot, shape.kind == ShapeKind::Dot ? 1.0f : 0.0f, static_cast<float>(Shape::kMostDot), WriteDotWidth);
        ImGui::EndDisabled();
        UiWidgets::EndSection();
        if (!changed) return;

        shape.length = static_cast<int>(std::lround(length));
        shape.gap = static_cast<int>(std::lround(gap));
        shape.thickness = NearestOdd(thickness);
        // The dot comes back in the colour of the lines.
        if (shape.dot == 0) shape.dotColor = shape.color;
        shape.dot = DotWidth(dot);
        const Shape& before = g_shape.shape;
        if (shape.length == before.length && shape.gap == before.gap && shape.thickness == before.thickness && shape.dot == before.dot) return;
        DrawOnCanvas(edit, shape, edit.profile.drawing->colors);
        CrosshairEditor::KeepInView(edit.profile.drawing);
    }

    void LookSection(Profile& profile) {
        UiWidgets::BeginSection("In game");
        static constexpr const char* scales[]{"1x", "2x", "3x", "4x"};
        static_assert(std::size(scales) == Profile::kLargestDrawingScale);
        int scale = profile.drawingScale - 1;
        if (UiWidgets::SegmentedRow("scale", "Size", scales, IM_ARRAYSIZE(scales), &scale, "At 1x every square of the canvas is one pixel of your screen.")) profile.drawingScale = scale + 1;

        static constexpr const char* edges[]{"Smooth", "Sharp"};
        int edge = profile.smoothDrawing ? 0 : 1;
        ImGui::BeginDisabled(profile.drawingScale == 1);
        if (UiWidgets::SegmentedRow("edges", "Edges", edges, IM_ARRAYSIZE(edges), &edge, "Smooth rounds off the steps between squares from 2x up.")) profile.smoothDrawing = edge == 0;
        ImGui::EndDisabled();

        SwitchRow("Outline", &profile.outline);
        if (OverlayMenuTheme::BeginReveal("outline", profile.outline)) {
            static constexpr const char* styles[]{"Soft", "Solid"};
            int style = profile.softOutline ? 0 : 1;
            if (UiWidgets::SegmentedRow("style", "Style", styles, IM_ARRAYSIZE(styles), &style)) profile.softOutline = style == 0;
            SliderRow("thickness", "Thickness", &profile.outlineThickness, 0.5f, 4.0f, "%.1f");
            UiWidgets::ColorRow("color", "Colour", profile.outlineColor.data(), true);
            OverlayMenuTheme::EndReveal();
        }
        UiWidgets::EndSection();
    }

    // One field for sharing: it shows the current crosshair's code, and a
    // valid code typed or pasted into it is applied right away.
    void ShareSection(const Profile& stored, Edit& edit) {
        UiWidgets::BeginSection("Share code", "Copy it to share this crosshair, or paste one over it to use that.");
        UiWidgets::BeginBlock();
        // Resync only while the field is idle so typing is never overwritten.
        if (!g_codeEditing) {
            const std::string& code = CurrentCode(stored);
            const std::size_t length = (std::min)(code.size(), sizeof(g_codeText) - 1);
            std::memcpy(g_codeText, code.data(), length);
            g_codeText[length] = '\0';
            g_codeError = nullptr;
        }
        if (UiWidgets::TextField("##shareCode", "Paste a crosshair code", g_codeText, sizeof(g_codeText), ImGuiInputTextFlags_AutoSelectAll)) {
            const auto decoded = CrosshairProduct::ShareCode::Decode(g_codeText);
            g_codeError = decoded || !g_codeText[0] ? nullptr : decoded.error;
            if (decoded) Replace(edit, decoded.profile);
        }
        g_codeEditing = ImGui::IsItemActive();
        if (g_codeError) {
            ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ImGui::GetColorU32(Palette::Warning), ImGui::GetStyle().FrameRounding, 0, 1.5f);
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(Palette::Warning));
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(g_codeError);
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
        }
        UiWidgets::EndBlock();
        UiWidgets::EndSection();
    }

    void ChargeSection(CrosshairProduct::ChargeSettings& charge) {
        ImGui::PushID("charge");
        UiWidgets::BeginSection("All crosshairs");
        SwitchRow("Charge ring", &charge.enabled, "Shows the shrinking ring while charging shots on Sha Lin, Atlas, and Imani's fire stance.");
        if (OverlayMenuTheme::BeginReveal("settings", charge.enabled)) {
            SliderRow("thickness", "Thickness", &charge.thickness, 1.0f, 8.0f, "%.1f");
            SwitchRow("Own colour", &charge.customColor);
            if (OverlayMenuTheme::BeginReveal("customColor", charge.customColor)) {
                UiWidgets::ColorRow("color", "Colour", charge.color.data(), true);
                OverlayMenuTheme::EndReveal();
            }
            OverlayMenuTheme::EndReveal();
        }
        UiWidgets::EndSection();
        ImGui::PopID();
    }

    // ---- Page ------------------------------------------------------------------

    void SavedDataSection() {
        static constexpr SavedData::Kind kSaved[] = {
            {
                .label = "Your presets",
                .one = "preset",
                .many = "presets",
                .consequence = "Your crosshair stays as it is.",
                .measure = [] { return SavedData::Amount{CrosshairProduct::GetConfiguration().saved.size()}; },
                .remove =
                    [] {
                        auto configuration = CrosshairProduct::GetConfiguration();
                        configuration.saved.clear();
                        CrosshairProduct::SetConfiguration(std::move(configuration));
                        return std::size_t{0};
                    },
                .inSettings = true,
            },
            {
                .label = "Champions' own crosshairs",
                .one = "crosshair",
                .many = "crosshairs",
                .consequence = "These champions use the Default one again.",
                .measure = [] { return SavedData::Amount{CrosshairProduct::GetConfiguration().champions.size()}; },
                .remove =
                    [] {
                        auto configuration = CrosshairProduct::GetConfiguration();
                        configuration.champions.clear();
                        CrosshairProduct::SetConfiguration(std::move(configuration));
                        return std::size_t{0};
                    },
                .inSettings = true,
            },
        };
        SavedData::Section(kSaved);
    }

    void RenderSettings(CrosshairProduct::Configuration& configuration, const Profile& stored, Edit& edit) {
        PreviewCard(configuration.previewBackground, stored);
        ShapeSection(edit);
        LookSection(edit.profile);
        ShareSection(stored, edit);
        ChargeSection(configuration.charge);
        SavedDataSection();
    }

    // The canvas on the left, where it stays in view while the page scrolls, and the settings on the right; one column
    // when the page is narrow.
    void RenderColumns(CrosshairProduct::Configuration& configuration, const Profile& stored, Edit& edit) {
        const float font = ImGui::GetFontSize();
        const float gap = std::round(font * 1.4f);
        const float margin = std::round(font * 0.8f);
        const float available = ImGui::GetContentRegionAvail().x;
        // The narrowest that keeps a slider beside its label.
        const float settingsWidth = std::round(font * 27.2f);
        const float canvasWidth = available - settingsWidth - gap;
        const float room = ImGui::GetWindowHeight() - Metrics::DockHeight - margin * 2.0f;
        if (canvasWidth < font * 31.0f) {
            CrosshairEditor::Render(g_selectedChampion, edit, room);
            ImGui::Spacing();
            RenderSettings(configuration, stored, edit);
            return;
        }

        const ImVec2 start = ImGui::GetCursorScreenPos();
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        ImGui::SetCursorScreenPos(ImVec2(start.x + canvasWidth + gap, start.y));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::BeginChild("##settings", ImVec2(settingsWidth, 0.0f), ImGuiChildFlags_AutoResizeY, flags);
        ImGui::PopStyleVar();
        RenderSettings(configuration, stored, edit);
        ImGui::EndChild();
        const ImVec2 afterSettings = ImGui::GetCursorScreenPos();
        const float settingsBottom = ImGui::GetItemRectMax().y;

        // The canvas sticks below the top of the page and stops at the end of the settings. One that does not fit above
        // the dock sticks by its foot.
        static float canvasHeight = 0.0f;
        const float stuck = ImGui::GetWindowPos().y + margin + (std::min)(room - canvasHeight, 0.0f);
        const float top = (std::max)(start.y, (std::min)(stuck, settingsBottom - canvasHeight));
        ImGui::SetCursorScreenPos(ImVec2(start.x, std::floor(top)));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::BeginChild("##canvasColumn", ImVec2(canvasWidth, 0.0f), ImGuiChildFlags_AutoResizeY, flags);
        ImGui::PopStyleVar();
        CrosshairEditor::Render(g_selectedChampion, edit, room);
        ImGui::EndChild();
        canvasHeight = ImGui::GetItemRectSize().y;
        ImGui::SetCursorScreenPos(ImVec2(start.x, (std::max)(afterSettings.y, ImGui::GetCursorScreenPos().y)));
    }

    void RenderSection() {
        const auto saved = CrosshairProduct::GetConfiguration();
        auto configuration = saved;
        if (!g_selectedChampion.empty() && !configuration.champions.contains(g_selectedChampion)) g_selectedChampion.clear();
        UiWidgets::PageHeader("Crosshair", "Pick a preset, then draw on it.", &configuration.enabled);

        UiWidgets::BeginSection();
        ChampionRow(configuration);
        if (GameCrosshairRow(configuration)) {
            UiWidgets::EndSection();
            ChargeSection(configuration.charge);
            SavedDataSection();
            if (configuration != saved) CrosshairProduct::SetConfiguration(std::move(configuration));
            return;
        }
        Profile& stored = SelectedProfile(configuration);
        CrosshairHistory::Open(g_selectedChampion, stored);
        ImGui::PushID(g_selectedChampion.empty() ? "generalProfile" : g_selectedChampion.c_str());
        const Profile opened = OnCanvas(stored);
        Edit edit{opened, std::nullopt};
        ReadShape(stored, edit);
        const bool reading = UiWidgets::ReadingForSearch();
        if (!reading) PresetTiles(configuration.saved, stored, edit);
        ImGui::PopID();
        UiWidgets::EndSection();
        ImGui::Spacing();
        ImGui::Spacing();

        ImGui::PushID(g_selectedChampion.empty() ? "generalProfile" : g_selectedChampion.c_str());
        if (reading)
            RenderSettings(configuration, stored, edit);
        else
            RenderColumns(configuration, stored, edit);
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
