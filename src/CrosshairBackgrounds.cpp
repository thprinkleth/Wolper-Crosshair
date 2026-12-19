#include "CrosshairBackgrounds.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <climits>
#include <string>
#include <vector>
#include <wincodec.h>

#include "src/Overlay/OverlayTexture.h"
#include "src/Runtime/ModuleState.h"

namespace {
    constexpr std::array<CrosshairBackgrounds::Map, 7> kMaps{{
        {"AscensionPeak", "Ascension Peak"},
        {"Bazaar", "Bazaar"},
        {"Brightmarsh", "Brightmarsh"},
        {"FrogIsle", "Frog Isle"},
        {"JaguarFalls", "Jaguar Falls"},
        {"SerpentBeach", "Serpent Beach"},
        {"StoneKeep", "Stone Keep"},
    }};

    constexpr UINT kThumbnailWidth = 160;

    struct Slot {
        OverlayTexture texture;
        bool attempted = false;
    };

    std::array<Slot, kMaps.size()> g_full{};
    std::array<Slot, kMaps.size()> g_thumbnails{};
    IUnknown* g_device = nullptr;
    IWICImagingFactory* g_imagingFactory = nullptr;

    template<typename T>
    void Release(T*& object) {
        if (!object) return;
        object->Release();
        object = nullptr;
    }

    int IndexOf(const std::string_view key) {
        for (std::size_t index = 0; index < kMaps.size(); ++index) {
            if (key == kMaps[index].key) return static_cast<int>(index);
        }
        return -1;
    }

    std::wstring ResourceName(const std::string_view key) {
        std::wstring result = L"CROSSHAIR_MAP_";
        for (const unsigned char character : key) {
            result.push_back(static_cast<wchar_t>(std::toupper(character)));
        }
        return result;
    }

    bool EnsureImagingFactory() {
        if (g_imagingFactory) return true;
        const HRESULT comResult = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (FAILED(comResult) && comResult != RPC_E_CHANGED_MODE) return false;
        return SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&g_imagingFactory)));
    }

    void ReleaseTextures() {
        for (auto* slots : {&g_full, &g_thumbnails}) {
            for (auto& slot : *slots) {
                slot.texture.Reset();
                slot.attempted = false;
            }
        }
    }

    // Decodes the embedded image; a nonzero `maximumWidth` scales it down first.
    OverlayTexture Load(const std::string_view key, const UINT maximumWidth) {
        if (!ModuleState::module || !EnsureImagingFactory()) return {};
        HRSRC resource = FindResourceW(ModuleState::module, ResourceName(key).c_str(), MAKEINTRESOURCEW(10));
        if (!resource) return {};
        const DWORD resourceSize = SizeofResource(ModuleState::module, resource);
        HGLOBAL loadedResource = LoadResource(ModuleState::module, resource);
        const void* resourceBytes = loadedResource ? LockResource(loadedResource) : nullptr;
        if (!resourceBytes || resourceSize == 0) return {};

        IWICStream* stream = nullptr;
        IWICBitmapDecoder* decoder = nullptr;
        IWICBitmapFrameDecode* frame = nullptr;
        IWICBitmapScaler* scaler = nullptr;
        IWICFormatConverter* converter = nullptr;

        HRESULT result = g_imagingFactory->CreateStream(&stream);
        if (SUCCEEDED(result)) result = stream->InitializeFromMemory(static_cast<BYTE*>(const_cast<void*>(resourceBytes)), resourceSize);
        if (SUCCEEDED(result)) result = g_imagingFactory->CreateDecoderFromStream(stream, nullptr, WICDecodeMetadataCacheOnLoad, &decoder);
        if (SUCCEEDED(result)) result = decoder->GetFrame(0, &frame);
        IWICBitmapSource* source = frame;
        UINT width = 0;
        UINT height = 0;
        if (SUCCEEDED(result)) result = frame->GetSize(&width, &height);
        if (SUCCEEDED(result) && maximumWidth > 0 && width > maximumWidth && height > 0) {
            const UINT scaledHeight = (std::max)(1u, height * maximumWidth / width);
            result = g_imagingFactory->CreateBitmapScaler(&scaler);
            if (SUCCEEDED(result)) result = scaler->Initialize(frame, maximumWidth, scaledHeight, WICBitmapInterpolationModeFant);
            if (SUCCEEDED(result)) source = scaler;
        }
        if (SUCCEEDED(result)) result = g_imagingFactory->CreateFormatConverter(&converter);
        if (SUCCEEDED(result)) result = converter->Initialize(source, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom);

        if (SUCCEEDED(result)) result = converter->GetSize(&width, &height);
        if (SUCCEEDED(result) && (width == 0 || height == 0)) result = E_FAIL;

        std::vector<BYTE> pixels;
        if (SUCCEEDED(result)) {
            const size_t byteCount = static_cast<size_t>(width) * height * 4;
            if (byteCount > static_cast<size_t>(UINT_MAX)) {
                result = E_OUTOFMEMORY;
            } else {
                pixels.resize(byteCount);
                result = converter->CopyPixels(nullptr, width * 4, static_cast<UINT>(pixels.size()), pixels.data());
            }
        }
        OverlayTexture texture;
        if (SUCCEEDED(result)) texture = OverlayTexture::Create(pixels.data(), width, height);

        Release(converter);
        Release(scaler);
        Release(frame);
        Release(decoder);
        Release(stream);
        return texture;
    }
    ImTextureID Texture(std::array<Slot, kMaps.size()>& slots, const std::string_view key, const UINT maximumWidth) {
        const int index = IndexOf(key);
        if (index < 0) return ImTextureID_Invalid;
        if (IUnknown* device = OverlayTexture::CurrentDevice(); device != g_device) {
            ReleaseTextures();
            g_device = device;
        }
        if (!g_device) return ImTextureID_Invalid;
        // Try each image once per device so a missing one is not decoded every frame.
        Slot& slot = slots[index];
        if (!slot.attempted) {
            slot.attempted = true;
            slot.texture = Load(key, maximumWidth);
        }
        return slot.texture.Id();
    }
} // namespace

namespace CrosshairBackgrounds {
    std::span<const Map> Maps() {
        return kMaps;
    }

    bool Available(const std::string_view key) {
        return IndexOf(key) >= 0 && ModuleState::module && FindResourceW(ModuleState::module, ResourceName(key).c_str(), MAKEINTRESOURCEW(10));
    }

    ImTextureID Get(const std::string_view key) {
        return Texture(g_full, key, 0);
    }

    ImTextureID Thumbnail(const std::string_view key) {
        return Texture(g_thumbnails, key, kThumbnailWidth);
    }
} // namespace CrosshairBackgrounds
