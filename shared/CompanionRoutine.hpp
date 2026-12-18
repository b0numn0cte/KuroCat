#pragma once
// KuroCat companion routine: shared, platform-independent behaviour that keeps the cat
// alive between input events.
//
//   NightSchedule  bedtime presets; at night the cat gets sleepy much sooner
//   WakeStartle    short startle burst when a dozing cat is woken by new input
//   DreamTwitch    little ear and paw twitches while the cat sleeps
//   IdleFidgets    looks around, ear flicks, sniffs, tail curls, paw grooming, face washing,
//                   scratching behind the ear, stretching, yawning, tail wagging, listening,
//                   a startled look and shifting the front paws
//   RestReminder   reminder after long uninterrupted typing
//   LaserToy       red-dot script the cat chases and pounces on
//   CursorPrey     the cat hunts the pointer with a paw when it lingers by the front paws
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

// ---------------------------------------------------------------- Dream twitches

// A sleeping cat now and then twitches an ear or a paw, as if chasing something in a dream.
class DreamTwitch {
public:
    // Call every frame. Returns 0 while awake or between twitches, and a signed strength in
    // [0.55, 1] on the frame a twitch fires; the sign says which ear moves.
    float step(float dt, float sleepiness, Rng& rng) {
        if (sleepiness < kThreshold) {
            timer_ = 1.6f;   // the first twitch comes shortly after the cat settles
            return 0.0f;
        }
        timer_ -= dt;
        if (timer_ > 0.0f) return 0.0f;
        timer_ = rng.range(2.2f, 5.0f);
        const float strength = rng.range(0.55f, 1.0f);
        return rng.unit() < 0.5f ? -strength : strength;
    }

    static constexpr float kThreshold = 0.70f;

private:
    float timer_ = 1.6f;
};

// ---------------------------------------------------------------- Idle fidgets

// New kinds go at the end: Sources/CatPhysics.swift builds its enum from these ordinals.
enum class FidgetKind : uint8_t {
    None = 0, LookAround, EarFlicks, Sniff, TailCurl, Groom, Wash, EarScratch,
    Stretch, Yawn, TailWag, Listen, AlertLook, PawShift
};
// Fidget kinds by their choice index (ordinal - 1): choice = rng.below(kFidgetChoiceCount).
inline constexpr int kFidgetChoiceCount = int(FidgetKind::PawShift);
static_assert(kFidgetChoiceCount == 13, "every kind above must be among the choices");
inline constexpr int kNoPawChoiceCount = 8;
// The fidgets that leave the front paws alone; skins with a paw rig of their own only get these.
inline constexpr uint8_t kNoPawChoices[kNoPawChoiceCount] = { 0, 1, 2, 3, 8, 9, 10, 11 };
// True for the choices in kNoPawChoices (the others move a front paw).
inline constexpr bool fidgetNeedsPaw(int choice) {
    for (int i = 0; i < kNoPawChoiceCount; ++i) if (int(kNoPawChoices[i]) == choice) return false;
    return true;
}

// Names of the fidgets for the settings window, Chinese / English / Russian (UTF-8), by choice index.
struct FidgetName { const char* zh; const char* en; const char* ru; };
inline constexpr FidgetName kFidgetNames[kFidgetChoiceCount] = {
    { "张望",       "Looks around",      "Оглядывается" },
    { "抖耳朵",     "Flicks its ears",   "Дёргает ушами" },
    { "闻一闻",     "Sniffs",            "Принюхивается" },
    { "卷尾巴",     "Curls its tail",    "Завивает хвост" },
    { "舔爪",       "Licks its paw",     "Вылизывает лапку" },
    { "洗脸",       "Washes its face",   "Умывается" },
    { "挠耳朵",     "Scratches its ear", "Чешет за ухом" },
    { "伸懒腰",     "Stretches",         "Потягивается" },
    { "打哈欠",     "Yawns",             "Зевает" },
    { "摇尾巴",     "Wags its tail",      "Качает хвостом" },
    { "竖耳听",     "Pricks up its ears", "Прислушивается" },
    { "警觉张望",   "Looks alert",       "Настораживается" },
    { "挪爪子",     "Shifts its paws",   "Переставляет лапы" },
};

// The red-dot game closes the fidget show (FidgetShowcase::kLaserChoice); it is no fidget itself.
inline constexpr FidgetName kLaserName{ "追激光点", "Plays with the laser dot", "Играет с лазерной точкой" };

// How often the active paw moves while washing / scratching, in strokes per second.
inline constexpr float kWashRate = 3.0f;
inline constexpr float kScratchRate = 7.0f;

// Where the front paws rest, as offsets from their default spots (left x / y, right x / y).
struct PawSpots {
    float leftX, leftY, rightX, rightY;
};
inline constexpr PawSpots kPawSpots[4] = {
    { 0.0f, 0.0f, 0.0f, 0.0f },      // as drawn by default
    { 7.0f, 1.0f, -7.0f, 1.0f },     // tucked together
    { -7.0f, 1.0f, 7.0f, 1.0f },     // wide apart
    { -2.0f, 9.0f, 3.0f, -2.0f },    // one paw forward
};

class IdleFidgets {
public:
    // First fidget after 5-9 s without input, then the next one 5-11 s after the one before
    // ended, so a pause holds a few fidgets and not a chain of them. Nothing new starts after
    // 34 s, when the yawn takes over.
    static constexpr float kFirstMin = 5.0f;
    static constexpr float kFirstMax = 9.0f;
    static constexpr float kGapMin = 5.0f;
    static constexpr float kGapMax = 11.0f;
    static constexpr float kLastStart = 34.0f;
    // A fidget chosen at random is never one of the last kNoRepeat played (as long as the skin
    // has others), so that the order of the fidgets does not repeat itself and cannot be learnt.
    static constexpr int kNoRepeat = 3;

    // idleSec: seconds since the last input. allowed: false while the cat is typing, being
    // petted, dragged, hunting, angry, dizzy, listening to music or already drowsy.
    // allowGroom: false for skins whose paws are drawn by a separate rig; such skins never
    // get the fidgets that move a paw (Groom, Wash, EarScratch, Stretch, PawShift).
    // Returns true while a fidget is running.
    bool step(float dt, float idleSec, bool allowed, bool allowGroom, Rng& rng) {
        // One asked for with play() does not wait for the user to go quiet: the click that asked
        // for it counts as input, and the fidget would be over at once.
        const float idle = forced_ ? 100.0f : idleSec;
        if (kind_ != FidgetKind::None) {
            if (!allowed || idle < 3.0f) {
                // Interrupted: fade out at once and let a later idle period start fresh.
                interrupted_ = true;
                weight_ = std::max(0.0f, weight_ - dt * 10.0f);
                if (weight_ <= 0.0f) reset();
            } else {
                time_ += dt;
                runPhase();
                if (time_ >= duration_) {
                    // Over: the next fidget of this idle period comes after a pause.
                    nextStart_ = idleSec + rng.range(kGapMin, kGapMax);
                    reset();
                }
            }
        } else if (idleSec < 3.0f) {
            nextStart_ = rng.range(kFirstMin, kFirstMax);
        } else if (allowed && idleSec >= nextStart_ && idleSec <= kLastStart) {
            begin(rng, allowGroom, -1);
        }
        return kind_ != FidgetKind::None;
    }

    // Plays one fidget by its choice index, starting at once rather than on the idle schedule.
    // Returns false and plays nothing for a fidget that moves a paw when allowGroom is false.
    bool play(Rng& rng, bool allowGroom, int choice) {
        if (choice < 0 || choice >= kFidgetChoiceCount || (!allowGroom && fidgetNeedsPaw(choice))) return false;
        begin(rng, allowGroom, choice);
        return true;
    }

    // True while the running fidget was asked for with play().
    bool forced() const { return forced_; }

    // Ends a fidget asked for with play() the way typing would: over the next steps of step() it
    // fades out instead of running to its end.
    void yield() { forced_ = false; }

    // True after the last fidget was interrupted (by typing, petting, the cat growing drowsy...)
    // rather than running to its end. It stays so until the next fidget starts, so the caller can
    // tell the two apart after a forced fidget is over.
    bool interrupted() const { return interrupted_; }

    FidgetKind kind() const { return kind_; }

    float weight = 0.0f;      // 0..1 strength of the running fidget
    float gazeX = 0.0f;       // scripted look target in the head yaw / pitch range
    float gazeY = 0.0f;
    float gazeBlend = 0.0f;   // how much of the scripted target replaces the cursor look
    float nod = 0.0f;         // added to the head pitch
    float earImpulse = 0.0f;  // add to the ear spring velocity this frame
    float tailCurl = 0.0f;    // -1..1 slow tail curl
    bool pawRaised = false;  // Groom: the left paw goes up to the chin
    // Wash / EarScratch / Stretch / PawShift: paws leave their resting spots for a spot given
    // by pawX / pawY: in canvas pixels from the head centre while pawOverFace is set, otherwise
    // from the seat, with x mirrored for the left and the right paw.
    float pawLift = 0.0f;     // 0..1 blend between the resting spot and that spot
    float pawSide = -1.0f;    // which paw: -1 = left, 1 = right, 0 = both (the wash alternates)
    float pawX = 0.0f;
    float pawY = 0.0f;
    bool pawOverFace = false; // the paw is up at the head: draw the foreleg in front of the face
    float eyeClose = 0.0f;    // 0..1 eyes shut while washing
    float headRoll = 0.0f;    // -1..1 added to the head tilt
    float earFold = 0.0f;     // 0..1 ears fold back a little while the cat is scratched
    // Stretch, Yawn, TailWag, Listen and AlertLook.
    float stretch = 0.0f;     // 0..1 front paws forward and back arched
    float yawn = 0.0f;        // 0..1 mouth wide open
    float tailWag = 0.0f;     // 0..1 extra slow sway of the tail
    float earTurn = 0.0f;     // -1..1 both ears swivel toward one side
    // PawShift: where the front paws rest as offsets from their default spots. The arrangement
    // stays after the fidget ends, until the cat shifts them again.
    float pawShiftX[2] = { 0.0f, 0.0f };   // [0] = left paw, [1] = right paw
    float pawShiftY[2] = { 0.0f, 0.0f };

private:
    // Any of the skin's fidgets, drawn evenly, except the last kNoRepeat played.
    int pickRandom(Rng& rng, bool allowGroom) {
        const int count = allowGroom ? kFidgetChoiceCount : kNoPawChoiceCount;
        int candidates[kFidgetChoiceCount];
        int n = 0;
        for (int i = 0; i < count; ++i) {
            const int choice = allowGroom ? i : int(kNoPawChoices[i]);
            if (!playedRecently(choice)) candidates[n++] = choice;
        }
        if (n == 0) return allowGroom ? rng.below(kFidgetChoiceCount) : int(kNoPawChoices[rng.below(kNoPawChoiceCount)]);
        return candidates[rng.below(n)];
    }

    bool playedRecently(int choice) const {
        for (int c : recent_) if (c == choice) return true;
        return false;
    }

    void rememberChoice(int choice) {
        for (int i = kNoRepeat - 1; i > 0; --i) recent_[i] = recent_[i - 1];
        recent_[0] = choice;
    }

    static float smooth(float t) {
        const float u = std::clamp(t, 0.0f, 1.0f);
        return u * u * (3.0f - 2.0f * u);
    }

    void reset() {
        kind_ = FidgetKind::None;
        forced_ = false;
        weight_ = 0.0f; weight = 0.0f;
        gazeX = 0.0f; gazeY = 0.0f; gazeBlend = 0.0f; nod = 0.0f;
        earImpulse = 0.0f; tailCurl = 0.0f; pawRaised = false;
        pawLift = 0.0f; pawSide = -1.0f; pawX = 0.0f; pawY = 0.0f; pawOverFace = false;
        eyeClose = 0.0f; headRoll = 0.0f; earFold = 0.0f;
        stretch = 0.0f; yawn = 0.0f; tailWag = 0.0f; earTurn = 0.0f;
    }

    void begin(Rng& rng, bool allowGroom, int choice) {
        // A negative choice picks one at random, as the idle schedule does.
        forced_ = choice >= 0;
        interrupted_ = false;
        if (choice < 0) choice = pickRandom(rng, allowGroom);
        rememberChoice(choice);
        kind_ = static_cast<FidgetKind>(choice + 1);
        time_ = 0.0f;
        stepsDone_ = 0;
        side_ = rng.unit() < 0.5f ? -1.0f : 1.0f;
        fadeInTime_ = 0.30f;
        fadeOutTime_ = 0.40f;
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
                duration_ = rng.range(1.3f, 1.8f);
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
            case FidgetKind::Stretch:
                duration_ = rng.range(2.8f, 3.6f);
                break;
            case FidgetKind::Yawn:
                duration_ = rng.range(2.4f, 2.9f);
                fadeInTime_ = 0.55f;
                fadeOutTime_ = 0.85f;
                break;
            case FidgetKind::TailWag:
                duration_ = rng.range(3.0f, 4.2f);
                fadeInTime_ = 0.60f;
                fadeOutTime_ = 0.70f;
                break;
            case FidgetKind::Listen:
                duration_ = rng.range(2.4f, 3.2f);
                fadeInTime_ = 0.20f;
                break;
            case FidgetKind::AlertLook:
                duration_ = rng.range(1.9f, 2.5f);
                waypoints_ = 2 + rng.below(2);   // with 3 the cat also checks the other side
                fadeInTime_ = 0.08f;
                stepsDone_ = -1;                 // the ears perk on the first frame of the snap
                break;
            case FidgetKind::PawShift: {
                duration_ = 1.9f;
                int spot = rng.below(4);
                if (spot == spot_) spot = (spot + 1) % 4;   // always a new arrangement
                spot_ = spot;
                break;
            }
            default:
                duration_ = 1.0f;
                break;
        }
        runPhase();   // the outputs are valid from the very first frame
    }

    void runPhase() {
        const float fadeIn = std::min(time_ / fadeInTime_, 1.0f);
        const float fadeOut = std::min((duration_ - time_) / fadeOutTime_, 1.0f);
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
            case FidgetKind::Sniff: {
                // Sniffing: the head dips toward what it smells and jerks up with each breath,
                // about six a second, the eyes look down and the ears quiver along. The head has to
                // move by several pixels: on Windows and Linux a pitch of 1.0 is barely 5 px at the
                // nose, so the old twitch of 0.11 was invisible.
                const float breaths = time_ * 6.4f;
                nod = (0.20f + 0.20f * std::sin(breaths * 6.2831853f)) * weight_;
                gazeX = std::sin(breaths * 6.2831853f) * 0.10f;   // the nose swings a hair from side to side
                gazeY = 0.30f;
                gazeBlend = weight_;
                const int breath = int(breaths);
                if (breath != stepsDone_) {
                    stepsDone_ = breath;
                    earImpulse = (breath % 2 == 0 ? 1.0f : -1.0f) * 2.5f * weight_;
                }
                break;
            }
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
            case FidgetKind::Stretch:
                // Both paws slide forward and apart onto the keyboard while the back arches
                // and the head dips between the shoulders.
                pawSide = 0.0f;
                pawLift = weight_;
                pawX = 34.0f;
                pawY = 36.0f;
                stretch = weight_;
                eyeClose = 0.55f * weight_;
                gazeX = 0.0f;
                gazeY = 0.60f;
                gazeBlend = weight_;
                earFold = 0.20f * weight_;
                break;
            case FidgetKind::Yawn:
                // A slow, wide yawn: the mouth opens, the eyes close, the ears go back and the
                // head lifts a little.
                yawn = smooth(std::min(time_ / 0.70f, 1.0f)) * smooth(std::min((duration_ - time_) / 0.90f, 1.0f));
                eyeClose = 0.90f * weight_;
                earFold = 0.30f * weight_;
                gazeX = side_ * 0.10f;
                gazeY = -0.45f;
                gazeBlend = weight_;
                break;
            case FidgetKind::TailWag:
                // The tail sways slowly from side to side.
                tailWag = weight_;
                break;
            case FidgetKind::Listen: {
                // The ears swivel toward one side, then the other, following a sound.
                const float sweep = std::sin(time_ * 3.4f);
                earTurn = sweep * weight_;
                gazeX = sweep * 0.35f;
                gazeY = -0.40f;
                gazeBlend = weight_ * 0.80f;
                headRoll = sweep * 0.08f * weight_;
                const int quarter = int(time_ * 3.4f / 1.5707963f);
                if (quarter != stepsDone_) {
                    stepsDone_ = quarter;
                    earImpulse = (quarter % 2 == 0 ? 1.0f : -1.0f) * 5.0f * weight_;
                }
                break;
            }
            case FidgetKind::AlertLook: {
                // Something made a noise: the ears and the head snap toward it, hold, and with
                // three waypoints turn to the other side before relaxing.
                const int look = (waypoints_ == 3 && time_ >= 0.85f) ? 1 : 0;
                const float to = (look == 0) ? side_ : -side_;
                gazeX = to * (look == 0 ? 0.92f : 0.70f);
                gazeY = -0.12f;
                gazeBlend = weight_;
                earFold = -0.18f * weight_;   // ears pricked up
                earTurn = to * 0.85f * weight_;
                headRoll = to * 0.20f * weight_;
                if (look != stepsDone_) {
                    stepsDone_ = look;
                    earImpulse = 9.0f;   // the ears perk up
                }
                break;
            }
            case FidgetKind::PawShift: {
                // One paw at a time lifts a little and settles on a new spot; set down there,
                // it keeps that spot as its resting place.
                const PawSpots spot = kPawSpots[spot_];
                pawLift = 0.0f;
                pawX = 0.0f;
                pawY = 0.0f;
                pawSide = -1.0f;
                for (int paw = 0; paw < 2; ++paw) {
                    const float u = (time_ - (0.10f + 0.70f * float(paw))) / 0.55f;
                    const float x = (paw == 0) ? spot.leftX : spot.rightX;
                    const float y = (paw == 0) ? spot.leftY : spot.rightY;
                    if (u >= 1.0f) {
                        const int done = 1 << paw;
                        if (!(stepsDone_ & done)) {
                            stepsDone_ |= done;
                            pawShiftX[paw] = x;
                            pawShiftY[paw] = y;
                        }
                    } else if (u > 0.0f) {
                        pawSide = (paw == 0) ? -1.0f : 1.0f;
                        pawLift = smooth(u);
                        // The default resting spots are 20 px either side of the seat, 9 px below it.
                        pawX = 20.0f + pawSide * x;
                        pawY = 9.0f + y - std::sin(u * 3.1415927f) * 6.0f;
                    }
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
    int recent_[kNoRepeat] = {-1, -1, -1};   // the choices of the last fidgets played, newest first
    float side_ = 1.0f;
    float pendingYaw_ = 0.0f;
    float pendingPitch_ = 0.0f;
    float stepDuration_ = 1.0f;
    int stepsDone_ = -1;
    int waypoints_ = 2;
    float fadeInTime_ = 0.30f;
    float fadeOutTime_ = 0.40f;
    int spot_ = 0;   // PawShift: the arrangement the paws rest in (index into kPawSpots)
    bool forced_ = false;   // the running fidget was asked for with play()
    bool interrupted_ = false;
};

// ---------------------------------------------------------------- Fidget showcase

// Plays the fidgets on request, for a "show me" control in the settings: every kind in turn, or one.
class FidgetShowcase {
public:
    static constexpr int kAll = -1;   // start() with this plays every fidget there is, in order
    // The red-dot game, the one item of a show that is not a fidget. It comes last in a whole show
    // and needs the platform: step() only says it is due, and the platform starts the game and
    // reports back through laserStarted().
    static constexpr int kLaserChoice = kFidgetChoiceCount;
    static constexpr int kShowItems = kFidgetChoiceCount + 1;

    // choice: a fidget's choice index, kLaserChoice, or kAll. A fidget asked for earlier fades out at
    // once (see IdleFidgets::yield()) instead of running to its end, and the new show begins right
    // after it. The first item starts on the next frame on which the cat can fidget at all (step()
    // below), so it also works while the cat is dozing off.
    void start(IdleFidgets& fidgets, int choice) {
        fidgets.yield();
        which_ = choice;
        index_ = 0;
        started_ = false;
        current_ = -1;
        laserDue_ = false;
        running_ = true;
    }

    // True if choice names something a show can play (a fidget there is, the laser dot, or kAll).
    static bool isValid(int choice, bool allowGroom) {
        return choice == kAll || (choice >= 0 && choice < (allowGroom ? kFidgetChoiceCount : kNoPawChoiceCount))
            || choice == kLaserChoice;
    }

    // Call every frame, after IdleFidgets::step(). allowed: the cat could fidget now (not typing,
    // asleep, being petted...). allowGroom as for IdleFidgets::step(). laserActive: a red-dot game
    // is running, whichever way it began.
    void step(IdleFidgets& fidgets, bool allowed, bool allowGroom, Rng& rng, bool laserActive = false) {
        if (!running_) return;
        allowGroom_ = allowGroom;
        // The item asked for is still playing. A game counts as playing even though the cat cannot
        // fidget meanwhile.
        if (fidgets.forced() || laserActive) return;
        // The previous fidget did not run to its end (typing, petting, the cat growing drowsy), or
        // the cat cannot fidget now: the show is over rather than resuming some time later.
        if (started_ && (!allowed || fidgets.interrupted())) { running_ = false; return; }
        if (!allowed) return;                                   // wait for a moment the cat can fidget
        const int choice = which_ == kAll ? nth(index_, allowGroom) : which_;
        if (choice == kLaserChoice) { laserDue_ = true; return; }
        if (!fidgets.play(rng, allowGroom, choice)) { running_ = false; return; }
        itemStarted(choice);
    }

    // True on the frames the show is waiting for the platform to start the red-dot game. The
    // platform answers with laserStarted().
    bool laserDue() const { return laserDue_; }
    void laserStarted(bool started) {
        laserDue_ = false;
        if (!started) { running_ = false; return; }
        itemStarted(kLaserChoice);
    }

    // True from start() until the last fidget has started (or the show was given up).
    bool running() const { return running_; }
    // The item being played, by choice index (kLaserChoice for the game); -1 until the first one starts.
    int current() const { return current_; }
    // How many items of the show have started, and how many it has (1 and 1 for a single item;
    // for the whole show, as many as the skin's fidgets plus the game, once the first has started).
    int position() const { return index_; }
    int total() const { return which_ == kAll ? count(allowGroom_) : 1; }

    // The items of a whole show, in order: the skin's fidgets, then the game.
    static int count(bool allowGroom) { return fidgetCount(allowGroom) + 1; }
    static int nth(int index, bool allowGroom) {
        return index < fidgetCount(allowGroom) ? (allowGroom ? index : int(kNoPawChoices[index])) : kLaserChoice;
    }
    // The name of a show item.
    static const FidgetName& name(int choice) {
        return choice == kLaserChoice ? kLaserName : kFidgetNames[choice];
    }

private:
    static int fidgetCount(bool allowGroom) { return allowGroom ? kFidgetChoiceCount : kNoPawChoiceCount; }
    void itemStarted(int choice) {
        started_ = true;
        current_ = choice;
        ++index_;
        // The show runs until the last item has started; it plays on by itself.
        if (which_ != kAll || index_ >= count(allowGroom_)) running_ = false;
    }

    int which_ = kAll;
    int index_ = 0;
    int current_ = -1;
    bool allowGroom_ = true;
    bool started_ = false;
    bool laserDue_ = false;
    bool running_ = false;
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

    // A game asked for lasts kDuration; one the cat starts while waiting is shorter (see IdleLaserPlay).
    void start(Rng& rng, float duration = kDuration) {
        active_ = true;
        finished = false;
        duration_ = std::max(1.0f, duration);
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
            if (elapsed_ >= duration_) {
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
    float duration_ = kDuration;
    float phaseTime_ = 0.0f;
    float moveDuration_ = 1.0f;
    float pauseDuration_ = 1.0f;
    float fromX_ = 0.0f, fromY_ = 0.0f;
    float toX_ = 0.0f, toY_ = 0.0f;
};

// ---------------------------------------------------------------- Pointer prey

// The cat hunts the pointer with a front paw when the pointer lingers by its front paws: the paw
// lifts, follows the pointer and comes down on it whenever it pauses. After three strikes at the
// same motionless spot the cat gives up until the pointer moves on or leaves and comes back.
// The platform calls step() every frame with `isNear` (the pointer is by the front paws, see
// nearPaws()), the pointer's place in the 360 x 320 logical canvas as the cat sees it (before any
// flip or rotation of its window) and `allowed` (the cat is awake and free: not typing, dragged,
// dizzy, lying or being petted).
class CursorPrey {
public:
    // By the front paws: the hanging front legs and the keyboard right in front of them. The
    // sitting cat's front paws rest at (164, 235) and (204, 235).
    static constexpr float kLeft = 126.0f, kRight = 242.0f, kTop = 192.0f, kBottom = 286.0f;

    static bool nearPaws(float x, float y) { return x >= kLeft && x <= kRight && y >= kTop && y <= kBottom; }

    // Returns true for one frame, when a strike starts.
    bool step(float dt, bool isNear, float x, float y, bool allowed, Rng& rng) {
        struck = false;
        windup = 0.0f;
        if (!allowed) {
            stop();
            nearTime_ = awayTime_ = 0.0f;
            return false;
        }
        if (!isNear) {
            nearTime_ = 0.0f;
            awayTime_ += dt;
            if (awayTime_ >= kEndDelay) {
                if (active_) stop();
                bored_ = false;   // leaving and coming back makes the pointer interesting again
            }
        } else {
            awayTime_ = 0.0f;
            if (bored_ && std::hypot(x - spotX_, y - spotY_) >= kMoveAgain) bored_ = false;
            if (!active_) {
                nearTime_ = bored_ ? 0.0f : nearTime_ + dt;   // a pointer given up on must move first
                if (!bored_ && rest_ <= 0.0f && nearTime_ >= kStartDelay) {
                    active_ = true;
                    elapsed_ = still_ = strikes_ = 0.0f;
                    cooldown_ = 0.3f;
                    phase_ = Phase::Track;
                    lastX_ = spotX_ = x;
                    lastY_ = spotY_ = y;
                }
            }
        }
        if (rest_ > 0.0f) rest_ -= dt;
        if (!active_) return false;

        elapsed_ += dt;
        px = x;
        py = y;
        left = x <= 184.0f;   // the paw on the pointer's side reaches out

        const float moved = std::hypot(x - lastX_, y - lastY_);
        lastX_ = x;
        lastY_ = y;
        // A pointer far from the last strike is a new place to hunt at.
        if (std::hypot(x - spotX_, y - spotY_) >= kMoveAgain) strikes_ = 0;
        still_ = moved > kAlive ? 0.0f : still_ + dt;

        cooldown_ = std::max(0.0f, cooldown_ - dt);
        phaseTime_ += dt;
        if (phase_ == Phase::Windup) {
            // Gathering itself above the pointer; a pointer that gets away cancels the strike.
            if (std::hypot(x - aimX_, y - aimY_) > kEscapes) {
                phase_ = Phase::Track;
            } else {
                windup = std::clamp(phaseTime_ / kWindup, 0.0f, 1.0f);
                if (phaseTime_ >= kWindup) {
                    phase_ = Phase::Strike;
                    phaseTime_ = 0.0f;
                    struck = true;
                    spotX_ = x;
                    spotY_ = y;
                    strikes_ += 1.0f;
                }
            }
        } else if (phase_ == Phase::Strike) {
            if (phaseTime_ >= kStrike) {
                phase_ = Phase::Track;
                phaseTime_ = 0.0f;
                cooldown_ = rng.range(kCooldownMin, kCooldownMax);
                // Three strikes at a motionless pointer: it is not prey any more.
                if (strikes_ >= float(kMaxStrikes)) {
                    bored_ = true;
                    stop();
                    return false;
                }
            }
        } else if (still_ >= kPause && cooldown_ <= 0.0f) {
            phase_ = Phase::Windup;
            phaseTime_ = 0.0f;
            aimX_ = x;
            aimY_ = y;
        }
        if (elapsed_ >= kMaxDuration) {
            stop();
            rest_ = kRest;
            return false;
        }

        // Where the paw goes: held above the pointer, a little higher while it gathers itself, and
        // onto the pointer for the strike, always within reach of that arm.
        float lift = kLift + windup * 8.0f;
        if (phase_ == Phase::Strike) lift = 2.0f;
        pawX = left ? std::clamp(x, 164.0f - 92.0f, 164.0f + 40.0f) : std::clamp(x, 204.0f - 40.0f, 204.0f + 92.0f);
        pawY = std::clamp(y - lift, kTop - 26.0f, kBottom - 6.0f);
        striking = phase_ == Phase::Strike;
        return struck;
    }

    bool active() const { return active_; }

    void stop() {
        active_ = false;
        phase_ = Phase::Track;
        phaseTime_ = 0.0f;
        windup = 0.0f;
        striking = false;
    }

    // The pointer must stay by the paws this long before the cat notices it ...
    static constexpr float kStartDelay = 0.40f;
    // ... and be away this long before the cat gives up on it.
    static constexpr float kEndDelay = 0.30f;
    // The pointer must be still this long before the cat gathers itself ...
    static constexpr float kPause = 0.50f;
    // ... for this long, and the strike itself lasts ...
    static constexpr float kWindup = 0.35f;
    static constexpr float kStrike = 0.28f;
    // Between two strikes at a pointer that keeps pausing nearby.
    static constexpr float kCooldownMin = 0.55f;
    static constexpr float kCooldownMax = 0.95f;
    // A pointer moving less than this per frame counts as still.
    static constexpr float kAlive = 1.5f;
    // A pointer that moves this far during the wind-up escapes.
    static constexpr float kEscapes = 6.0f;
    // After this many strikes at one spot the cat gives up ...
    static constexpr int kMaxStrikes = 3;
    // ... until the pointer moves this far, or leaves and comes back.
    static constexpr float kMoveAgain = 14.0f;
    // However much the pointer moves, the cat plays this long at most ...
    static constexpr float kMaxDuration = 18.0f;
    // ... then rests this long before it will hunt again.
    static constexpr float kRest = 5.0f;
    // How high the paw is held above the pointer.
    static constexpr float kLift = 30.0f;

    float px = 0.0f, py = 0.0f;         // the pointer, canvas units
    float pawX = 0.0f, pawY = 0.0f;     // where the hunting paw goes, canvas units
    float windup = 0.0f;                // 0..1, rises during the gathering before a strike
    bool left = true;                   // the left paw hunts
    bool striking = false;              // the paw is coming down on the pointer
    bool struck = false;                // true on the frame a strike starts

private:
    enum class Phase { Track, Windup, Strike };

    bool active_ = false;
    bool bored_ = false;                 // gave up at (spotX_, spotY_)
    Phase phase_ = Phase::Track;
    float nearTime_ = 0.0f, awayTime_ = 0.0f;
    float elapsed_ = 0.0f, still_ = 0.0f, phaseTime_ = 0.0f, cooldown_ = 0.0f, rest_ = 0.0f;
    float strikes_ = 0.0f;
    float lastX_ = 0.0f, lastY_ = 0.0f;
    float aimX_ = 0.0f, aimY_ = 0.0f;
    float spotX_ = 0.0f, spotY_ = 0.0f;
};

// ---------------------------------------------------------------- Red-dot game while waiting

// The cat starting a game with the red dot on its own, the way it starts a fidget: in some of the
// longer pauses, once per pause. It waits longer than a fidget does, so the small moves come first,
// and it stops asking once the cat is drowsy (the platform passes the same `allowed` as for the
// fidgets), so a cat settling down for a nap never starts a game.
class IdleLaserPlay {
public:
    // A game the cat starts itself is shorter than one asked for: long enough to stalk and
    // pounce several times, short enough to stay a small move among the others.
    static constexpr float kDuration = 14.0f;
    static constexpr float kEarliest = 13.0f;   // idle seconds of the earliest start
    static constexpr float kLatest = 24.0f;
    static constexpr int kPercent = 35;         // the share of pauses with a game, in a hundred

    // Call every frame. Returns true on the frame a game should start. idleSec: seconds since the
    // last input. allowed: the cat could fidget now, and no game is running.
    bool step(float idleSec, bool allowed, Rng& rng) {
        if (idleSec < 1.0f) { armed_ = false; return false; }   // fresh input: the next pause decides anew
        if (!armed_) {
            armed_ = true;
            planned_ = rng.below(100) < kPercent;
            due_ = rng.range(kEarliest, kLatest);
        }
        if (!planned_ || idleSec < due_) return false;
        planned_ = false;                                      // one game per pause, at most
        return allowed;
    }

private:
    bool armed_ = false;
    bool planned_ = false;
    float due_ = 0.0f;
};

}  // namespace companion
