#pragma once
// Shared graphics-tablet device filtering & active-input-first arbitration.
// Pure C++17, zero platform dependencies — used by Windows & Linux InputEngine
// and mirrored identically in Sources/InputEngine.swift (macOS).
#include <algorithm>
#include <cstdint>
#include <string_view>

namespace tabletfilter {

// Dedicated graphics tablet vendor IDs allowed to activate tablet mode via
// static hardware enumeration (in addition to live pen/pressure input).
inline bool isWhitelistedTabletVid(uint32_t vid) {
    switch (vid) {
        case 0x056A: // Wacom
        case 0x256C: // Huion / Gaomon
        case 0x28BD: // XP-Pen / UGEE
        case 0x5543: // UC-Logic / UGEE
        case 0x2FEB: // Veikk
        case 0x0B57: // Hanvon
        case 0x2179: // Hanvon (alt VID)
        case 0x34A0: // Xencelabs
        case 0x33F8: // Xencelabs (alt VID)
        case 0x2FBB: // Parblo
            return true;
        default:
            return false;
    }
}

// Non-tablet pointing/mouse/trackball and built-in touch/trackpad vendor IDs
// that must never be classified as drawing tablets (neither statically nor on
// spurious composite HID reports).
inline bool isBlacklistedNonTabletVid(uint32_t vid) {
    switch (vid) {
        // Trackball / gaming mouse / pointing device vendors (Issue #173)
        case 0x046D: // Logitech
        case 0x047D: // Kensington
        case 0x056E: // Elecom
        case 0x1532: // Razer
        case 0x1038: // SteelSeries
        case 0x1B1C: // Corsair
        // Built-in laptop touchpads, touchscreens & Apple trackpads/mice
        case 0x05AC: // Apple USB
        case 0x004C: // Apple Bluetooth
        case 0x1B96: // N-Trig built-in digitizer
        case 0x045E: // Microsoft Surface built-in digitizer
        case 0x06CB: // Synaptics Precision Touchpad
        case 0x04F3: // ELAN laptop touchpad/touchscreen
        case 0x0488: // Cirque touchpad
        case 0x27C6: // Goodix touchscreen
        case 0x222A: // ILI Technology touchscreen
            return true;
        default:
            return false;
    }
}

inline bool isAsciiAlpha(unsigned char c) {
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
}

inline bool containsAsciiCaseInsensitive(std::string_view haystack, std::string_view needle) {
    if (needle.empty() || haystack.size() < needle.size()) return false;
    auto toLower = [](unsigned char c) -> unsigned char {
        return (c >= 'A' && c <= 'Z') ? static_cast<unsigned char>(c - 'A' + 'a') : c;
    };
    const size_t limit = haystack.size() - needle.size();
    for (size_t i = 0; i <= limit; ++i) {
        size_t j = 0;
        while (j < needle.size() &&
               toLower(static_cast<unsigned char>(haystack[i + j])) ==
               toLower(static_cast<unsigned char>(needle[j]))) {
            ++j;
        }
        if (j == needle.size()) return true;
    }
    return false;
}

// ASCII word-boundary case-insensitive matcher: requires characters immediately
// before and after `word` (if any) to be non-alphabetic, so "pen" matches
// "Wacom Pen", "Pen stylus", "XP-Pen" without matching "Open" or "Independent".
inline bool containsAsciiWordCaseInsensitive(std::string_view haystack, std::string_view word) {
    if (word.empty() || haystack.size() < word.size()) return false;
    auto toLower = [](unsigned char c) -> unsigned char {
        return (c >= 'A' && c <= 'Z') ? static_cast<unsigned char>(c - 'A' + 'a') : c;
    };
    const size_t limit = haystack.size() - word.size();
    for (size_t i = 0; i <= limit; ++i) {
        if (i > 0 && isAsciiAlpha(static_cast<unsigned char>(haystack[i - 1]))) {
            continue;
        }
        const size_t end = i + word.size();
        if (end < haystack.size() && isAsciiAlpha(static_cast<unsigned char>(haystack[end]))) {
            continue;
        }
        size_t j = 0;
        while (j < word.size() &&
               toLower(static_cast<unsigned char>(haystack[i + j])) ==
               toLower(static_cast<unsigned char>(word[j]))) {
            ++j;
        }
        if (j == word.size()) return true;
    }
    return false;
}

// Case-insensitive product/device-name blacklist: rejects trackballs, mice,
// touchpads, touchscreens, keyboards, and virtual/remote stubs.
inline bool hasExcludedDeviceNameKeyword(std::string_view deviceName) {
    if (deviceName.empty()) return false;
    static constexpr std::string_view kExcludedKeywords[] = {
        "trackball",
        "rollerball",
        "pointing",
        "mouse",
        "touchpad",
        "trackpad",
        "touchscreen",
        "touch screen",
        "virtual",
        "sidecar",
        "remote",
        "keyboard",
        "tablet mode",
    };
    for (std::string_view kw : kExcludedKeywords) {
        if (containsAsciiCaseInsensitive(deviceName, kw)) return true;
    }
    return false;
}

// Heuristic device-name matcher for Linux XInput2 (where XIQueryDevice only
// provides the device name string). Rejects excluded keywords first and uses
// ASCII word boundaries for "pen" so words like "open" never false-match.
inline bool isXI2TabletDeviceName(std::string_view deviceName) {
    if (deviceName.empty()) return false;
    if (hasExcludedDeviceNameKeyword(deviceName)) return false;
    return containsAsciiCaseInsensitive(deviceName, "stylus") ||
           containsAsciiCaseInsensitive(deviceName, "eraser") ||
           containsAsciiWordCaseInsensitive(deviceName, "pen") ||
           containsAsciiCaseInsensitive(deviceName, "wacom") ||
           containsAsciiCaseInsensitive(deviceName, "huion") ||
           containsAsciiCaseInsensitive(deviceName, "gaomon") ||
           containsAsciiCaseInsensitive(deviceName, "xp-pen") ||
           containsAsciiCaseInsensitive(deviceName, "xencelabs") ||
           containsAsciiCaseInsensitive(deviceName, "veikk") ||
           containsAsciiCaseInsensitive(deviceName, "hanvon") ||
           containsAsciiCaseInsensitive(deviceName, "parblo");
}

struct DeviceDescriptor {
    uint32_t vendorId = 0;
    std::string_view productName;
    bool isExternalPhysical = false;
    bool isDigitizerOrVendorTabletInterface = false; // Digitizer (0x0D) or >= 0xFF00 / evdev pen+abs
    bool isExplicitPenInterface = false;             // Digitizer Pen (0x0D / 0x02) or evdev BTN_TOOL_PEN/BTN_STYLUS
};

// Static hardware enumeration filter: ONLY whitelisted tablet vendors with a
// physical external bus, valid tablet interface, and non-blacklisted name may
// activate tablet mode on initial static scan. Composite non-whitelisted HID
// devices are strictly barred from locking tablet mode statically.
inline bool canStaticEnumActivateTablet(const DeviceDescriptor& dev) {
    if (!dev.isExternalPhysical) return false;
    if (isBlacklistedNonTabletVid(dev.vendorId)) return false;
    if (hasExcludedDeviceNameKeyword(dev.productName)) return false;
    if (!isWhitelistedTabletVid(dev.vendorId)) return false;
    return dev.isDigitizerOrVendorTabletInterface || dev.isExplicitPenInterface;
}

// Live pen/stylus event source filter: allows whitelisted tablets and unknown
// external pen devices sending real pen events, while still hard-blocking
// blacklisted mouse/trackball vendors, excluded device names, and virtual stubs.
inline bool canAcceptLivePenEvent(const DeviceDescriptor& dev) {
    if (!dev.isExternalPhysical) return false;
    if (isBlacklistedNonTabletVid(dev.vendorId)) return false;
    if (hasExcludedDeviceNameKeyword(dev.productName)) return false;
    if (isWhitelistedTabletVid(dev.vendorId)) {
        return dev.isDigitizerOrVendorTabletInterface || dev.isExplicitPenInterface;
    }
    return dev.isExplicitPenInterface;
}

// Active-input-first arbitration constants.
inline constexpr double kMouseFallbackGraceSec = 1.2;
inline constexpr double kPenIdleTimeoutSec = 20.0;
inline constexpr double kPenProximityTimeoutSec = 25.0;

struct ArbitrationState {
    bool whitelistedHardwarePresent = false;
    double hardwareDetectedTime = 0.0;
    double lastTabletEventTime = 0.0;
    double lastRegularMouseEventTime = 0.0;
    bool penInProximity = false;
};

// Active-input-first arbitration:
// - Whitelisted hardware: initially activates tablet mode, and smoothly falls
//   back to mouse mode once regular relative mouse input continues with > 1.2s
//   elapsed since the last pen/pressure event (or initial plug-in).
// - Non-whitelisted hardware: never activates statically; requires live pen
//   events with lastTabletEventTime > lastRegularMouseEventTime, and falls back
//   as soon as regular relative mouse input dominates or pen goes idle.
inline bool isTabletModeActive(const ArbitrationState& s, double now) {
    if (s.whitelistedHardwarePresent) {
        const double baseline = (s.lastTabletEventTime > 0.0)
            ? std::max(s.lastTabletEventTime, s.hardwareDetectedTime)
            : s.hardwareDetectedTime;
        if (s.lastRegularMouseEventTime > baseline + kMouseFallbackGraceSec &&
            (now - baseline) > kMouseFallbackGraceSec) {
            return false;
        }
        return true;
    }
    if (s.lastTabletEventTime <= 0.0) return false;
    const double timeout = s.penInProximity ? kPenProximityTimeoutSec : kPenIdleTimeoutSec;
    if (now - s.lastTabletEventTime >= timeout) return false;
    return s.lastTabletEventTime > s.lastRegularMouseEventTime;
}

} // namespace tabletfilter
