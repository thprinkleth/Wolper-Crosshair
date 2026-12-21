#include "CrosshairUi.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <numbers>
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
#include "src/Game/GameContext.h"
#include "src/Overlay/ChampionPortraits.h"
#include "src/Overlay/OverlayMenuTheme.h"
#include "src/Overlay/UiColor.h"
#include "src/Overlay/UiFeedback.h"
#include "src/Overlay/UiWidgets.h"
#include "src/Runtime/ProductUiSupport.h"
#include "src/State/OverlayState.h"

namespace {
    namespace Metrics = OverlayMenuTheme::Metrics;
    namespace Palette = OverlayMenuTheme::Palette;
    using UiWidgets::SliderRow;
    using UiWidgets::SwitchRow;

    constexpr float kListIconSize = 24.0f;

    std::string g_selectedChampion;
    char g_championSearch[64]{};
    char g_codeText[CrosshairProduct::ShareCode::kMaxLength + 1]{};
    const char* g_codeError = nullptr;
    bool g_codeEditing = false;

    constexpr int kMostSaved = 23;

    struct SavedCrosshair {
        std::string code;
        // Empty when a newer version wrote the code.
        std::optional<CrosshairProduct::Profile> profile;
    };

    // The saved codes, read once.
    std::vector<SavedCrosshair> g_saved;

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
                UiWidgets::SectionHeader("Add a champion");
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

        ImGui::PopStyleVar();
        UiWidgets::ScrollAffordance(0.0f, Palette::Popup);
        ImGui::EndChild();
        ImGui::PopStyleVar();
        ImGui::EndPopup();
    }

    // Which profile the settings below change, and a way back to Default.
    void ProfileSection(CrosshairProduct::Configuration& configuration) {
        UiWidgets::BeginSection("Profile");
        UiWidgets::BeginRow("Editing", "Champions without their own crosshair use the Default one.", ProfileButtonWidth(g_selectedChampion));
        if (ProfileButton(g_selectedChampion)) {
            g_championSearch[0] = '\0';
            ImGui::OpenPopup("profilePicker");
        }
        ProfilePicker(configuration);
        UiWidgets::EndRow();
        if (!g_selectedChampion.empty() && configuration.champions.at(g_selectedChampion) != configuration.general) {
            if (UiWidgets::ActionRow("Reset to Default")) {
                configuration.champions.at(g_selectedChampion) = configuration.general;
                CrosshairEditor::AdaptTo(configuration.general.drawing);
            }
        }
        UiWidgets::EndSection();
    }

    void DrawStyleIcon(ImDrawList* drawList, ImVec2 center, float size, CrosshairProduct::Style style, ImU32 color) {
        const float gap = size * 0.4f;
        const float length = size;
        constexpr float thickness = 1.8f;
        const auto arm = [&](float angle) {
            const ImVec2 unit(std::cos(angle), std::sin(angle));
            drawList->AddLine(ImVec2(center.x + unit.x * gap, center.y + unit.y * gap), ImVec2(center.x + unit.x * (gap + length), center.y + unit.y * (gap + length)), color, thickness);
        };
        constexpr float pi = std::numbers::pi_v<float>;
        switch (style) {
            case CrosshairProduct::Style::Dot:
                drawList->AddCircleFilled(center, size * 0.42f, color, 16);
                break;
            case CrosshairProduct::Style::Circle:
                drawList->AddCircle(center, gap + length * 0.75f, color, 28, thickness);
                break;
            case CrosshairProduct::Style::XShape:
                arm(pi * 0.25f);
                arm(pi * 0.75f);
                arm(pi * 1.25f);
                arm(pi * 1.75f);
                break;
            case CrosshairProduct::Style::Chevron: {
                constexpr float diagonal = 0.70710678f;
                const float outer = (gap + length) * diagonal;
                const float inner = gap * diagonal;
                drawList->AddLine(ImVec2(center.x - inner, center.y + inner), ImVec2(center.x - outer, center.y - outer), color, thickness);
                drawList->AddLine(ImVec2(center.x + inner, center.y + inner), ImVec2(center.x + outer, center.y - outer), color, thickness);
                break;
            }
            case CrosshairProduct::Style::Drawn:
                CrosshairEditor::DrawPencil(drawList, center, size, color);
                break;
            case CrosshairProduct::Style::Cross:
            default:
                arm(0.0f);
                arm(pi * 0.5f);
                arm(pi);
                arm(pi * 1.5f);
                break;
        }
    }

    void DrawStyleTileIcon(ImDrawList* drawList, const ImVec2 center, const float size, const ImU32 color, const int style) {
        DrawStyleIcon(drawList, center, size, static_cast<CrosshairProduct::Style>(style), color);
    }

    void ChooseStyle(CrosshairProduct::Profile& profile, const CrosshairProduct::Style style) {
        // The first drawing starts as the crosshair it replaces.
        if (style == CrosshairProduct::Style::Drawn && !profile.drawing) {
            profile.drawing = CrosshairProduct::SharedDrawing(DrawingFromShapes(profile));
            CrosshairEditor::AdaptTo(profile.drawing);
        }
        profile.style = style;
    }

    // Puts a crosshair read from a code in the place of the edited one.
    void Apply(CrosshairProduct::Profile& profile, const CrosshairProduct::Profile& chosen) {
        const CrosshairProduct::Profile before = profile;
        profile = chosen;
        if (chosen.drawing) {
            CrosshairEditor::AdaptTo(chosen.drawing);
            return;
        }
        // Codes of the other styles carry no drawing; the one made here stays for later.
        profile.drawing = before.drawing;
        profile.drawingScale = before.drawingScale;
        profile.smoothDrawing = before.smoothDrawing;
    }

    void CrosshairStyleSelector(CrosshairProduct::Profile& profile) {
        struct Item {
            CrosshairProduct::Style style;
            const char* name;
        };
        static const Item items[] = {
            {CrosshairProduct::Style::Cross, "Cross"}, {CrosshairProduct::Style::Dot, "Dot"}, {CrosshairProduct::Style::Circle, "Circle"}, {CrosshairProduct::Style::XShape, "X"}, {CrosshairProduct::Style::Chevron, "Chevron"}, {CrosshairProduct::Style::Drawn, "Draw your own"},
        };
        constexpr int count = IM_ARRAYSIZE(items);
        constexpr float spacing = 6.0f;
        const float box = std::round(ImGui::GetFrameHeight() * 1.5f);
        UiWidgets::BeginRow("Shape", nullptr, box * count + spacing * (count - 1), box);
        for (int index = 0; index < count; ++index) {
            if (UiWidgets::ChoiceTile(items[index].name, items[index].name, profile.style == items[index].style, ImVec2(box, box), DrawStyleTileIcon, static_cast<int>(items[index].style))) ChooseStyle(profile, items[index].style);
            if (index < count - 1) ImGui::SameLine(0.0f, spacing);
        }
        UiWidgets::EndRow();
    }

    // The edited crosshair's share code. A large drawing's takes long to work out, so it waits until a change is
    // finished.
    const std::string& CurrentCode(const CrosshairProduct::Profile& profile) {
        static CrosshairProduct::Profile known;
        static std::string code;
        if (code.empty() || (profile != known && !ImGui::IsAnyItemActive())) {
            code = CrosshairProduct::ShareCode::Encode(profile);
            known = profile;
        }
        return code;
    }

    // One field for sharing: it shows the current crosshair's code, and a
    // valid code typed or pasted into it is applied right away.
    void CodeField(CrosshairProduct::Profile& profile) {
        // Resync only while the field is idle so typing is never overwritten.
        if (!g_codeEditing) {
            const std::string& code = CurrentCode(profile);
            const std::size_t length = (std::min)(code.size(), sizeof(g_codeText) - 1);
            std::memcpy(g_codeText, code.data(), length);
            g_codeText[length] = '\0';
            g_codeError = nullptr;
        }
        if (UiWidgets::TextField("##shareCode", "Paste a crosshair code", g_codeText, sizeof(g_codeText), ImGuiInputTextFlags_AutoSelectAll)) {
            const auto decoded = CrosshairProduct::ShareCode::Decode(g_codeText);
            g_codeError = decoded || !g_codeText[0] ? nullptr : decoded.error;
            if (decoded) Apply(profile, decoded.profile);
        }
        g_codeEditing = ImGui::IsItemActive();
        if (!g_codeEditing && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayShort)) UiWidgets::Tooltip("Copy to share, or paste a code to apply it.");
        if (g_codeError) {
            ImGui::GetWindowDrawList()->AddRect(ImGui::GetItemRectMin(), ImGui::GetItemRectMax(), ImGui::GetColorU32(Palette::Warning), ImGui::GetStyle().FrameRounding, 0, 1.5f);
            ImGui::PushStyleColor(ImGuiCol_Text, ImGui::ColorConvertU32ToFloat4(Palette::Warning));
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(g_codeError);
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
        }
    }

    // Rows of equal tiles, as many side by side as fit at `smallest` wide. Call Place before each tile.
    class TileGrid {
    public:
        static constexpr float kSpacing = 6.0f;

        TileGrid(const int count, const float smallest, const float largest) {
            const float available = ImGui::GetContentRegionAvail().x;
            m_columns = std::clamp(static_cast<int>((available + kSpacing) / (smallest + kSpacing)), 1, count);
            m_width = std::floor((std::min)((available - kSpacing * static_cast<float>(m_columns - 1)) / static_cast<float>(m_columns), largest));
            ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2(kSpacing, kSpacing));
        }
        ~TileGrid() {
            ImGui::PopStyleVar();
        }
        TileGrid(const TileGrid&) = delete;
        TileGrid& operator=(const TileGrid&) = delete;

        void Place(const int index) const {
            if (index % m_columns != 0) ImGui::SameLine();
        }
        float Width() const {
            return m_width;
        }

    private:
        int m_columns = 1;
        float m_width = 0.0f;
    };

    void ReadSaved(const std::vector<std::string>& codes) {
        if (std::equal(codes.begin(), codes.end(), g_saved.begin(), g_saved.end(), [](const std::string& code, const SavedCrosshair& saved) { return code == saved.code; })) return;
        g_saved.clear();
        for (const std::string& code : codes) {
            auto decoded = CrosshairProduct::ShareCode::Decode(code);
            g_saved.push_back({code, decoded ? std::optional(std::move(decoded.profile)) : std::nullopt});
        }
    }

    void DrawSavedIcon(ImDrawList* draw, const ImVec2 center, const float size, const ImU32, const int index) {
        DrawCrosshairIcon(draw, center, size * 1.7f, *g_saved[static_cast<std::size_t>(index)].profile);
    }

    void DrawPlusOrMinus(ImDrawList* draw, const ImVec2 center, const float size, const ImU32 color, const int plus) {
        const float arm = size * 0.65f;
        draw->AddLine(ImVec2(center.x - arm, center.y), ImVec2(center.x + arm, center.y), color, 1.8f);
        if (plus) draw->AddLine(ImVec2(center.x, center.y - arm), ImVec2(center.x, center.y + arm), color, 1.8f);
    }

    // The player's own crosshairs to choose from. The last tile saves the edited one, or takes it off the list again
    // while it is on it; either way it stays the one being edited.
    void SavedCrosshairs(std::vector<std::string>& codes, CrosshairProduct::Profile& profile) {
        const std::string current = CurrentCode(profile);
        ReadSaved(codes);
        const TileGrid grid(kMostSaved + 1, 44.0f, 60.0f);
        const ImVec2 size(grid.Width(), grid.Width());
        int place = 0;
        for (std::size_t index = 0; index < g_saved.size(); ++index) {
            const SavedCrosshair& saved = g_saved[index];
            if (!saved.profile) continue;
            grid.Place(place++);
            if (UiWidgets::ChoiceTile(saved.code.c_str(), nullptr, saved.code == current, size, DrawSavedIcon, static_cast<int>(index))) Apply(profile, *saved.profile);
        }

        const auto listed = std::find(codes.begin(), codes.end(), current);
        const bool save = listed == codes.end();
        const bool full = save && static_cast<int>(codes.size()) >= kMostSaved;
        grid.Place(place);
        ImGui::BeginDisabled(full);
        if (UiWidgets::ChoiceTile("save", save ? "Save this crosshair" : "Remove from saved", false, size, DrawPlusOrMinus, save ? 1 : 0)) {
            if (save)
                codes.push_back(current);
            else
                codes.erase(listed);
        }
        ImGui::EndDisabled();
    }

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

    // Thumbnails of the maps built into this module, led by the plain card.
    void BackgroundSelector(std::string& selected) {
        std::vector<const CrosshairBackgrounds::Map*> maps;
        for (const auto& map : CrosshairBackgrounds::Maps()) {
            if (CrosshairBackgrounds::Available(map.key)) maps.push_back(&map);
        }
        if (maps.empty()) return;

        const int count = static_cast<int>(maps.size()) + 1;
        const TileGrid grid(count, 56.0f, 72.0f);
        const ImVec2 size(grid.Width(), std::round(grid.Width() * 9.0f / 16.0f));
        for (int index = 0; index < count; ++index) {
            grid.Place(index);
            if (index == 0) {
                if (BackgroundTile("none", "None", ImTextureID_Invalid, selected.empty(), size)) selected.clear();
                continue;
            }
            const auto* map = maps[index - 1];
            if (BackgroundTile(map->key, map->name, CrosshairBackgrounds::Thumbnail(map->key), selected == map->key, size)) selected = map->key;
        }
    }

    // Undo and redo at the right end of the card's title line, for every change to the crosshair.
    void HistoryButtons(CrosshairProduct::Profile& profile) {
        const bool undoKey = CrosshairUi::ShortcutPressed(ImGuiMod_Ctrl | ImGuiKey_Z);
        const bool redoKey = CrosshairUi::ShortcutPressed(ImGuiMod_Ctrl | ImGuiKey_Y) || CrosshairUi::ShortcutPressed(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z);
        constexpr float spacing = 4.0f;
        const float button = ImGui::GetFrameHeight();
        const ImVec2 below = ImGui::GetCursorScreenPos();
        const float titleMiddle = (ImGui::GetItemRectMin().y + ImGui::GetItemRectMax().y) * 0.5f;
        ImGui::SetCursorScreenPos(ImVec2(below.x + ImGui::GetContentRegionAvail().x - button * 2.0f - spacing, std::floor(titleMiddle - button * 0.5f)));
        ImGui::BeginDisabled(!CrosshairHistory::CanUndo());
        if (UiWidgets::IconButton("undo", UiWidgets::Icon::Undo, "Undo (Ctrl+Z)") || undoKey) CrosshairHistory::Undo(profile);
        ImGui::EndDisabled();
        ImGui::SameLine(0.0f, spacing);
        ImGui::BeginDisabled(!CrosshairHistory::CanRedo());
        if (UiWidgets::IconButton("redo", UiWidgets::Icon::Redo, "Redo (Ctrl+Y)") || redoKey) CrosshairHistory::Redo(profile);
        ImGui::EndDisabled();
        ImGui::SetCursorScreenPos(below);
    }

    // The preview card: the crosshair over the chosen background, the
    // backgrounds to choose from, the share code, and the saved crosshairs.
    // The picture is up to `largest` tall, and down to half of that to keep
    // the card within `room`. Returns the card's height.
    float PreviewCard(CrosshairProduct::Configuration& configuration, CrosshairProduct::Profile& profile, const float largest, const float room) {
        // The card without its picture, as the last frame laid it out.
        static float rest = 0.0f;
        const float height = std::round(std::clamp(room - rest, largest * 0.5f, largest));
        std::string& background = configuration.previewBackground;
        UiWidgets::BeginCard("preview");
        const float padding = ImGui::GetCursorPosY();
        UiWidgets::SubHeader("Preview");
        HistoryButtons(profile);
        const ImTextureID texture = background.empty() ? ImTextureID_Invalid : CrosshairBackgrounds::Get(background);
        DrawCrosshairPreview(ImVec2(-1.0f, height), profile, texture);
        BackgroundSelector(background);
        ImGui::Spacing();
        UiWidgets::SubHeader("Share code");
        CodeField(profile);
        ImGui::Spacing();
        UiWidgets::SubHeader("Saved");
        SavedCrosshairs(configuration.saved, profile);
        const float cardHeight = ImGui::GetCursorPosY() - TileGrid::kSpacing + padding;
        UiWidgets::EndCard();
        rest = cardHeight - height;
        return cardHeight;
    }

    CrosshairProduct::Profile& SelectedProfile(CrosshairProduct::Configuration& configuration) {
        return g_selectedChampion.empty() ? configuration.general : configuration.champions.at(g_selectedChampion);
    }

    void ColorControls(std::array<float, 4>& color) {
        UiWidgets::ColorRow("color", "Colour", color.data(), false);
        float opacity = color[3] * 100.0f;
        if (SliderRow("opacity", "Opacity", &opacity, 0.0f, 100.0f, "%.0f%%")) color[3] = opacity * 0.01f;
    }

    void ArmControls(std::array<bool, 4>& arms, const bool xShape = false) {
        static constexpr const char* labels[]{"Right", "Bottom", "Left", "Top"};
        constexpr float spacing = 6.0f;
        constexpr int count = IM_ARRAYSIZE(labels);
        const float width = std::round(ImGui::GetFontSize() * 4.2f);
        UiWidgets::BeginRow("Arms", nullptr, width * count + spacing * (count - 1));
        for (int index = 0; index < count; ++index) {
            if (index > 0) ImGui::SameLine(0.0f, spacing);
            if (UiWidgets::ChoiceTile(labels[index], labels[index], arms[index], ImVec2(width, ImGui::GetFrameHeight()))) arms[index] = !arms[index];
        }
        UiWidgets::EndRow();
    }

    void ShapeControls(CrosshairProduct::Profile& profile) {
        if (profile.style == CrosshairProduct::Style::Dot) return;
        const bool circle = profile.style == CrosshairProduct::Style::Circle;
        const bool hasArms = profile.style == CrosshairProduct::Style::Cross || profile.style == CrosshairProduct::Style::XShape;
        ImGui::PushID("shape");
        UiWidgets::BeginSection(circle ? "Circle" : "Inner lines");
        SwitchRow(circle ? "Show the circle" : "Show inner lines", &profile.innerLines);
        if (OverlayMenuTheme::BeginReveal("settings", profile.innerLines)) {
            SliderRow("size", circle ? "Radius" : "Length", &profile.size, 1.0f, 30.0f, "%.0f");
            SliderRow("gap", "Gap", &profile.gap, 0.0f, 20.0f, "%.0f", nullptr);
            SliderRow("thickness", "Thickness", &profile.thickness, 1.0f, 8.0f, "%.1f");
            if (hasArms) ArmControls(profile.arms, profile.style == CrosshairProduct::Style::XShape);
            OverlayMenuTheme::EndReveal();
        }
        UiWidgets::EndSection();
        ImGui::PopID();
    }

    void OuterLineControls(CrosshairProduct::OuterLines& outer) {
        ImGui::PushID("outer");
        UiWidgets::BeginSection("Outer lines");
        SwitchRow("Show outer lines", &outer.enabled);
        if (OverlayMenuTheme::BeginReveal("settings", outer.enabled)) {
            SliderRow("size", "Length", &outer.size, 1.0f, 30.0f, "%.0f");
            SliderRow("gap", "Gap", &outer.gap, 0.0f, 40.0f, "%.0f");
            SliderRow("thickness", "Thickness", &outer.thickness, 1.0f, 8.0f, "%.1f");
            ArmControls(outer.arms);
            ColorControls(outer.color);
            OverlayMenuTheme::EndReveal();
        }
        UiWidgets::EndSection();
        ImGui::PopID();
    }

    void DotControls(CrosshairProduct::Profile& profile) {
        ImGui::PushID("dot");
        UiWidgets::BeginSection("Centre dot");
        const bool dotStyle = profile.style == CrosshairProduct::Style::Dot;
        if (!dotStyle) SwitchRow("Show a centre dot", &profile.centerDot);
        if (OverlayMenuTheme::BeginReveal("settings", dotStyle || profile.centerDot)) {
            static constexpr const char* shapes[]{"Round", "Square"};
            int shape = profile.squareDot ? 1 : 0;
            if (UiWidgets::SegmentedRow("shape", "Shape", shapes, IM_ARRAYSIZE(shapes), &shape)) profile.squareDot = shape == 1;
            SliderRow("size", "Size", &profile.dotSize, 1.0f, 8.0f, "%.1f");
            SwitchRow("Own colour", &profile.customDotColor);
            if (OverlayMenuTheme::BeginReveal("customColor", profile.customDotColor)) {
                ColorControls(profile.dotColor);
                OverlayMenuTheme::EndReveal();
            }
            OverlayMenuTheme::EndReveal();
        }
        UiWidgets::EndSection();
        ImGui::PopID();
    }

    void OutlineControls(CrosshairProduct::Profile& profile) {
        ImGui::PushID("outline");
        UiWidgets::BeginSection("Outline");
        SwitchRow("Show an outline", &profile.outline);
        if (OverlayMenuTheme::BeginReveal("settings", profile.outline)) {
            static constexpr const char* styles[]{"Soft", "Solid"};
            int style = profile.softOutline ? 0 : 1;
            if (UiWidgets::SegmentedRow("style", "Style", styles, IM_ARRAYSIZE(styles), &style)) profile.softOutline = style == 0;
            SliderRow("thickness", "Thickness", &profile.outlineThickness, 0.5f, 4.0f, "%.1f");
            ColorControls(profile.outlineColor);
            OverlayMenuTheme::EndReveal();
        }
        UiWidgets::EndSection();
        ImGui::PopID();
    }

    void ChargeControls(CrosshairProduct::ChargeSettings& charge) {
        ImGui::PushID("charge");
        UiWidgets::BeginSection("Charge ring");
        SwitchRow("Show a charge ring", &charge.enabled, "Shows the shrinking ring while charging shots on Sha Lin, Atlas, and Imani's fire stance.");
        if (OverlayMenuTheme::BeginReveal("settings", charge.enabled)) {
            SliderRow("thickness", "Thickness", &charge.thickness, 1.0f, 8.0f, "%.1f");
            SwitchRow("Own colour", &charge.customColor);
            if (OverlayMenuTheme::BeginReveal("customColor", charge.customColor)) {
                ColorControls(charge.color);
                OverlayMenuTheme::EndReveal();
            }
            OverlayMenuTheme::EndReveal();
        }
        UiWidgets::EndSection();
        ImGui::PopID();
    }

    // The profile, shape, colour, and line settings. With `inlinePreview`
    // the preview card comes first in the same column.
    void RenderSettings(CrosshairProduct::Configuration& configuration, const bool inlinePreview) {
        ProfileSection(configuration);
        auto& profile = SelectedProfile(configuration);
        CrosshairHistory::Open(g_selectedChampion, profile);
        ImGui::PushID(g_selectedChampion.empty() ? "generalProfile" : g_selectedChampion.c_str());
        if (inlinePreview) {
            ImGui::Spacing();
            PreviewCard(configuration, profile, 180.0f, FLT_MAX);
        }
        UiWidgets::BeginSection("Look");
        CrosshairStyleSelector(profile);
        const bool drawn = profile.style == CrosshairProduct::Style::Drawn;
        if (!drawn) ColorControls(profile.color);
        UiWidgets::EndSection();
        if (drawn) {
            CrosshairEditor::Render(g_selectedChampion, profile);
        } else {
            ShapeControls(profile);
            OuterLineControls(profile.outer);
            DotControls(profile);
        }
        OutlineControls(profile);
        ImGui::PopID();
        ChargeControls(configuration.charge);
    }

    // Settings on the left and the preview card on the right, where it stays
    // in view while the page scrolls; one column when the page is narrow.
    void RenderLayout(CrosshairProduct::Configuration& configuration) {
        const float gap = std::round(ImGui::GetFontSize() * 1.4f);
        const float minimumSettingsWidth = ImGui::GetFontSize() * 26.0f;
        const float available = ImGui::GetContentRegionAvail().x;
        const float previewWidth = std::clamp(available * 0.36f, 260.0f, 340.0f);
        if (available - previewWidth - gap < minimumSettingsWidth) {
            RenderSettings(configuration, true);
            return;
        }

        const ImVec2 start = ImGui::GetCursorScreenPos();
        const ImGuiWindowFlags flags = ImGuiWindowFlags_NoBackground | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse;
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::BeginChild("##settings", ImVec2(available - previewWidth - gap, 0.0f), ImGuiChildFlags_AutoResizeY, flags);
        ImGui::PopStyleVar();
        RenderSettings(configuration, false);
        ImGui::EndChild();
        const ImVec2 afterSettings = ImGui::GetCursorScreenPos();
        const float settingsBottom = ImGui::GetItemRectMax().y;

        // The card lines up with the first list, then sticks below the top
        // of the page while it scrolls, and stops at the end of the settings.
        // One that does not fit above the dock sticks by its foot.
        static float previewHeight = 0.0f;
        const float margin = std::round(ImGui::GetFontSize() * 1.2f);
        const float room = ImGui::GetWindowHeight() - Metrics::DockHeight - margin * 2.0f;
        const float firstList = start.y + std::round(ImGui::GetFontSize() * 0.7f) + std::round(ImGui::GetFontSize() * 0.86f) + ImGui::GetStyle().ItemSpacing.y * 2.0f;
        const float stuck = ImGui::GetWindowPos().y + margin + (std::min)(room - previewHeight, 0.0f);
        const float top = (std::max)(firstList, (std::min)(stuck, settingsBottom - previewHeight));
        ImGui::SetCursorScreenPos(ImVec2(start.x + available - previewWidth, top));
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(0.0f, 0.0f));
        ImGui::BeginChild("##preview", ImVec2(previewWidth, 0.0f), ImGuiChildFlags_AutoResizeY, flags);
        ImGui::PopStyleVar();
        auto& profile = SelectedProfile(configuration);
        ImGui::PushID(g_selectedChampion.empty() ? "generalProfile" : g_selectedChampion.c_str());
        previewHeight = PreviewCard(configuration, profile, std::round(previewWidth * 0.75f), room);
        ImGui::PopID();
        ImGui::EndChild();
        // The page continues under the settings, not under the card.
        ImGui::SetCursorScreenPos(afterSettings);
    }

    void RenderSection() {
        const auto saved = CrosshairProduct::GetConfiguration();
        auto configuration = saved;
        if (!g_selectedChampion.empty() && !configuration.champions.contains(g_selectedChampion)) g_selectedChampion.clear();
        UiWidgets::PageHeader("Crosshair", "Your own crosshair, per champion if you like.", &configuration.enabled);
        RenderLayout(configuration);
        CrosshairHistory::Keep(SelectedProfile(configuration));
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

    bool ShortcutPressed(const ImGuiKeyChord chord) {
        if (UiWidgets::ReadingForSearch() || ImGui::GetIO().WantTextInput || ImGui::IsAnyItemActive()) return false;
        return ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && ImGui::IsKeyChordPressed(chord);
    }

    void __cdecl RenderOverlay(ImGuiContext* context, ImGuiMemAllocFunc allocate, ImGuiMemFreeFunc free, void* userData, bool) {
        if (!context) return;
        ProductUiSupport::ImGuiHostContext host(context, allocate, free, userData);
        DrawCrosshair();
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
