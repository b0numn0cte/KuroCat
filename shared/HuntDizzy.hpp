// Shared hunting & mouse-shake dizzy state logic for Windows and Linux;
// Sources/CatPhysics.swift mirrors these exact constants and transitions for macOS.
// Header-only, C++17.
#pragma once
#include <algorithm>
#include <cmath>

namespace huntdizzy {

constexpr float MouseSpeedThreshold = 1500.0f;
constexpr float MouseSpeedBoostSpan = 1800.0f;
constexpr float MaxSampledMouseSpeed = 4500.0f;
constexpr float DizzyHuntThreshold = 0.42f;
constexpr float PreDizzyStartSec = 6.8f;
constexpr float FullDizzyTriggerSec = 10.0f;
constexpr float FullDizzyDurationSec = 6.0f;

/// Clamps sampled pointer velocity magnitude so single-frame multi-monitor warps/teleports
/// cannot inject huge velocity spikes that linger across subsequent decay frames.
inline void clampMouseVelocity(float& vx, float& vy) {
    float speed = std::hypot(vx, vy);
    if (speed > MaxSampledMouseSpeed && speed > 0.0f) {
        float s = MaxSampledMouseSpeed / speed;
        vx *= s;
        vy *= s;
    }
}

/// Frame-rate-independent velocity decay when pointer is stationary between samples.
inline void decayMouseVelocity(float& vx, float& vy, float dt) {
    float decay = std::pow(0.82f, std::max(1.0f, dt * 60.0f));
    vx *= decay;
    vy *= decay;
    if (std::fabs(vx) < 0.5f && std::fabs(vy) < 0.5f) {
        vx = 0.0f;
        vy = 0.0f;
    }
}

/// Computes visual hunting boost from plugin mood (1 = focused, 3 = excited).
/// This boost ONLY affects visual huntIntensity.target and NEVER feeds fastMouseDuration/dizzy!
inline float pluginMoodHuntTarget(int pluginMood, bool alwaysHunt, bool isScruffDragging,
                                  float dizzyTimer, float dizzyValue,
                                  float sleepiness, float angerValue) {
    if (alwaysHunt || isScruffDragging || dizzyTimer > 0.0f || dizzyValue >= 0.15f
        || sleepiness >= 0.45f || angerValue >= 0.15f) {
        return 0.0f;
    }
    if (pluginMood == 3) return 0.68f;
    if (pluginMood == 1) return 0.28f;
    return 0.0f;
}

struct StepResult {
    float huntTarget = 0.0f;
    float dizzyTarget = 0.0f;
    bool advanceDizzyPhase = false;
    bool wokeFromSleep = false;
};

/// Advances mouse-shake hunting target and dizzy timer strictly from real pointer motion
/// (`mouseHuntTarget`), completely isolated from plugin mood (`pluginMood`).
///
/// `toyHunt` — the cat is hunting a toy instead of the mouse: the red-dot game or the pointer
/// by its front paws (this branch only). The eyes open wide, the cat wakes up, and nothing
/// advances towards the mouse-shake dizzy: a toy is never shaken at the cat.
inline StepResult step(float dt, float mouseSpeed,
                       bool alwaysHunt, bool isScruffDragging,
                       float petHeadIntensity, float petBodyIntensity,
                       int pluginMood, float dizzyValue,
                       float sleepiness, float angerValue,
                       float& mouseHuntTarget, float& fastMouseDuration, float& dizzyTimer,
                       bool toyHunt = false) {
    StepResult out;
    if (alwaysHunt) {
        mouseHuntTarget = 0.0f;
        fastMouseDuration = 0.0f;
        dizzyTimer = 0.0f;
        out.huntTarget = 1.0f;
        out.dizzyTarget = 0.0f;
        return out;
    }
    if (toyHunt) {
        mouseHuntTarget = 0.0f;
        fastMouseDuration = 0.0f;
        dizzyTimer = 0.0f;
        out.huntTarget = 1.0f;
        out.dizzyTarget = 0.0f;
        out.wokeFromSleep = true;
        return out;
    }

    if (!isScruffDragging && dizzyTimer <= 0.0f && mouseSpeed > MouseSpeedThreshold
        && petHeadIntensity < 0.25f && petBodyIntensity < 0.25f) {
        float boost = std::min(1.0f, (mouseSpeed - MouseSpeedThreshold) / MouseSpeedBoostSpan);
        mouseHuntTarget = std::min(1.0f, mouseHuntTarget + (0.40f + boost * 1.25f) * dt);
        out.wokeFromSleep = true;
    } else {
        mouseHuntTarget = std::max(0.0f, mouseHuntTarget - dt * 1.15f);
    }

    if (!isScruffDragging && dizzyTimer <= 0.0f && mouseHuntTarget > DizzyHuntThreshold) {
        fastMouseDuration += dt;
        if (fastMouseDuration >= FullDizzyTriggerSec) {
            dizzyTimer = FullDizzyDurationSec;
            fastMouseDuration = 0.0f;
            mouseHuntTarget = 0.0f;
            out.wokeFromSleep = true;
        }
    } else if (dizzyTimer <= 0.0f) {
        fastMouseDuration = std::max(0.0f, fastMouseDuration - dt * 1.5f);
    }

    if (dizzyTimer > 0.0f) {
        dizzyTimer = std::max(0.0f, dizzyTimer - dt);
        out.dizzyTarget = 1.0f;
        out.advanceDizzyPhase = true;
    } else if (fastMouseDuration > PreDizzyStartSec) {
        float pre = std::min(1.0f, (fastMouseDuration - PreDizzyStartSec) / (FullDizzyTriggerSec - PreDizzyStartSec));
        out.dizzyTarget = pre * 0.48f;
        out.advanceDizzyPhase = true;
    } else {
        out.dizzyTarget = 0.0f;
    }

    float moodHunt = pluginMoodHuntTarget(pluginMood, alwaysHunt, isScruffDragging,
                                          dizzyTimer, dizzyValue, sleepiness, angerValue);
    out.huntTarget = (dizzyTimer > 0.0f) ? 0.0f : std::max(mouseHuntTarget, moodHunt);
    return out;
}

} // namespace huntdizzy
