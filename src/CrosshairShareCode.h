#pragma once

#include <string>
#include <string_view>

#include "CrosshairState.h"

namespace CrosshairProduct::ShareCode {
    struct DecodeResult {
        Profile profile;
        const char* error = nullptr;

        explicit operator bool() const {
            return error == nullptr;
        }
    };

    // Short, versioned codes that contain only the crosshair's appearance.
    // Shape values are stored in tenths and colors in 8 bits per channel.
    // Current exports round-trip unchanged; legacy profiles normalize retired
    // settings when imported and may produce a different code. Invalid profiles cannot
    // be exported; invalid codes never change settings. The wire format is
    // documented in CrosshairShareCode.cpp.
    std::string Encode(const Profile& profile);
    DecodeResult Decode(std::string_view code);
} // namespace CrosshairProduct::ShareCode
