#pragma once

#include <span>
#include <string_view>

#include "ext/imgui/imgui.h"

namespace CrosshairBackgrounds {
    struct Map {
        const char* key;
        const char* name;
    };

    // Every known map, including ones whose image was not built into the module.
    std::span<const Map> Maps();
    // True when the map's image is embedded in this module.
    bool Available(std::string_view key);
    // The map's texture, or ImTextureID_Invalid when it is unknown, missing,
    // or the device is unavailable.
    ImTextureID Get(std::string_view key);
    // A small copy for thumbnails. The menu sampler has no mipmaps, so a
    // full-size image drawn tiny would alias.
    ImTextureID Thumbnail(std::string_view key);
} // namespace CrosshairBackgrounds
