#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>

#include "ext/json.hpp"
#include "src/CrosshairState.h"
#include "src/Presets.h"
#include "src/Settings/Settings.h"

namespace {
    using Json = nlohmann::json;
    using CrosshairProduct::Drawing;
    using CrosshairProduct::Profile;
    using CrosshairProduct::SharedDrawing;

    template<typename T>
    void ReadValue(const Json& object, const char* key, T& value) {
        try {
            if (object.contains(key)) value = object.at(key).get<T>();
        } catch (...) {
        }
    }

    void ReadFloat(const Json& object, const char* key, float& value, const float minimum, const float maximum) {
        const auto entry = object.find(key);
        if (entry == object.end() || !entry->is_number()) return;
        float candidate = value;
        ReadValue(object, key, candidate);
        if (std::isfinite(candidate)) value = std::clamp(candidate, minimum, maximum);
    }

    void ReadColor(const Json& object, const char* key, std::array<float, 4>& color) {
        const auto entry = object.find(key);
        if (entry == object.end() || !entry->is_array() || entry->size() != color.size()) return;
        if (!std::all_of(entry->begin(), entry->end(), [](const Json& channel) { return channel.is_number(); })) return;
        auto candidate = color;
        ReadValue(object, key, candidate);
        for (std::size_t index = 0; index < color.size(); ++index) {
            if (std::isfinite(candidate[index])) color[index] = std::clamp(candidate[index], 0.0f, 1.0f);
        }
    }

    void ReadArms(const Json& object, const char* key, std::array<bool, 4>& arms) {
        const auto entry = object.find(key);
        if (entry == object.end() || !entry->is_array() || entry->size() != arms.size()) return;
        if (!std::all_of(entry->begin(), entry->end(), [](const Json& arm) { return arm.is_boolean(); })) return;
        ReadValue(object, key, arms);
    }

    // A colour as eight hexadecimal digits: red, green, blue, alpha.
    std::string ColorText(const std::uint32_t color) {
        char text[9];
        std::snprintf(text, sizeof(text), "%08lX", _byteswap_ulong(color));
        return text;
    }

    void ReadColorText(const std::string& text, std::uint32_t& color) {
        std::uint32_t value = 0;
        const char* const end = text.data() + text.size();
        const auto [last, error] = std::from_chars(text.data(), end, value, 16);
        if (text.size() == 8 && error == std::errc{} && last == end) color = _byteswap_ulong(value);
    }

    SharedDrawing LoadDrawing(const Json& object) {
        const auto entry = object.find("crosshairDrawing");
        if (entry == object.end() || !entry->is_object()) return {};
        std::vector<std::string> rows;
        std::vector<std::string> colors;
        ReadValue(*entry, "rows", rows);
        ReadValue(*entry, "colors", colors);
        const std::vector<std::string_view> rowViews(rows.begin(), rows.end());
        auto drawing = Drawing::FromRows(rowViews);
        if (!drawing) return {};
        for (std::size_t index = 0; index < (std::min)(colors.size(), drawing->colors.size()); ++index)
            ReadColorText(colors[index], drawing->colors[index]);
        return SharedDrawing(*drawing);
    }

    Json SaveDrawing(const Drawing& drawing) {
        Json colors = Json::array();
        for (const std::uint32_t color : drawing.colors)
            colors.push_back(ColorText(color));
        return {{"rows", drawing.ToRows()}, {"colors", std::move(colors)}};
    }

    void LoadProfile(const Json& object, Profile& profile) {
        profile.drawing = LoadDrawing(object);
        ReadValue(object, "crosshairDrawingScale", profile.drawingScale);
        profile.drawingScale = std::clamp(profile.drawingScale, 1, Profile::kLargestDrawingScale);
        ReadValue(object, "crosshairSmoothDrawing", profile.smoothDrawing);
        int style = static_cast<int>(profile.style);
        ReadValue(object, "crosshairStyle", style);
        profile.style = style == 3 ? CrosshairProduct::Style::Cross : static_cast<CrosshairProduct::Style>(std::clamp(style, 0, 6));
        if (profile.style == CrosshairProduct::Style::Drawn && !profile.drawing) profile.style = CrosshairProduct::Style::Cross;
        ReadFloat(object, "crosshairSize", profile.size, 1.0f, 30.0f);
        ReadFloat(object, "crosshairGap", profile.gap, 0.0f, 20.0f);
        ReadFloat(object, "crosshairThickness", profile.thickness, 1.0f, 8.0f);
        ReadValue(object, "crosshairCenterDot", profile.centerDot);
        ReadFloat(object, "crosshairDotSize", profile.dotSize, 1.0f, 8.0f);
        ReadValue(object, "crosshairOutline", profile.outline);
        ReadFloat(object, "crosshairOutlineThickness", profile.outlineThickness, 0.5f, 4.0f);
        ReadColor(object, "crosshairColor", profile.color);
        ReadValue(object, "crosshairInnerLines", profile.innerLines);
        if (object.contains("crosshairStyle") && object.at("crosshairStyle").is_number_integer() && !object.contains("crosshairArms")) profile.arms = {true, true, true, true};
        ReadArms(object, "crosshairArms", profile.arms);
        if (style == 3) profile.arms[3] = false;
        const auto outer = object.find("crosshairOuterLines");
        if (outer != object.end() && outer->is_object()) {
            ReadValue(*outer, "enabled", profile.outer.enabled);
            ReadFloat(*outer, "size", profile.outer.size, 1.0f, 30.0f);
            ReadFloat(*outer, "gap", profile.outer.gap, 0.0f, 40.0f);
            ReadFloat(*outer, "thickness", profile.outer.thickness, 1.0f, 8.0f);
            ReadArms(*outer, "arms", profile.outer.arms);
            ReadColor(*outer, "color", profile.outer.color);
        }
        ReadValue(object, "crosshairSquareDot", profile.squareDot);
        ReadValue(object, "crosshairCustomDotColor", profile.customDotColor);
        ReadColor(object, "crosshairDotColor", profile.dotColor);
        ReadValue(object, "crosshairSoftOutline", profile.softOutline);
        ReadColor(object, "crosshairOutlineColor", profile.outlineColor);
    }

    void SaveProfile(Json& object, const Profile& profile) {
        object["crosshairStyle"] = static_cast<int>(profile.style);
        object["crosshairSize"] = profile.size;
        object["crosshairGap"] = profile.gap;
        object["crosshairThickness"] = profile.thickness;
        object["crosshairCenterDot"] = profile.centerDot;
        object["crosshairDotSize"] = profile.dotSize;
        object["crosshairOutline"] = profile.outline;
        object["crosshairOutlineThickness"] = profile.outlineThickness;
        object["crosshairColor"] = profile.color;
        object["crosshairInnerLines"] = profile.innerLines;
        object.erase("crosshairIndependentAxes");
        object.erase("crosshairVerticalSize");
        object.erase("crosshairVerticalGap");
        object["crosshairArms"] = profile.arms;
        object.erase("crosshairRotation");
        object["crosshairOuterLines"] = {
            {"enabled", profile.outer.enabled}, {"size", profile.outer.size}, {"gap", profile.outer.gap}, {"thickness", profile.outer.thickness}, {"arms", profile.outer.arms}, {"color", profile.outer.color},
        };
        object["crosshairSquareDot"] = profile.squareDot;
        object["crosshairCustomDotColor"] = profile.customDotColor;
        object["crosshairDotColor"] = profile.dotColor;
        object["crosshairSoftOutline"] = profile.softOutline;
        object["crosshairOutlineColor"] = profile.outlineColor;
        object["crosshairDrawingScale"] = profile.drawingScale;
        object["crosshairSmoothDrawing"] = profile.smoothDrawing;
        if (profile.drawing)
            object["crosshairDrawing"] = SaveDrawing(*profile.drawing);
        else
            object.erase("crosshairDrawing");
    }

    void Reset() {
        CrosshairProduct::state.obscured.store(false, std::memory_order_release);
        CrosshairProduct::state.activeChampion.store(nullptr, std::memory_order_release);
        CrosshairProduct::SetCharge({});
        CrosshairProduct::Configuration configuration;
        configuration.general = CrosshairProduct::DefaultProfile();
        CrosshairProduct::SetConfiguration(std::move(configuration));
    }

    void Load(const Json& root) {
        if (!root.contains("features") || !root.at("features").is_object()) return;
        const Json& features = root.at("features");
        CrosshairProduct::Configuration configuration;
        ReadValue(features, "crosshair", configuration.enabled);
        ReadValue(features, "crosshairChargeIndicator", configuration.charge.enabled);
        ReadFloat(features, "crosshairChargeThickness", configuration.charge.thickness, 1.0f, 8.0f);
        ReadValue(features, "crosshairChargeCustomColor", configuration.charge.customColor);
        ReadColor(features, "crosshairChargeColor", configuration.charge.color);
        ReadValue(features, "crosshairPreviewBackground", configuration.previewBackground);
        ReadValue(features, "crosshairSaved", configuration.saved);
        // Existing flat settings remain the general profile, so older files need no migration.
        if (features.contains("crosshairStyle") || features.contains("crosshairSize"))
            LoadProfile(features, configuration.general);
        else
            configuration.general = CrosshairProduct::DefaultProfile();
        const auto profiles = features.find("crosshairChampions");
        if (profiles != features.end() && profiles->is_object()) {
            // Restrict stored profiles to the known roster and ignore malformed entries.
            for (const auto& champion : CrosshairProduct::Champions()) {
                const auto entry = profiles->find(champion);
                if (entry == profiles->end() || !entry->is_object()) continue;
                CrosshairProduct::ChampionCrosshair own{configuration.general};
                LoadProfile(*entry, own.profile);
                ReadValue(*entry, "crosshairUseGame", own.useGame);
                configuration.champions.emplace(champion, std::move(own));
            }
        }
        CrosshairProduct::SetConfiguration(std::move(configuration));
    }

    void Save(Json&, Json& features, Json&) {
        const auto configuration = CrosshairProduct::GetConfiguration();
        features["crosshair"] = configuration.enabled;
        features["crosshairChargeIndicator"] = configuration.charge.enabled;
        features["crosshairChargeThickness"] = configuration.charge.thickness;
        features["crosshairChargeCustomColor"] = configuration.charge.customColor;
        features["crosshairChargeColor"] = configuration.charge.color;
        features["crosshairPreviewBackground"] = configuration.previewBackground;
        features["crosshairSaved"] = configuration.saved;
        SaveProfile(features, configuration.general);
        Json profiles = Json::object();
        for (const auto& [champion, own] : configuration.champions) {
            SaveProfile(profiles[champion], own.profile);
            profiles[champion]["crosshairUseGame"] = own.useGame;
        }
        // Replace the object so removing an override also removes it from disk.
        features["crosshairChampions"] = std::move(profiles);
    }
} // namespace

namespace CrosshairProduct {
    void RegisterSettings() {
        Settings::RegisterProduct({Reset, Load, Save});
    }
} // namespace CrosshairProduct
