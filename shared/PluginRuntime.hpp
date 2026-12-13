// KuroCat lightweight native plugin runtime engine for Windows & Linux (zero external deps).
// Executes official `.kuroplugin` v1 plugins natively via declared permissions + user config,
// outputting controlled cat visual state and logical 360x320 overlay primitives for GDI+ / Cairo.
// When no plugins are enabled, tick() and event hooks are near-zero-cost no-ops.
#pragma once
#include "PluginLibrary.hpp"
#include <cmath>
#include <deque>
#include <random>

namespace kuro_plugin {

enum class PrivacyStyle : int { Off = 0, Paws = 1, Peek = 2, ClosedEyes = 3 };
enum class Mood : int { Normal = 0, Focused = 1, Happy = 2, Excited = 3 };

struct ColorRGB {
    uint8_t r = 180, g = 83, b = 9;
};

inline ColorRGB parseHexColorRGB(const std::string& hex, ColorRGB fallback = {180, 83, 9}) {
    std::string norm;
    if (!PluginSpec::normalizeHexColor(hex, norm) || norm.size() != 7) return fallback;
    auto hexVal = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return 0;
    };
    return {
        (uint8_t)((hexVal(norm[1]) << 4) | hexVal(norm[2])),
        (uint8_t)((hexVal(norm[3]) << 4) | hexVal(norm[4])),
        (uint8_t)((hexVal(norm[5]) << 4) | hexVal(norm[6]))
    };
}

struct VisualState {
    bool active = false;
    float opacity = 1.0f;
    bool privacyCover = false;
    PrivacyStyle privacyStyle = PrivacyStyle::Off;
    float earFold = 0.0f;
    Mood mood = Mood::Normal;
    bool bounceTriggered = false;
};

struct SparkParticle {
    float x = 0, y = 0, vx = 0, vy = 0, size = 4.0f, age = 0, life = 0.7f;
    ColorRGB color{245, 158, 11};
};

struct RectF {
    float x = 0, y = 0, w = 0, h = 0;
    bool contains(float px, float py) const {
        return w > 0 && h > 0 && px >= x && px <= x + w && py >= y && py <= y + h;
    }
};

struct OverlaySnapshot {
    bool hasAnyOverlay = false;

    // 1. hover-transparent indicator pill
    bool showHoverPill = false;
    int hoverOpacityPct = 100;

    // 2. paw-cover-privacy badge
    bool showPrivacyBadge = false;
    bool privacyActive = false;
    bool privacyRipple = false;
    std::string privacyPosition = "top-center";
    ColorRGB privacyColor{30, 86, 49};

    // 3. caps-lock-indicator badge
    bool showCapsBadge = false;
    bool capsActive = false;
    std::string capsStyle = "keycap";
    std::string capsPosition = "bottom-left";
    ColorRGB capsColor{217, 119, 6};
    float capsScale = 1.0f;

    // 4. pomodoro-timer compact interactive widget (logical 360x320 space)
    bool showPomodoro = false;
    bool pomodoroRunning = false;
    bool pomodoroBreak = false;
    bool pomodoroCompleted = false;
    bool pomodoroCompact = false;
    float pomodoroProgress = 0.0f; // 0..1
    float pomodoroPulse = 0.0f;    // 0..1 typing beat pulse
    std::string pomodoroTimeText;  // "25:00"
    std::string pomodoroPhaseText; // "专注" / "FOCUS" / "休息"
    std::string pomodoroPosition = "top-right";
    ColorRGB pomodoroColor{180, 83, 9};
    RectF pomodoroBounds;
    RectF pomodoroToggleBtn;
    RectF pomodoroResetBtn;

    // 5. typing-combo-fx
    bool showComboPill = false;
    int comboCount = 0;
    int kpm = 0;
    bool showComboNumber = true;
    bool showKpm = true;
    std::vector<SparkParticle> particles;

    // 6. skin-swap-theater
    bool showTheaterBubble = false;
    float theaterAlpha = 0.0f;
    float theaterCurtainProgress = 0.0f; // 0..1 when transitionStyle == curtain
    std::string theaterText;
    std::string theaterTheme = "warm";

    // 7. app-focus-mood pill
    bool showAppFocusPill = false;
    float appFocusAlpha = 0.0f;
    std::string appFocusLabel;
};

class PluginRuntime {
public:
    static bool isNativelySupported(const std::string& pluginId) {
        return pluginId == "hover-transparent"
            || pluginId == "paw-cover-privacy"
            || pluginId == "caps-lock-indicator"
            || pluginId == "pomodoro-timer"
            || pluginId == "typing-combo-fx"
            || pluginId == "skin-swap-theater"
            || pluginId == "app-focus-mood";
    }

    static std::string classifyAppCategory(const std::string& rawName) {
        std::string s = PluginSpec::toLowerAscii(rawName);
        if (s.find("code") != std::string::npos || s.find("cursor") != std::string::npos ||
            s.find("xcode") != std::string::npos || s.find("clion") != std::string::npos ||
            s.find("idea") != std::string::npos || s.find("pycharm") != std::string::npos ||
            s.find("devenv") != std::string::npos || s.find("terminal") != std::string::npos ||
            s.find("iterm") != std::string::npos || s.find("alacritty") != std::string::npos ||
            s.find("kitty") != std::string::npos || s.find("wezterm") != std::string::npos ||
            s.find("zed") != std::string::npos || s.find("nvim") != std::string::npos ||
            s.find("vim") != std::string::npos || s.find("sublime") != std::string::npos ||
            s.find("windowsterminal") != std::string::npos || s.find("powershell") != std::string::npos) {
            return "code";
        }
        if (s.find("figma") != std::string::npos || s.find("photoshop") != std::string::npos ||
            s.find("illustrator") != std::string::npos || s.find("blender") != std::string::npos ||
            s.find("krita") != std::string::npos || s.find("gimp") != std::string::npos ||
            s.find("inkscape") != std::string::npos || s.find("aseprite") != std::string::npos ||
            s.find("clipstudio") != std::string::npos || s.find("sai") != std::string::npos ||
            s.find("sketch") != std::string::npos || s.find("procreate") != std::string::npos) {
            return "design";
        }
        if (s.find("spotify") != std::string::npos || s.find("music") != std::string::npos ||
            s.find("cloudmusic") != std::string::npos || s.find("qqmusic") != std::string::npos ||
            s.find("foobar") != std::string::npos || s.find("vlc") != std::string::npos ||
            s.find("ableton") != std::string::npos || s.find("logic") != std::string::npos) {
            return "music";
        }
        if (s.find("chrome") != std::string::npos || s.find("firefox") != std::string::npos ||
            s.find("safari") != std::string::npos || s.find("msedge") != std::string::npos ||
            s.find("edge") != std::string::npos || s.find("arc") != std::string::npos ||
            s.find("brave") != std::string::npos) {
            return "browser";
        }
        return "other";
    }

    void syncWithLibrary(const PluginLibrary& lib) {
        hoverPlugin_ = nullptr;
        privacyPlugin_ = nullptr;
        capsPlugin_ = nullptr;
        pomoPlugin_ = nullptr;
        comboPlugin_ = nullptr;
        theaterPlugin_ = nullptr;
        appFocusPlugin_ = nullptr;
        anyEnabled_ = false;

        for (const auto& p : lib.plugins) {
            if (!p.enabled) continue;
            anyEnabled_ = true;
            const std::string& id = p.spec.manifest.id;
            if (id == "hover-transparent") hoverPlugin_ = &p;
            else if (id == "paw-cover-privacy") privacyPlugin_ = &p;
            else if (id == "caps-lock-indicator") capsPlugin_ = &p;
            else if (id == "pomodoro-timer") pomoPlugin_ = &p;
            else if (id == "typing-combo-fx") comboPlugin_ = &p;
            else if (id == "skin-swap-theater") theaterPlugin_ = &p;
            else if (id == "app-focus-mood") appFocusPlugin_ = &p;
        }

        if (!hoverPlugin_) {
            currentOpacity_ = 1.0f;
            targetOpacity_ = 1.0f;
            hoveringCat_ = false;
            hoveringAccessory_ = false;
        }
        if (!comboPlugin_) {
            comboCount_ = 0;
            particles_.clear();
        }
        if (!theaterPlugin_) {
            theaterRemaining_ = 0.0f;
            theaterCurtainAge_ = 0.0f;
        }
        if (!appFocusPlugin_) {
            appFocusRemaining_ = 0.0f;
            appFocusMood_ = Mood::Normal;
            lastAppName_.clear();
        }
        if (pomoPlugin_) {
            syncPomodoroConfig();
        } else {
            pomoRunning_ = false;
            pomoCelebrateRemaining_ = 0.0f;
        }
    }

    bool hasActivePlugins() const { return anyEnabled_; }
    bool needsAppFocusPolling() const { return appFocusPlugin_ != nullptr; }
    bool needsCapsPolling() const { return capsPlugin_ != nullptr; }

    void onHover(double nowSec, bool hoveringCat, bool hoveringAccessory) {
        hoveringCat_ = hoveringCat;
        hoveringAccessory_ = hoveringAccessory;
        if (!hoverPlugin_ || !hoverPlugin_->spec.manifest.hasPermission("events:hover")) return;
        bool includeKb = cfgBool(*hoverPlugin_, "includeKeyboard", false);
        bool hit = hoveringCat || (includeKb && hoveringAccessory);
        if (hit) {
            hoverRestoreAtSec_ = 0.0;
            targetOpacity_ = (float)std::clamp(cfgNum(*hoverPlugin_, "hoverOpacity", 0.30), 0.15, 0.85);
        } else {
            double delaySec = std::clamp(cfgNum(*hoverPlugin_, "restoreDelayMs", 150.0), 0.0, 800.0) / 1000.0;
            if (hoverRestoreAtSec_ <= 0.0 && targetOpacity_ < 0.999f) {
                hoverRestoreAtSec_ = nowSec + delaySec;
            }
        }
    }

    void onPasswordFocus(bool active) {
        passwordFocused_ = active;
    }

    void onCapsLock(bool active) {
        capsLockActive_ = active;
    }

    void onTypingBeat(double nowSec, bool isLeft, bool suppressPrivacy) {
        if (!anyEnabled_ || suppressPrivacy || passwordFocused_) return;

        if (pomoPlugin_ && pomoPlugin_->spec.manifest.hasPermission("events:typing-rhythm")) {
            pomoPulse_ = 1.0f;
        }

        if (comboPlugin_ && comboPlugin_->spec.manifest.hasPermission("events:typing-rhythm")) {
            double timeoutSec = std::clamp(cfgNum(*comboPlugin_, "comboTimeoutSec", 3.0), 1.5, 6.0);
            if (lastBeatSec_ > 0.0 && (nowSec - lastBeatSec_) > timeoutSec) {
                comboCount_ = 0;
            }
            lastBeatSec_ = nowSec;
            comboCount_ += 1;
            beatTimestamps_.push_back(nowSec);
            while (!beatTimestamps_.empty() && (nowSec - beatTimestamps_.front()) > 8.0) {
                beatTimestamps_.pop_front();
            }

            int count = (int)std::clamp(cfgNum(*comboPlugin_, "particleCount", 12.0), 4.0, 24.0);
            std::string theme = cfgStr(*comboPlugin_, "theme", "starlight");
            spawnComboParticles(count, theme, isLeft);
        }
    }

    void onSkinSwap(double nowSec, const std::string& /*fromName*/, const std::string& toName) {
        if (!theaterPlugin_ || !theaterPlugin_->spec.manifest.hasPermission("events:skin-swap")) return;
        float dur = (float)std::clamp(cfgNum(*theaterPlugin_, "durationSec", 4.0), 2.0, 8.0);
        theaterDuration_ = dur;
        theaterRemaining_ = dur;
        theaterCurtainAge_ = 0.001f;
        std::string style = cfgStr(*theaterPlugin_, "transitionStyle", "curtain");
        if (style == "pop") pendingBounce_ = true;
        if (style == "sparkle") spawnComboParticles(14, "starlight", (int)(nowSec * 10) % 2 == 0);
        if (kuro_i18n::currentLanguage() == kuro_i18n::LANG_ZH) {
            theaterText_ = toName.empty() ? "交班完成，新喵上岗！" : (toName + " 上岗交班啦！");
        } else if (kuro_i18n::currentLanguage() == kuro_i18n::LANG_RU) {
            theaterText_ = toName.empty() ? "Смена передана!" : (toName + " на смене!");
        } else {
            theaterText_ = toName.empty() ? "Shift handover complete!" : (toName + " on duty!");
        }
    }

    static std::string utf8Truncate(const std::string& s, size_t maxChars) {
        size_t i = 0, chars = 0;
        while (i < s.size() && chars < maxChars) {
            unsigned char c = (unsigned char)s[i];
            size_t step = 1;
            if ((c & 0xE0) == 0xC0) step = 2;
            else if ((c & 0xF0) == 0xE0) step = 3;
            else if ((c & 0xF8) == 0xF0) step = 4;
            if (i + step > s.size()) break;
            i += step;
            ++chars;
        }
        return s.substr(0, i);
    }

    void onAppFocus(double /*nowSec*/, const std::string& appName, const std::string& categoryOverride = "") {
        if (!appFocusPlugin_) return;
        if (appName.empty()) return;
        if (appName == lastAppName_) return;
        lastAppName_ = appName;
        std::string cat = categoryOverride.empty() ? classifyAppCategory(appName) : categoryOverride;
        appFocusMood_ = (cat == "design" || cat == "music") ? Mood::Happy : Mood::Focused;
        appFocusLabel_ = utf8Truncate(appName, 24);
        appFocusRemaining_ = 2.4f;
    }

    // Handle pointer click in logical 360x320 coordinates; returns true if consumed by an interactive plugin widget.
    bool handleClick(float lx, float ly) {
        if (!pomoPlugin_ || !overlay_.showPomodoro) return false;
        if (overlay_.pomodoroResetBtn.contains(lx, ly)) {
            resetPomodoro();
            return true;
        }
        if (overlay_.pomodoroToggleBtn.contains(lx, ly) || overlay_.pomodoroBounds.contains(lx, ly)) {
            togglePomodoro();
            return true;
        }
        return false;
    }

    bool hitTestInteractive(float lx, float ly) const {
        return pomoPlugin_ && overlay_.showPomodoro && overlay_.pomodoroBounds.contains(lx, ly);
    }

    void togglePomodoro() {
        if (!pomoPlugin_) return;
        if (pomoCompleted_) {
            resetPomodoro();
            pomoRunning_ = true;
            return;
        }
        pomoRunning_ = !pomoRunning_;
    }

    void resetPomodoro() {
        if (!pomoPlugin_) return;
        pomoRunning_ = false;
        pomoCompleted_ = false;
        pomoBreak_ = false;
        pomoCelebrateRemaining_ = 0.0f;
        pomoElapsedSec_ = 0.0;
        std::string mode = cfgStr(*pomoPlugin_, "mode", "pomodoro");
        if (mode == "stopwatch") {
            pomoDurationSec_ = 0.0;
            pomoRemainingSec_ = 0.0;
        } else if (mode == "countdown") {
            pomoDurationSec_ = std::clamp(cfgNum(*pomoPlugin_, "countdownMinutes", 25.0), 1.0, 720.0) * 60.0;
            pomoRemainingSec_ = pomoDurationSec_;
        } else {
            pomoDurationSec_ = std::clamp(cfgNum(*pomoPlugin_, "focusMinutes", 25.0), 1.0, 720.0) * 60.0;
            pomoRemainingSec_ = pomoDurationSec_;
        }
    }

    void tick(double nowSec, float dt) {
        visual_ = VisualState{};
        overlay_ = OverlaySnapshot{};
        if (!anyEnabled_) return;

        dt = std::clamp(dt, 0.001f, 0.1f);
        visual_.active = true;

        // 1. hover-transparent
        if (hoverPlugin_) {
            if (hoverRestoreAtSec_ > 0.0 && nowSec >= hoverRestoreAtSec_) {
                targetOpacity_ = 1.0f;
                hoverRestoreAtSec_ = 0.0;
            }
            float transSec = (float)std::clamp(cfgNum(*hoverPlugin_, "transitionMs", 220.0), 60.0, 800.0) / 1000.0f;
            float rate = std::min(1.0f, dt / std::max(0.03f, transSec * 0.45f));
            currentOpacity_ += (targetOpacity_ - currentOpacity_) * rate;
            if (std::fabs(currentOpacity_ - targetOpacity_) < 0.004f) currentOpacity_ = targetOpacity_;
            if (hoverPlugin_->spec.manifest.hasPermission("cat:visual-state")) {
                visual_.opacity = std::clamp(currentOpacity_, 0.12f, 1.0f);
            }
            if (cfgBool(*hoverPlugin_, "showIndicator", true) && currentOpacity_ < 0.96f) {
                overlay_.showHoverPill = true;
                overlay_.hoverOpacityPct = (int)std::round(currentOpacity_ * 100.0f);
                overlay_.hasAnyOverlay = true;
            }
        }

        // 2. paw-cover-privacy
        if (privacyPlugin_ && privacyPlugin_->spec.manifest.hasPermission("cat:visual-state")) {
            bool active = passwordFocused_;
            std::string styleStr = cfgStr(*privacyPlugin_, "coverStyle", "paws");
            PrivacyStyle st = PrivacyStyle::Paws;
            if (styleStr == "peek") st = PrivacyStyle::Peek;
            else if (styleStr == "closedEyes") st = PrivacyStyle::ClosedEyes;
            if (active) {
                visual_.privacyCover = true;
                visual_.privacyStyle = st;
                visual_.earFold = std::max(visual_.earFold, st == PrivacyStyle::ClosedEyes ? 0.18f : 0.36f);
            }
            bool hideWhenIdle = cfgBool(*privacyPlugin_, "hideWhenIdle", false);
            if (active || !hideWhenIdle) {
                overlay_.showPrivacyBadge = true;
                overlay_.privacyActive = active;
                overlay_.privacyRipple = active && cfgBool(*privacyPlugin_, "showShieldRipple", true);
                overlay_.privacyPosition = cfgStr(*privacyPlugin_, "badgePosition", "top-center");
                overlay_.privacyColor = parseHexColorRGB(cfgStr(*privacyPlugin_, "badgeColor", "#1E5631"), {30, 86, 49});
                overlay_.hasAnyOverlay = true;
            }
        }

        // 3. caps-lock-indicator
        if (capsPlugin_ && capsPlugin_->spec.manifest.hasPermission("overlay:render")) {
            bool showWhenOff = cfgBool(*capsPlugin_, "showWhenOff", true);
            if (capsLockActive_ || showWhenOff) {
                overlay_.showCapsBadge = true;
                overlay_.capsActive = capsLockActive_;
                overlay_.capsStyle = cfgStr(*capsPlugin_, "style", "keycap");
                overlay_.capsPosition = cfgStr(*capsPlugin_, "position", "bottom-left");
                overlay_.capsColor = parseHexColorRGB(cfgStr(*capsPlugin_, "accentColor", "#D97706"), {217, 119, 6});
                overlay_.capsScale = (float)std::clamp(cfgNum(*capsPlugin_, "scale", 1.0), 0.8, 1.5);
                overlay_.hasAnyOverlay = true;
            }
        }

        // 4. pomodoro-timer
        if (pomoPlugin_) {
            stepPomodoro(dt);
        }

        // 5. typing-combo-fx
        if (comboPlugin_) {
            double timeoutSec = std::clamp(cfgNum(*comboPlugin_, "comboTimeoutSec", 3.0), 1.5, 6.0);
            if (lastBeatSec_ > 0.0 && (nowSec - lastBeatSec_) > timeoutSec) {
                comboCount_ = 0;
            }
            while (!beatTimestamps_.empty() && (nowSec - beatTimestamps_.front()) > 8.0) {
                beatTimestamps_.pop_front();
            }
            int kpm = 0;
            if (!beatTimestamps_.empty()) {
                double span = std::max(1.8, nowSec - beatTimestamps_.front());
                kpm = (int)std::round(((double)beatTimestamps_.size() / span) * 60.0);
            }
            if (comboCount_ >= 15 && comboPlugin_->spec.manifest.hasPermission("cat:visual-state")) {
                promoteMood(Mood::Excited);
            }
            bool showCombo = cfgBool(*comboPlugin_, "showComboCounter", true);
            bool showKpm = cfgBool(*comboPlugin_, "showKpm", true);
            if ((comboCount_ > 0 && showCombo) || (kpm > 0 && showKpm)) {
                overlay_.showComboPill = true;
                overlay_.comboCount = comboCount_;
                overlay_.kpm = kpm;
                overlay_.showComboNumber = showCombo;
                overlay_.showKpm = showKpm;
                overlay_.hasAnyOverlay = true;
            }
        }

        // Step particles (shared by typing-combo-fx & skin-swap-theater sparkle)
        for (size_t i = particles_.size(); i-- > 0;) {
            auto& sp = particles_[i];
            sp.age += dt;
            sp.x += sp.vx * dt;
            sp.y += sp.vy * dt;
            sp.vy += 42.0f * dt;
            if (sp.age >= sp.life) {
                particles_.erase(particles_.begin() + (ptrdiff_t)i);
            }
        }
        if (!particles_.empty()) {
            overlay_.particles = particles_;
            overlay_.hasAnyOverlay = true;
        }

        // 6. skin-swap-theater
        if (theaterPlugin_ && theaterRemaining_ > 0.0f) {
            theaterRemaining_ = std::max(0.0f, theaterRemaining_ - dt);
            theaterCurtainAge_ += dt;
            float fadeIn = std::min(1.0f, (theaterDuration_ - theaterRemaining_) / 0.22f);
            float fadeOut = std::min(1.0f, theaterRemaining_ / 0.45f);
            overlay_.showTheaterBubble = true;
            overlay_.theaterAlpha = std::clamp(std::min(fadeIn, fadeOut), 0.0f, 1.0f);
            overlay_.theaterText = theaterText_;
            overlay_.theaterTheme = cfgStr(*theaterPlugin_, "bubbleTheme", "warm");
            if (cfgStr(*theaterPlugin_, "transitionStyle", "curtain") == "curtain" && theaterCurtainAge_ < 0.85f) {
                overlay_.theaterCurtainProgress = std::clamp(1.0f - theaterCurtainAge_ / 0.85f, 0.0f, 1.0f);
            }
            if (theaterPlugin_->spec.manifest.hasPermission("cat:visual-state")) {
                promoteMood(Mood::Happy);
            }
            overlay_.hasAnyOverlay = true;
        }

        // 7. app-focus-mood
        if (appFocusPlugin_) {
            if (appFocusPlugin_->spec.manifest.hasPermission("cat:visual-state") && appFocusMood_ != Mood::Normal) {
                promoteMood(appFocusMood_);
            }
            if (appFocusRemaining_ > 0.0f) {
                appFocusRemaining_ = std::max(0.0f, appFocusRemaining_ - dt);
                overlay_.showAppFocusPill = true;
                overlay_.appFocusAlpha = std::clamp(appFocusRemaining_ / 0.45f, 0.0f, 1.0f);
                overlay_.appFocusLabel = appFocusLabel_;
                overlay_.hasAnyOverlay = true;
            }
        }

        if (pendingBounce_) {
            visual_.bounceTriggered = true;
            pendingBounce_ = false;
        }
    }

    const VisualState& visual() const { return visual_; }
    const OverlaySnapshot& overlay() const { return overlay_; }

    /// Content-based hash of the rendered plugin overlay state. Static badges (e.g. idle CapsLock
    /// or idle Privacy shield) produce a stable hash so Windows/Linux keep 0 FPS idle redraws.
    uint64_t overlayVisualSignature() const {
        if (!anyEnabled_ || !overlay_.hasAnyOverlay) return 0;
        uint64_t h = 14695981039346656037ULL;
        auto mix = [&](uint64_t v) { h ^= v; h *= 1099511628211ULL; };
        auto mixStr = [&](const std::string& s) {
            mix(s.size());
            for (unsigned char c : s) mix(c);
        };
        auto mixCol = [&](const ColorRGB& c) { mix(((uint64_t)c.r << 16) | ((uint64_t)c.g << 8) | c.b); };

        mix(overlay_.showHoverPill ? 1u : 0u);
        if (overlay_.showHoverPill) mix((uint64_t)overlay_.hoverOpacityPct);

        mix(overlay_.showPrivacyBadge ? 1u : 0u);
        if (overlay_.showPrivacyBadge) {
            mix(overlay_.privacyActive ? 1u : 0u);
            mix(overlay_.privacyRipple ? 1u : 0u);
            mixStr(overlay_.privacyPosition);
            mixCol(overlay_.privacyColor);
        }

        mix(overlay_.showCapsBadge ? 1u : 0u);
        if (overlay_.showCapsBadge) {
            mix(overlay_.capsActive ? 1u : 0u);
            mixStr(overlay_.capsStyle);
            mixStr(overlay_.capsPosition);
            mixCol(overlay_.capsColor);
            mix((uint64_t)std::llround(overlay_.capsScale * 100.0f));
        }

        mix(overlay_.showPomodoro ? 1u : 0u);
        if (overlay_.showPomodoro) {
            mix(overlay_.pomodoroRunning ? 1u : 0u);
            mix(overlay_.pomodoroBreak ? 1u : 0u);
            mix(overlay_.pomodoroCompleted ? 1u : 0u);
            mix(overlay_.pomodoroCompact ? 1u : 0u);
            mix((uint64_t)std::llround(overlay_.pomodoroProgress * 1000.0f));
            mix((uint64_t)std::llround(overlay_.pomodoroPulse * 50.0f));
            mixStr(overlay_.pomodoroTimeText);
            mixStr(overlay_.pomodoroPhaseText);
            mixStr(overlay_.pomodoroPosition);
            mixCol(overlay_.pomodoroColor);
        }

        mix(overlay_.showComboPill ? 1u : 0u);
        if (overlay_.showComboPill) {
            mix((uint64_t)overlay_.comboCount);
            mix((uint64_t)overlay_.kpm);
            mix(overlay_.showComboNumber ? 1u : 0u);
            mix(overlay_.showKpm ? 1u : 0u);
        }

        mix(overlay_.particles.size());
        for (const auto& sp : overlay_.particles) {
            mix((uint64_t)std::llround(sp.x * 4.0f));
            mix((uint64_t)std::llround(sp.y * 4.0f));
            mix((uint64_t)std::llround(sp.age * 100.0f));
        }

        mix(overlay_.showTheaterBubble ? 1u : 0u);
        if (overlay_.showTheaterBubble) {
            mix((uint64_t)std::llround(overlay_.theaterAlpha * 100.0f));
            mix((uint64_t)std::llround(overlay_.theaterCurtainProgress * 100.0f));
            mixStr(overlay_.theaterText);
            mixStr(overlay_.theaterTheme);
        }

        mix(overlay_.showAppFocusPill ? 1u : 0u);
        if (overlay_.showAppFocusPill) {
            mix((uint64_t)std::llround(overlay_.appFocusAlpha * 100.0f));
            mixStr(overlay_.appFocusLabel);
        }
        return h == 0 ? 1u : h;
    }

private:
    bool anyEnabled_ = false;
    const InstalledPlugin* hoverPlugin_ = nullptr;
    const InstalledPlugin* privacyPlugin_ = nullptr;
    const InstalledPlugin* capsPlugin_ = nullptr;
    const InstalledPlugin* pomoPlugin_ = nullptr;
    const InstalledPlugin* comboPlugin_ = nullptr;
    const InstalledPlugin* theaterPlugin_ = nullptr;
    const InstalledPlugin* appFocusPlugin_ = nullptr;

    // Hover state
    bool hoveringCat_ = false;
    bool hoveringAccessory_ = false;
    float currentOpacity_ = 1.0f;
    float targetOpacity_ = 1.0f;
    double hoverRestoreAtSec_ = 0.0;

    // Privacy & Caps state
    bool passwordFocused_ = false;
    bool capsLockActive_ = false;

    // Pomodoro state
    std::string pomoMode_ = "pomodoro";
    bool pomoRunning_ = false;
    bool pomoBreak_ = false;
    bool pomoCompleted_ = false;
    double pomoDurationSec_ = 25.0 * 60.0;
    double pomoRemainingSec_ = 25.0 * 60.0;
    double pomoElapsedSec_ = 0.0;
    float pomoPulse_ = 0.0f;
    float pomoCelebrateRemaining_ = 0.0f;

    // Typing combo & particles
    int comboCount_ = 0;
    double lastBeatSec_ = 0.0;
    std::deque<double> beatTimestamps_;
    std::vector<SparkParticle> particles_;
    std::mt19937 rng_{0x5A17C0DEu};

    // Skin swap theater
    float theaterDuration_ = 4.0f;
    float theaterRemaining_ = 0.0f;
    float theaterCurtainAge_ = 0.0f;
    std::string theaterText_;

    // App focus mood
    std::string lastAppName_;
    std::string appFocusLabel_;
    float appFocusRemaining_ = 0.0f;
    Mood appFocusMood_ = Mood::Normal;

    bool pendingBounce_ = false;
    VisualState visual_;
    OverlaySnapshot overlay_;

    static bool cfgBool(const InstalledPlugin& p, const char* key, bool def) {
        auto it = p.config.find(key);
        return it != p.config.end() ? it->second.asBool(def) : def;
    }
    static double cfgNum(const InstalledPlugin& p, const char* key, double def) {
        auto it = p.config.find(key);
        return it != p.config.end() ? it->second.asNumber(def) : def;
    }
    static std::string cfgStr(const InstalledPlugin& p, const char* key, const char* def) {
        auto it = p.config.find(key);
        return it != p.config.end() ? it->second.asString(def) : std::string(def);
    }

    void promoteMood(Mood m) {
        auto prio = [](Mood x) -> int {
            switch (x) {
                case Mood::Happy: return 3;
                case Mood::Excited: return 2;
                case Mood::Focused: return 1;
                default: return 0;
            }
        };
        if (prio(m) > prio(visual_.mood)) visual_.mood = m;
    }

    void syncPomodoroConfig() {
        if (!pomoPlugin_) return;
        std::string mode = cfgStr(*pomoPlugin_, "mode", "pomodoro");
        if (mode != pomoMode_) {
            pomoMode_ = mode;
            resetPomodoro();
        } else if (!pomoRunning_ && !pomoCompleted_) {
            if (mode == "countdown") {
                double target = std::clamp(cfgNum(*pomoPlugin_, "countdownMinutes", 25.0), 1.0, 720.0) * 60.0;
                pomoDurationSec_ = target;
                pomoRemainingSec_ = target;
            } else if (mode == "pomodoro") {
                double target = std::clamp(cfgNum(*pomoPlugin_, pomoBreak_ ? "breakMinutes" : "focusMinutes", pomoBreak_ ? 5.0 : 25.0), 1.0, 720.0) * 60.0;
                pomoDurationSec_ = target;
                pomoRemainingSec_ = target;
            }
        }
    }

    void stepPomodoro(float dt) {
        pomoPulse_ = std::max(0.0f, pomoPulse_ - dt * 3.5f);
        if (pomoCelebrateRemaining_ > 0.0f) {
            pomoCelebrateRemaining_ = std::max(0.0f, pomoCelebrateRemaining_ - dt);
        }

        if (pomoRunning_) {
            if (pomoMode_ == "stopwatch") {
                pomoElapsedSec_ += dt;
            } else {
                pomoRemainingSec_ -= dt;
                if (pomoRemainingSec_ <= 0.0) {
                    pomoCelebrateRemaining_ = 5.0f;
                    pendingBounce_ = true;
                    if (pomoMode_ == "countdown") {
                        pomoRemainingSec_ = 0.0;
                        pomoRunning_ = false;
                        pomoCompleted_ = true;
                    } else {
                        pomoBreak_ = !pomoBreak_;
                        double target = std::clamp(cfgNum(*pomoPlugin_, pomoBreak_ ? "breakMinutes" : "focusMinutes", pomoBreak_ ? 5.0 : 25.0), 1.0, 720.0) * 60.0;
                        pomoDurationSec_ = target;
                        pomoRemainingSec_ = target;
                    }
                }
            }
        }

        if (pomoPlugin_->spec.manifest.hasPermission("cat:visual-state")) {
            if (pomoCelebrateRemaining_ > 0.0f) promoteMood(Mood::Happy);
            else if (pomoRunning_ && (pomoMode_ == "countdown" || (pomoMode_ == "pomodoro" && !pomoBreak_))) promoteMood(Mood::Focused);
        }

        if (!pomoPlugin_->spec.manifest.hasPermission("overlay:render")) return;

        overlay_.showPomodoro = true;
        overlay_.pomodoroRunning = pomoRunning_;
        overlay_.pomodoroBreak = pomoBreak_;
        overlay_.pomodoroCompleted = pomoCompleted_;
        overlay_.pomodoroCompact = cfgBool(*pomoPlugin_, "compact", false);
        overlay_.pomodoroPulse = pomoPulse_;
        overlay_.pomodoroPosition = cfgStr(*pomoPlugin_, "position", "top-right");
        overlay_.pomodoroColor = parseHexColorRGB(cfgStr(*pomoPlugin_, "accentColor", "#B45309"), {180, 83, 9});

        int displaySec = (pomoMode_ == "stopwatch") ? (int)std::floor(pomoElapsedSec_) : (int)std::ceil(std::max(0.0, pomoRemainingSec_));
        int h = displaySec / 3600;
        int m = (displaySec % 3600) / 60;
        int s = displaySec % 60;
        char buf[32];
        if (h > 0) std::snprintf(buf, sizeof buf, "%d:%02d:%02d", h, m, s);
        else std::snprintf(buf, sizeof buf, "%02d:%02d", m, s);
        overlay_.pomodoroTimeText = buf;

        if (pomoMode_ == "stopwatch") {
            overlay_.pomodoroPhaseText = kuro_i18n::tr("秒表", "STOPWATCH", "СЕКУНД.");
            overlay_.pomodoroProgress = std::fmod((float)pomoElapsedSec_, 60.0f) / 60.0f;
        } else if (pomoMode_ == "countdown") {
            overlay_.pomodoroPhaseText = pomoCompleted_
                ? kuro_i18n::tr("已完成", "DONE", "ГОТОВО")
                : kuro_i18n::tr("倒计时", "TIMER", "ТАЙМЕР");
            overlay_.pomodoroProgress = pomoDurationSec_ > 0.0 ? (float)std::clamp(1.0 - pomoRemainingSec_ / pomoDurationSec_, 0.0, 1.0) : 0.0f;
        } else {
            overlay_.pomodoroPhaseText = pomoBreak_
                ? kuro_i18n::tr("休息中", "BREAK", "ПЕРЕРЫВ")
                : (pomoRunning_ ? kuro_i18n::tr("专注中", "FOCUS", "ФОКУС") : kuro_i18n::tr("番茄钟", "POMO", "ПОМО"));
            overlay_.pomodoroProgress = pomoDurationSec_ > 0.0 ? (float)std::clamp(1.0 - pomoRemainingSec_ / pomoDurationSec_, 0.0, 1.0) : 0.0f;
        }

        // Compute logical 360x320 bounds for interactive click hit-testing
        float w = overlay_.pomodoroCompact ? 88.0f : 108.0f;
        float hBox = overlay_.pomodoroCompact ? 34.0f : 44.0f;
        float margin = 10.0f;
        float bx = (overlay_.pomodoroPosition == "top-left" || overlay_.pomodoroPosition == "bottom-left") ? margin : (360.0f - w - margin);
        float by = (overlay_.pomodoroPosition == "bottom-left" || overlay_.pomodoroPosition == "bottom-right") ? (320.0f - hBox - margin) : margin;
        overlay_.pomodoroBounds = {bx, by, w, hBox};
        overlay_.pomodoroToggleBtn = {bx, by, w - 22.0f, hBox};
        overlay_.pomodoroResetBtn = {bx + w - 22.0f, by, 22.0f, hBox};
        overlay_.hasAnyOverlay = true;
    }

    void spawnComboParticles(int count, const std::string& theme, bool isLeft) {
        if (particles_.size() > 72) return;
        std::uniform_real_distribution<float> rx(-34.0f, 34.0f);
        std::uniform_real_distribution<float> rvx(-46.0f, 46.0f);
        std::uniform_real_distribution<float> rvy(-88.0f, -32.0f);
        std::uniform_real_distribution<float> rsz(2.4f, 5.0f);
        std::uniform_real_distribution<float> rlife(0.45f, 0.85f);

        static const ColorRGB starlightCols[3] = {{245, 158, 11}, {253, 224, 71}, {254, 240, 138}};
        static const ColorRGB neonCols[3]      = {{56, 189, 248}, {232, 121, 249}, {52, 211, 153}};
        static const ColorRGB sakuraCols[3]    = {{244, 114, 182}, {251, 207, 232}, {253, 164, 175}};
        static const ColorRGB emberCols[3]     = {{249, 115, 22}, {239, 68, 68}, {251, 191, 36}};

        const ColorRGB* pal = starlightCols;
        if (theme == "neon") pal = neonCols;
        else if (theme == "sakura") pal = sakuraCols;
        else if (theme == "ember") pal = emberCols;

        float baseX = isLeft ? 156.0f : 212.0f;
        float baseY = 236.0f;
        for (int i = 0; i < count && particles_.size() < 84; ++i) {
            SparkParticle sp;
            sp.x = baseX + rx(rng_);
            sp.y = baseY + (rx(rng_) * 0.25f);
            sp.vx = rvx(rng_);
            sp.vy = rvy(rng_);
            sp.size = rsz(rng_);
            sp.age = 0.0f;
            sp.life = rlife(rng_);
            sp.color = pal[i % 3];
            particles_.push_back(sp);
        }
    }
};

} // namespace kuro_plugin
