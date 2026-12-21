#pragma once
// Shared pure-C++17 Wayland/XWayland cursor tracking state machine (Issue #110).
// Decoupled from X11/GTK/evdev headers so both Linux InputEngine and cross-platform
// unit tests exercise the exact same coordinate arbitration logic.
#include <algorithm>

namespace wayland_cursor {

struct CursorSample {
    bool waylandSession = false;
    bool hasLocalCursor = false;
    float localX = 0.0f;
    float localY = 0.0f;
    bool hasXCursor = false;
    bool newXCursor = false; // true when XQueryPointer saw first sample, changed root (rx,ry), or changed non-zero child window
    bool xCursorOnWindow = false;
    float xCursorX = 0.0f;
    float xCursorY = 0.0f;
    bool hasFallbackCursor = false;
    float fallbackX = 0.0f;
    float fallbackY = 0.0f;
    float evdevDx = 0.0f;
    float evdevDy = 0.0f;
    int rootWidth = 0;
    int rootHeight = 0;
};

struct State {
    bool initialized = false;
    bool positionExact = false;
    bool usesX11RootPixels = false;
    float curX = 0.0f;
    float curY = 0.0f;
};

// Pure helper matching XQueryPointer sample acceptance on Wayland/XWayland:
// accepts a sample whenever root coordinates actually changed regardless of child == 0
// (e.g. DDE desktop / panel / native Wayland surfaces under XWayland), or when entering a new X11 window.
inline bool shouldAcceptXQuerySample(bool hadXCursor, float prevX, float prevY,
                                     unsigned long prevChild,
                                     float newX, float newY, unsigned long newChild) {
    if (!hadXCursor) return true;
    if (newX != prevX || newY != prevY) return true;
    if (newChild != 0 && newChild != prevChild) return true;
    return false;
}

inline void resolve(State& st, const CursorSample& in, float& relDx, float& relDy) {
    if (!in.waylandSession) {
        // Classic X11 path: always trust XQueryPointer root pixels and accumulate relative deltas.
        relDx += in.evdevDx;
        relDy += in.evdevDy;
        if (in.hasXCursor) {
            st.curX = in.xCursorX;
            st.curY = in.xCursorY;
            st.usesX11RootPixels = true;
        } else if (in.hasFallbackCursor) {
            st.curX = in.fallbackX;
            st.curY = in.fallbackY;
            st.usesX11RootPixels = false;
        }
        st.positionExact = true;
        return;
    }

    // Wayland / XWayland path:
    // 1. Direct GTK motion inside our own window is always exact in logical pixels.
    if (in.hasLocalCursor) {
        st.curX = in.localX;
        st.curY = in.localY;
        st.positionExact = true;
        st.usesX11RootPixels = false;
        return;
    }

    // 2. Accept updated XQueryPointer root coordinates even when child == 0 (desktop / panel /
    //    native Wayland surface), fixing Issue #110 cursor freeze when evdev isn't active.
    if (in.newXCursor) {
        st.curX = in.xCursorX;
        st.curY = in.xCursorY;
        st.positionExact = true;
        st.usesX11RootPixels = true;
        return;
    }

    // 3. XWayland repeated stale coordinates over a native Wayland window: integrate evdev deltas
    //    when available and preserve exactness while stationary.
    if (!st.initialized) {
        if (in.hasXCursor) {
            st.curX = in.xCursorX;
            st.curY = in.xCursorY;
            st.usesX11RootPixels = true;
        } else if (in.hasFallbackCursor) {
            st.curX = in.fallbackX;
            st.curY = in.fallbackY;
            st.usesX11RootPixels = false;
        } else {
            st.curX = in.rootWidth * 0.5f;
            st.curY = in.rootHeight * 0.5f;
            st.usesX11RootPixels = true;
        }
    }
    if (in.evdevDx != 0.0f || in.evdevDy != 0.0f) {
        st.positionExact = false;
        if (in.rootWidth > 0 && in.rootHeight > 0) {
            st.curX = std::clamp(st.curX + in.evdevDx, 0.0f, static_cast<float>(in.rootWidth - 1));
            st.curY = std::clamp(st.curY + in.evdevDy, 0.0f, static_cast<float>(in.rootHeight - 1));
        }
        relDx = in.evdevDx;
        relDy = in.evdevDy;
    }
}

} // namespace wayland_cursor
