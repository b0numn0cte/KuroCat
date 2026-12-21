// Tablet / trackball arbitration (shared/TabletFilter.hpp) and the cursor over Wayland
// (shared/WaylandCursor.hpp). The cases are the ones the official project keeps in
// tests/plugin-format/plugin_test.cpp (which does not build here).
// Build: c++ -std=c++17 -O2 -I shared tests/input-devices/input_devices_test.cpp -o input_devices_test
#include <cassert>
#include <cstdint>
#include <iostream>

#include "TabletFilter.hpp"
#include "WaylandCursor.hpp"

static int g_checks = 0;

template <class T>
static void expectTrue(const T& value) { ++g_checks; assert(value); }

// A mouse, a trackball or a touchpad must never turn the cat into "tablet mode",
// even when it calls itself a pen device.
static void testTabletFilter() {
    using namespace tabletfilter;

    const char* blockedNames[] = {
        "Logitech MX Ergo TrackBall",
        "Kensington Orbit Rollerball",
        "USB Optical Pointing Device",
        "Gaming Mouse Wireless",
        "Precision TouchPad HID",
        "Apple Magic Trackpad",
        "Wacom Intuos Mouse",
        "Virtual Pen Digitizer"
    };
    for (const char* name : blockedNames) {
        expectTrue(hasExcludedDeviceNameKeyword(name));
        DeviceDescriptor d;
        d.vendorId = 0x056A;   // even with a tablet vendor id
        d.productName = name;
        d.isExternalPhysical = true;
        d.isDigitizerOrVendorTabletInterface = true;
        d.isExplicitPenInterface = true;
        expectTrue(!canStaticEnumActivateTablet(d));
        expectTrue(!canAcceptLivePenEvent(d));
    }

    // Vendors of mice and keyboards are never tablets.
    const uint32_t blockedVids[] = { 0x046D, 0x047D, 0x056E, 0x1532, 0x1038, 0x1B1C };
    for (uint32_t vid : blockedVids) {
        expectTrue(isBlacklistedNonTabletVid(vid));
        DeviceDescriptor d;
        d.vendorId = vid;
        d.productName = "Composite HID";
        d.isExternalPhysical = true;
        d.isDigitizerOrVendorTabletInterface = true;
        d.isExplicitPenInterface = true;
        expectTrue(!canStaticEnumActivateTablet(d));
        expectTrue(!canAcceptLivePenEvent(d));
    }

    // Known tablet makers are recognised as soon as they are plugged in.
    const uint32_t allowedVids[] = { 0x056A, 0x256C, 0x28BD, 0x5543, 0x2FEB, 0x0B57, 0x2179, 0x34A0, 0x33F8, 0x2FBB };
    for (uint32_t vid : allowedVids) {
        expectTrue(isWhitelistedTabletVid(vid));
        DeviceDescriptor d;
        d.vendorId = vid;
        d.productName = "Drawing Tablet Pen";
        d.isExternalPhysical = true;
        d.isDigitizerOrVendorTabletInterface = true;
        d.isExplicitPenInterface = true;
        expectTrue(canStaticEnumActivateTablet(d));
        expectTrue(canAcceptLivePenEvent(d));
    }

    // An unknown device turns tablet mode on only when its pen really touches.
    {
        DeviceDescriptor composite;
        composite.vendorId = 0x1234;
        composite.productName = "Composite USB Device";
        composite.isExternalPhysical = true;
        composite.isDigitizerOrVendorTabletInterface = true;
        composite.isExplicitPenInterface = true;
        expectTrue(!canStaticEnumActivateTablet(composite));
        expectTrue(canAcceptLivePenEvent(composite));

        ArbitrationState st;
        st.whitelistedHardwarePresent = false;
        expectTrue(!isTabletModeActive(st, 10.0));
        st.lastRegularMouseEventTime = 5.0;
        st.lastTabletEventTime = 10.0;
        expectTrue(isTabletModeActive(st, 10.2));    // the pen touched last
        st.lastRegularMouseEventTime = 10.3;
        expectTrue(!isTabletModeActive(st, 10.4));    // the mouse took over
    }

    // A known tablet: tablet mode from the start, a short mouse bump does not break it,
    // a mouse that keeps moving for more than 1.2 s does.
    {
        ArbitrationState st;
        st.whitelistedHardwarePresent = true;
        st.hardwareDetectedTime = 1.0;
        expectTrue(isTabletModeActive(st, 1.5));

        st.lastTabletEventTime = 10.0;
        st.lastRegularMouseEventTime = 10.8;
        expectTrue(isTabletModeActive(st, 11.0));

        st.lastRegularMouseEventTime = 11.35;
        expectTrue(!isTabletModeActive(st, 11.4));

        st.lastTabletEventTime = 12.0;
        expectTrue(isTabletModeActive(st, 12.05));
    }

    // "pen" is matched as a whole word: "open" and "independent" are not pens.
    {
        expectTrue(!containsAsciiWordCaseInsensitive("OpenRGB HID", "pen"));
        expectTrue(!containsAsciiWordCaseInsensitive("OpenInput USB Device", "pen"));
        expectTrue(!containsAsciiWordCaseInsensitive("Independent HID Controller", "pen"));
        expectTrue(!containsAsciiWordCaseInsensitive("Suspend Button", "pen"));
        expectTrue(!containsAsciiWordCaseInsensitive("Pencil Stub", "pen"));
        expectTrue(containsAsciiWordCaseInsensitive("Pen", "pen"));
        expectTrue(containsAsciiWordCaseInsensitive("Wacom Intuos Pen", "pen"));
        expectTrue(containsAsciiWordCaseInsensitive("Pen Tablet", "pen"));
        expectTrue(containsAsciiWordCaseInsensitive("XP-Pen Deco 01 V2", "pen"));
        expectTrue(containsAsciiWordCaseInsensitive("USB Pen-0", "pen"));
        expectTrue(containsAsciiWordCaseInsensitive("OpenInput Pen", "pen"));

        const char* xi2NonTablets[] = {
            "OpenRGB USB HID",
            "OpenInput Controller",
            "Open Source Trackpoint",
            "Independent HID Device",
            "Logitech OpenGaming Trackball",
            "Wacom Intuos Mouse",
            "Virtual Pen Digitizer"
        };
        for (const char* name : xi2NonTablets) expectTrue(!isXI2TabletDeviceName(name));

        const char* xi2Tablets[] = {
            "Wacom Intuos PT S Pen stylus",
            "HUION Huion Tablet Pen",
            "XP-Pen Deco 01 V2",
            "Generic USB Pen",
            "Pen Tablet Stylus",
            "UGEE Eraser",
            "OpenInput Pen"
        };
        for (const char* name : xi2Tablets) expectTrue(isXI2TabletDeviceName(name));
    }
}

// Under Wayland the pointer position over the desktop is read from the XWayland root window;
// the old code dropped such samples (no child window) and the cat stopped following the cursor.
static void testWaylandCursor() {
    using namespace wayland_cursor;

    expectTrue(shouldAcceptXQuerySample(false, 0.0f, 0.0f, 0, 100.0f, 200.0f, 0));
    expectTrue(shouldAcceptXQuerySample(true, 100.0f, 200.0f, 0, 120.0f, 210.0f, 0));
    expectTrue(!shouldAcceptXQuerySample(true, 120.0f, 210.0f, 0, 120.0f, 210.0f, 0));
    expectTrue(shouldAcceptXQuerySample(true, 120.0f, 210.0f, 0, 120.0f, 210.0f, 42));

    State st;
    float relDx = 0.0f, relDy = 0.0f;
    CursorSample s1;
    s1.waylandSession = true;
    s1.hasXCursor = true;
    s1.newXCursor = true;
    s1.xCursorOnWindow = false;   // over the desktop: no child window
    s1.xCursorX = 800.0f;
    s1.xCursorY = 450.0f;
    s1.rootWidth = 1920;
    s1.rootHeight = 1080;
    resolve(st, s1, relDx, relDy);
    st.initialized = true;
    expectTrue(st.curX == 800.0f && st.curY == 450.0f);
    expectTrue(st.positionExact);
    expectTrue(st.usesX11RootPixels);

    // The pointer rests on the desktop: the position stays exact (petting does not flicker off).
    CursorSample s2 = s1;
    s2.newXCursor = false;
    resolve(st, s2, relDx, relDy);
    expectTrue(st.curX == 800.0f && st.curY == 450.0f);
    expectTrue(st.positionExact);

    // Over a native Wayland program the X coordinates freeze: the deltas are added up instead.
    CursorSample s3 = s2;
    s3.evdevDx = 35.0f;
    s3.evdevDy = -20.0f;
    resolve(st, s3, relDx, relDy);
    expectTrue(st.curX == 835.0f && st.curY == 430.0f);
    expectTrue(!st.positionExact);
    expectTrue(relDx == 35.0f && relDy == -20.0f);

    // A pointer event of the cat's own window wins again with an exact position.
    CursorSample s4 = s2;
    s4.hasLocalCursor = true;
    s4.localX = 410.0f;
    s4.localY = 215.0f;
    resolve(st, s4, relDx, relDy);
    expectTrue(st.curX == 410.0f && st.curY == 215.0f);
    expectTrue(st.positionExact);
    expectTrue(!st.usesX11RootPixels);
}

int main() {
    testTabletFilter();
    testWaylandCursor();
    std::cout << "input_devices_test: " << g_checks << " checks passed (tablet filter, Wayland cursor)\n";
    return 0;
}
