#include "ClipboardPicture.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <numeric>
#include <string>
#include <utility>
#include <vector>
#include <windows.h>

#include <shellapi.h>
#include <wincodec.h>
#include <wrl/client.h>

namespace {
    using CrosshairProduct::Drawing;
    using Microsoft::WRL::ComPtr;

    // Pictures are read at this size at most, which leaves several pixels for every square.
    constexpr UINT kLargestSide = 256;
    // How far a channel can be off, out of 255, in what still counts as background and as one colour.
    constexpr int kBackgroundTolerance = 24;
    constexpr int kAlikeRange = 16;

    struct ComScope {
        const bool initialized = SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED));

        ~ComScope() {
            if (initialized) CoUninitialize();
        }
    };

    struct ClipboardScope {
        const bool open = OpenClipboard(nullptr) != FALSE;

        ~ClipboardScope() {
            if (open) CloseClipboard();
        }
    };

    // Premultiplied RGBA bytes.
    struct Pixels {
        int width = 0;
        int height = 0;
        std::vector<std::uint8_t> bytes;

        std::uint8_t* At(const int x, const int y) {
            return &bytes[static_cast<std::size_t>(y * width + x) * 4];
        }
        const std::uint8_t* At(const int x, const int y) const {
            return &bytes[static_cast<std::size_t>(y * width + x) * 4];
        }
    };

    ComPtr<IWICBitmapSource> FirstFrame(IWICBitmapDecoder* decoder) {
        ComPtr<IWICBitmapFrameDecode> frame;
        if (FAILED(decoder->GetFrame(0, &frame))) return nullptr;
        return frame;
    }

    // Browsers and chat apps copy a PNG beside the plain bitmap; only the PNG keeps transparency.
    ComPtr<IWICBitmapSource> CopiedPng(IWICImagingFactory* factory) {
        static const UINT format = RegisterClipboardFormatW(L"PNG");
        const HANDLE data = GetClipboardData(format);
        const void* const bytes = data ? GlobalLock(data) : nullptr;
        if (!bytes) return nullptr;

        const SIZE_T size = GlobalSize(data);
        ComPtr<IStream> stream;
        const bool copied = SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, &stream)) && SUCCEEDED(stream->Write(bytes, static_cast<ULONG>(size), nullptr)) && SUCCEEDED(stream->Seek({}, STREAM_SEEK_SET, nullptr));
        GlobalUnlock(data);
        ComPtr<IWICBitmapDecoder> decoder;
        if (!copied || FAILED(factory->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnDemand, &decoder))) return nullptr;
        return FirstFrame(decoder.Get());
    }

    ComPtr<IWICBitmapSource> CopiedFile(IWICImagingFactory* factory) {
        const auto files = static_cast<HDROP>(GetClipboardData(CF_HDROP));
        if (!files) return nullptr;
        std::wstring path(DragQueryFileW(files, 0, nullptr, 0), L'\0');
        DragQueryFileW(files, 0, path.data(), static_cast<UINT>(path.size() + 1));
        ComPtr<IWICBitmapDecoder> decoder;
        if (FAILED(factory->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, &decoder))) return nullptr;
        return FirstFrame(decoder.Get());
    }

    ComPtr<IWICBitmapSource> CopiedBitmap(IWICImagingFactory* factory) {
        const auto handle = static_cast<HBITMAP>(GetClipboardData(CF_BITMAP));
        ComPtr<IWICBitmap> bitmap;
        if (!handle || FAILED(factory->CreateBitmapFromHBITMAP(handle, nullptr, WICBitmapIgnoreAlpha, &bitmap))) return nullptr;
        return bitmap;
    }

    ComPtr<IWICBitmapSource> Convert(IWICImagingFactory* factory, IWICBitmapSource* picture, const WICPixelFormatGUID& format) {
        ComPtr<IWICFormatConverter> converter;
        if (FAILED(factory->CreateFormatConverter(&converter)) || FAILED(converter->Initialize(picture, format, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) return nullptr;
        return converter;
    }

    std::optional<Pixels> ReadPixels(IWICImagingFactory* factory, IWICBitmapSource* picture) {
        UINT width = 0;
        UINT height = 0;
        if (FAILED(picture->GetSize(&width, &height)) || width == 0 || height == 0) return std::nullopt;

        ComPtr<IWICBitmapSource> source = picture;
        if (const UINT side = (std::max)(width, height); side > kLargestSide) {
            width = (std::max)(1u, width * kLargestSide / side);
            height = (std::max)(1u, height * kLargestSide / side);
            // The scaler picks its own channel order, so the picture is put in RGBA order after it.
            source = Convert(factory, picture, GUID_WICPixelFormat32bppPBGRA);
            ComPtr<IWICBitmapScaler> scaler;
            if (!source || FAILED(factory->CreateBitmapScaler(&scaler)) || FAILED(scaler->Initialize(source.Get(), width, height, WICBitmapInterpolationModeFant))) return std::nullopt;
            source = scaler;
        }
        source = Convert(factory, source.Get(), GUID_WICPixelFormat32bppPRGBA);
        Pixels pixels{static_cast<int>(width), static_cast<int>(height), std::vector<std::uint8_t>(static_cast<std::size_t>(width) * height * 4)};
        if (!source || FAILED(source->CopyPixels(nullptr, width * 4, static_cast<UINT>(pixels.bytes.size()), pixels.bytes.data()))) return std::nullopt;
        return pixels;
    }

    std::optional<Pixels> ReadClipboard() {
        const ComScope com;
        ComPtr<IWICImagingFactory> factory;
        if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory)))) return std::nullopt;
        const ClipboardScope clipboard;
        if (!clipboard.open) return std::nullopt;
        for (const auto copied : {CopiedPng, CopiedFile, CopiedBitmap}) {
            if (const ComPtr<IWICBitmapSource> picture = copied(factory.Get())) return ReadPixels(factory.Get(), picture.Get());
        }
        return std::nullopt;
    }

    struct Area {
        int left = 0;
        int top = 0;
        int right = 0;
        int bottom = 0;

        bool Empty() const {
            return right <= left || bottom <= top;
        }
    };

    Area VisibleArea(const Pixels& pixels) {
        Area area{pixels.width, pixels.height, 0, 0};
        for (int y = 0; y < pixels.height; ++y) {
            for (int x = 0; x < pixels.width; ++x) {
                if (pixels.At(x, y)[3] < 128) continue;
                area.left = (std::min)(area.left, x);
                area.top = (std::min)(area.top, y);
                area.right = (std::max)(area.right, x + 1);
                area.bottom = (std::max)(area.bottom, y + 1);
            }
        }
        return area;
    }

    // Clears a background of one colour from the picture's edges inward. Without this, a picture copied without
    // transparency would cover the middle of the screen with a box.
    void ClearBackground(Pixels& pixels) {
        const std::array<std::uint8_t, 4> background{pixels.At(0, 0)[0], pixels.At(0, 0)[1], pixels.At(0, 0)[2], pixels.At(0, 0)[3]};
        const auto isBackground = [&](const int x, const int y) {
            const std::uint8_t* pixel = pixels.At(x, y);
            for (std::size_t channel = 0; channel < background.size(); ++channel) {
                if (std::abs(pixel[channel] - background[channel]) > kBackgroundTolerance) return false;
            }
            return pixel[3] != 0;
        };
        const int right = pixels.width - 1;
        const int bottom = pixels.height - 1;
        if (background[3] != 255 || !isBackground(right, 0) || !isBackground(0, bottom) || !isBackground(right, bottom)) return;

        std::vector<std::pair<int, int>> open;
        const auto clear = [&](const int x, const int y) {
            if (x < 0 || x > right || y < 0 || y > bottom || !isBackground(x, y)) return;
            std::fill_n(pixels.At(x, y), 4, std::uint8_t{0});
            open.emplace_back(x, y);
        };
        for (int x = 0; x <= right; ++x) {
            clear(x, 0);
            clear(x, bottom);
        }
        for (int y = 0; y <= bottom; ++y) {
            clear(0, y);
            clear(right, y);
        }
        while (!open.empty()) {
            const auto [x, y] = open.back();
            open.pop_back();
            clear(x - 1, y);
            clear(x + 1, y);
            clear(x, y - 1);
            clear(x, y + 1);
        }
    }

    using Rgb = std::array<std::uint8_t, 3>;

    struct FilledSquare {
        int x;
        int y;
        Rgb color;
    };

    // The picture shrunk to at most `side` squares each way and centred on the sheet. A smaller one keeps its pixels.
    std::vector<FilledSquare> Shrink(const Pixels& pixels, const Area& area, const int side) {
        const int width = area.right - area.left;
        const int height = area.bottom - area.top;
        const int longest = (std::max)(width, height);
        const auto fit = [&](const int length) {
            if (longest <= side) return length;
            // An odd count has a middle square to sit on the middle of the sheet.
            const int squares = length * side / longest;
            return squares % 2 == 1 ? squares : (std::max)(1, squares - 1);
        };
        const int columns = fit(width);
        const int rows = fit(height);

        std::vector<FilledSquare> squares;
        for (int row = 0; row < rows; ++row) {
            const int top = row * height / rows;
            const int bottom = (std::max)(top + 1, (row + 1) * height / rows);
            for (int column = 0; column < columns; ++column) {
                const int left = column * width / columns;
                const int right = (std::max)(left + 1, (column + 1) * width / columns);
                std::array<int, 4> sum{};
                for (int y = top; y < bottom; ++y) {
                    for (int x = left; x < right; ++x) {
                        const std::uint8_t* pixel = pixels.At(area.left + x, area.top + y);
                        for (std::size_t channel = 0; channel < sum.size(); ++channel)
                            sum[channel] += pixel[channel];
                    }
                }
                if (sum[3] < 128 * (right - left) * (bottom - top)) continue;
                Rgb color;
                for (std::size_t channel = 0; channel < color.size(); ++channel)
                    color[channel] = static_cast<std::uint8_t>((std::min)(255, sum[channel] * 255 / sum[3]));
                squares.push_back({column - columns / 2, row - rows / 2, color});
            }
        }
        return squares;
    }

    // Splits the squares into groups of similar colours, always halving the group whose colours differ most, until
    // the colours in every group look alike or all of the drawing's colours are taken. The largest group comes first.
    std::vector<std::vector<FilledSquare>> GroupColors(std::vector<FilledSquare> squares) {
        struct Spread {
            int range = 0;
            std::size_t channel = 0;
            int middle = 0;
        };
        const auto widest = [](const std::vector<FilledSquare>& group) {
            Spread spread;
            for (std::size_t channel = 0; channel < 3; ++channel) {
                const auto [low, high] = std::minmax_element(group.begin(), group.end(), [&](const FilledSquare& first, const FilledSquare& second) { return first.color[channel] < second.color[channel]; });
                const int range = high->color[channel] - low->color[channel];
                if (range > spread.range) spread = {range, channel, (high->color[channel] + low->color[channel]) / 2};
            }
            return spread;
        };

        std::vector<std::vector<FilledSquare>> groups{std::move(squares)};
        while (groups.size() < Drawing::kColorCount) {
            std::size_t chosen = 0;
            Spread spread;
            for (std::size_t index = 0; index < groups.size(); ++index) {
                const Spread candidate = widest(groups[index]);
                if (candidate.range <= spread.range) continue;
                spread = candidate;
                chosen = index;
            }
            if (spread.range <= kAlikeRange) break;
            const auto split = std::partition(groups[chosen].begin(), groups[chosen].end(), [&](const FilledSquare& square) { return square.color[spread.channel] <= spread.middle; });
            std::vector<FilledSquare> brighter(split, groups[chosen].end());
            groups[chosen].erase(split, groups[chosen].end());
            groups.push_back(std::move(brighter));
        }
        std::sort(groups.begin(), groups.end(), [](const auto& first, const auto& second) { return first.size() > second.size(); });
        return groups;
    }

    std::uint32_t AverageColor(const std::vector<FilledSquare>& squares) {
        std::uint32_t color = 0xFF000000u;
        for (std::size_t channel = 0; channel < 3; ++channel) {
            const int sum = std::accumulate(squares.begin(), squares.end(), 0, [&](const int total, const FilledSquare& square) { return total + square.color[channel]; });
            color |= static_cast<std::uint32_t>(sum / static_cast<int>(squares.size())) << (channel * 8);
        }
        return color;
    }
} // namespace

namespace CrosshairProduct::ClipboardPicture {
    std::optional<Drawing> Read(const int reach) {
        auto pixels = ReadClipboard();
        if (!pixels) return std::nullopt;
        Pixels cleared = *pixels;
        ClearBackground(cleared);
        // A picture that is all background is wanted as it is.
        if (!VisibleArea(cleared).Empty()) pixels = std::move(cleared);
        const Area area = VisibleArea(*pixels);
        if (area.Empty()) return std::nullopt;

        std::vector<FilledSquare> squares = Shrink(*pixels, area, reach * 2 + 1);
        if (squares.empty()) return std::nullopt;

        Drawing drawing;
        const auto groups = GroupColors(std::move(squares));
        for (std::size_t index = 0; index < groups.size(); ++index) {
            drawing.colors[index] = AverageColor(groups[index]);
            for (const FilledSquare& square : groups[index])
                drawing.Set(square.x, square.y, static_cast<std::uint8_t>(index + 1));
        }
        return drawing;
    }
} // namespace CrosshairProduct::ClipboardPicture
