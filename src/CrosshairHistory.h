#pragma once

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
    void Undo(CrosshairProduct::Profile& profile);
    void Redo(CrosshairProduct::Profile& profile);
} // namespace CrosshairHistory
