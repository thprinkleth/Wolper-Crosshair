#include "CrosshairOverlay.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>
#include <vector>

#include "src/CrosshairState.h"
#include "src/Overlay/OverlayTexture.h"

namespace {
    using CrosshairProduct::Drawing;

    // Everything the picture depends on.
    struct Look {
        CrosshairProduct::SharedDrawing drawing;
        int scale = 1;
        bool smooth = false;
        bool outline = false;
        bool softOutline = false;
        float outlineThickness = 0.0f;
        std::array<float, 4> outlineColor{};
        // Leaves out the drawing itself.
        bool outlineOnly = false;

        bool operator==(const Look&) const = default;
    };

    Look LookOf(const CrosshairProduct::Profile& profile) {
        return {profile.drawing, profile.drawingScale, profile.smoothDrawing, profile.outline, profile.softOutline, profile.outlineThickness, profile.outlineColor};
    }

    struct Picture {
        Look look;
        OverlayTexture texture;
        // Screen pixels from the picture's corner to the corner of the drawing's middle square.
        int middleX = 0;
        int middleY = 0;
        int width = 0;
        int height = 0;
        int lastFrame = 0;
    };

    std::vector<Picture> g_pictures;
    IUnknown* g_device = nullptr;

    // What the drawing puts on one pixel. The colour keeps its own opacity; `coverage` is how much of the pixel it takes.
    struct Sample {
        ImVec4 color;
        float coverage = 0.0f;
    };

    // A square beside one of the same colour with more opacity is a soft edge of that one: it covers part of its pixels,
    // and the outline goes on in the rest.
    Sample SampleSharp(const Drawing& drawing, const int x, const int y) {
        constexpr std::uint32_t kHue = ~IM_COL32_A_MASK;
        const std::uint8_t square = drawing.At(x, y);
        if (!square) return {};
        const std::uint32_t color = drawing.colors[square - 1];
        std::uint32_t strongest = color;
        for (int index = 0; index < 9; ++index) {
            const std::uint8_t neighbor = drawing.At(x + index % 3 - 1, y + index / 3 - 1);
            if (neighbor && (drawing.colors[neighbor - 1] & kHue) == (color & kHue)) strongest = (std::max)(strongest, drawing.colors[neighbor - 1]);
        }
        const float opacity = static_cast<float>(color >> IM_COL32_A_SHIFT);
        return {ImGui::ColorConvertU32ToFloat4(strongest), opacity / (std::max)(static_cast<float>(strongest >> IM_COL32_A_SHIFT), 1.0f)};
    }

    // The drawing with its steps rounded off, at a point in squares from the middle of the middle square. The four
    // squares around the point pull at it by how near they are, and the edge runs where half of the pull is drawn.
    // Straight edges stay where they are and stay sharp.
    Sample SampleSmooth(const Drawing& drawing, const float x, const float y, const int scale) {
        const int left = static_cast<int>(std::floor(x));
        const int top = static_cast<int>(std::floor(y));
        const float right = x - static_cast<float>(left);
        const float down = y - static_cast<float>(top);
        const std::array<std::uint8_t, 4> squares{drawing.At(left, top), drawing.At(left + 1, top), drawing.At(left, top + 1), drawing.At(left + 1, top + 1)};
        const std::array<float, 4> weights{(1.0f - right) * (1.0f - down), right * (1.0f - down), (1.0f - right) * down, right * down};

        float drawn = 0.0f;
        std::array<float, Drawing::kColorCount + 1> pull{};
        for (std::size_t index = 0; index < squares.size(); ++index) {
            if (!squares[index]) continue;
            drawn += weights[index];
            pull[squares[index]] += weights[index];
        }
        // Squares that touch only at a corner are joined by a band, or diagonal lines would fall apart.
        if (squares[0] && squares[3] && !squares[1] && !squares[2]) drawn = 1.0f - std::fabs(right - down);
        if (squares[1] && squares[2] && !squares[0] && !squares[3]) drawn = 1.0f - std::fabs(right + down - 1.0f);

        const auto pixels = static_cast<float>(scale);
        const float coverage = std::clamp((drawn - 0.5f) * pixels + 0.5f, 0.0f, 1.0f);
        if (coverage <= 0.0f) return {};

        // The two strongest colours meet halfway between them.
        const auto strongest = static_cast<std::size_t>(std::max_element(pull.begin() + 1, pull.end()) - pull.begin());
        const float first = std::exchange(pull[strongest], 0.0f);
        const auto next = static_cast<std::size_t>(std::max_element(pull.begin() + 1, pull.end()) - pull.begin());
        const ImVec4 color = ImGui::ColorConvertU32ToFloat4(drawing.colors[strongest - 1]);
        const ImVec4 other = ImGui::ColorConvertU32ToFloat4(drawing.colors[next - 1]);
        const float share = pull[next] > 0.0f ? (std::min)((first - pull[next]) * pixels * 0.5f + 0.5f, 1.0f) : 1.0f;
        return {ImVec4(std::lerp(other.x, color.x, share), std::lerp(other.y, color.y, share), std::lerp(other.z, color.z, share), std::lerp(other.w, color.w, share)), coverage};
    }

    // How dark the outline is `distance` pixels away from the drawing; the pixel next to it is at 1.
    float OutlineCoverage(const Look& look, const float distance) {
        const int layers = look.softOutline ? 3 : 1;
        float clear = 1.0f;
        for (int layer = 1; layer <= layers; ++layer) {
            const float grow = look.outlineThickness * static_cast<float>(layer) / static_cast<float>(layers);
            clear *= 1.0f - std::clamp(grow - distance + 1.0f, 0.0f, 1.0f) * (look.softOutline ? 0.3f : 1.0f);
        }
        return 1.0f - clear;
    }

    // The outline's opacity on every pixel. Two sweeps give each pixel its distance to the nearest drawn one, and that
    // one's opacity. A smooth drawing gets round corners, a sharp one square corners.
    std::vector<float> OutlineOpacity(const std::vector<Sample>& samples, const int width, const int height, const Look& look) {
        struct Nearest {
            float distance;
            float opacity;
        };
        const float farthest = std::ceil(look.outlineThickness);
        std::vector<Nearest> nearest(samples.size());
        for (std::size_t index = 0; index < samples.size(); ++index) {
            const float coverage = samples[index].coverage;
            const bool drawn = (look.smooth ? coverage >= 0.5f : coverage > 0.0f) && samples[index].color.w > 0.0f;
            // The outline of a soft edge starts inside its pixels, where the edge ends.
            const float edge = look.smooth ? 0.0f : 1.0f - coverage;
            nearest[index] = {drawn ? edge : farthest + 1.0f, samples[index].color.w};
        }
        const float diagonal = look.smooth ? std::sqrt(2.0f) : 1.0f;
        const auto sweep = [&](const int direction) {
            const int first = direction > 0 ? 0 : height * width - 1;
            for (int step = 0; step < height * width; ++step) {
                const int index = first + step * direction;
                const int x = index % width;
                const int y = index / width;
                const auto reachFrom = [&](const int fromX, const int fromY, const float length) {
                    if (fromX < 0 || fromX >= width || fromY < 0 || fromY >= height) return;
                    const Nearest& neighbor = nearest[static_cast<std::size_t>(fromY * width + fromX)];
                    if (neighbor.distance + length < nearest[index].distance) nearest[index] = {neighbor.distance + length, neighbor.opacity};
                };
                reachFrom(x - direction, y, 1.0f);
                reachFrom(x - 1, y - direction, diagonal);
                reachFrom(x, y - direction, 1.0f);
                reachFrom(x + 1, y - direction, diagonal);
            }
        };
        sweep(1);
        sweep(-1);

        std::vector<float> result(samples.size(), 0.0f);
        for (std::size_t index = 0; index < samples.size(); ++index) {
            if (nearest[index].distance <= (look.smooth ? farthest : farthest + 0.99f)) result[index] = look.outlineColor[3] * nearest[index].opacity * OutlineCoverage(look, (std::max)(nearest[index].distance, 1.0f));
        }
        return result;
    }

    Picture MakePicture(const Look& look) {
        const Drawing& drawing = *look.drawing;
        const Drawing::Extent reach = drawing.Reach();
        // The empty pixel around the outline lets it fade out where the canvas enlarges it.
        const int margin = look.outline ? static_cast<int>(std::ceil(look.outlineThickness)) + 1 : 0;
        Picture picture;
        picture.look = look;
        picture.middleX = reach.x * look.scale + margin;
        picture.middleY = reach.y * look.scale + margin;
        picture.width = (reach.x * 2 + 1) * look.scale + margin * 2;
        picture.height = (reach.y * 2 + 1) * look.scale + margin * 2;

        std::vector<Sample> samples(static_cast<std::size_t>(picture.width) * picture.height);
        for (int y = margin; y < picture.height - margin; ++y) {
            for (int x = margin; x < picture.width - margin; ++x) {
                Sample& sample = samples[static_cast<std::size_t>(y * picture.width + x)];
                if (look.smooth) {
                    const auto along = [&](const int pixel, const int middle) { return (static_cast<float>(pixel - middle) + 0.5f) / static_cast<float>(look.scale) - 0.5f; };
                    sample = SampleSmooth(drawing, along(x, picture.middleX), along(y, picture.middleY), look.scale);
                } else {
                    sample = SampleSharp(drawing, (x - margin) / look.scale - reach.x, (y - margin) / look.scale - reach.y);
                }
            }
        }

        const std::vector<float> outline = look.outline ? OutlineOpacity(samples, picture.width, picture.height, look) : std::vector<float>(samples.size(), 0.0f);
        std::vector<std::uint32_t> pixels(samples.size(), 0);
        for (std::size_t index = 0; index < samples.size(); ++index) {
            const Sample& sample = samples[index];
            // The outline fills what the drawing leaves of a pixel, so it never shows through a see-through colour.
            const float drawn = look.outlineOnly ? 0.0f : sample.color.w * sample.coverage;
            const float around = outline[index] * (1.0f - sample.coverage);
            const float alpha = drawn + around;
            if (alpha <= 0.0f) continue;
            const auto mix = [&](const float inner, const float outer) { return (inner * drawn + outer * around) / alpha; };
            pixels[index] = ImGui::ColorConvertFloat4ToU32(ImVec4(mix(sample.color.x, look.outlineColor[0]), mix(sample.color.y, look.outlineColor[1]), mix(sample.color.z, look.outlineColor[2]), alpha));
        }
        picture.texture = OverlayTexture::Create(pixels.data(), static_cast<unsigned>(picture.width), static_cast<unsigned>(picture.height));
        return picture;
    }

    // The reference is good until the next call.
    const Picture& PictureFor(const Look& look) {
        const int frame = ImGui::GetFrameCount();
        if (IUnknown* device = OverlayTexture::CurrentDevice(); device != g_device) {
            g_pictures.clear();
            g_device = device;
        }
        auto found = std::find_if(g_pictures.begin(), g_pictures.end(), [&](const Picture& picture) { return picture.look == look; });
        if (found == g_pictures.end()) {
            // The last frame can still be on screen, so only pictures it did not use are dropped.
            std::erase_if(g_pictures, [&](const Picture& picture) { return picture.lastFrame < frame - 1; });
            g_pictures.push_back(MakePicture(look));
            found = g_pictures.end() - 1;
        }
        found->lastFrame = frame;
        return *found;
    }
} // namespace

void DrawDrawing(ImDrawList* draw, const ImVec2& center, const CrosshairProduct::Profile& profile) {
    if (!profile.drawing) return;
    const Picture& picture = PictureFor(LookOf(profile));
    if (!picture.texture) return;

    // Squares are whole screen pixels at every interface size, so they stay sharp. The small bias keeps the rounding
    // of the interface size from moving them by a pixel.
    const float interfaceScale = ImGui::GetIO().DisplayFramebufferScale.x;
    const float bias = 0.51f - static_cast<float>(profile.drawingScale) * 0.5f;
    const ImVec2 middle(std::floor(center.x * interfaceScale + bias), std::floor(center.y * interfaceScale + bias));
    const ImVec2 minimum((middle.x - static_cast<float>(picture.middleX)) / interfaceScale, (middle.y - static_cast<float>(picture.middleY)) / interfaceScale);
    const ImVec2 maximum(minimum.x + static_cast<float>(picture.width) / interfaceScale, minimum.y + static_cast<float>(picture.height) / interfaceScale);
    draw->AddImage(ImTextureRef(picture.texture.Id()), minimum, maximum);
}

void DrawDrawingOutline(ImDrawList* draw, const ImVec2& middle, const float square, const CrosshairProduct::Profile& profile) {
    if (!profile.drawing || !profile.outline) return;
    Look look = LookOf(profile);
    look.outlineOnly = true;
    const Picture& picture = PictureFor(look);
    if (!picture.texture) return;

    const float pixel = square / static_cast<float>(profile.drawingScale);
    const ImVec2 minimum(middle.x - static_cast<float>(picture.middleX) * pixel, middle.y - static_cast<float>(picture.middleY) * pixel);
    draw->AddImage(ImTextureRef(picture.texture.Id()), minimum, ImVec2(minimum.x + static_cast<float>(picture.width) * pixel, minimum.y + static_cast<float>(picture.height) * pixel), ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), ImGui::GetColorU32(IM_COL32_WHITE));
}

void DrawDrawingIcon(ImDrawList* draw, const ImVec2& center, const float room, const CrosshairProduct::SharedDrawing& drawing, const bool smooth) {
    if (!drawing) return;
    const float interfaceScale = ImGui::GetIO().DisplayFramebufferScale.x;
    const Drawing::Extent reach = drawing->Reach();
    const auto side = static_cast<float>((std::max)(reach.x, reach.y) * 2 + 1);
    const int scale = std::clamp(static_cast<int>(room * 2.0f * interfaceScale / side), 1, 4);
    const Picture& picture = PictureFor({drawing, scale, smooth});
    if (!picture.texture) return;

    // A drawing too large even at one pixel for each square is shrunk to fit.
    const float shrink = (std::min)(room * 2.0f * interfaceScale / (side * static_cast<float>(scale)), 1.0f) / interfaceScale;
    const ImVec2 size(static_cast<float>(picture.width) * shrink, static_cast<float>(picture.height) * shrink);
    const auto snap = [&](const float value) { return std::floor(value * interfaceScale + 0.01f) / interfaceScale; };
    const ImVec2 minimum(snap(center.x - size.x * 0.5f), snap(center.y - size.y * 0.5f));
    draw->AddImage(ImTextureRef(picture.texture.Id()), minimum, ImVec2(minimum.x + size.x, minimum.y + size.y), ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), ImGui::GetColorU32(IM_COL32_WHITE));
}
