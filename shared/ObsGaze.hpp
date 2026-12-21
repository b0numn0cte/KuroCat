// Shared OBS Hide-Desktop logical anchor & gaze calculation helpers for Windows and Linux
// (mirrored in Sources/CatPhysics.swift + Sources/OverlayWindow.swift on macOS).
// Header-only, C++17, zero external dependencies.
#pragma once
#include <algorithm>
#include <cmath>
#include <vector>

namespace obsgaze {

constexpr int kUnsetPos = -99999;
constexpr float kCanvasWidth = 360.0f;
constexpr float kCanvasHeight = 320.0f;

struct Rect {
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;

    int width() const { return std::max(1, right - left); }
    int height() const { return std::max(1, bottom - top); }
};

/// Returns true iff `target` overlaps at least one real monitor rectangle by at least `minOverlap` px
/// along both axes (or the full target extent if smaller than `minOverlap`).
inline bool rectVisibleOnAnyMonitor(const Rect& target, const std::vector<Rect>& monitors, int minOverlap = 40) {
    const int reqW = std::min(minOverlap, std::max(1, target.right - target.left));
    const int reqH = std::min(minOverlap, std::max(1, target.bottom - target.top));
    for (const Rect& m : monitors) {
        const int il = std::max(target.left, m.left);
        const int it = std::max(target.top, m.top);
        const int ir = std::min(target.right, m.right);
        const int ib = std::min(target.bottom, m.bottom);
        if ((ir - il) >= reqW && (ib - it) >= reqH) {
            return true;
        }
    }
    return false;
}

/// Resolves the logical desktop rectangle for the cat (used both when placing/restoring the window
/// and when computing gaze origin while the real window is parked offscreen in OBS Hide Desktop mode).
/// Guarantees visible and hidden-desktop modes agree on the exact same anchor, including on L-shaped
/// multi-monitor setups and negative secondary monitor coordinates.
inline Rect resolveLogicalDesktopRect(int savedX, int savedY, int width, int height,
                                      const std::vector<Rect>& monitors,
                                      const Rect& defaultRect,
                                      int minOverlap = 40) {
    const int w = std::max(1, width);
    const int h = std::max(1, height);
    if (savedX != kUnsetPos && savedY != kUnsetPos) {
        const Rect candidate{ savedX, savedY, savedX + w, savedY + h };
        if (monitors.empty() || rectVisibleOnAnyMonitor(candidate, monitors, minOverlap)) {
            return candidate;
        }
    }
    return Rect{ defaultRect.left, defaultRect.top, defaultRect.left + w, defaultRect.top + h };
}

/// Computes a bottom-center anchored resized rectangle from a logical rectangle.
inline Rect anchorBottomCenterRect(const Rect& oldRect, int newW, int newH) {
    const int w = std::max(1, newW);
    const int h = std::max(1, newH);
    const int oldMidX = (oldRect.left + oldRect.right) / 2;
    const int oldBotY = oldRect.bottom;
    const int x = oldMidX - w / 2;
    const int y = oldBotY - h;
    return Rect{ x, y, x + w, y + h };
}

struct GazeTarget {
    float headScreenX = 0.0f;
    float headScreenY = 0.0f;
    float cursorNX = 0.0f;
    float cursorNY = 0.0f;
};

/// Computes the normalized head/eye gaze target vector from a logical window rectangle and screen cursor.
/// Matches Sources/CatPhysics.swift, windows/src/CatPhysics.hpp, and linux/src/CatPhysics.hpp.
inline GazeTarget computeGazeTarget(const Rect& gazeRect,
                                    float eyeOriginCanvasX, float eyeOriginCanvasY,
                                    float cursorX, float cursorY,
                                    bool flipHorizontal, float rotationDeg,
                                    bool yUpScreen = false) {
    const float winW = std::max(1.0f, static_cast<float>(gazeRect.right - gazeRect.left));
    const float winScale = std::max(0.2f, winW / kCanvasWidth);
    const bool hasRot = std::fabs(rotationDeg) > 0.05f;
    const float rotRad = rotationDeg * (3.14159265f / 180.0f);
    const float flipSign = flipHorizontal ? -1.0f : 1.0f;

    float headCanvasX = flipHorizontal ? (kCanvasWidth - eyeOriginCanvasX) : eyeOriginCanvasX;
    float headCanvasY = eyeOriginCanvasY;
    if (hasRot) {
        const float fitScale = 1.0f - std::fabs(std::sin(rotRad)) * 0.14f;
        const float dx = headCanvasX - kCanvasWidth * 0.5f;
        const float dy = headCanvasY - kCanvasHeight * 0.5f;
        headCanvasX = kCanvasWidth * 0.5f + (dx * std::cos(rotRad) - dy * std::sin(rotRad)) * fitScale;
        headCanvasY = kCanvasHeight * 0.5f + (dx * std::sin(rotRad) + dy * std::cos(rotRad)) * fitScale;
    }

    const float headScreenX = static_cast<float>(gazeRect.left) + headCanvasX * winScale;
    const float headScreenY = yUpScreen
        ? (static_cast<float>(gazeRect.bottom) - headCanvasY * winScale)
        : (static_cast<float>(gazeRect.top) + headCanvasY * winScale);

    const float rawWorldDx = cursorX - headScreenX;
    const float rawWorldDy = yUpScreen ? -(cursorY - headScreenY) : (cursorY - headScreenY);
    const float localWorldDx = hasRot ? (rawWorldDx * std::cos(-rotRad) - rawWorldDy * std::sin(-rotRad)) : rawWorldDx;
    const float localWorldDy = hasRot ? (rawWorldDx * std::sin(-rotRad) + rawWorldDy * std::cos(-rotRad)) : rawWorldDy;

    const float curDx = (localWorldDx / 290.0f) * flipSign;
    const float curDy = localWorldDy / 260.0f;
    const float curMag = std::hypot(curDx, curDy);
    const float clampedCur = std::min(1.0f, curMag);

    GazeTarget out;
    out.headScreenX = headScreenX;
    out.headScreenY = headScreenY;
    out.cursorNX = curMag > 0.001f ? (curDx / curMag) * clampedCur : 0.0f;
    out.cursorNY = curMag > 0.001f ? (curDy / curMag) * clampedCur : 0.0f;
    return out;
}

} // namespace obsgaze
