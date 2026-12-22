#pragma once

#include <optional>
#include <string>

namespace CrosshairProduct {
    struct Profile;
} // namespace CrosshairProduct

// The finished changes to the crosshair being edited, whatever made them. Presentation thread.
namespace CrosshairHistory {
    // Call before the others each frame. The steps start over when another `champion` is edited; the general profile
    // has no name.
    void Open(const std::string& champion, const CrosshairProduct::Profile& profile);
    // Call after the page. A change becomes a step once nothing is held any more.
    void Keep(const CrosshairProduct::Profile& profile);

    bool CanUndo();
    bool CanRedo();
    // The crosshair to go back or forward to, or nothing at the end of the steps.
    std::optional<CrosshairProduct::Profile> Undo();
    std::optional<CrosshairProduct::Profile> Redo();
} // namespace CrosshairHistory
