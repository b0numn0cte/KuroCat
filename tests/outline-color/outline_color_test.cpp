#include <cassert>
#include <iostream>
#include <string>

#include "OutlineColor.hpp"

int main() {
    using namespace kuro_outline;

    // Valid parsing & canonical uppercase normalization
    {
        RGB c;
        assert(parseHex("#FFFFFF", c));
        assert(c == (RGB{255, 255, 255}));
        assert(parseHex("#1f2328", c));
        assert(c == (RGB{0x1F, 0x23, 0x28}));
        assert(parseHex("  #6b4F3b\r\n", c));
        assert(c == (RGB{0x6B, 0x4F, 0x3B}));
        assert(parseHex("#000000", c));
        assert(c == (RGB{0, 0, 0}));

        assert(normalizeHex("#e6a23c") == "#E6A23C");
        assert(normalizeHex(" #9ca3af ") == "#9CA3AF");
        assert(formatHex(0x1F, 0x23, 0x28) == "#1F2328");
        assert(toRgb24({0xE6, 0xA2, 0x3C}) == 0xE6A23Cu);
    }

    // Strict rejection & safe fallback to #FFFFFF
    {
        const char* invalid[] = {
            "",
            "   ",
            "#",
            "#FFF",
            "#FFFF",
            "#FFFFFFFF",
            "FFFFFF",
            "#GGGGGG",
            "#12345",
            "#1234567",
            "#12345Z",
            "0xFFFFFF",
            "rgb(255,255,255)",
            "#12 345",
            "#-12345",
        };
        for (const char* s : invalid) {
            RGB c{1, 2, 3};
            assert(!parseHex(s, c));
            assert(normalizeHex(s) == "#FFFFFF");
            assert(parseOrDefault(s) == kDefaultRGB);
            assert(rgb24OrDefault(s) == 0xFFFFFFu);
            assert(presetIndex(s) == -1);
        }
    }

    // Embedded null byte must be rejected
    {
        std::string withNull("#FF\0FF1", 7);
        RGB c;
        assert(!parseHex(withNull, c));
        assert(normalizeHex(withNull) == "#FFFFFF");
    }

    // Preset table integrity
    {
        assert(kPresetCount == 5);
        for (int i = 0; i < kPresetCount; ++i) {
            RGB c;
            assert(parseHex(kPresets[i].hex, c));
            assert(c == kPresets[i].rgb);
            assert(normalizeHex(kPresets[i].hex) == kPresets[i].hex);
            assert(presetIndex(kPresets[i].hex) == i);
        }
        assert(presetIndex("#1f2328") == 1);
        assert(presetIndex("#123456") == -1);
    }

    std::cout << "outline_color_test: all assertions passed\n";
    return 0;
}
