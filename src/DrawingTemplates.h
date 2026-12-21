#pragma once

#include <span>

#include "Drawing.h"

namespace CrosshairProduct {
    // A finished drawing to start from.
    struct DrawingTemplate {
        const char* name;
        SharedDrawing drawing;
    };

    std::span<const DrawingTemplate> DrawingTemplates();
} // namespace CrosshairProduct
