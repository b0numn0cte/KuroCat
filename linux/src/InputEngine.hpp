#pragma once
#include <unordered_set>
#include <unordered_map>
#include <vector>
#include <deque>
#include <mutex>
#include <condition_variable>
#include <optional>
#include <thread>
#include <atomic>
#include <functional>
#include <algorithm>
#include <chrono>
#include <cerrno>
#include <cstring>
#include <cstdlib>
#include "../../shared/UiLanguage.hpp"
#include "../../shared/HuntDizzy.hpp"
#include "../../shared/TabletFilter.hpp"
#include "../../shared/WaylandCursor.hpp"
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>
#include <dirent.h>
#include <fcntl.h>
#include <unistd.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <linux/input.h>
#include <X11/Xlib.h>
#include <X11/extensions/XInput2.h>
#ifdef None
#undef None
#endif
#include "KeyMap.hpp"

inline double nowSeconds() {
    static const auto start = std::chrono::steady_clock::now();
    auto cur = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(cur - start).count();
}

/// Dual-layer full-state Linux keyboard & mouse input engine (works on Ubuntu, Debian,
/// Arch, Fedora, Deepin, 统信 UOS, and 银河麒麟 Kylin!).
/// - Layer 1: X11 XInput2 (XI_RawKeyPress/Release/Button/Motion) — zero sudo on X11/UOS!
/// - Layer 2: Kernel evdev (/dev/input/event*) — works on Wayland + X11 + Steam games!
class InputEngine {
public:
    std::unordered_set<PhysicalKey> activeKeys;
    std::vector<PhysicalKey> pressedOrder;

    bool leftMouseDown = false;
    bool rightMouseDown = false;
    bool otherMouseDown = false;
    double lastMouseMoveTime = 0.0;
    double lastMouseClickTime = 0.0;
    double lastKeyActivityTime = 0.0;

    Pt lastCursorPos = { 0.0f, 0.0f };
    Pt mouseVelocity = { 0.0f, 0.0f };
    std::function<bool()> suppressStats;
    int totalKeystrokesToday = 0;

    std::atomic<bool> isXI2Active{false};
    std::atomic<bool> isEvdevActive{false};

    std::function<void(PhysicalKey, uint16_t)> onKeyDown;
    std::function<void(PhysicalKey)> onKeyUp;
    std::function<void(int, bool)> onMouseClick;

    ~InputEngine() { stop(); }

    void start() {
        running_ = true;
        evdevScanDone_.store(false);
        {
            std::lock_guard<std::mutex> lk(evdevWakeMu_);
            evdevReopenRequested_.store(evdevReopenGen_);
        }
        xi2Thread_ = std::thread([this]() { runXI2Loop(); });
        evdevThread_ = std::thread([this]() { runEvdevLoop(); });
    }

    void stop() {
        running_ = false;
        {
            std::lock_guard<std::mutex> lk(evdevWakeMu_);
        }
        evdevWakeCv_.notify_all();
        if (xi2Thread_.joinable()) xi2Thread_.join();
        if (evdevThread_.joinable()) evdevThread_.join();
    }

    int evdevOpenFailures() const { return evdevOpenFailures_.load(); }
    int evdevLastErrno() const { return evdevLastErrno_.load(); }
    bool isWaylandSession() const { return waylandSession_; }
    bool hasCompletedInitialEvdevScan() const { return evdevScanDone_.load(); }
    bool needsPermissionHint() const {
        return waylandSession_ && !isEvdevActive.load() && evdevOpenFailures_.load() > 0;
    }

    /// Closes existing evdev descriptors and re-enumerates /dev/input/event* on evdevThread_,
    /// so permissions/ACLs granted after launch take effect without restarting KuroCat.
    bool reopenEvdev() {
        if (!running_.load()) return false;
        uint64_t targetGen = 0;
        {
            std::lock_guard<std::mutex> lk(evdevWakeMu_);
            targetGen = ++evdevReopenGen_;
            evdevReopenRequested_.store(targetGen);
        }
        evdevWakeCv_.notify_all();
        std::unique_lock<std::mutex> lk(evdevWakeMu_);
        evdevWakeCv_.wait_for(lk, std::chrono::milliseconds(500), [&]() {
            return !running_.load() || evdevHandledGen_ >= targetGen;
        });
        return isEvdevActive.load();
    }

    std::string statusText() const {
        if (isEvdevActive && isXI2Active) return kuro_i18n::tr("🟢 硬件全状态监听中 (evdev + XInput2)", "🟢 Hardware input active (evdev + XInput2)", "🟢 Аппаратный ввод активен (evdev + XInput2)");
        if (isEvdevActive) return kuro_i18n::tr("🟢 内核硬件监听中 (evdev Wayland/X11)", "🟢 Kernel input active (evdev Wayland/X11)", "🟢 Ввод через ядро активен (evdev Wayland/X11)");
        if (isXI2Active) {
            if (waylandSession_) {
                return kuro_i18n::tr(
                    "🟡 仅 XWayland 应用内生效（缺少 evdev 权限）",
                    "🟡 XWayland apps only (missing evdev permission)",
                    "🟡 Только приложения XWayland (нет прав evdev)");
            }
            return kuro_i18n::tr("🟢 全局原始监听中 (XInput2 打字/游戏)", "🟢 Global raw input active (XInput2 typing/games)", "🟢 Глобальный raw-ввод активен (XInput2: набор и игры)");
        }
        if (waylandSession_) {
            return kuro_i18n::tr(
                "⚠️ 缺少输入设备权限（Wayland 无法全局监听）",
                "⚠️ Missing input device permission (no global input on Wayland)",
                "⚠️ Нет прав на устройства ввода (нет глобального ввода в Wayland)");
        }
        return kuro_i18n::tr("⚠️ 需配置输入权限以全局监听", "⚠️ Input permission required for global monitoring", "⚠️ Требуются права ввода для глобального отслеживания");
    }

    bool hasExactCursorPosition() const { return !waylandSession_ || cursorPositionExact_; }

    bool cursorUsesX11RootPixels() const { return cursorInX11RootPixels_; }

    void noteLocalPointerMotion(float x, float y) {
        if (!waylandSession_) return;
        std::lock_guard<std::mutex> lk(mu_);
        localCursor_ = Pt{x, y};
        evdevRelX_ = evdevRelY_ = 0.0f;
    }

    /// Drains queued events from background input threads and updates mouse velocity on main 60Hz loop.
    void pollAndDrain(float dt, float fallbackCursorX, float fallbackCursorY, bool hasFallbackCursor) {
        std::vector<RawEvt> batch;
        float relDx = 0.0f, relDy = 0.0f;
        float evdevDx = 0.0f, evdevDy = 0.0f;
        bool hasXCursor = false, newXCursor = false, xCursorOnWindow = false;
        float xCursorX = 0.0f, xCursorY = 0.0f;
        int rootWidth = 0, rootHeight = 0;
        std::optional<Pt> localCursor;
        bool evHwOk = false, xiHwOk = false;
        std::unordered_set<PhysicalKey> evHw, xiHw;
        int evMouseMask = 0, xiMouseMask = 0;
        double evStamp = -10.0, xiStamp = -10.0;
        {
            std::lock_guard<std::mutex> lk(mu_);
            batch.swap(queue_);
            relDx = rawRelX_; rawRelX_ = 0.0f;
            relDy = rawRelY_; rawRelY_ = 0.0f;
            evdevDx = evdevRelX_; evdevRelX_ = 0.0f;
            evdevDy = evdevRelY_; evdevRelY_ = 0.0f;
            hasXCursor = hasXCursor_;
            newXCursor = newXCursor_; newXCursor_ = false;
            xCursorOnWindow = xCursorWindow_ != 0;
            xCursorX = xCursorX_;
            xCursorY = xCursorY_;
            rootWidth = rootWidth_;
            rootHeight = rootHeight_;
            localCursor.swap(localCursor_);
            evHwOk = hasEvdevHwSnapshot_;
            xiHwOk = hasXi2HwSnapshot_;
            evHw = evdevHwKeys_;
            xiHw = xi2HwKeys_;
            evMouseMask = evdevHwMouseMask_;
            xiMouseMask = xi2HwMouseMask_;
            evStamp = evdevHwStamp_;
            xiStamp = xi2HwStamp_;
        }

        double now = nowSeconds();
        for (const auto& e : batch) {
            if (e.isResetKeys) {
                if (!activeKeys.empty() && (now - lastKeyActivityTime > 0.30)) {
                    // Stuck-key reset: clear state silently. onKeyUp is reserved for real
                    // releases (it drives the key-release sound).
                    evdevKeys_.clear();
                    xi2Keys_.clear();
                    activeKeys.clear();
                    keyDownTime_.clear();
                    pressedOrder.clear();
                }
            } else if (e.isMouseBtn) {
                updateMouseButton(e.mouseButton, e.isDown);
            } else {
                setKeyState(e.key, e.isDown, e.fromEvdev, e.keycode);
            }
        }

        if (!activeKeys.empty()) {
            bool checkEvdev = isEvdevActive && evHwOk && (now - evStamp < 1.2);
            bool checkXi2 = !checkEvdev && isXI2Active && xiHwOk && (now - xiStamp < 1.2);
            std::vector<PhysicalKey> stale;
            for (PhysicalKey k : activeKeys) {
                auto it = keyDownTime_.find(k);
                double held = (it != keyDownTime_.end()) ? (now - it->second) : 0.5;
                if (k == PhysicalKey::CapsLock && held > 0.45) {
                    stale.push_back(k);
                    continue;
                }
                if (held > 0.18) {
                    if (checkEvdev && evHw.count(k) == 0) stale.push_back(k);
                    else if (checkXi2 && xiHw.count(k) == 0) stale.push_back(k);
                    else if (!checkEvdev && !checkXi2 && held > 6.0) stale.push_back(k);
                }
            }
            for (PhysicalKey k : stale) forceReleaseKey(k);
        }

        bool checkEvMouse = isEvdevActive && evHwOk && (now - evStamp < 1.2);
        bool checkXiMouse = !checkEvMouse && isXI2Active && xiHwOk && (now - xiStamp < 1.2);
        if (checkEvMouse || checkXiMouse) {
            int hwMask = checkEvMouse ? evMouseMask : xiMouseMask;
            if (leftMouseDown && leftBtnDownTime_ > 0.0 && (now - leftBtnDownTime_) > 0.18 && !(hwMask & 1)) {
                updateMouseButton(0, false);
            }
            if (rightMouseDown && rightBtnDownTime_ > 0.0 && (now - rightBtnDownTime_) > 0.18 && !(hwMask & 2)) {
                updateMouseButton(1, false);
            }
            if (otherMouseDown && otherBtnDownTime_ > 0.0 && (now - otherBtnDownTime_) > 0.18 && !(hwMask & 4)) {
                updateMouseButton(2, false);
            }
        }

        wayland_cursor::CursorSample sample;
        sample.waylandSession = waylandSession_;
        sample.hasLocalCursor = localCursor.has_value();
        if (localCursor) {
            sample.localX = localCursor->x;
            sample.localY = localCursor->y;
        }
        sample.hasXCursor = hasXCursor;
        sample.newXCursor = newXCursor;
        sample.xCursorOnWindow = xCursorOnWindow;
        sample.xCursorX = xCursorX;
        sample.xCursorY = xCursorY;
        sample.hasFallbackCursor = hasFallbackCursor;
        sample.fallbackX = fallbackCursorX;
        sample.fallbackY = fallbackCursorY;
        sample.evdevDx = evdevDx;
        sample.evdevDy = evdevDy;
        sample.rootWidth = rootWidth;
        sample.rootHeight = rootHeight;

        wayland_cursor::State wst;
        wst.initialized = cursorInitialized_;
        wst.positionExact = cursorPositionExact_;
        wst.usesX11RootPixels = cursorInX11RootPixels_;
        wst.curX = lastCursorPos.x;
        wst.curY = lastCursorPos.y;
        wayland_cursor::resolve(wst, sample, relDx, relDy);
        cursorPositionExact_ = wst.positionExact;
        cursorInX11RootPixels_ = wst.usesX11RootPixels;
        Pt cur = { wst.curX, wst.curY };

        float dx = cur.x - lastCursorPos.x;
        float dy = cur.y - lastCursorPos.y;
        if (!cursorInitialized_) {
            dx = 0.0f; dy = 0.0f;
            cursorInitialized_ = true;
        }
        lastCursorPos = cur;

        if (std::fabs(dx) < 0.5f && std::fabs(dy) < 0.5f && (std::fabs(relDx) > 0.5f || std::fabs(relDy) > 0.5f)) {
            dx = relDx;
            dy = relDy;
        }

        float dist = std::hypot(dx, dy);
        if (dist > 0.4f && dt > 0.001f) {
            lastMouseMoveTime = nowSeconds();
            mouseVelocity.x = dx / dt;
            mouseVelocity.y = dy / dt;
            huntdizzy::clampMouseVelocity(mouseVelocity.x, mouseVelocity.y);
        } else {
            huntdizzy::decayMouseVelocity(mouseVelocity.x, mouseVelocity.y, dt);
        }

        now = nowSeconds();
        if (now - lastTabletScanTime_ > 2.5) {
            refreshTabletPresence(now);
        }
        while (!recentKeyTimes_.empty() && now - recentKeyTimes_.front() > 10.0) {
            recentKeyTimes_.pop_front();
        }
    }

    bool isTabletConnected() const {
        tabletfilter::ArbitrationState st;
        st.whitelistedHardwarePresent = tabletHardwareFound_;
        st.hardwareDetectedTime = tabletHardwareDetectedTime_;
        st.lastTabletEventTime = lastTabletEventTime_.load(std::memory_order_relaxed);
        st.lastRegularMouseEventTime = lastRegularMouseEventTime_.load(std::memory_order_relaxed);
        st.penInProximity = isPenInProximity_.load(std::memory_order_relaxed);
        return tabletfilter::isTabletModeActive(st, nowSeconds());
    }

    static bool hasEvdevCapBit(const std::string& capPath, int bit) {
        std::ifstream f(capPath);
        if (!f) return false;
        std::string line;
        if (!std::getline(f, line)) return false;
        std::istringstream iss(line);
        std::vector<unsigned long> words;
        std::string tok;
        while (iss >> tok) {
            try {
                words.push_back(std::stoul(tok, nullptr, 16));
            } catch (...) {
                return false;
            }
        }
        if (words.empty()) return false;
        // sysfs lists capability bitmask words MSB-first; reverse to index from bit 0
        std::reverse(words.begin(), words.end());
        constexpr int bitsPerWord = (int)(sizeof(unsigned long) * 8);
        int wordIdx = bit / bitsPerWord;
        int bitIdx = bit % bitsPerWord;
        if (wordIdx < 0 || wordIdx >= (int)words.size()) return false;
        return ((words[wordIdx] >> bitIdx) & 1UL) != 0;
    }

    void refreshTabletPresence(double now) {
        lastTabletScanTime_ = now;
        bool found = false;
        if (DIR* dir = opendir("/sys/class/input")) {
            struct dirent* ent = nullptr;
            while ((ent = readdir(dir)) != nullptr) {
                if (std::strncmp(ent->d_name, "event", 5) != 0) continue;
                std::string devBase = std::string("/sys/class/input/") + ent->d_name + "/device";

                // 1. Require physical external USB (0003) or Bluetooth (0005) bus — rejects internal I2C/ACPI touchscreens, Tablet Mode switches & virtual uinput
                std::string bustype;
                {
                    std::ifstream bf(devBase + "/id/bustype");
                    if (!bf || !std::getline(bf, bustype)) continue;
                }
                unsigned long busVal = 0;
                try { busVal = std::stoul(bustype, nullptr, 16); } catch (...) { continue; }
                if (busVal != 0x0003 && busVal != 0x0005) continue;

                // 2. Read vendor ID & device name
                uint32_t vid = 0;
                {
                    std::ifstream vf(devBase + "/id/vendor");
                    std::string vendorHex;
                    if (vf && std::getline(vf, vendorHex)) {
                        try { vid = static_cast<uint32_t>(std::stoul(vendorHex, nullptr, 16)); } catch (...) { vid = 0; }
                    }
                }
                std::string name;
                {
                    std::ifstream nf(devBase + "/name");
                    if (!nf || !std::getline(nf, name)) continue;
                }
                if (tabletfilter::containsAsciiCaseInsensitive(name, "switch") ||
                    tabletfilter::containsAsciiCaseInsensitive(name, "buttons") ||
                    tabletfilter::containsAsciiCaseInsensitive(name, "hotkey")) {
                    continue;
                }

                // 3. Verify real kernel evdev stylus capabilities (BTN_TOOL_PEN=320 / BTN_STYLUS=331 + ABS_X/Y + optional ABS_PRESSURE=24)
                bool hasPenCap = hasEvdevCapBit(devBase + "/capabilities/key", 320) ||
                                 hasEvdevCapBit(devBase + "/capabilities/key", 331);
                bool hasAbsXY  = hasEvdevCapBit(devBase + "/capabilities/abs", 0) &&
                                 hasEvdevCapBit(devBase + "/capabilities/abs", 1);
                bool hasPressure = hasEvdevCapBit(devBase + "/capabilities/abs", 24);

                tabletfilter::DeviceDescriptor desc;
                desc.vendorId = vid;
                desc.productName = name;
                desc.isExternalPhysical = true;
                desc.isExplicitPenInterface = hasPenCap && hasAbsXY;
                desc.isDigitizerOrVendorTabletInterface = desc.isExplicitPenInterface || (hasAbsXY && hasPressure);

                if (tabletfilter::canStaticEnumActivateTablet(desc)) {
                    found = true;
                    break;
                }
            }
            closedir(dir);
        }
        if (found && !tabletHardwareFound_) {
            tabletHardwareDetectedTime_ = now;
        }
        tabletHardwareFound_ = found;
    }

    int currentKPM() const {
        return (int)recentKeyTimes_.size() * 6;
    }

    double lastAnyInputTime() const {
        return std::max(lastKeyActivityTime, std::max(lastMouseMoveTime, lastMouseClickTime));
    }

private:
    struct RawEvt {
        bool isMouseBtn = false;
        bool fromEvdev = false;
        bool isDown = false;
        bool isResetKeys = false;
        int mouseButton = 0;
        PhysicalKey key = PhysicalKey::None;
        uint16_t keycode = 0;
    };

    std::atomic<bool> running_{false};
    std::atomic<int> evdevOpenFailures_{0};
    std::atomic<int> evdevLastErrno_{0};
    std::atomic<bool> evdevScanDone_{false};
    std::mutex evdevWakeMu_;
    std::condition_variable evdevWakeCv_;
    uint64_t evdevReopenGen_ = 0;
    uint64_t evdevHandledGen_ = 0;
    std::atomic<uint64_t> evdevReopenRequested_{0};
    std::thread xi2Thread_;
    std::thread evdevThread_;

    std::mutex mu_;
    std::vector<RawEvt> queue_;
    float rawRelX_ = 0.0f;
    float rawRelY_ = 0.0f;
    float evdevRelX_ = 0.0f;
    float evdevRelY_ = 0.0f;
    const bool waylandSession_ = [] {
        const char* session = std::getenv("XDG_SESSION_TYPE");
        if (session && *session) return std::strcmp(session, "wayland") == 0;
        const char* display = std::getenv("WAYLAND_DISPLAY");
        return display && *display;
    }();
    bool cursorPositionExact_ = false;
    bool cursorInX11RootPixels_ = false;
    std::optional<Pt> localCursor_;
    bool hasXCursor_ = false;
    bool newXCursor_ = false;
    Window xCursorWindow_ = 0;
    int rootWidth_ = 0;
    int rootHeight_ = 0;
    float xCursorX_ = 0.0f;
    float xCursorY_ = 0.0f;
    bool cursorInitialized_ = false;
    bool tabletHardwareFound_ = false;
    double tabletHardwareDetectedTime_ = 0.0;
    double lastTabletScanTime_ = -10.0;
    std::atomic<double> lastTabletEventTime_{0.0};
    std::atomic<double> lastRegularMouseEventTime_{0.0};
    std::atomic<bool> isPenInProximity_{false};

    std::unordered_set<PhysicalKey> evdevKeys_;
    std::unordered_set<PhysicalKey> xi2Keys_;
    std::unordered_map<PhysicalKey, double> keyDownTime_;
    double leftBtnDownTime_ = -1.0;
    double rightBtnDownTime_ = -1.0;
    double otherBtnDownTime_ = -1.0;
    std::unordered_set<PhysicalKey> evdevHwKeys_;
    std::unordered_set<PhysicalKey> xi2HwKeys_;
    int evdevHwMouseMask_ = 0;
    int xi2HwMouseMask_ = 0;
    double evdevHwStamp_ = -10.0;
    double xi2HwStamp_ = -10.0;
    bool hasEvdevHwSnapshot_ = false;
    bool hasXi2HwSnapshot_ = false;
    std::deque<double> recentKeyTimes_;

    void pushKey(PhysicalKey k, bool isDown, bool fromEvdev, uint16_t keycode) {
        if (k == PhysicalKey::None) return;
        std::lock_guard<std::mutex> lk(mu_);
        queue_.push_back({ false, fromEvdev, isDown, false, 0, k, keycode });
    }

    void pushMouseBtn(int btn, bool isDown, bool fromEvdev) {
        std::lock_guard<std::mutex> lk(mu_);
        queue_.push_back({ true, fromEvdev, isDown, false, btn, PhysicalKey::None });
    }

    void pushResetKeys() {
        std::lock_guard<std::mutex> lk(mu_);
        queue_.push_back({ false, false, false, true, 0, PhysicalKey::None });
    }

    void setKeyState(PhysicalKey key, bool isDown, bool fromEvdev, uint16_t keycode) {
        bool wasActive = activeKeys.count(key) > 0;
        if (fromEvdev) {
            if (isDown) evdevKeys_.insert(key);
            else { evdevKeys_.erase(key); xi2Keys_.erase(key); }
        } else {
            if (isDown) xi2Keys_.insert(key);
            else { xi2Keys_.erase(key); evdevKeys_.erase(key); }
        }

        activeKeys = evdevKeys_;
        activeKeys.insert(xi2Keys_.begin(), xi2Keys_.end());
        bool isNowActive = activeKeys.count(key) > 0;

        if (!wasActive && isNowActive) {
            pressedOrder.erase(std::remove(pressedOrder.begin(), pressedOrder.end(), key), pressedOrder.end());
            pressedOrder.push_back(key);
            double now = nowSeconds();
            keyDownTime_[key] = now;
            lastKeyActivityTime = now;
            if (!suppressStats || !suppressStats()) {
                recentKeyTimes_.push_back(now);
                totalKeystrokesToday++;
            }
            if (onKeyDown) onKeyDown(key, keycode);
        } else if (wasActive && !isNowActive) {
            keyDownTime_.erase(key);
            pressedOrder.erase(std::remove(pressedOrder.begin(), pressedOrder.end(), key), pressedOrder.end());
            if (onKeyUp) onKeyUp(key);
        }
    }

    void forceReleaseKey(PhysicalKey key) {
        evdevKeys_.erase(key);
        xi2Keys_.erase(key);
        activeKeys.erase(key);
        keyDownTime_.erase(key);
        pressedOrder.erase(std::remove(pressedOrder.begin(), pressedOrder.end(), key), pressedOrder.end());
        if (onKeyUp) onKeyUp(key);
    }

    void updateMouseButton(int button, bool isDown) {
        bool prev = false;
        if (button == 0) { prev = leftMouseDown; leftMouseDown = isDown; }
        else if (button == 1) { prev = rightMouseDown; rightMouseDown = isDown; }
        else { prev = otherMouseDown; otherMouseDown = isDown; }

        if (prev != isDown) {
            double now = nowSeconds();
            if (button == 0) leftBtnDownTime_ = isDown ? now : -1.0;
            else if (button == 1) rightBtnDownTime_ = isDown ? now : -1.0;
            else otherBtnDownTime_ = isDown ? now : -1.0;
            lastMouseMoveTime = now;
            if (isDown) lastMouseClickTime = now;
            if (onMouseClick) onMouseClick(button, isDown);
        }
    }

    // MARK: - Layer 1: X11 XInput2 (Zero-permission global raw input on X11 / Deepin / UOS!)

    void runXI2Loop() {
        Display* dpy = XOpenDisplay(nullptr);
        if (!dpy) return;

        Window root = DefaultRootWindow(dpy);
        if (waylandSession_) {
            XSelectInput(dpy, root, StructureNotifyMask);
            std::lock_guard<std::mutex> lk(mu_);
            rootWidth_ = DisplayWidth(dpy, DefaultScreen(dpy));
            rootHeight_ = DisplayHeight(dpy, DefaultScreen(dpy));
        }

        int xiOpcode = 0, eventBase = 0, errorBase = 0;
        if (!XQueryExtension(dpy, "XInputExtension", &xiOpcode, &eventBase, &errorBase)) {
            XCloseDisplay(dpy);
            return;
        }

        // Announce XI 2.2: with 2.0 semantics the server stops sending raw events to us while
        // another client (e.g. a fullscreen game) holds a keyboard/pointer grab.
        int major = 2, minor = 2;
        if (XIQueryVersion(dpy, &major, &minor) != Success) {
            XCloseDisplay(dpy);
            return;
        }

        XIEventMask evmask;
        unsigned char mask[XIMaskLen(XI_LASTEVENT)] = {0};
        evmask.deviceid = XIAllMasterDevices;
        evmask.mask_len = sizeof(mask);
        evmask.mask = mask;
        XISetMask(mask, XI_RawKeyPress);
        XISetMask(mask, XI_RawKeyRelease);
        XISetMask(mask, XI_RawButtonPress);
        XISetMask(mask, XI_RawButtonRelease);
        XISetMask(mask, XI_RawMotion);

        XISelectEvents(dpy, root, &evmask, 1);
        XFlush(dpy);
        isXI2Active = true;

        int xfd = ConnectionNumber(dpy);
        double lastPointerQuery = -1.0;
        double waylandActiveUntil = -1.0;
        bool pointerQueryPending = true;
        std::unordered_map<int, bool> xi2SourceTabletCache;
        auto isXI2SourceTablet = [&](int sourceid) -> bool {
            if (sourceid <= 0) return false;
            auto it = xi2SourceTabletCache.find(sourceid);
            if (it != xi2SourceTabletCache.end()) return it->second;
            if (xi2SourceTabletCache.size() > 64) xi2SourceTabletCache.clear();
            bool isTab = false;
            int nDevices = 0;
            XIDeviceInfo* info = XIQueryDevice(dpy, sourceid, &nDevices);
            if (info && nDevices > 0 && info[0].name) {
                isTab = tabletfilter::isXI2TabletDeviceName(info[0].name);
            }
            if (info) XIFreeDeviceInfo(info);
            xi2SourceTabletCache[sourceid] = isTab;
            return isTab;
        };
        while (running_) {
            // Only round-trip to the X server for the cursor position when the mouse actually
            // moved (max 60Hz), plus a slow 2Hz refresh. On Wayland desktop surfaces where
            // XWayland omits XI_RawMotion but still updates XQueryPointer root coordinates,
            // briefly keep 60Hz polling while coordinates are actively changing, then settle to idle.
            const double prePollT = nowSeconds();
            const bool waylandMoving = waylandSession_ && (prePollT < waylandActiveUntil);
            struct pollfd pfd = { xfd, POLLIN, 0 };
            int ret = poll(&pfd, 1, (pointerQueryPending || waylandMoving) ? 16 : 100);

            double nowT = nowSeconds();
            if (((pointerQueryPending || waylandMoving) && nowT - lastPointerQuery >= 0.016) || nowT - lastPointerQuery > 0.18) {
                Window rRet, cRet;
                int rx = 0, ry = 0, wx = 0, wy = 0;
                unsigned int maskRet = 0;
                if (XQueryPointer(dpy, root, &rRet, &cRet, &rx, &ry, &wx, &wy, &maskRet)) {
                    std::lock_guard<std::mutex> lk(mu_);
                    const bool accepted = waylandSession_ && wayland_cursor::shouldAcceptXQuerySample(
                        hasXCursor_, xCursorX_, xCursorY_, static_cast<unsigned long>(xCursorWindow_),
                        static_cast<float>(rx), static_cast<float>(ry), static_cast<unsigned long>(cRet));
                    if (accepted) {
                        if (hasXCursor_ && ((float)rx != xCursorX_ || (float)ry != xCursorY_)) {
                            waylandActiveUntil = nowT + 0.35;
                        }
                        newXCursor_ = true;
                        // The absolute sample already includes motion gathered before this point.
                        evdevRelX_ = evdevRelY_ = 0.0f;
                    }
                    hasXCursor_ = true;
                    xCursorWindow_ = cRet;
                    xCursorX_ = (float)rx;
                    xCursorY_ = (float)ry;
                    xi2HwMouseMask_ = ((maskRet & Button1Mask) ? 1 : 0)
                                    | ((maskRet & Button3Mask) ? 2 : 0)
                                    | ((maskRet & Button2Mask) ? 4 : 0);
                }
                if (nowT - lastPointerQuery > 0.18) {
                    char keys[32] = {};
                    XQueryKeymap(dpy, keys);
                    std::unordered_set<PhysicalKey> hw;
                    bool anyHeld = false;
                    for (int kc = 8; kc < 256; ++kc) {
                        if (keys[kc >> 3] & (1 << (kc & 7))) {
                            anyHeld = true;
                            PhysicalKey pk = mapLinuxEvdevKey((uint16_t)(kc - 8));
                            if (pk != PhysicalKey::None) hw.insert(pk);
                        }
                    }
                    {
                        std::lock_guard<std::mutex> lk(mu_);
                        xi2HwKeys_.swap(hw);
                        xi2HwStamp_ = nowT;
                        hasXi2HwSnapshot_ = true;
                    }
                    if (!anyHeld) pushResetKeys();
                }
                lastPointerQuery = nowT;
                pointerQueryPending = false;
            }

            if (ret <= 0 && XPending(dpy) == 0) continue;
            while (XPending(dpy) > 0) {
                XEvent ev;
                XNextEvent(dpy, &ev);
                if (waylandSession_ && ev.type == ConfigureNotify && ev.xconfigure.window == root) {
                    std::lock_guard<std::mutex> lk(mu_);
                    rootWidth_ = ev.xconfigure.width;
                    rootHeight_ = ev.xconfigure.height;
                }
                if (ev.xcookie.type == GenericEvent && ev.xcookie.extension == xiOpcode) {
                    if (XGetEventData(dpy, &ev.xcookie)) {
                        const auto* raw = static_cast<const XIRawEvent*>(ev.xcookie.data);
                        if (ev.xcookie.evtype == XI_RawKeyPress || ev.xcookie.evtype == XI_RawKeyRelease) {
                            int kc = raw->detail;
                            if (kc >= 8) {
                                PhysicalKey pk = mapLinuxEvdevKey((uint16_t)(kc - 8));
                                pushKey(pk, ev.xcookie.evtype == XI_RawKeyPress, false, static_cast<uint16_t>(kc));
                            }
                        } else if (ev.xcookie.evtype == XI_RawButtonPress || ev.xcookie.evtype == XI_RawButtonRelease) {
                            bool down = (ev.xcookie.evtype == XI_RawButtonPress);
                            if (raw->detail == 1) pushMouseBtn(0, down, false);
                            else if (raw->detail == 3) pushMouseBtn(1, down, false);
                            else if (raw->detail == 2) pushMouseBtn(2, down, false);
                            if ((raw->detail == 1 || raw->detail == 2 || raw->detail == 3) &&
                                !isXI2SourceTablet(raw->sourceid)) {
                                lastRegularMouseEventTime_.store(nowT, std::memory_order_relaxed);
                            }
                        } else if (ev.xcookie.evtype == XI_RawMotion) {
                            pointerQueryPending = true;
                            double* vals = raw->raw_values;
                            float dx = 0.0f, dy = 0.0f;
                            int idx = 0;
                            if (XIMaskIsSet(raw->valuators.mask, 0)) dx = (float)vals[idx++];
                            if (XIMaskIsSet(raw->valuators.mask, 1)) dy = (float)vals[idx++];
                            if (dx != 0.0f || dy != 0.0f) {
                                if (isXI2SourceTablet(raw->sourceid)) {
                                    lastTabletEventTime_.store(nowT, std::memory_order_relaxed);
                                } else {
                                    lastRegularMouseEventTime_.store(nowT, std::memory_order_relaxed);
                                }
                                std::lock_guard<std::mutex> lk(mu_);
                                rawRelX_ += dx;
                                rawRelY_ += dy;
                            }
                        }
                        XFreeEventData(dpy, &ev.xcookie);
                    }
                }
            }
        }

        isXI2Active = false;
        XCloseDisplay(dpy);
    }

    // MARK: - Layer 2: Kernel evdev (/dev/input/event* — Works on Wayland + X11 + Games!)

    static bool hasEvBit(int fd, unsigned evType, unsigned bit) {
        if (evType == 0) {
            unsigned long evBits[(EV_MAX / (8 * sizeof(unsigned long))) + 1] = {0};
            if (ioctl(fd, EVIOCGBIT(0, sizeof(evBits)), evBits) < 0) return false;
            return (evBits[bit / (8 * sizeof(unsigned long))] & (1UL << (bit % (8 * sizeof(unsigned long))))) != 0;
        }
        if (evType == EV_KEY) {
            unsigned long keyBits[(KEY_MAX / (8 * sizeof(unsigned long))) + 1] = {0};
            if (ioctl(fd, EVIOCGBIT(EV_KEY, sizeof(keyBits)), keyBits) < 0) return false;
            return bit < KEY_MAX && (keyBits[bit / (8 * sizeof(unsigned long))] & (1UL << (bit % (8 * sizeof(unsigned long))))) != 0;
        }
        if (evType == EV_ABS) {
            unsigned long absBits[(ABS_MAX / (8 * sizeof(unsigned long))) + 1] = {0};
            if (ioctl(fd, EVIOCGBIT(EV_ABS, sizeof(absBits)), absBits) < 0) return false;
            return bit < ABS_MAX && (absBits[bit / (8 * sizeof(unsigned long))] & (1UL << (bit % (8 * sizeof(unsigned long))))) != 0;
        }
        return false;
    }

    static bool isEvdevVerifiedPenFd(int fd) {
        struct input_id id = {};
        if (ioctl(fd, EVIOCGID, &id) < 0) return false;
        char nameBuf[128] = {};
        ioctl(fd, EVIOCGNAME(sizeof(nameBuf) - 1), nameBuf);
        tabletfilter::DeviceDescriptor desc;
        desc.vendorId = static_cast<uint32_t>(id.vendor);
        desc.productName = nameBuf;
        desc.isExternalPhysical = (id.bustype == BUS_USB || id.bustype == BUS_BLUETOOTH);
        bool hasPen = hasEvBit(fd, EV_KEY, BTN_TOOL_PEN) || hasEvBit(fd, EV_KEY, BTN_STYLUS);
        bool hasAbsXY = hasEvBit(fd, EV_ABS, ABS_X) && hasEvBit(fd, EV_ABS, ABS_Y);
        bool hasPressure = hasEvBit(fd, EV_ABS, ABS_PRESSURE);
        desc.isExplicitPenInterface = hasPen && hasAbsXY;
        desc.isDigitizerOrVendorTabletInterface = desc.isExplicitPenInterface || (hasAbsXY && hasPressure);
        return tabletfilter::canAcceptLivePenEvent(desc);
    }

    static bool hasEvKeyBit(int fd) {
        return hasEvBit(fd, 0, EV_KEY);
    }

    void runEvdevLoop() {
        auto closeFds = [](std::vector<int>& fds) {
            for (int fd : fds) close(fd);
            fds.clear();
        };

        while (running_) {
            uint64_t gen = 0;
            {
                std::lock_guard<std::mutex> lk(evdevWakeMu_);
                gen = evdevReopenGen_;
            }

            std::vector<int> fds;
            std::vector<bool> fdIsPen;
            int openFailures = 0;
            int lastErr = 0;
            DIR* dir = opendir("/dev/input");
            if (dir) {
                struct dirent* ent = nullptr;
                while ((ent = readdir(dir)) != nullptr) {
                    if (std::strncmp(ent->d_name, "event", 5) != 0) continue;
                    std::string path = std::string("/dev/input/") + ent->d_name;
                    int fd = open(path.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
                    if (fd >= 0) {
                        if (hasEvKeyBit(fd)) {
                            fds.push_back(fd);
                            fdIsPen.push_back(isEvdevVerifiedPenFd(fd));
                        } else {
                            close(fd);
                        }
                    } else {
                        ++openFailures;
                        lastErr = errno;
                    }
                }
                closedir(dir);
            } else {
                ++openFailures;
                lastErr = errno;
            }

            evdevOpenFailures_.store(openFailures);
            evdevLastErrno_.store(lastErr);
            isEvdevActive.store(!fds.empty());
            evdevScanDone_.store(true);
            {
                std::lock_guard<std::mutex> lk(evdevWakeMu_);
                evdevHandledGen_ = gen;
            }
            evdevWakeCv_.notify_all();

            if (fds.empty()) {
                {
                    std::lock_guard<std::mutex> lk(mu_);
                    evdevHwKeys_.clear();
                    evdevHwMouseMask_ = 0;
                    hasEvdevHwSnapshot_ = false;
                }
                std::unique_lock<std::mutex> lk(evdevWakeMu_);
                evdevWakeCv_.wait(lk, [&]() {
                    return !running_.load() || evdevReopenGen_ != gen;
                });
                continue;
            }

            std::vector<struct pollfd> pfds(fds.size());
            for (size_t i = 0; i < fds.size(); ++i) pfds[i] = { fds[i], POLLIN, 0 };

            double lastEvdevSync = -10.0;
            while (running_ && evdevReopenRequested_.load() == gen) {
                int ret = poll(pfds.data(), pfds.size(), 25);
                double nowT = nowSeconds();
                if (nowT - lastEvdevSync > 0.18) {
                    lastEvdevSync = nowT;
                    std::unordered_set<PhysicalKey> hw;
                    int mMask = 0;
                    constexpr size_t keyBytes = (KEY_MAX / 8) + 1;
                    uint8_t keyBits[keyBytes];
                    for (int fd : fds) {
                        std::memset(keyBits, 0, sizeof(keyBits));
                        if (ioctl(fd, EVIOCGKEY(sizeof(keyBits)), keyBits) < 0) continue;
                        auto isSet = [&](unsigned code) -> bool {
                            return code < KEY_MAX && (keyBits[code >> 3] & (1u << (code & 7))) != 0;
                        };
                        if (isSet(BTN_LEFT)) mMask |= 1;
                        if (isSet(BTN_RIGHT)) mMask |= 2;
                        if (isSet(BTN_MIDDLE)) mMask |= 4;
                        for (size_t b = 0; b < keyBytes; ++b) {
                            uint8_t byteVal = keyBits[b];
                            if (!byteVal) continue;
                            for (int bit = 0; bit < 8; ++bit) {
                                if (!(byteVal & (1u << bit))) continue;
                                uint16_t code = (uint16_t)(b * 8 + (size_t)bit);
                                PhysicalKey pk = mapLinuxEvdevKey(code);
                                if (pk != PhysicalKey::None) hw.insert(pk);
                            }
                        }
                    }
                    {
                        std::lock_guard<std::mutex> lk(mu_);
                        evdevHwKeys_.swap(hw);
                        evdevHwMouseMask_ = mMask;
                        evdevHwStamp_ = nowT;
                        hasEvdevHwSnapshot_ = true;
                    }
                }
                if (ret <= 0) continue;

                for (size_t i = 0; i < pfds.size(); ++i) {
                    if (!(pfds[i].revents & POLLIN)) continue;
                    const bool isPenFd = (i < fdIsPen.size()) && fdIsPen[i];
                    struct input_event ev;
                    while (read(pfds[i].fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
                        if (ev.type == EV_KEY) {
                            if (ev.value == 2) continue; // ignore kernel auto-repeat
                            bool isDown = (ev.value != 0);
                            if (isPenFd && (ev.code == BTN_TOOL_PEN || ev.code == BTN_TOOL_RUBBER)) {
                                isPenInProximity_.store(isDown, std::memory_order_relaxed);
                                if (isDown) lastTabletEventTime_.store(nowT, std::memory_order_relaxed);
                            } else if (isPenFd && (ev.code == BTN_STYLUS || ev.code == BTN_STYLUS2 || ev.code == BTN_TOUCH)) {
                                if (isDown) lastTabletEventTime_.store(nowT, std::memory_order_relaxed);
                            } else if (ev.code == BTN_LEFT) {
                                pushMouseBtn(0, isDown, true);
                                if (!isPenFd) lastRegularMouseEventTime_.store(nowT, std::memory_order_relaxed);
                            } else if (ev.code == BTN_RIGHT) {
                                pushMouseBtn(1, isDown, true);
                                if (!isPenFd) lastRegularMouseEventTime_.store(nowT, std::memory_order_relaxed);
                            } else if (ev.code == BTN_MIDDLE) {
                                pushMouseBtn(2, isDown, true);
                                if (!isPenFd) lastRegularMouseEventTime_.store(nowT, std::memory_order_relaxed);
                            } else {
                                PhysicalKey pk = mapLinuxEvdevKey(ev.code);
                                pushKey(pk, isDown, true, static_cast<uint16_t>(ev.code + 8));
                            }
                        } else if (ev.type == EV_ABS) {
                            if (isPenFd && ev.code == ABS_PRESSURE && ev.value > 0) {
                                lastTabletEventTime_.store(nowT, std::memory_order_relaxed);
                            }
                        } else if (ev.type == EV_REL) {
                            if (!isPenFd && (ev.code == REL_X || ev.code == REL_Y) && ev.value != 0) {
                                lastRegularMouseEventTime_.store(nowT, std::memory_order_relaxed);
                            }
                            std::lock_guard<std::mutex> lk(mu_);
                            if (ev.code == REL_X) evdevRelX_ += (float)ev.value;
                            else if (ev.code == REL_Y) evdevRelY_ += (float)ev.value;
                        }
                    }
                }
            }

            isEvdevActive.store(false);
            closeFds(fds);
        }

        isEvdevActive.store(false);
        {
            std::lock_guard<std::mutex> lk(evdevWakeMu_);
        }
        evdevWakeCv_.notify_all();
    }
};
