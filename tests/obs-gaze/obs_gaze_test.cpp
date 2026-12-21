#include "ObsGaze.hpp"
#include "SkinSwap.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <vector>

static bool nearf(float a, float b, float eps = 1e-4f) {
    return std::fabs(a - b) <= eps;
}

static void testHideDesktopGazeInvariance() {
    // Primary 1920x1080 + secondary 2560x1440 to the right, L-shaped top offset
    const std::vector<obsgaze::Rect> monitors = {
        { 0, 0, 1920, 1080 },
        { 1920, -360, 4480, 1080 }
    };
    const obsgaze::Rect defaultRect{ 1536, 708, 1896, 1028 };

    // Cat sitting near middle-left of primary monitor (like Issue #89 screenshot 2)
    const int catX = 620, catY = 480, catW = 360, catH = 320;
    const obsgaze::Rect visibleRect{ catX, catY, catX + catW, catY + catH };

    // Cursor resting on the "Hide Desktop" checkbox to the upper-right of the cat
    const float cursorX = 1120.0f, cursorY = 390.0f;

    const obsgaze::GazeTarget visibleGaze = obsgaze::computeGazeTarget(
        visibleRect, 180.0f, 124.0f, cursorX, cursorY, false, 0.0f, false);
    assert(visibleGaze.cursorNX > 0.5f && "Cursor is to the right -> must look right");
    assert(visibleGaze.cursorNY < -0.5f && "Cursor is above head -> must look up");

    // When Hide Desktop parks the actual HWND at virtual screen bottom-right (4479, 1079),
    // resolving the logical desktop rect MUST recover the exact visibleRect.
    const obsgaze::Rect hiddenLogical = obsgaze::resolveLogicalDesktopRect(
        catX, catY, catW, catH, monitors, defaultRect);
    assert(hiddenLogical.left == visibleRect.left);
    assert(hiddenLogical.top == visibleRect.top);
    assert(hiddenLogical.right == visibleRect.right);
    assert(hiddenLogical.bottom == visibleRect.bottom);

    const obsgaze::GazeTarget hiddenGaze = obsgaze::computeGazeTarget(
        hiddenLogical, 180.0f, 124.0f, cursorX, cursorY, false, 0.0f, false);
    assert(nearf(visibleGaze.headScreenX, hiddenGaze.headScreenX));
    assert(nearf(visibleGaze.headScreenY, hiddenGaze.headScreenY));
    assert(nearf(visibleGaze.cursorNX, hiddenGaze.cursorNX));
    assert(nearf(visibleGaze.cursorNY, hiddenGaze.cursorNY));

    // Contrast: if the parked offscreen HWND (4479, 1079) were erroneously used, gaze flips completely left!
    const obsgaze::Rect offscreenRect{ 4479, 1079, 4479 + catW, 1079 + catH };
    const obsgaze::GazeTarget wrongGaze = obsgaze::computeGazeTarget(
        offscreenRect, 180.0f, 124.0f, cursorX, cursorY, false, 0.0f, false);
    assert(wrongGaze.cursorNX < -0.5f && "Sanity check: offscreen rect flips gaze to the left");

    std::printf("PASS: Hide Desktop keeps logical anchor & gaze identical (no gaze jump)\n");
}

static void testScaleAndResetWhileHidden() {
    const std::vector<obsgaze::Rect> monitors = { { 0, 0, 1920, 1080 } };
    const obsgaze::Rect defaultRect{ 1536, 708, 1896, 1028 };

    // Logical position before scaling while Hide Desktop is active
    const obsgaze::Rect oldLogical = obsgaze::resolveLogicalDesktopRect(
        500, 400, 360, 320, monitors, defaultRect);
    assert(oldLogical.left == 500 && oldLogical.top == 400);

    // Scale from 100% (360x320) to 150% (540x480), bottom-center anchored on logical rect
    const obsgaze::Rect scaled = obsgaze::anchorBottomCenterRect(oldLogical, 540, 480);
    // oldMidX = 680, oldBotY = 720 -> left = 680 - 270 = 410, top = 720 - 480 = 240
    assert(scaled.left == 410 && scaled.top == 240);
    assert(scaled.right == 950 && scaled.bottom == 720);
    assert(obsgaze::rectVisibleOnAnyMonitor(scaled, monitors, 40));

    // Gaze after scaling stays centered on the scaled cat's head (headCanvasX=180, headCanvasY=124 -> +270, +186)
    const obsgaze::GazeTarget g = obsgaze::computeGazeTarget(
        scaled, 180.0f, 124.0f, 680.0f, 426.0f, false, 0.0f, false);
    assert(nearf(g.headScreenX, 680.0f));
    assert(nearf(g.headScreenY, 426.0f));
    assert(nearf(g.cursorNX, 0.0f) && nearf(g.cursorNY, 0.0f));

    // Corrupted offscreen parking coords (e.g. Linux -10000,-10000 or unset -99999) fall back to defaultRect
    const obsgaze::Rect rescuedLinux = obsgaze::resolveLogicalDesktopRect(
        -10000, -10000, 360, 320, monitors, defaultRect);
    assert(rescuedLinux.left == defaultRect.left && rescuedLinux.top == defaultRect.top);
    const obsgaze::Rect rescuedUnset = obsgaze::resolveLogicalDesktopRect(
        obsgaze::kUnsetPos, obsgaze::kUnsetPos, 360, 320, monitors, defaultRect);
    assert(rescuedUnset.left == defaultRect.left && rescuedUnset.top == defaultRect.top);

    std::printf("PASS: Scale anchoring & offscreen fallback stay locked to logical desktop rect\n");
}

static void testMultiMonitorNegativeAndLShaped() {
    // Left secondary monitor has negative X coordinates; top-left of L-shape is a dead zone!
    const std::vector<obsgaze::Rect> monitors = {
        { -1920, 0, 0, 1080 },
        { 0, -360, 2560, 1080 }
    };
    const obsgaze::Rect defaultRect{ 2176, 708, 2536, 1028 };

    // Valid position on left secondary monitor (negative X)
    const obsgaze::Rect leftMon = obsgaze::resolveLogicalDesktopRect(
        -1000, 500, 360, 320, monitors, defaultRect);
    assert(leftMon.left == -1000 && leftMon.top == 500);

    // Dead-zone position (-1000, -350): inside virtual bounding box [-1920..2560, -360..1080],
    // but NOT on any actual monitor! Must fall back to defaultRect.
    const obsgaze::Rect deadZone = obsgaze::resolveLogicalDesktopRect(
        -1000, -350, 360, 320, monitors, defaultRect);
    assert(deadZone.left == defaultRect.left && deadZone.top == defaultRect.top);

    // Gaze on negative-X monitor works identically for cursor to the left and right
    const obsgaze::GazeTarget lookRight = obsgaze::computeGazeTarget(
        leftMon, 180.0f, 124.0f, -500.0f, 624.0f, false, 0.0f, false);
    assert(lookRight.cursorNX > 0.8f && nearf(lookRight.cursorNY, 0.0f));
    const obsgaze::GazeTarget lookLeft = obsgaze::computeGazeTarget(
        leftMon, 180.0f, 124.0f, -1200.0f, 624.0f, false, 0.0f, false);
    assert(lookLeft.cursorNX < -0.8f && nearf(lookLeft.cursorNY, 0.0f));

    std::printf("PASS: Multi-monitor negative coordinates & L-shaped dead zones handled accurately\n");
}

static void testFlipRotationAndYUpCoords() {
    const obsgaze::Rect r{ 200, 200, 560, 520 };
    // Horizontal flip reverses gaze X
    const obsgaze::GazeTarget normalRight = obsgaze::computeGazeTarget(
        r, 180.0f, 124.0f, 700.0f, 324.0f, false, 0.0f, false);
    const obsgaze::GazeTarget flippedRight = obsgaze::computeGazeTarget(
        r, 180.0f, 124.0f, 700.0f, 324.0f, true, 0.0f, false);
    assert(nearf(normalRight.cursorNX, -flippedRight.cursorNX));
    assert(nearf(normalRight.cursorNY, flippedRight.cursorNY));

    // Y-up screen (macOS): cursor ABOVE head (larger Y in AppKit coords) yields negative cursorNY (look up)
    const obsgaze::GazeTarget macUp = obsgaze::computeGazeTarget(
        r, 180.0f, 124.0f, 380.0f, 650.0f, false, 0.0f, true);
    assert(nearf(macUp.headScreenX, 380.0f));
    assert(nearf(macUp.headScreenY, 520.0f - 124.0f));
    assert(macUp.cursorNY < -0.5f && "Cursor above head on Y-up screen must look up (negative Y)");

    // 90-degree clockwise rotation points the cat's right (+X) downward (+Y), so a cursor below is to the cat's right (+X)
    const obsgaze::GazeTarget rot90 = obsgaze::computeGazeTarget(
        r, 180.0f, 124.0f, 380.0f, 900.0f, false, 90.0f, false);
    assert(rot90.cursorNX > 0.5f);

    std::printf("PASS: Flip, rotation, and Y-up (macOS) gaze coordinate transforms verified\n");
}

static void testSkinSwapFullTimelineAndCancel() {
    SkinSpec a;
    a.id = "builtin:0";
    a.renderStyle = SkinRenderStyle::Standard;
    SkinSpec b;
    b.id = "builtin:1";
    b.renderStyle = SkinRenderStyle::Standard;
    SkinSpec c;
    c.id = "custom:tabby";
    c.renderStyle = SkinRenderStyle::Standard;

    skinswap::Tracker tr;
    tr.seed(a, 0, false);
    assert(!tr.active());

    // Switch A -> B starts immediately with dt=0
    assert(tr.update(b, 0.0f, true, 1, false));
    assert(tr.active());
    assert(tr.fromSkin() && tr.fromSkin()->id == "builtin:0");
    assert(tr.fromEyeTheme() == 0);

    // Incoming phase: new cat enters from left (-250 -> -66), old cat shifts slightly right
    const auto pStart = skinswap::poseAt(0.0f);
    assert(pStart.newX < -200.0f && nearf(pStart.oldX, 0.0f));

    // Mid-bump phase: both cats are near center and bumping heads
    assert(!tr.update(b, 1.05f, true, 1, false));
    assert(tr.active());
    const auto pBump = skinswap::poseAt(tr.elapsed());
    assert(pBump.newX > -70.0f && pBump.newX < -50.0f);
    assert(pBump.oldX > 4.0f && pBump.oldX < 20.0f);

    // Outgoing phase: old cat slides out to the right and fades
    assert(!tr.update(b, 0.83f, true, 1, false)); // t = 1.88s (u = 0.80)
    assert(tr.active());
    const auto pOut = skinswap::poseAt(tr.elapsed());
    assert(pOut.oldX > 150.0f && pOut.oldAlpha < 0.5f);

    // Completion after TotalDuration (2.0s)
    assert(!tr.update(b, 0.15f, true, 1, false)); // t = 2.03s
    assert(!tr.active());

    // Rapid switch B -> C then toggle off immediately cancels
    assert(tr.update(c, 0.0f, true, 2, true));
    assert(tr.active() && tr.fromSkin()->id == "builtin:1" && tr.fromEyeTheme() == 1);
    tr.cancel();
    assert(!tr.active());

    std::printf("PASS: SkinSwap Tracker full timeline, eye-theme snapshot, and cancel verified\n");
}

int main() {
    testHideDesktopGazeInvariance();
    testScaleAndResetWhileHidden();
    testMultiMonitorNegativeAndLShaped();
    testFlipRotationAndYUpCoords();
    testSkinSwapFullTimelineAndCancel();
    std::printf("ALL OBS GAZE & SKIN SWAP TESTS PASSED\n");
    return 0;
}
