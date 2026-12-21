#include "CrosshairHistory.h"

#include <optional>
#include <vector>

#include "ext/imgui/imgui.h"
#include "src/CrosshairState.h"

namespace {
    using CrosshairProduct::Profile;

    constexpr std::size_t kSteps = 100;

    struct History {
        // Empty until the first profile opens.
        std::optional<std::string> champion;
        Profile settled;
        std::vector<Profile> undo;
        std::vector<Profile> redo;
    };

    History g_history;

    void Step(Profile& profile, std::vector<Profile>& from, std::vector<Profile>& to) {
        if (from.empty()) return;
        to.push_back(profile);
        profile = from.back();
        from.pop_back();
        g_history.settled = profile;
    }
} // namespace

namespace CrosshairHistory {
    void Open(const std::string& champion, const Profile& profile) {
        if (g_history.champion != champion) g_history = {champion, profile, {}, {}};
    }

    void Keep(const Profile& profile) {
        if (ImGui::IsAnyItemActive() || profile == g_history.settled) return;
        g_history.undo.push_back(g_history.settled);
        if (g_history.undo.size() > kSteps) g_history.undo.erase(g_history.undo.begin());
        g_history.redo.clear();
        g_history.settled = profile;
    }

    bool CanUndo() {
        return !g_history.undo.empty();
    }

    bool CanRedo() {
        return !g_history.redo.empty();
    }

    void Undo(Profile& profile) {
        Step(profile, g_history.undo, g_history.redo);
    }

    void Redo(Profile& profile) {
        Step(profile, g_history.redo, g_history.undo);
    }
} // namespace CrosshairHistory
