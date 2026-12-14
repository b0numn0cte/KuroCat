#pragma once
// KuroCat companion routine: shared, platform-independent behaviour that keeps the cat
// alive between input events.
//
//   NightSchedule  bedtime presets; at night the cat gets sleepy much sooner
//   WakeStartle    short startle burst when a dozing cat is woken by new input
//   IdleFidgets    looks around, ear flicks, sniffs, tail curls, paw grooming, face washing
//                   and scratching behind the ear
//   RestReminder   reminder after long uninterrupted typing
//   LaserToy       red-dot script the cat chases and pounces on
//
// Windows and Linux include this header directly. Sources/CatPhysics.swift mirrors the
// same numbers, and tests/companion-routine/companion_routine_test.cpp pins them.

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace companion {

// Small deterministic generator, so a scripted seed replays exactly the same routine.
class Rng {
public:
    explicit Rng(uint32_t seed = 0x6D2B79F5u) : s_(seed ? seed : 1u) {}

    uint32_t next() {
        s_ ^= s_ << 13;
        s_ ^= s_ >> 17;
        s_ ^= s_ << 5;
        return s_;
    }
    // Uniform in [0, 1).
    float unit() { return float(next() & 0x00FFFFFFu) * (1.0f / 16777216.0f); }
    float range(float lo, float hi) { return lo + (hi - lo) * unit(); }
    // Uniform integer in [0, n).
    int below(int n) { return int(next() % uint32_t(n > 0 ? n : 1)); }

private:
    uint32_t s_;
};

// ---------------------------------------------------------------- Night schedule

// Bedtime preset: 0 = off, 1 = 21:00-07:00, 2 = 22:00-08:00, 3 = 23:00-09:00,
// 4 = 00:00-08:00, 5 = 01:00-10:00.
inline int clampNightMode(int mode) { return std::clamp(mode, 0, 5); }

inline void nightWindow(int mode, int& startHour, int& endHour) {
    static const int windows[6][2] = {{21, 7}, {21, 7}, {22, 8}, {23, 9}, {0, 8}, {1, 10}};
    const int m = clampNightMode(mode);
    startHour = windows[m][0];
    endHour = windows[m][1];
}

// hour is local wall-clock time (0..23; other values wrap).
inline bool isNightHour(int mode, int hour) {
    if (mode <= 0) return false;
    int startHour = 0, endHour = 0;
    nightWindow(mode, startHour, endHour);
    const int h = ((hour % 24) + 24) % 24;
    return startHour <= endHour ? (h >= startHour && h < endHour) : (h >= startHour || h < endHour);
}

struct SleepThresholds {
    float yawnAfter;   // idle seconds before the yawn
    float sleepAfter;  // idle seconds when sleepiness starts rising
    float sleepRamp;   // idle seconds from the first drowsiness to a full nap
};

// Daytime keeps the classic 42 s yawn / 45-80 s nap. At night the cat settles down quickly.
inline SleepThresholds sleepThresholds(bool night) {
    return night ? SleepThresholds{10.0f, 12.0f, 12.0f} : SleepThresholds{42.0f, 45.0f, 35.0f};
}

// ---------------------------------------------------------------- Wake startle

class WakeStartle {
public:
    // Call only on a frame with new input (key, mouse move, pet or gamepad button).
    // Returns true once when that input disturbs a dozing cat.
    bool onActivity(float sleepiness) {
        if (!armed_ || sleepiness < 0.35f) return false;
        armed_ = false;
        amount_ = 1.0f;
        return true;
    }

    void step(float dt, float sleepiness) {
        if (sleepiness > 0.50f) armed_ = true;
        else if (sleepiness < 0.30f) armed_ = false;
        amount_ = std::max(0.0f, amount_ - dt / 0.75f);
    }

    float amount() const { return amount_; }

private:
    bool armed_ = false;
    float amount_ = 0.0f;
};

// ---------------------------------------------------------------- Idle fidgets

// New kinds go at the end: Sources/CatPhysics.swift builds its enum from these ordinals.
enum class FidgetKind : uint8_t { None = 0, LookAround, EarFlicks, Sniff, TailCurl, Groom, Wash, EarScratch };

// How often the active paw moves while washing / scratching, in strokes per second.
inline constexpr float kWashRate = 3.0f;
inline constexpr float kScratchRate = 7.0f;

class IdleFidgets {
public:
    // First fidget after 5-9 s without input, then one every 5-11 s. Nothing new starts
    // after 34 s, when the yawn takes over.
    static constexpr float kFirstMin = 5.0f;
    static constexpr float kFirstMax = 9.0f;
    static constexpr float kGapMin = 5.0f;
    static constexpr float kGapMax = 11.0f;
    static constexpr float kLastStart = 34.0f;

    // idleSec: seconds since the last input. allowed: false while the cat is typing, being
    // petted, dragged, hunting, angry, dizzy, listening to music or already drowsy.
    // allowGroom: false for skins whose paws are drawn by a separate rig; such skins never
    // get the fidgets that raise a paw (Groom, Wash, EarScratch).
    // Returns true while a fidget is running.
    bool step(float dt, float idleSec, bool allowed, bool allowGroom, Rng& rng) {
        if (kind_ != FidgetKind::None) {
            if (!allowed || idleSec < 3.0f) {
                // Interrupted: fade out at once and let a later idle period start fresh.
                weight_ = std::max(0.0f, weight_ - dt * 10.0f);
                if (weight_ <= 0.0f) reset();
            } else {
                time_ += dt;
                runPhase();
                if (time_ >= duration_) reset();
            }
        } else if (idleSec < 3.0f) {
            nextStart_ = rng.range(kFirstMin, kFirstMax);
        } else if (allowed && idleSec >= nextStart_ && idleSec <= kLastStart) {
            begin(rng, allowGroom);
        }
        return kind_ != FidgetKind::None;
    }

    FidgetKind kind() const { return kind_; }

    float weight = 0.0f;      // 0..1 strength of the running fidget
    float gazeX = 0.0f;       // scripted look target in the head yaw / pitch range
    float gazeY = 0.0f;
    float gazeBlend = 0.0f;   // how much of the scripted target replaces the cursor look
    float nod = 0.0f;         // added to the head pitch
    float earImpulse = 0.0f;  // add to the ear spring velocity this frame
    float tailCurl = 0.0f;    // -1..1 slow tail curl
    bool pawRaised = false;  // Groom: the left paw goes up to the chin
    // Wash / EarScratch: one paw leaves the keyboard and travels to the head.
    float pawLift = 0.0f;     // 0..1 blend between the paw's resting spot and the head
    float pawSide = -1.0f;    // which paw: -1 = left, 1 = right (the wash alternates them)
    float pawX = 0.0f;        // where it rubs, in canvas pixels from the head centre
    float pawY = 0.0f;
    bool pawOverFace = false; // the paw is up at the head: draw the foreleg in front of the face
    float eyeClose = 0.0f;    // 0..1 eyes shut while washing
    float headRoll = 0.0f;    // -1..1 added to the head tilt
    float earFold = 0.0f;     // 0..1 ears fold back a little while the cat is scratched

private:
    static float smooth(float t) {
        const float u = std::clamp(t, 0.0f, 1.0f);
        return u * u * (3.0f - 2.0f * u);
    }

    void reset() {
        kind_ = FidgetKind::None;
        weight = 0.0f; weight_ = 0.0f;
        gazeX = 0.0f; gazeY = 0.0f; gazeBlend = 0.0f; nod = 0.0f;
        earImpulse = 0.0f; tailCurl = 0.0f; pawRaised = false;
        pawLift = 0.0f; pawSide = -1.0f; pawX = 0.0f; pawY = 0.0f; pawOverFace = false;
        eyeClose = 0.0f; headRoll = 0.0f; earFold = 0.0f;
    }

    void begin(Rng& rng, bool allowGroom) {
        int kind = rng.below(allowGroom ? 7 : 4);
        if (!allowGroom && kind >= 4) kind = 3;
        kind_ = static_cast<FidgetKind>(kind + 1);
        time_ = 0.0f;
        stepsDone_ = 0;
        side_ = rng.unit() < 0.5f ? -1.0f : 1.0f;
        switch (kind_) {
            case FidgetKind::LookAround:
                duration_ = rng.range(2.2f, 3.2f);
                waypoints_ = 2 + rng.below(2);
                stepDuration_ = duration_ / float(waypoints_);
                break;
            case FidgetKind::EarFlicks:
                duration_ = 1.0f;
                break;
            case FidgetKind::Sniff:
                duration_ = 0.9f;
                break;
            case FidgetKind::TailCurl:
                duration_ = rng.range(1.6f, 2.2f);
                break;
            case FidgetKind::Groom:
                duration_ = rng.range(2.4f, 3.2f);
                break;
            case FidgetKind::Wash:
                duration_ = rng.range(3.2f, 4.4f);
                break;
            case FidgetKind::EarScratch:
                duration_ = rng.range(1.8f, 2.6f);
                break;
            default:
                duration_ = 1.0f;
                break;
        }
        runPhase();   // the outputs are valid from the very first frame
    }

    void runPhase() {
        const float fadeIn = std::min(time_ / 0.30f, 1.0f);
        const float fadeOut = std::min((duration_ - time_) / 0.40f, 1.0f);
        weight_ = smooth(fadeIn) * smooth(fadeOut);
        weight = weight_;
        earImpulse = 0.0f;

        switch (kind_) {
            case FidgetKind::LookAround: {
                // A new point to inspect every step, alternating sides.
                const int step = std::min(int(time_ / stepDuration_), waypoints_ - 1);
                if (step != stepsDone_) {
                    stepsDone_ = step;
                    const float flip = (step % 2 == 0) ? side_ : -side_;
                    pendingYaw_ = flip * (0.50f + 0.40f * fract(float(step) * 0.618f + 0.21f));
                    pendingPitch_ = -0.30f + 0.80f * fract(float(step) * 0.382f + 0.57f);
                }
                gazeX = pendingYaw_;
                gazeY = pendingPitch_;
                gazeBlend = weight_ * 0.92f;
                break;
            }
            case FidgetKind::EarFlicks: {
                // Three flicks, alternating ears.
                static const float at[3] = {0.0f, 0.22f, 0.50f};
                const int due = int(time_ >= at[0]) + int(time_ >= at[1]) + int(time_ >= at[2]);
                if (due != stepsDone_) {
                    stepsDone_ = due;
                    const float sign = (due % 2 == 1) ? side_ : -side_;
                    earImpulse = sign * 8.0f;
                }
                break;
            }
            case FidgetKind::Sniff:
                nod = std::sin(time_ * 40.8f) * 0.11f * weight_;
                break;
            case FidgetKind::TailCurl:
                tailCurl = side_ * weight_;
                break;
            case FidgetKind::Groom:
                gazeX = -0.22f;
                gazeY = 0.88f;
                gazeBlend = weight_;
                nod = std::sin(time_ * 25.1f) * 0.13f * weight_;
                pawRaised = weight_ > 0.45f;
                break;
            case FidgetKind::Wash: {
                // One stroke sweeps from the cheek up past the shut eye; after two strokes
                // the other paw takes over, the way cats wash.
                const float strokes = time_ * kWashRate;
                const int stroke = int(strokes);
                pawSide = ((stroke / 2) % 2 == 0) ? side_ : -side_;
                const float up = 0.5f - 0.5f * std::cos(fract(strokes) * 6.2831853f);   // 0 at the cheek, 1 by the eye
                pawX = pawSide * (23.0f - 5.0f * up);
                pawY = 21.0f - 25.0f * up;
                pawLift = weight_;
                pawOverFace = true;
                eyeClose = weight_;
                gazeX = pawSide * 0.30f;
                gazeY = 0.55f;
                gazeBlend = weight_;
                nod = std::sin(strokes * 6.2831853f) * 0.05f * weight_;
                headRoll = pawSide * 0.10f * weight_;
                break;
            }
            case FidgetKind::EarScratch: {
                // Fast scratching beside the ear on one side; the ears flutter along.
                const float cycles = time_ * kScratchRate;
                const float wave = std::sin(cycles * 6.2831853f);
                pawSide = side_;
                pawX = side_ * (41.0f + 1.5f * wave);
                pawY = -14.0f + 4.0f * wave;   // at the base of the ear, raking up and down
                pawLift = weight_;
                pawOverFace = true;
                eyeClose = 0.25f * weight_;
                earFold = 0.35f * weight_;
                gazeX = side_ * 0.55f;
                gazeY = -0.30f;
                gazeBlend = weight_ * 0.8f;
                headRoll = side_ * 0.22f * weight_;
                const int half = int(cycles * 2.0f);
                if (half != stepsDone_) {
                    stepsDone_ = half;
                    earImpulse = (half % 2 == 0 ? 1.0f : -1.0f) * 16.0f * weight_;
                }
                break;
            }
            default:
                break;
        }
    }

    static float fract(float v) { return v - float(int(v)); }

    FidgetKind kind_ = FidgetKind::None;
    float time_ = 0.0f;
    float duration_ = 1.0f;
    float weight_ = 0.0f;
    float nextStart_ = 6.5f;
    float side_ = 1.0f;
    float pendingYaw_ = 0.0f;
    float pendingPitch_ = 0.0f;
    float stepDuration_ = 1.0f;
    int stepsDone_ = -1;
    int waypoints_ = 2;
};

// ---------------------------------------------------------------- Rest reminder

class RestReminder {
public:
    // Minutes of typing before the first reminder; 0 = off.
    static constexpr int kRepeatMinutes = 20;      // again every 20 min until a break
    static constexpr float kBreakSeconds = 300.0f;  // a 5 min pause counts as a break

    // typing: a key was pressed within the last 30 s. Returns true once when a reminder is due.
    bool step(float dt, bool typing, int reminderMinutes) {
        if (reminderMinutes <= 0) {
            typed_ = 0.0; idle_ = 0.0f; fired_ = 0;
            return false;
        }
        if (typing) {
            idle_ = 0.0f;
            typed_ += double(dt);
            if (typed_ >= double(reminderMinutes + fired_ * kRepeatMinutes) * 60.0) {
                ++fired_;
                return true;
            }
        } else if (typed_ > 0.0f) {
            idle_ += dt;
            if (idle_ >= kBreakSeconds) {
                typed_ = 0.0f; idle_ = 0.0f; fired_ = 0;
            }
        }
        return false;
    }

    float typingMinutes() const { return float(typed_ / 60.0); }

private:
    // Double, so an hour of 60 Hz frames adds up without float drift.
    double typed_ = 0.0;
    float idle_ = 0.0f;
    int fired_ = 0;
};

// ---------------------------------------------------------------- Laser toy

class LaserToy {
public:
    // Dot coordinates are in the 360 x 320 logical canvas, in front of the cat.
    static constexpr float kCanvasWidth = 360.0f;
    static constexpr float kCanvasHeight = 320.0f;
    static constexpr float kDuration = 24.0f;

    void start(Rng& rng) {
        active_ = true;
        finished = false;
        visible = false;
        alpha = 0.0f;
        windup = 0.0f;
        elapsed_ = 0.0f;
        phaseTime_ = 0.0f;
        darting_ = false;
        moveDuration_ = 1.0f;
        pauseDuration_ = 1.0f;
        willPounce_ = true;
        pounceDone_ = false;
        x = toX_ = fromX_ = 0.0f;
        y = toY_ = fromY_ = 0.0f;
        pickPoint(rng, toX_, toY_, 0.0f);
        x = fromX_ = toX_;
        y = fromY_ = toY_;
    }

    void stop() {
        active_ = false;
        visible = false;
        alpha = 0.0f;
        windup = 0.0f;
    }

    bool active() const { return active_; }

    // Returns true for one frame, when the cat should commit a pounce on the dot.
    // `finished` is true only on the frame a session ends by itself.
    bool step(float dt, Rng& rng) {
        bool pounce = false;
        finished = false;
        if (active_) {
            elapsed_ += dt;
            alpha = std::min(1.0f, alpha + dt * 2.5f);
            phaseTime_ += dt;
            windup = 0.0f;
            if (darting_) {
                const float u = std::min(phaseTime_ / moveDuration_, 1.0f);
                const float e = u * u * (3.0f - 2.0f * u);
                x = fromX_ + (toX_ - fromX_) * e;
                y = fromY_ + (toY_ - fromY_) * e;
                if (u >= 1.0f) {
                    darting_ = false;
                    phaseTime_ = 0.0f;
                    pauseDuration_ = rng.range(0.75f, 1.15f);
                    willPounce_ = rng.unit() < 0.65f;
                    pounceDone_ = false;
                }
            } else {
                // The cat gathers itself for 0.35 s, then strikes; the dot escapes right after.
                if (!pounceDone_) {
                    const float untilPounce = kPounceAt - phaseTime_;
                    if (untilPounce > 0.0f) windup = std::clamp((0.35f - untilPounce) / 0.35f, 0.0f, 1.0f);
                    else {
                        pounceDone_ = true;
                        pounce = willPounce_;
                    }
                }
                if (phaseTime_ >= pauseDuration_) {
                    darting_ = true;
                    phaseTime_ = 0.0f;
                    moveDuration_ = rng.range(0.26f, 0.42f);
                    fromX_ = toX_; fromY_ = toY_;
                    pickPoint(rng, toX_, toY_, 70.0f);
                }
            }
            if (elapsed_ >= kDuration) {
                stop();
                finished = true;  // the cat played itself tired and purrs
            } else {
                visible = true;
            }
        }
        return pounce;
    }

    static constexpr float kPounceAt = 0.35f;

    float x = 0.0f;    // canvas units
    float y = 0.0f;
    float alpha = 0.0f;  // 0..1 dot brightness (fades in)
    float windup = 0.0f;  // 0..1, rises during the 0.35 s before a pounce
    bool visible = false;
    bool finished = false;

private:
    // Low points sit on the desk around the keyboard; one in five is up in the air.
    static void pickPoint(Rng& rng, float& outX, float& outY, float minDistance) {
        const float cx = outX, cy = outY;
        for (int attempt = 0; attempt < 12; ++attempt) {
            const float px = rng.range(52.0f, 318.0f);
            const float high = rng.unit() < 0.2f;
            const float py = high ? rng.range(150.0f, 196.0f) : rng.range(198.0f, 298.0f);
            outX = px;
            outY = py;
            if (minDistance <= 0.0f || std::hypot(px - cx, py - cy) >= minDistance) return;
        }
    }

    bool active_ = false;
    bool darting_ = false;
    bool willPounce_ = true;
    bool pounceDone_ = true;
    float elapsed_ = 0.0f;
    float phaseTime_ = 0.0f;
    float moveDuration_ = 1.0f;
    float pauseDuration_ = 1.0f;
    float fromX_ = 0.0f, fromY_ = 0.0f;
    float toX_ = 0.0f, toY_ = 0.0f;
};

}  // namespace companion
