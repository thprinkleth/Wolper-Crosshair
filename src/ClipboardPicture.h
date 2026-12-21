#pragma once

#include <optional>

#include "Drawing.h"

namespace CrosshairProduct::ClipboardPicture {
    // The copied picture or picture file as a drawing that goes at most `reach` squares from the middle, or nothing
    // when no picture is copied. A plain background around the picture is left out, and its colours are merged until
    // they fit the drawing. Reads and decodes the clipboard, so call it on a worker thread.
    std::optional<Drawing> Read(int reach);
} // namespace CrosshairProduct::ClipboardPicture
