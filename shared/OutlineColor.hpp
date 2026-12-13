#pragma once
// Shared outline color parsing, normalization, and presets (Windows / Linux).
// Mirrors the Swift OutlineColor helper in Sources/CatPhysics.swift.

#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace kuro_outline {

struct RGB {
    uint8_t r = 255;
    uint8_t g = 255;
    uint8_t b = 255;

    constexpr bool operator==(const RGB& o) const { return r == o.r && g == o.g && b == o.b; }
    constexpr bool operator!=(const RGB& o) const { return !(*this == o); }
};

struct Preset {
    const char* hex;
    RGB rgb;
    const char* zh;
    const char* en;
    const char* ru;
};

inline constexpr const char* kDefaultHex = "#FFFFFF";
inline constexpr RGB kDefaultRGB = { 255, 255, 255 };
inline constexpr int kPresetCount = 5;

inline constexpr Preset kPresets[kPresetCount] = {
    { "#FFFFFF", { 0xFF, 0xFF, 0xFF }, "\xE7\xBA\xAF\xE7\x99\xBD",         "Pure White", "Белый" },
    { "#1F2328", { 0x1F, 0x23, 0x28 }, "\xE5\xA2\xA8\xE9\xBB\x91",         "Ink Black",  "Чёрный" },
    { "#6B4F3B", { 0x6B, 0x4F, 0x3B }, "\xE6\x9A\x96\xE6\xA3\x95",         "Warm Brown", "Тёплый коричневый" },
    { "#9CA3AF", { 0x9C, 0xA3, 0xAF }, "\xE6\xB5\x85\xE7\x81\xB0",         "Cool Gray",  "Светло-серый" },
    { "#E6A23C", { 0xE6, 0xA2, 0x3C }, "\xE5\xA5\xB6\xE6\xB2\xB9\xE9\x87\x91", "Cream Gold", "Золотистый" },
};

inline constexpr int hexNibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

inline std::string_view trimAscii(std::string_view s) {
    auto isWs = [](char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; };
    while (!s.empty() && isWs(s.front())) s.remove_prefix(1);
    while (!s.empty() && isWs(s.back())) s.remove_suffix(1);
    return s;
}

// Strict 6-digit #RRGGBB parser. Rejects shorthand, alpha, missing '#', and non-hex characters.
inline bool parseHex(std::string_view input, RGB& out) {
    std::string_view s = trimAscii(input);
    if (s.size() != 7 || s[0] != '#') return false;
    int nib[6];
    for (int i = 0; i < 6; ++i) {
        nib[i] = hexNibble(s[i + 1]);
        if (nib[i] < 0) return false;
    }
    out.r = static_cast<uint8_t>((nib[0] << 4) | nib[1]);
    out.g = static_cast<uint8_t>((nib[2] << 4) | nib[3]);
    out.b = static_cast<uint8_t>((nib[4] << 4) | nib[5]);
    return true;
}

inline std::string formatHex(uint8_t r, uint8_t g, uint8_t b) {
    char buf[8];
    std::snprintf(buf, sizeof(buf), "#%02X%02X%02X", (unsigned)r, (unsigned)g, (unsigned)b);
    return std::string(buf, 7);
}

inline std::string formatHex(RGB c) {
    return formatHex(c.r, c.g, c.b);
}

inline RGB parseOrDefault(std::string_view input) {
    RGB c = kDefaultRGB;
    if (!parseHex(input, c)) return kDefaultRGB;
    return c;
}

inline std::string normalizeHex(std::string_view input) {
    RGB c = kDefaultRGB;
    if (!parseHex(input, c)) return std::string(kDefaultHex);
    return formatHex(c);
}

inline constexpr uint32_t toRgb24(RGB c) {
    return (static_cast<uint32_t>(c.r) << 16) |
           (static_cast<uint32_t>(c.g) << 8) |
           static_cast<uint32_t>(c.b);
}

inline uint32_t rgb24OrDefault(std::string_view input) {
    return toRgb24(parseOrDefault(input));
}

inline int presetIndex(std::string_view input) {
    RGB c;
    if (!parseHex(input, c)) return -1;
    for (int i = 0; i < kPresetCount; ++i) {
        if (kPresets[i].rgb == c) return i;
    }
    return -1;
}

} // namespace kuro_outline
