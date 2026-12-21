#include "CrosshairShareCode.h"
#include "src/Settings/ShareCode.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdint>
#include <vector>

// Wire format
// -----------
// Text: "WOLPER-" followed by the digits of the shared code alphabet in
// src/Settings/ShareCode.cpp; codes from earlier builds use dash-separated
// base58 and still decode. The digits are one big-endian number holding these bytes:
//
//   [checksum: 2][format: 1][format body]
//
// The checksum is the low 16 bits of the CRC-32 of the format byte and body.
// The format byte selects the body layout and length, so later formats (more
// fields, drawn crosshairs) can use a longer body while every build keeps
// decoding the formats it knows. Never change an existing format's layout;
// add a new format number instead and keep decoding the old ones.
//
// Format 1 body, packed most significant bit first into 10 bytes:
//   style 4, center dot 1, outline 1,
//   size 9, gap 8, thickness 7, dot size 7, outline thickness 6 (tenths above the minimum),
//   red 8, green 8, blue 8, alpha 8,
//   5 reserved bits that must be zero.
//
// Format 2 body: the complete format 1 body followed by 23 bytes:
//   inner lines 1, independent axes 1, vertical size 9, vertical gap 8,
//   right/bottom/left/top arms 1 each, rotation 12 (tenths above -180 degrees),
//   outer enabled 1, size 9, gap 9, thickness 7, independent axes 1,
//   outer vertical size 9, vertical gap 9, arms 4, RGBA 8 each,
//   square dot 1, custom dot color 1, dot RGBA 8 each,
//   soft outline 1, outline RGBA 8 each, 1 reserved zero bit.
// Shape values are tenths above their minimum, as in format 1.
// The axes and rotation fields are retired: exports write their original defaults,
// imports validate their original ranges then discard them. Style 3 (legacy T)
// imports as Cross with its top arm disabled.
//
// Format 3 body, for the drawn style, as long as its drawing needs:
//   scale 2 (above 1), smooth edges 1,
//   outline 1, soft outline 1, outline thickness 6 (tenths above the minimum), outline RGBA 8 each,
//   mirror 2 (the Mirror value whose copies make up the whole drawing),
//   reach sideways 6, reach up and down 6, color count 4, RGBA 8 each,
//   then the squares that are not mirrored copies, row by row from the top left:
//     1 if the square is the same as its left neighbor; left out when that equals the one above,
//     otherwise 1 if it is the same as the one above,
//     otherwise its color, in as many bits as the color count needs (0 for an empty square).
//   The first square of a row has the one above for a left neighbor, and the rows start below an empty one.
//   Zero bits fill the last byte.
// The other styles' settings are left out, so they import at their defaults.
namespace {
    using CrosshairProduct::Drawing;
    using CrosshairProduct::Mirror;
    using CrosshairProduct::Profile;
    using CrosshairProduct::Style;

    constexpr std::string_view kPrefix = "WOLPER-";

    constexpr std::uint8_t kFormatBasic = 1;
    constexpr std::uint8_t kFormatExtended = 2;
    constexpr std::uint8_t kFormatDrawn = 3;
    constexpr std::uint8_t kNewestFormat = kFormatDrawn;
    constexpr std::size_t kBasicBodySize = 10;
    constexpr std::size_t kExtendedBodySize = kBasicBodySize + 23;
    constexpr int kBasicStyleCount = static_cast<int>(Style::Chevron) + 1;

    struct TenthsField {
        float Profile::* member;
        int minimum;
        int maximum;
        int bits;
    };

    constexpr TenthsField kShapeFields[] = {
        {&Profile::size, 10, 300, 9}, {&Profile::gap, 0, 200, 8}, {&Profile::thickness, 10, 80, 7}, {&Profile::dotSize, 10, 80, 7}, {&Profile::outlineThickness, 5, 40, 6},
    };

    bool InRange(const float value, const float low, const float high) {
        return std::isfinite(value) && value >= low && value <= high;
    }

    bool Valid(const Profile& profile) {
        const int style = static_cast<int>(profile.style);
        if (style < 0 || style > static_cast<int>(Style::Drawn) || style == 3) return false;
        if (profile.style == Style::Drawn && !profile.drawing) return false;
        if (profile.drawingScale < 1 || profile.drawingScale > Profile::kLargestDrawingScale) return false;
        for (const auto& field : kShapeFields) {
            if (!InRange(profile.*field.member, field.minimum / 10.0f, field.maximum / 10.0f)) return false;
        }
        const auto& outer = profile.outer;
        if (!InRange(outer.size, 1, 30) || !InRange(outer.gap, 0, 40) || !InRange(outer.thickness, 1, 8)) return false;
        for (const auto* color : {&profile.color, &outer.color, &profile.dotColor, &profile.outlineColor}) {
            for (const float channel : *color) {
                if (!InRange(channel, 0, 1)) return false;
            }
        }
        return true;
    }

    bool HasExtendedSettings(const Profile& profile) {
        const Profile defaults;
        return profile.innerLines != defaults.innerLines || profile.arms != defaults.arms || profile.outer != defaults.outer || profile.squareDot != defaults.squareDot || profile.customDotColor != defaults.customDotColor || profile.dotColor != defaults.dotColor || profile.softOutline != defaults.softOutline || profile.outlineColor != defaults.outlineColor;
    }

    class BitWriter {
    public:
        void Write(const std::uint32_t value, const int bits) {
            for (int bit = bits - 1; bit >= 0; --bit) {
                if (m_bits % 8 == 0) m_bytes.push_back(0);
                if ((value >> bit) & 1u) m_bytes.back() |= static_cast<std::uint8_t>(0x80u >> (m_bits % 8));
                ++m_bits;
            }
        }

        void WriteTenths(const float value, const int minimum, const int bits) {
            Write(static_cast<std::uint32_t>(std::lround(value * 10.0f) - minimum), bits);
        }

        void WriteColor(const std::array<float, 4>& color) {
            for (const float channel : color)
                Write(static_cast<std::uint32_t>(std::lround(channel * 255.0f)), 8);
        }

        void WriteArms(const std::array<bool, 4>& arms) {
            for (const bool arm : arms)
                Write(arm ? 1 : 0, 1);
        }

        std::vector<std::uint8_t>& Bytes() {
            return m_bytes;
        }

    private:
        std::vector<std::uint8_t> m_bytes;
        std::size_t m_bits = 0;
    };

    class BitReader {
    public:
        BitReader(const std::uint8_t* data, const std::size_t size) : m_data(data), m_size(size) {}

        std::uint32_t Read(const int bits) {
            std::uint32_t value = 0;
            for (int bit = 0; bit < bits; ++bit) {
                const std::size_t index = m_bits / 8;
                const bool set = index < m_size && (m_data[index] & (0x80u >> (m_bits % 8)));
                value = (value << 1) | (set ? 1u : 0u);
                ++m_bits;
            }
            return value;
        }

        float ReadTenths(const int minimum, const int maximum, const int bits, bool& inRange) {
            const int tenths = static_cast<int>(Read(bits)) + minimum;
            inRange = inRange && tenths <= maximum;
            return static_cast<float>(tenths) / 10.0f;
        }

        void ReadColor(std::array<float, 4>& color) {
            for (auto& channel : color)
                channel = static_cast<float>(Read(8)) / 255.0f;
        }

        void ReadArms(std::array<bool, 4>& arms) {
            for (auto&& arm : arms)
                arm = Read(1) != 0;
        }

        // True when the read position is in the last byte.
        bool InLastByte() const {
            return (m_bits + 7) / 8 == m_size;
        }

        // True when every bit after the read position is zero.
        bool RestIsZero() {
            if (m_bits > m_size * 8) return false;
            while (m_bits < m_size * 8) {
                if (Read(1)) return false;
            }
            return true;
        }

    private:
        const std::uint8_t* m_data;
        std::size_t m_size;
        std::size_t m_bits = 0;
    };

    std::vector<std::uint8_t> EncodeBasic(const Profile& profile) {
        BitWriter writer;
        writer.Write(static_cast<std::uint32_t>(profile.style), 4);
        writer.Write(profile.centerDot ? 1 : 0, 1);
        writer.Write(profile.outline ? 1 : 0, 1);
        for (const auto& field : kShapeFields) {
            const long tenths = std::lround(profile.*field.member * 10.0f);
            writer.Write(static_cast<std::uint32_t>(std::clamp<long>(tenths, field.minimum, field.maximum) - field.minimum), field.bits);
        }
        for (const float channel : profile.color)
            writer.Write(static_cast<std::uint32_t>(std::lround(channel * 255.0f)), 8);
        auto& body = writer.Bytes();
        body.resize(kBasicBodySize, 0);
        return body;
    }

    CrosshairProduct::ShareCode::DecodeResult DecodeBasic(const std::uint8_t* body, const std::size_t size) {
        if (size != kBasicBodySize) return {{}, "The code is incomplete or contains extra text."};
        BitReader reader(body, size);
        Profile profile;
        const auto style = static_cast<int>(reader.Read(4));
        profile.centerDot = reader.Read(1) != 0;
        profile.outline = reader.Read(1) != 0;
        bool inRange = true;
        for (const auto& field : kShapeFields) {
            const int tenths = static_cast<int>(reader.Read(field.bits)) + field.minimum;
            inRange = inRange && tenths <= field.maximum;
            profile.*field.member = static_cast<float>(tenths) / 10.0f;
        }
        for (auto& channel : profile.color)
            channel = static_cast<float>(reader.Read(8)) / 255.0f;
        // Unknown styles and reserved bits come from a newer build that kept
        // this format, so they need an update rather than being damage.
        if (style >= kBasicStyleCount || !reader.RestIsZero()) return {{}, "This code needs a newer version of Wolper."};
        if (!inRange) return {{}, "The code contains invalid crosshair settings."};
        profile.style = style == 3 ? Style::Cross : static_cast<Style>(style);
        if (style == 3) profile.arms[3] = false;
        return {profile, nullptr};
    }

    std::vector<std::uint8_t> EncodeExtended(const Profile& profile) {
        BitWriter writer;
        writer.Write(profile.innerLines ? 1 : 0, 1);
        writer.Write(0, 1);
        writer.WriteTenths(7.0f, 10, 9);
        writer.WriteTenths(3.0f, 0, 8);
        writer.WriteArms(profile.arms);
        writer.WriteTenths(0.0f, -1800, 12);
        const auto& outer = profile.outer;
        writer.Write(outer.enabled ? 1 : 0, 1);
        writer.WriteTenths(outer.size, 10, 9);
        writer.WriteTenths(outer.gap, 0, 9);
        writer.WriteTenths(outer.thickness, 10, 7);
        writer.Write(0, 1);
        writer.WriteTenths(4.0f, 10, 9);
        writer.WriteTenths(12.0f, 0, 9);
        writer.WriteArms(outer.arms);
        writer.WriteColor(outer.color);
        writer.Write(profile.squareDot ? 1 : 0, 1);
        writer.Write(profile.customDotColor ? 1 : 0, 1);
        writer.WriteColor(profile.dotColor);
        writer.Write(profile.softOutline ? 1 : 0, 1);
        writer.WriteColor(profile.outlineColor);
        auto body = EncodeBasic(profile);
        const auto& extended = writer.Bytes();
        body.insert(body.end(), extended.begin(), extended.end());
        return body;
    }

    CrosshairProduct::ShareCode::DecodeResult DecodeExtended(const std::uint8_t* body, const std::size_t size) {
        if (size != kExtendedBodySize) return {{}, "The code is incomplete or contains extra text."};
        auto result = DecodeBasic(body, kBasicBodySize);
        if (!result) return result;
        auto& profile = result.profile;
        BitReader reader(body + kBasicBodySize, size - kBasicBodySize);
        bool inRange = true;
        profile.innerLines = reader.Read(1) != 0;
        reader.Read(1);
        reader.ReadTenths(10, 300, 9, inRange);
        reader.ReadTenths(0, 200, 8, inRange);
        reader.ReadArms(profile.arms);
        if ((body[0] >> 4) == 3) profile.arms[3] = false;
        reader.ReadTenths(-1800, 1800, 12, inRange);
        auto& outer = profile.outer;
        outer.enabled = reader.Read(1) != 0;
        outer.size = reader.ReadTenths(10, 300, 9, inRange);
        outer.gap = reader.ReadTenths(0, 400, 9, inRange);
        outer.thickness = reader.ReadTenths(10, 80, 7, inRange);
        reader.Read(1);
        reader.ReadTenths(10, 300, 9, inRange);
        reader.ReadTenths(0, 400, 9, inRange);
        reader.ReadArms(outer.arms);
        reader.ReadColor(outer.color);
        profile.squareDot = reader.Read(1) != 0;
        profile.customDotColor = reader.Read(1) != 0;
        reader.ReadColor(profile.dotColor);
        profile.softOutline = reader.Read(1) != 0;
        reader.ReadColor(profile.outlineColor);
        if (!reader.RestIsZero()) return {{}, "This code needs a newer version of Wolper."};
        if (!inRange || !Valid(profile)) return {{}, "The code contains invalid crosshair settings."};
        return result;
    }

    // Visits the squares that are not mirrored copies, each with its left and upper neighbor.
    template<typename Visit>
    void ForEachCodedSquare(const Drawing& drawing, const Mirror mirror, const Drawing::Extent reach, Visit&& visit) {
        const int top = mirror >= Mirror::Quarters ? 0 : -reach.y;
        for (int y = top; y <= reach.y; ++y) {
            const int start = mirror == Mirror::Eighths ? y : (mirror == Mirror::Off ? -reach.x : 0);
            for (int x = start; x <= reach.x; ++x) {
                const std::uint8_t above = y > top ? drawing.At(x, y - 1) : 0;
                const std::uint8_t left = x > start ? drawing.At(x - 1, y) : above;
                visit(x, y, left, above);
            }
        }
    }

    std::vector<std::uint8_t> EncodeDrawn(const Profile& profile) {
        const Drawing& drawing = *profile.drawing;
        BitWriter writer;
        writer.Write(static_cast<std::uint32_t>(profile.drawingScale - 1), 2);
        writer.Write(profile.smoothDrawing ? 1 : 0, 1);
        writer.Write(profile.outline ? 1 : 0, 1);
        writer.Write(profile.softOutline ? 1 : 0, 1);
        writer.WriteTenths(profile.outlineThickness, 5, 6);
        writer.WriteColor(profile.outlineColor);

        const Mirror mirror = drawing.Symmetry();
        const Drawing::Extent reach = drawing.Reach();
        writer.Write(static_cast<std::uint32_t>(mirror), 2);
        writer.Write(static_cast<std::uint32_t>(reach.x), 6);
        writer.Write(static_cast<std::uint32_t>(reach.y), 6);

        // Only the used colors are written, so squares are numbered anew.
        const auto used = drawing.UsedColors();
        const auto colorCount = static_cast<std::uint32_t>(std::count(used.begin(), used.end(), true));
        std::array<std::uint8_t, Drawing::kColorCount + 1> renumbered{};
        std::uint8_t next = 1;
        writer.Write(colorCount, 4);
        for (std::size_t index = 0; index < used.size(); ++index) {
            if (!used[index]) continue;
            renumbered[index + 1] = next++;
            for (int channel = 0; channel < 4; ++channel)
                writer.Write(drawing.colors[index] >> (channel * 8) & 0xFFu, 8);
        }

        const int colorBits = std::bit_width(colorCount);
        ForEachCodedSquare(drawing, mirror, reach, [&](const int x, const int y, const std::uint8_t left, const std::uint8_t above) {
            const std::uint8_t square = drawing.At(x, y);
            if (left != above) {
                writer.Write(square == left ? 1 : 0, 1);
                if (square == left) return;
            }
            writer.Write(square == above ? 1 : 0, 1);
            if (square != above) writer.Write(renumbered[square], colorBits);
        });
        return writer.Bytes();
    }

    CrosshairProduct::ShareCode::DecodeResult DecodeDrawn(const std::uint8_t* body, const std::size_t size) {
        BitReader reader(body, size);
        Profile profile;
        bool inRange = true;
        profile.style = Style::Drawn;
        profile.drawingScale = static_cast<int>(reader.Read(2)) + 1;
        profile.smoothDrawing = reader.Read(1) != 0;
        profile.outline = reader.Read(1) != 0;
        profile.softOutline = reader.Read(1) != 0;
        profile.outlineThickness = reader.ReadTenths(5, 40, 6, inRange);
        reader.ReadColor(profile.outlineColor);

        const auto mirror = static_cast<Mirror>(reader.Read(2));
        Drawing::Extent reach;
        reach.x = static_cast<int>(reader.Read(6));
        reach.y = static_cast<int>(reader.Read(6));
        inRange = inRange && Drawing::Contains(reach.x, reach.y);
        Drawing drawing;
        const std::uint32_t colorCount = reader.Read(4);
        for (std::uint32_t index = 0; index < colorCount; ++index) {
            drawing.colors[index] = 0;
            for (int channel = 0; channel < 4; ++channel)
                drawing.colors[index] |= reader.Read(8) << (channel * 8);
        }
        if (!inRange) return {{}, "The code contains invalid crosshair settings."};

        const int colorBits = std::bit_width(colorCount);
        ForEachCodedSquare(drawing, mirror, reach, [&](const int x, const int y, const std::uint8_t left, const std::uint8_t above) {
            std::uint32_t square = left;
            if (left == above || !reader.Read(1)) square = reader.Read(1) ? above : reader.Read(colorBits);
            inRange = inRange && square <= colorCount;
            CrosshairProduct::ForEachMirrored(x, y, mirror, [&](const int copyX, const int copyY) { drawing.Set(copyX, copyY, static_cast<std::uint8_t>(square)); });
        });
        if (!reader.InLastByte()) return {{}, "The code is incomplete or contains extra text."};
        if (!inRange || !reader.RestIsZero()) return {{}, "The code contains invalid crosshair settings."};
        profile.drawing = CrosshairProduct::SharedDrawing(drawing);
        return {profile, nullptr};
    }

    std::vector<std::uint8_t> EncodeBody(const Profile& profile, const std::uint8_t format) {
        switch (format) {
            case kFormatDrawn:
                return EncodeDrawn(profile);
            case kFormatExtended:
                return EncodeExtended(profile);
            default:
                return EncodeBasic(profile);
        }
    }
} // namespace

namespace CrosshairProduct::ShareCode {
    std::string Encode(const Profile& profile) {
        if (!Valid(profile)) return {};
        const std::uint8_t format = profile.style == Style::Drawn ? kFormatDrawn : (HasExtendedSettings(profile) ? kFormatExtended : kFormatBasic);
        std::vector<std::uint8_t> body{format};
        const auto appearance = EncodeBody(profile, format);
        body.insert(body.end(), appearance.begin(), appearance.end());
        return ConfigCode::Encode(kPrefix, body);
    }

    DecodeResult Decode(std::string_view code) {
        if (code.size() > kMaxLength) return {{}, "This code is too long."};
        if (code.find_first_not_of(" \t\r\n") == std::string_view::npos) return {{}, "Paste a crosshair code to apply it."};
        auto decoded = ConfigCode::Decode(code, kPrefix, kMaxLength, "This is not a Wolper crosshair code.");
        if (!decoded) return {{}, decoded.error};
        const auto format = decoded.bytes[0];
        if (format == kFormatBasic) return DecodeBasic(decoded.bytes.data() + 1, decoded.bytes.size() - 1);
        if (format == kFormatExtended) return DecodeExtended(decoded.bytes.data() + 1, decoded.bytes.size() - 1);
        if (format == kFormatDrawn) return DecodeDrawn(decoded.bytes.data() + 1, decoded.bytes.size() - 1);
        if (format > kNewestFormat) return {{}, "This code needs a newer version of Wolper."};
        return {{}, "The code appears damaged. Copy it again."};
    }
} // namespace CrosshairProduct::ShareCode
