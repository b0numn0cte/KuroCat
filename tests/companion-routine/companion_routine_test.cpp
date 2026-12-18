// Tests for shared/CompanionRoutine.hpp
//   c++ -std=c++17 -O2 -Wall -Wextra -I shared tests/companion-routine/companion_routine_test.cpp -o /tmp/companion_routine_test && /tmp/companion_routine_test
#include "CompanionRoutine.hpp"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <set>
#include <vector>

using namespace companion;

static int g_failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_failures; } } while (0)

// The fidgets that raise a paw to the head.
static bool pawAtHead(FidgetKind kind) { return kind == FidgetKind::Wash || kind == FidgetKind::EarScratch; }
// The fidgets that move a front paw without bringing it up to the head.
static bool pawMoves(FidgetKind kind) { return kind == FidgetKind::Stretch || kind == FidgetKind::PawShift; }
// The fidgets that look somewhere scripted instead of at the cursor.
static bool scriptedGaze(FidgetKind kind) {
    return kind == FidgetKind::LookAround || kind == FidgetKind::Groom || pawAtHead(kind)
        || kind == FidgetKind::Stretch || kind == FidgetKind::Yawn || kind == FidgetKind::Listen
        || kind == FidgetKind::AlertLook || kind == FidgetKind::Sniff;
}
// The fidgets that shut the eyes, tilt the head or move the ears.
static bool faceMoves(FidgetKind kind) {
    return pawAtHead(kind) || kind == FidgetKind::Stretch || kind == FidgetKind::Yawn
        || kind == FidgetKind::Listen || kind == FidgetKind::AlertLook;
}

// Which arrangement of kPawSpots the front paws rest in (-1 if none of them).
static int restingSpot(const IdleFidgets& f) {
    const int count = int(sizeof(kPawSpots) / sizeof(kPawSpots[0]));
    for (int i = 0; i < count; ++i) {
        const PawSpots& s = kPawSpots[i];
        if (f.pawShiftX[0] == s.leftX && f.pawShiftY[0] == s.leftY
            && f.pawShiftX[1] == s.rightX && f.pawShiftY[1] == s.rightY) return i;
    }
    return -1;
}

// Runs idle fidgets through several idle periods (the idle clock restarts after 36 s) and
// calls visit() for every frame of the wanted kind. Returns how many fidgets of that kind ran.
template <typename Fn>
static int collectFidget(FidgetKind wanted, uint32_t seed, int periods, Fn visit) {
    Rng rng(seed);
    IdleFidgets f;
    float idle = 0.0f;
    int runs = 0;
    bool wasRunning = false;
    for (int i = 0; i < periods * 2400; ++i) {
        idle += 0.016f;
        if (idle > 36.0f) idle = 0.0f;
        const bool running = f.step(0.016f, idle, true, true, rng);
        if (running && f.kind() == wanted) {
            if (!wasRunning) ++runs;
            visit(f);
        }
        wasRunning = running;
    }
    return runs;
}

int main() {
    // ---- Night schedule
    CHECK(clampNightMode(-3) == 0);
    CHECK(clampNightMode(99) == 5);
    CHECK(!isNightHour(0, 23));           // off stays off
    CHECK(isNightHour(2, 23));            // 22-08
    CHECK(isNightHour(2, 22));
    CHECK(!isNightHour(2, 8));
    CHECK(isNightHour(2, 7));
    CHECK(isNightHour(3, 3));              // 23-09
    CHECK(!isNightHour(3, 9));
    CHECK(isNightHour(4, 0));              // 00-08 does not wrap
    CHECK(isNightHour(4, 7));
    CHECK(!isNightHour(4, 8));
    CHECK(!isNightHour(4, 23));
    CHECK(isNightHour(5, 1));              // 01-10
    CHECK(!isNightHour(5, 10));
    CHECK(!isNightHour(5, 23));
    {
        int start = -1, end = -1;
        nightWindow(1, start, end);
        CHECK(start == 21 && end == 7);
        nightWindow(0, start, end);
        CHECK(start == 21 && end == 7);    // a valid window even when off
    }
    const SleepThresholds day = sleepThresholds(false);
    const SleepThresholds night = sleepThresholds(true);
    CHECK(day.yawnAfter == 42.0f && day.sleepAfter == 45.0f && day.sleepRamp == 35.0f);
    CHECK(night.yawnAfter > 0.0f && night.yawnAfter < day.yawnAfter);
    CHECK(night.sleepAfter > night.yawnAfter && night.sleepAfter < day.sleepAfter);
    CHECK(night.sleepRamp < day.sleepRamp);

    // ---- Wake startle
    {
        WakeStartle w;
        CHECK(!w.onActivity(0.0f));        // an awake cat is not startled
        w.step(0.016f, 1.0f);              // falls asleep
        CHECK(w.onActivity(1.0f));        // first input wakes it with a start
        CHECK(w.amount() == 1.0f);
        CHECK(!w.onActivity(1.0f));        // only once per doze
        w.step(0.375f, 0.6f);
        CHECK(std::fabs(w.amount() - 0.5f) < 1e-4f);
        for (int i = 0; i < 60; ++i) w.step(0.016f, 0.0f);
        CHECK(w.amount() == 0.0f);
        CHECK(!w.onActivity(0.0f));
        w.step(0.016f, 0.40f);             // between 0.30 and 0.50 the startle stays disarmed
        CHECK(!w.onActivity(0.40f));
        w.step(0.016f, 0.9f);              // dozing again
        CHECK(w.onActivity(0.9f));
        CHECK(!w.onActivity(0.2f));        // already awake by the time the input arrives
    }

    // ---- Idle fidgets
    {
        // Every kind can be chosen, and skins without a free paw rig only get fidgets that leave
        // the front paws alone.
        CHECK(kFidgetChoiceCount == int(FidgetKind::PawShift));
        for (int i = 0; i < kNoPawChoiceCount; ++i) {
            const int choice = int(kNoPawChoices[i]);
            CHECK(choice >= 0 && choice < kFidgetChoiceCount);
            const FidgetKind kind = static_cast<FidgetKind>(choice + 1);
            CHECK(!pawMoves(kind) && !pawAtHead(kind) && kind != FidgetKind::Groom);
        }
        for (int choice = 0; choice < kFidgetChoiceCount; ++choice) {
            const FidgetKind kind = static_cast<FidgetKind>(choice + 1);
            bool listed = false;
            for (int i = 0; i < kNoPawChoiceCount; ++i) listed = listed || int(kNoPawChoices[i]) == choice;
            CHECK(listed == !(pawMoves(kind) || pawAtHead(kind) || kind == FidgetKind::Groom));
        }
    }
    {
        Rng rng(11);
        IdleFidgets f;
        // While the user types (no idle time) nothing ever starts.
        for (int i = 0; i < 900; ++i) CHECK(!f.step(0.016f, 0.0f, true, true, rng));
        CHECK(f.weight == 0.0f && f.gazeBlend == 0.0f);

        // Thirty-two seconds of quiet: a few fidgets with pauses between them, each gone when
        // it ends.
        std::set<int> seen;
        int starts = 0;
        bool wasRunning = false;
        float idle = 0.0f;
        float lastRunningIdle = 0.0f;
        for (int i = 0; i < 2000; ++i) {
            idle += 0.016f;
            const bool running = f.step(0.016f, idle, true, true, rng);
            if (running) {
                if (!wasRunning) {
                    if (starts == 0) {
                        CHECK(idle >= IdleFidgets::kFirstMin - 0.02f);     // the first one after 5-9 s
                    } else {
                        // The next one 5-11 s after the one before ended, never right after it.
                        const float gap = idle - lastRunningIdle;
                        CHECK(gap >= IdleFidgets::kGapMin - 0.02f && gap <= IdleFidgets::kGapMax + 0.02f);
                    }
                    ++starts;
                }
                lastRunningIdle = idle;
                seen.insert(int(f.kind()));
                CHECK(f.weight >= 0.0f && f.weight <= 1.0f);
                CHECK(f.gazeX >= -1.0f && f.gazeX <= 1.0f);
                CHECK(f.gazeY >= -1.0f && f.gazeY <= 1.0f);
                CHECK(f.gazeBlend >= 0.0f && f.gazeBlend <= 1.0f);
                CHECK(f.tailCurl >= -1.0f && f.tailCurl <= 1.0f);
                if (f.kind() != FidgetKind::Groom) CHECK(!f.pawRaised);
                CHECK(f.stretch >= 0.0f && f.stretch <= 1.0f && f.yawn >= 0.0f && f.yawn <= 1.0f);
                CHECK(f.tailWag >= 0.0f && f.tailWag <= 1.0f && std::fabs(f.earTurn) <= 1.0f);
                if (pawAtHead(f.kind())) {
                    // Washing and scratching keep one paw at the head for the whole fidget.
                    CHECK(f.pawLift == f.weight && f.pawOverFace);
                    CHECK(f.pawSide == -1.0f || f.pawSide == 1.0f);
                    CHECK(std::fabs(f.pawX) <= 46.0f && f.pawY >= -29.0f && f.pawY <= 22.0f);
                    CHECK(f.eyeClose >= 0.0f && f.eyeClose <= 1.0f);
                    CHECK(std::fabs(f.headRoll) <= 0.22f);
                } else {
                    CHECK(!f.pawOverFace);
                    if (!pawMoves(f.kind())) CHECK(f.pawLift == 0.0f);
                }
                // The eyes, the head tilt and the ears only move for the fidgets that need them.
                if (!faceMoves(f.kind())) CHECK(f.eyeClose == 0.0f && f.headRoll == 0.0f && f.earFold == 0.0f);
                if (!scriptedGaze(f.kind())) CHECK(f.gazeBlend == 0.0f);
                const bool nods = f.kind() == FidgetKind::Sniff || f.kind() == FidgetKind::Groom
                    || f.kind() == FidgetKind::Wash;
                if (!nods) CHECK(f.nod == 0.0f);
                // Each of the newer channels belongs to a single fidget.
                if (f.kind() != FidgetKind::Stretch) CHECK(f.stretch == 0.0f);
                if (f.kind() != FidgetKind::Yawn) CHECK(f.yawn == 0.0f);
                if (f.kind() != FidgetKind::TailWag) CHECK(f.tailWag == 0.0f);
                if (f.kind() != FidgetKind::Listen && f.kind() != FidgetKind::AlertLook) CHECK(f.earTurn == 0.0f);
            } else {
                CHECK(f.weight == 0.0f && f.earImpulse == 0.0f && f.pawRaised == false);
                CHECK(f.pawLift == 0.0f && !f.pawOverFace && f.eyeClose == 0.0f && f.headRoll == 0.0f);
                CHECK(f.stretch == 0.0f && f.yawn == 0.0f && f.tailWag == 0.0f && f.earTurn == 0.0f);
            }
            wasRunning = running;
        }
        CHECK(starts >= 2 && starts <= 5);   // two to five fidgets in 32 s of waiting, with pauses between
        CHECK(seen.size() >= 3);            // a mix, not the same twitch every time
        CHECK(*seen.begin() >= 1 && *seen.rbegin() <= int(FidgetKind::PawShift));   // and only real kinds
        CHECK(idle > 31.0f && idle < companion::IdleFidgets::kLastStart);
    }
    {
        // Input interrupts a running fidget at once.
        Rng rng(5);
        IdleFidgets f;
        float idle = 0.0f;
        bool started = false;
        for (int i = 0; i < 1200 && !started; ++i) {
            idle += 0.016f;
            started = f.step(0.016f, idle, true, true, rng);
        }
        CHECK(started);
        for (int i = 0; i < 40; ++i) CHECK(!f.step(0.016f, 0.0f, true, true, rng));
        CHECK(f.weight == 0.0f);
        CHECK(f.kind() == FidgetKind::None);
    }
    {
        // A busy state (hunting, petted, ...) also ends it quickly.
        Rng rng(9);
        IdleFidgets f;
        float idle = 0.0f;
        bool started = false;
        for (int i = 0; i < 1200 && !started; ++i) {
            idle += 0.016f;
            started = f.step(0.016f, idle, true, true, rng);
        }
        CHECK(started);
        for (int i = 0; i < 60; ++i) f.step(0.016f, idle + 1.0f, false, true, rng);
        CHECK(f.kind() == FidgetKind::None);
    }
    {
        // Past the last start time the yawn owns the idle period.
        Rng rng(3);
        IdleFidgets f;
        for (int i = 0; i < 600; ++i) CHECK(!f.step(0.016f, 36.0f, true, true, rng));
    }
    {
        // Without a free paw rig the fidgets that raise a paw are never picked.
        Rng rng(17);
        IdleFidgets f;
        float idle = 0.0f;
        std::set<int> seen;
        for (int i = 0; i < 3000; ++i) {
            idle += 0.016f;
            if (f.step(0.016f, idle, true, false, rng)) seen.insert(int(f.kind()));
        }
        CHECK(seen.count(int(FidgetKind::Groom)) == 0);
        CHECK(seen.count(int(FidgetKind::Wash)) == 0);
        CHECK(seen.count(int(FidgetKind::EarScratch)) == 0);
        CHECK(seen.count(int(FidgetKind::Stretch)) == 0);
        CHECK(seen.count(int(FidgetKind::PawShift)) == 0);
        CHECK(seen.size() >= 2);
    }
    {
        // Every kind shows up, and each ear impulse is one flick of the right size.
        Rng rng(23);
        IdleFidgets f;
        float idle = 0.0f;
        std::set<int> seen;
        int earImpulses = 0;
        for (int i = 0; i < 60 * 2400; ++i) {               // sixty idle periods: every kind gets its turn
            idle += 0.016f;
            if (idle > 36.0f) idle = 0.0f;
            if (f.step(0.016f, idle, true, true, rng)) {
                seen.insert(int(f.kind()));
                if (f.earImpulse != 0.0f) {
                    CHECK(std::fabs(f.earImpulse) <= 16.0f);
                    if (f.kind() == FidgetKind::EarFlicks) CHECK(std::fabs(f.earImpulse) == 8.0f);
                    ++earImpulses;
                }
            }
        }
        CHECK(seen.size() == 13);
        CHECK(earImpulses >= 3);
    }
    {
        // The fidgets of the idle schedule come at random, and never one of the last three
        // played: no order of fidgets repeats itself, and every kind still comes.
        Rng rng(47);
        IdleFidgets f;
        float idle = 0.0f;
        std::vector<int> played;   // the kinds of one idle period, in the order they started
        std::set<int> seen;
        int leastInAPeriod = 99, mostInAPeriod = 0;
        for (int period = 0; period < 60; ++period) {
            played.clear();
            idle = 0.0f;
            for (int i = 0; i < 2400; ++i) {
                idle += 0.016f;
                if (f.step(0.016f, idle, true, true, rng) && (played.empty() || played.back() != int(f.kind()))) {
                    played.push_back(int(f.kind()));
                }
            }
            leastInAPeriod = std::min(leastInAPeriod, int(played.size()));
            mostInAPeriod = std::max(mostInAPeriod, int(played.size()));
            for (size_t i = 0; i < played.size(); ++i) {
                seen.insert(played[i]);
                for (int back = 1; back <= IdleFidgets::kNoRepeat && back <= int(i); ++back) {
                    CHECK(played[i] != played[i - back]);   // not one of the last three played
                }
            }
        }
        CHECK(leastInAPeriod >= 2 && mostInAPeriod <= 5);   // a few fidgets per pause, with pauses between
        CHECK(seen.size() == 13);                          // and all of them still come
    }
    {
        // Skins whose paws are drawn by a separate rig get the eight fidgets that leave the paws
        // alone: the same rule, with fewer to choose from.
        Rng rng(48);
        IdleFidgets f;
        float idle = 0.0f;
        std::vector<int> played;
        std::set<int> seen;
        for (int period = 0; period < 60; ++period) {
            played.clear();
            idle = 0.0f;
            for (int i = 0; i < 2400; ++i) {
                idle += 0.016f;
                if (f.step(0.016f, idle, true, false, rng) && (played.empty() || played.back() != int(f.kind()))) {
                    played.push_back(int(f.kind()));
                }
            }
            for (size_t i = 0; i < played.size(); ++i) {
                seen.insert(played[i]);
                for (int back = 1; back <= IdleFidgets::kNoRepeat && back <= int(i); ++back) {
                    CHECK(played[i] != played[i - back]);
                }
            }
        }
        CHECK(seen.size() == kNoPawChoiceCount);
        for (int kind : seen) CHECK(!pawMoves(FidgetKind(kind)) && kind != int(FidgetKind::Groom));
    }
    {
        // Washing: the paw sweeps from the cheek up past the eye and both paws take turns.
        float lowest = -99.0f, highest = 99.0f, mostShut = 0.0f;
        int leftFrames = 0, rightFrames = 0, impulses = 0;
        const int runs = collectFidget(FidgetKind::Wash, 31, 40, [&](const IdleFidgets& f) {
            lowest = std::max(lowest, f.pawY);
            highest = std::min(highest, f.pawY);
            mostShut = std::max(mostShut, f.eyeClose);
            (f.pawSide < 0.0f ? leftFrames : rightFrames) += int(f.weight > 0.9f);
            impulses += f.earImpulse != 0.0f;
            CHECK(f.pawRaised == false);
            CHECK(f.earFold == 0.0f);
            CHECK(std::fabs(f.pawX) >= 18.0f && std::fabs(f.pawX) <= 23.0f);   // stays on the cheek
            CHECK(f.eyeClose == f.weight);
            CHECK(std::fabs(f.nod) <= 0.05f);
            CHECK(f.pawSide * f.headRoll >= 0.0f);                             // leans into the paw
            CHECK(f.gazeX * f.pawSide >= 0.0f);                                // and looks its way
        });
        CHECK(runs >= 3);
        CHECK(lowest >= 20.0f && highest <= -3.0f);
        CHECK(mostShut > 0.95f);
        CHECK(leftFrames > 0 && rightFrames > 0);
        CHECK(impulses == 0);
    }
    {
        // Scratching behind the ear: one paw on one side, the ears fluttering along.
        float lowest = 99.0f, highest = -99.0f;
        int impulses = 0;
        float lastSign = 0.0f, side = 0.0f, prevWeight = 1.0f;
        const int runs = collectFidget(FidgetKind::EarScratch, 47, 40, [&](const IdleFidgets& f) {
            if (f.weight < prevWeight) { lastSign = 0.0f; side = 0.0f; }      // a new fidget has begun
            prevWeight = f.weight;
            lowest = std::min(lowest, f.pawY);
            highest = std::max(highest, f.pawY);
            CHECK(f.pawRaised == false);
            CHECK(std::fabs(f.pawX) >= 39.5f && std::fabs(f.pawX) <= 42.5f);   // beside the ear
            CHECK(f.eyeClose <= 0.25f);
            CHECK(f.earFold <= 0.35f);
            if (f.weight > 0.05f) CHECK(f.earFold > 0.0f);
            CHECK(f.nod == 0.0f);
            CHECK(f.pawX * f.pawSide >= 0.0f && f.headRoll * f.pawSide >= 0.0f);
            if (f.earImpulse != 0.0f) {
                const float sign = f.earImpulse > 0.0f ? 1.0f : -1.0f;
                if (lastSign != 0.0f) CHECK(sign == -lastSign);                // alternates every half cycle
                lastSign = sign;
                CHECK(std::fabs(f.earImpulse) <= 16.0f);
                ++impulses;
            }
            if (f.weight > 0.5f) {
                if (side == 0.0f) side = f.pawSide;
                CHECK(f.pawSide == side);                                     // never changes paws mid-scratch
            }
        });
        CHECK(runs >= 3);
        CHECK(lowest <= -17.5f && highest >= -10.5f);
        CHECK(impulses >= 3);
    }
    {
        // The same seed replays the same fidgets.
        Rng a(77), b(77);
        IdleFidgets x, y;
        float idle = 0.0f;
        bool same = true;
        for (int i = 0; i < 4000; ++i) {
            idle += 0.016f;
            if (idle > 36.0f) idle = 0.0f;
            const bool rx = x.step(0.016f, idle, true, true, a);
            const bool ry = y.step(0.016f, idle, true, true, b);
            same = same && rx == ry && x.kind() == y.kind() && x.pawX == y.pawX && x.pawY == y.pawY
                && x.pawSide == y.pawSide && x.eyeClose == y.eyeClose && x.headRoll == y.headRoll;
        }
        CHECK(same);
    }
    {
        // Stretching: both front paws slide forward and apart onto the keyboard, never up at the
        // face; the body stretches and the cat looks down between its paws.
        float widest = 0.0f;
        const int runs = collectFidget(FidgetKind::Stretch, 61, 60, [&](const IdleFidgets& f) {
            CHECK(f.pawSide == 0.0f && f.pawLift == f.weight && !f.pawOverFace && f.pawRaised == false);
            CHECK(f.stretch == f.weight);
            CHECK(f.pawX == 34.0f && f.pawY == 36.0f);               // well in front of the seat
            CHECK(f.eyeClose <= 0.55f && f.earFold <= 0.20f);
            CHECK(f.gazeBlend == f.weight && f.gazeX == 0.0f && f.gazeY > 0.0f);
            CHECK(f.headRoll == 0.0f && f.nod == 0.0f && f.earImpulse == 0.0f);
            widest = std::max(widest, f.stretch);
        });
        CHECK(runs >= 3);
        CHECK(widest > 0.95f);
    }
    {
        // Yawning: the mouth opens slowly and wide, the eyes close and the ears go back a little.
        float widest = 0.0f, mostShut = 0.0f;
        const int runs = collectFidget(FidgetKind::Yawn, 67, 60, [&](const IdleFidgets& f) {
            CHECK(f.yawn <= 1.0f && f.eyeClose == 0.90f * f.weight && f.earFold <= 0.30f);
            CHECK(f.gazeBlend == f.weight && f.gazeY < 0.0f);         // the head lifts a little
            CHECK(f.pawLift == 0.0f && f.headRoll == 0.0f && f.nod == 0.0f && f.earImpulse == 0.0f);
            widest = std::max(widest, f.yawn);
            mostShut = std::max(mostShut, f.eyeClose);
        });
        CHECK(runs >= 3);
        CHECK(widest > 0.95f);
        CHECK(mostShut > 0.80f);
    }
    {
        // Sniffing: the head looks down and jerks with every breath, and the ears quiver along;
        // nothing else moves. The dip has to be large: on Windows and Linux a pitch of 1.0 is
        // barely 5 px at the nose, so the former twitch of 0.11 never showed.
        float lowest = 9.0f, highest = -9.0f, mostDown = 0.0f;
        int impulses = 0, frames = 0;
        const int runs = collectFidget(FidgetKind::Sniff, 67, 60, [&](const IdleFidgets& f) {
            if (f.weight <= 0.0f) return;   // the very first and last frame of a fidget carry no weight yet
            const float nod = f.nod / f.weight;
            CHECK(nod >= 0.0f && nod <= 0.41f);
            CHECK(f.gazeY == 0.30f && f.gazeBlend == f.weight);
            CHECK(f.pawLift == 0.0f && !f.pawOverFace && f.eyeClose == 0.0f && f.headRoll == 0.0f && f.earFold == 0.0f);
            CHECK(f.tailCurl == 0.0f && f.tailWag == 0.0f && f.stretch == 0.0f && f.yawn == 0.0f);
            lowest = std::min(lowest, nod);
            highest = std::max(highest, nod);
            mostDown = std::max(mostDown, f.gazeY * f.gazeBlend);
            if (f.earImpulse != 0.0f) ++impulses;
            ++frames;
        });
        CHECK(runs >= 2);
        CHECK(lowest <= 0.06f);              // back up between breaths...
        CHECK(highest >= 0.34f);            // ...and down at each breath
        CHECK(mostDown >= 0.25f);            // the eyes and the head aim at what is sniffed
        CHECK(impulses >= 4 && impulses <= frames);
    }
    {
        // Tail wagging: a slow, wide sway of the tail and nothing else.
        float widest = 0.0f;
        const int runs = collectFidget(FidgetKind::TailWag, 71, 60, [&](const IdleFidgets& f) {
            CHECK(f.tailWag == f.weight);
            CHECK(f.tailCurl == 0.0f && f.pawLift == 0.0f && f.eyeClose == 0.0f && f.gazeBlend == 0.0f);
            CHECK(f.headRoll == 0.0f && f.nod == 0.0f && f.earImpulse == 0.0f);
            widest = std::max(widest, f.tailWag);
        });
        CHECK(runs >= 3);
        CHECK(widest > 0.95f);
    }
    {
        // Listening: the ears swivel toward one side, then the other, and the head and the eyes
        // follow a little.
        float leftmost = 99.0f, rightmost = -99.0f;
        int impulses = 0;
        const int runs = collectFidget(FidgetKind::Listen, 73, 60, [&](const IdleFidgets& f) {
            CHECK(std::fabs(f.earTurn) <= 1.0f && std::fabs(f.headRoll) <= 0.08f);
            CHECK(f.earTurn * f.headRoll >= 0.0f && f.earTurn * f.gazeX >= 0.0f);   // ears, head and eyes agree
            CHECK(f.gazeBlend <= 0.80f && f.earFold == 0.0f && f.pawLift == 0.0f && f.nod == 0.0f);
            leftmost = std::min(leftmost, f.earTurn);
            rightmost = std::max(rightmost, f.earTurn);
            if (f.earImpulse != 0.0f) {
                CHECK(std::fabs(f.earImpulse) <= 5.0f);
                ++impulses;
            }
        });
        CHECK(runs >= 3);
        CHECK(leftmost < -0.8f && rightmost > 0.8f);                // both sides get a turn
        CHECK(impulses >= 3);
    }
    {
        // A startled look: the ears and the head snap toward one side and hold with the ears
        // pricked; with three waypoints the cat then checks the other side.
        int impulses = 0;
        float strongest = 0.0f;
        const int runs = collectFidget(FidgetKind::AlertLook, 79, 60, [&](const IdleFidgets& f) {
            CHECK(std::fabs(f.gazeX) >= 0.70f && std::fabs(f.gazeX) <= 0.92f);
            CHECK(f.gazeBlend == f.weight);
            CHECK(f.earTurn * f.gazeX >= 0.0f && f.headRoll * f.gazeX >= 0.0f);
            CHECK(std::fabs(f.headRoll) <= 0.20f && std::fabs(f.earTurn) <= 0.85f);
            if (f.weight > 0.0f) CHECK(f.earFold < 0.0f && f.earFold >= -0.18f);   // negative: the ears prick up
            CHECK(f.pawLift == 0.0f && f.eyeClose == 0.0f && f.nod == 0.0f);
            strongest = std::max(strongest, f.gazeBlend);
            if (f.earImpulse != 0.0f) {
                CHECK(f.earImpulse == 9.0f);
                ++impulses;
            }
        });
        CHECK(runs >= 3);
        CHECK(strongest > 0.95f);
        CHECK(impulses >= runs);                                    // the ears perk at every snap
    }
    {
        // Shifting the paws: one paw at a time lifts a little and is set down on a new spot. The
        // arrangement stays after the fidget ends, and the next shift picks a different one.
        Rng rng(83);
        IdleFidgets f;
        CHECK(restingSpot(f) == 0);                                 // a fresh cat's paws rest where they are drawn
        float idle = 0.0f;
        bool wasRunning = false, wasShift = false;
        int shifts = 0, liftFrames = 0;
        float before[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        std::set<int> resting;
        for (int i = 0; i < 90 * 2400; ++i) {
            idle += 0.016f;
            if (idle > 36.0f) idle = 0.0f;
            const bool running = f.step(0.016f, idle, true, true, rng);
            const bool shifting = running && f.kind() == FidgetKind::PawShift;
            if (running && !wasRunning) {                           // a fidget has just begun
                wasShift = shifting;
                before[0] = f.pawShiftX[0]; before[1] = f.pawShiftY[0];
                before[2] = f.pawShiftX[1]; before[3] = f.pawShiftY[1];
            }
            if (shifting) {
                CHECK(!f.pawOverFace && f.eyeClose == 0.0f && f.gazeBlend == 0.0f && f.nod == 0.0f);
                CHECK(f.earImpulse == 0.0f && f.stretch == 0.0f && f.yawn == 0.0f);
                if (f.pawLift > 0.0f) {
                    ++liftFrames;
                    CHECK(f.pawSide == -1.0f || f.pawSide == 1.0f);                            // one paw at a time
                    CHECK(std::fabs(f.pawX) >= 13.0f && std::fabs(f.pawX) <= 27.0f);          // on the keyboard, by the seat
                    CHECK(f.pawY >= 1.0f && f.pawY <= 18.0f);
                }
            }
            if (!running && wasRunning && wasShift) {               // a shift has just ended
                CHECK(restingSpot(f) >= 0);
                CHECK(f.pawShiftX[0] != before[0] || f.pawShiftY[0] != before[1]
                    || f.pawShiftX[1] != before[2] || f.pawShiftY[1] != before[3]);          // always a new arrangement
                resting.insert(restingSpot(f));
                ++shifts;
            }
            wasRunning = running;
        }
        CHECK(shifts >= 8);
        CHECK(resting.size() >= 3);                                 // the paws try every arrangement in turn
        CHECK(liftFrames >= shifts);
    }

    // ---- Fidget showcase (the "show me" control in the settings window)
    {
        using companion::FidgetShowcase;
        // Every fidget in turn, each at once although the user is anything but idle, in the order
        // of the choice list and nothing else; the red-dot game closes the show.
        {
            Rng rng(101);
            IdleFidgets f; FidgetShowcase s;
            s.start(f, FidgetShowcase::kAll);
            CHECK(s.running() && s.total() == FidgetShowcase::kShowItems && FidgetShowcase::count(true) == kFidgetChoiceCount + 1);
            int last = -1;
            int frames = 0;
            bool gameAsked = false;
            for (; frames < 60 * 120 && (s.running() || f.forced()); ++frames) {
                f.step(0.016f, 0.0f, true, true, rng);            // idleSec 0: the user has just clicked
                s.step(f, true, true, rng);
                if (s.laserDue()) {
                    // The platform starts the game and says so; it is no fidget.
                    gameAsked = true;
                    CHECK(!f.forced() && s.position() == kFidgetChoiceCount);
                    s.laserStarted(true);
                }
                if (s.current() != last) {
                    CHECK(s.current() == last + 1);               // in order, none skipped
                    last = s.current();
                    if (last < kFidgetChoiceCount) {
                        CHECK(f.forced());
                        CHECK(f.kind() == static_cast<FidgetKind>(last + 1));
                    }
                    CHECK(s.position() == last + 1);
                }
                CHECK(f.forced() || last == kFidgetChoiceCount);  // no fidget of the idle schedule in between
            }
            CHECK(gameAsked);
            CHECK(last == FidgetShowcase::kLaserChoice);
            CHECK(!s.running() && !f.forced() && !s.laserDue());
            CHECK(!f.interrupted());                               // every fidget ran to its end
        }
        // The game alone. Like a single fidget, the show is over as soon as it has started; the
        // game itself then runs its course on the platform.
        {
            Rng rng(117);
            IdleFidgets f; FidgetShowcase s;
            s.start(f, FidgetShowcase::kLaserChoice);
            f.step(0.016f, 0.0f, true, true, rng);
            s.step(f, true, true, rng);
            CHECK(s.laserDue() && s.running() && !f.forced() && f.kind() == FidgetKind::None);
            s.laserStarted(true);
            CHECK(!s.laserDue() && !s.running() && s.current() == FidgetShowcase::kLaserChoice && s.position() == 1 && s.total() == 1);
            // The platform could not start the game: the show is over and nothing stays due.
            s.start(f, FidgetShowcase::kLaserChoice);
            f.step(0.016f, 0.0f, true, true, rng);
            s.step(f, true, true, rng);
            CHECK(s.laserDue());
            s.laserStarted(false);
            CHECK(!s.running() && !s.laserDue() && s.current() == -1);
            CHECK(FidgetShowcase::isValid(FidgetShowcase::kLaserChoice, false) && FidgetShowcase::isValid(FidgetShowcase::kAll, true));
            CHECK(!FidgetShowcase::isValid(FidgetShowcase::kShowItems, true));
        }
        // One fidget only.
        {
            Rng rng(103);
            IdleFidgets f; FidgetShowcase s;
            s.start(f, int(FidgetKind::EarScratch) - 1);
            for (int i = 0; i < 60 * 20 && (s.running() || f.forced()); ++i) {
                f.step(0.016f, 0.0f, true, true, rng);
                s.step(f, true, true, rng);
                CHECK(f.kind() == FidgetKind::None || f.kind() == FidgetKind::EarScratch);
            }
            CHECK(!s.running() && !f.forced());
            CHECK(s.current() == int(FidgetKind::EarScratch) - 1);
            CHECK(s.position() == 1 && s.total() == 1);
        }
        // Asking again while a fidget plays: it fades out at once and the show starts over from
        // the first fidget.
        {
            Rng rng(113);
            IdleFidgets f; FidgetShowcase s;
            s.start(f, FidgetShowcase::kAll);
            for (int i = 0; i < 60 * 120 && s.position() < 3; ++i) { f.step(0.016f, 0.0f, true, true, rng); s.step(f, true, true, rng); }
            CHECK(s.position() == 3 && f.forced() && s.current() == 2);      // the third fidget is playing
            s.start(f, FidgetShowcase::kAll);
            CHECK(!f.forced());                                   // asked to stop: no longer the asked-for fidget
            int frames = 0;
            for (; frames < 60 && s.position() != 1; ++frames) { f.step(0.016f, 0.0f, true, true, rng); s.step(f, true, true, rng); }
            CHECK(frames < 30);                                    // it is gone in well under half a second...
            CHECK(s.position() == 1 && s.current() == 0 && f.forced());   // ...and the show starts with the first fidget
            CHECK(!f.interrupted());                               // the fade-out of the old fidget is not a reason to stop
        }
        // A skin whose paws have a rig of their own only gets the fidgets that leave the paws alone.
        {
            Rng rng(107);
            IdleFidgets f; FidgetShowcase s;
            s.start(f, FidgetShowcase::kAll);
            int last = -1, n = 0;
            for (int frames = 0; frames < 60 * 120 && (s.running() || f.forced()); ++frames) {
                f.step(0.016f, 0.0f, true, false, rng);
                s.step(f, true, false, rng);
                if (s.laserDue()) {
                    s.laserStarted(true);                        // the game needs no paw of the skin's own
                    ++n;
                    last = s.current();
                } else if (s.current() != last) {
                    ++n;
                    last = s.current();
                    CHECK(!fidgetNeedsPaw(last));
                    CHECK(last == int(kNoPawChoices[n - 1]));
                }
            }
            CHECK(n == kNoPawChoiceCount + 1 && last == FidgetShowcase::kLaserChoice);
            CHECK(s.total() == kNoPawChoiceCount + 1);
            s.start(f, int(FidgetKind::Groom) - 1);                  // a fidget that moves a paw: nothing to show
            f.step(0.016f, 0.0f, true, false, rng);
            s.step(f, true, false, rng);
            CHECK(!s.running() && !f.forced() && f.kind() == FidgetKind::None);
        }
        // While the cat is busy (dozing, being petted) the show waits. Typing in the middle of it
        // ends the show for good: it does not go on when the typing stops.
        {
            Rng rng(109);
            IdleFidgets f; FidgetShowcase s;
            s.start(f, FidgetShowcase::kAll);
            for (int i = 0; i < 120; ++i) { f.step(0.016f, 0.0f, false, true, rng); s.step(f, false, true, rng); }
            CHECK(s.running() && !f.forced() && f.kind() == FidgetKind::None);
            bool started = false;
            for (int i = 0; i < 600 && !started; ++i) { f.step(0.016f, 0.0f, true, true, rng); s.step(f, true, true, rng); started = f.forced(); }
            CHECK(started);
            for (int i = 0; i < 60; ++i) { f.step(0.016f, 0.0f, true, true, rng); s.step(f, true, true, rng); }
            CHECK(f.forced());
            for (int i = 0; i < 120; ++i) { f.step(0.016f, 0.0f, false, true, rng); s.step(f, false, true, rng); }
            CHECK(!s.running() && !f.forced());
            for (int i = 0; i < 600; ++i) { f.step(0.016f, 0.0f, true, true, rng); s.step(f, true, true, rng); }
            CHECK(!f.forced());
        }
        // Every fidget has a name in each language, and the Russian names are all different.
        {
            for (int c = 0; c < kFidgetChoiceCount; ++c) {
                CHECK(kFidgetNames[c].zh && *kFidgetNames[c].zh);
                CHECK(kFidgetNames[c].en && *kFidgetNames[c].en);
                CHECK(kFidgetNames[c].ru && *kFidgetNames[c].ru);
                for (int d = 0; d < c; ++d) CHECK(std::strcmp(kFidgetNames[c].ru, kFidgetNames[d].ru) != 0);
            }
            CHECK(std::strcmp(kFidgetNames[int(FidgetKind::PawShift) - 1].ru, "Переставляет лапы") == 0);
            // The game closes the show and has a name of its own, like every fidget.
            CHECK(kLaserName.zh && *kLaserName.zh && kLaserName.en && *kLaserName.en && kLaserName.ru && *kLaserName.ru);
            CHECK(&FidgetShowcase::name(FidgetShowcase::kLaserChoice) == &kLaserName);
            CHECK(&FidgetShowcase::name(int(FidgetKind::Stretch) - 1) == &kFidgetNames[int(FidgetKind::Stretch) - 1]);
            for (int c = 0; c < kFidgetChoiceCount; ++c) CHECK(std::strcmp(kLaserName.ru, kFidgetNames[c].ru) != 0);
        }
    }

    // ---- The cat's own red-dot game (one per pause at most, in some pauses, never early)
    {
        using companion::IdleLaserPlay;
        Rng rng(31);
        IdleLaserPlay p;
        int games = 0, early = 0, late = 0;
        for (int pause = 0; pause < 300; ++pause) {
            int inPause = 0;
            for (int i = 0; i < 1800; ++i) {                      // one pause of 28.8 s
                const float idle = i * 0.016f;
                if (!p.step(idle, true, rng)) continue;
                ++inPause;
                if (idle < IdleLaserPlay::kEarliest) ++early;
                if (idle > IdleLaserPlay::kLatest + 0.02f) ++late;
            }
            CHECK(inPause <= 1);                                  // one game per pause, at most
            games += inPause;
            for (int i = 0; i < 60; ++i) CHECK(!p.step(0.0f, true, rng));   // the user is back: a new pause decides anew
        }
        CHECK(!early && !late);
        CHECK(games > 60 && games < 150);                         // about a third of the pauses (35 in 100)
        CHECK(IdleLaserPlay::kDuration < companion::LaserToy::kDuration);   // shorter than a game asked for
        // A cat that cannot play when the moment comes (drowsy, the idle-fidgets switch off) does
        // not get the game later in the same pause...
        IdleLaserPlay q;
        Rng rng2(37);
        for (int i = 0; i < 1800; ++i) CHECK(!q.step(i * 0.016f, false, rng2));
        for (int i = 0; i < 600; ++i) CHECK(!q.step(28.0f, true, rng2));
        // ...but the next pauses decide anew: some of them have one.
        bool again = false;
        for (int pause = 0; pause < 40 && !again; ++pause) {
            CHECK(!q.step(0.0f, true, rng2));
            for (int i = 0; i < 1800 && !again; ++i) again = q.step(i * 0.016f, true, rng2);
        }
        CHECK(again);
    }

    // ---- Dream twitches
    {
        // Only while fast asleep, one frame at a time, a few seconds apart.
        Rng rng(29);
        DreamTwitch d;
        for (int i = 0; i < 600; ++i) CHECK(d.step(0.016f, 0.5f, rng) == 0.0f);     // awake
        for (int i = 0; i < 300; ++i) CHECK(d.step(0.016f, 0.69f, rng) == 0.0f);    // drowsy is not asleep
        int twitches = 0, left = 0, right = 0;
        float since = 0.0f, firstAt = -1.0f, shortest = 99.0f;
        for (int i = 0; i < 3000; ++i) {                        // 48 s asleep
            since += 0.016f;
            const float v = d.step(0.016f, 0.95f, rng);
            if (v == 0.0f) continue;
            CHECK(std::fabs(v) >= 0.55f && std::fabs(v) <= 1.0f);
            (v < 0.0f ? left : right) += 1;
            if (twitches == 0) firstAt = since; else shortest = std::min(shortest, since);
            since = 0.0f;
            ++twitches;
        }
        CHECK(firstAt >= 1.55f && firstAt <= 1.70f);            // the first twitch comes shortly after the cat settles
        CHECK(twitches >= 8 && twitches <= 21);                 // then one every 2.2-5.0 s
        CHECK(shortest >= 2.15f);
        CHECK(left > 0 && right > 0);                          // either ear may move
        for (int i = 0; i < 40; ++i) d.step(0.016f, 0.2f, rng); // the cat wakes up...
        since = 0.0f;
        firstAt = -1.0f;
        for (int i = 0; i < 300 && firstAt < 0.0f; ++i) {       // ...and settles again: no twitch at once
            since += 0.016f;
            if (d.step(0.016f, 0.9f, rng) != 0.0f) firstAt = since;
        }
        CHECK(firstAt >= 1.55f && firstAt <= 1.70f);
        Rng a(5), b(5);                                        // the same seed replays the same twitches
        DreamTwitch x, y;
        bool same = true;
        for (int i = 0; i < 2000; ++i) {
            const float s = (i % 400 < 200) ? 0.3f : 0.95f;    // asleep and awake in turn
            same = same && x.step(0.016f, s, a) == y.step(0.016f, s, b);
        }
        CHECK(same);
    }

    // ---- The pointer by the front paws is hunted with a paw
    {
        using companion::CursorPrey;
        // Only the front legs and the keyboard in front of them count.
        CHECK(CursorPrey::nearPaws(164.0f, 235.0f) && CursorPrey::nearPaws(204.0f, 250.0f) && CursorPrey::nearPaws(184.0f, 262.0f));
        CHECK(!CursorPrey::nearPaws(184.0f, 100.0f));      // the head: that is petting
        CHECK(!CursorPrey::nearPaws(78.0f, 258.0f));       // the toy mouse
        CHECK(!CursorPrey::nearPaws(300.0f, 250.0f));
        CHECK(!CursorPrey::nearPaws(184.0f, 180.0f));     // the chest above the legs
        Rng rng(41);
        CursorPrey c;
        // Frames until the cat starts hunting a pointer that has just arrived at (x, y).
        auto startFrames = [&](float x, float y) {
            int n = 0;
            while (n < 600) {
                c.step(0.016f, true, x, y, true, rng);
                if (c.active()) break;
                ++n;
            }
            return n;
        };
        int frames = 0;
        frames = startFrames(150.0f, 240.0f);
        CHECK(frames >= 24 && frames <= 26);                // noticed after 0.40 s, not on the way past
        CHECK(c.active() && c.left && !c.striking);
        CHECK(c.pawX == 150.0f && std::fabs(c.pawY - 210.0f) < 1e-4f);   // the paw is held 30 above the pointer
        int strikes = 0;
        float firstStrike = -1.0f, strikeFrames = 0.0f, highest = 0.0f;
        for (int i = 0; i < 600; ++i) {                    // 9.6 s, the pointer does not move
            const bool before = c.striking;
            c.step(0.016f, true, 150.0f, 240.0f, true, rng);
            if (c.striking) { ++strikeFrames; CHECK(std::fabs(c.pawY - 238.0f) < 1e-4f); }  // onto the pointer
            if (before && !c.striking) break;
            highest = std::max(highest, c.windup);
            if (c.struck) {
                if (++strikes == 1) firstStrike = (frames + i + 1) * 0.016f;
            }
        }
        CHECK(strikes == 1);
        CHECK(firstStrike > 1.20f && firstStrike < 1.30f);   // 0.40 s to notice + 0.50 s still + 0.35 s gathering
        CHECK(highest == 1.0f);
        CHECK(strikeFrames > 16.0f && strikeFrames < 19.0f); // the strike lasts 0.28 s
        strikes = 0;
        for (int i = 0; i < 600; ++i) {
            c.step(0.016f, true, 150.0f, 240.0f, true, rng);
            if (c.struck) ++strikes;
        }
        CHECK(strikes == 2);                                // three strikes at a motionless pointer in all...
        CHECK(!c.active());
        for (int i = 0; i < 600; ++i) CHECK(!c.step(0.016f, true, 150.0f, 240.0f, true, rng));   // ...then it is left alone
        frames = startFrames(150.0f, 254.0f);                // it moved: hunted again
        CHECK(frames >= 24 && frames <= 26);
        for (int i = 0; i < 60; ++i) c.step(0.016f, false, 150.0f, 254.0f, true, rng);
        CHECK(!c.active());                                // went away
        frames = startFrames(150.0f, 240.0f);               // back at the old spot
        CHECK(frames >= 24 && frames <= 26 && c.active());
        c.step(0.016f, true, 150.0f, 240.0f, false, rng);
        CHECK(!c.active());                                // typing comes first
        frames = startFrames(150.0f, 240.0f);               // free again: anew
        CHECK(frames >= 24 && frames <= 26);
        strikes = 0;
        for (int i = 0; i < 375; ++i) {                    // 6 s of a pointer that keeps moving
            const float x = 150.0f + 40.0f * std::sin(i * 0.11f);
            c.step(0.016f, true, x, 250.0f, true, rng);
            if (c.active()) {
                CHECK(std::fabs(c.pawX - x) < 1e-3f && c.pawY == 220.0f);   // the paw follows it
                CHECK(c.left == (x <= 184.0f));                             // with the paw on its side
            }
            if (c.struck) ++strikes;
        }
        CHECK(c.active() && strikes == 0);                 // never still, never struck at
        for (int i = 0; c.active() && i < 1500; ++i) c.step(0.016f, true, 150.0f + 40.0f * std::sin(i * 0.11f), 250.0f, true, rng);
        CHECK(!c.active());                                // 18 s at most, however much it moves
        frames = startFrames(150.0f, 250.0f);
        CHECK(frames >= 308 && frames <= 320);               // then 5 s of rest before it will hunt again
        c.stop();
        c.step(0.016f, true, 40.0f, 300.0f, true, rng);
        for (int i = 0; i < 30; ++i) c.step(0.016f, true, 40.0f, 300.0f, true, rng);
        CHECK(c.active() && c.left && c.pawX == 72.0f && c.pawY == 270.0f);    // no further than the left arm reaches
        c.step(0.016f, true, 300.0f, 170.0f, true, rng);
        CHECK(!c.left && c.pawX == 296.0f && c.pawY == 166.0f);               // nor the right
    }

    // ---- Rest reminder
    {
        RestReminder r;
        for (int i = 0; i < 60000; ++i) CHECK(!r.step(0.1f, true, 0));       // off
        CHECK(r.typingMinutes() == 0.0f);
    }
    {
        RestReminder r;
        int fired = 0;
        double at = -1.0;
        for (int i = 0; i < 36000; ++i) {                                     // one hour
            if (r.step(0.1f, true, 60)) {
                ++fired;
                if (fired == 1) at = i * 0.1 / 60.0;
            }
        }
        CHECK(fired == 1);
        CHECK(std::fabs(at - 60.0) < 0.02);
        CHECK(std::fabs(r.typingMinutes() - 60.0) < 0.02);
        for (int i = 0; i < 12000; ++i) {                                     // twenty more minutes
            if (r.step(0.1f, true, 60)) ++fired;
        }
        CHECK(fired == 2);                                                    // repeats until a break
    }
    {
        RestReminder r;
        for (int i = 0; i < 35990; ++i) CHECK(!r.step(0.1f, true, 60));      // 59.98 min
        // A four-minute pause is not a break: the counter carries on.
        for (int i = 0; i < 2400; ++i) CHECK(!r.step(0.1f, false, 60));
        CHECK(r.typingMinutes() > 59.0f);
        CHECK(!r.step(0.1f, false, 60));
        // Five minutes without typing is a break.
        for (int i = 0; i < 700; ++i) r.step(0.1f, false, 60);
        CHECK(r.typingMinutes() == 0.0f);
        bool fired = false;
        for (int i = 0; i < 3000; ++i) fired = fired || r.step(0.1f, true, 60);  // five fresh minutes
        CHECK(!fired);
    }
    {
        // The same seed replays the same sequence, and time still runs backwards safely.
        RestReminder a, b;
        for (int i = 0; i < 100; ++i) { a.step(0.5f, true, 30); b.step(0.25f, true, 30); b.step(0.25f, true, 30); }
        CHECK(std::fabs(a.typingMinutes() - b.typingMinutes()) < 1e-3f);
    }

    // ---- Laser toy
    {
        Rng rng(42);
        LaserToy toy;
        CHECK(!toy.active());
        CHECK(!toy.step(0.016f, rng));       // stepping an idle toy does nothing
        toy.start(rng);
        CHECK(toy.active());
        int pounces = 0, frames = 0, finishes = 0;
        for (int i = 0; i < 2000; ++i) {
            if (toy.step(0.016f, rng)) ++pounces;
            if (toy.active()) {
                ++frames;
                CHECK(toy.visible);
                CHECK(toy.x >= 50.0f && toy.x <= 320.0f);
                CHECK(toy.y >= 148.0f && toy.y <= 300.0f);
                CHECK(toy.windup >= 0.0f && toy.windup <= 1.0f);
                CHECK(toy.alpha >= 0.0f && toy.alpha <= 1.0f);
            }
            if (toy.finished) {
                ++finishes;
                CHECK(!toy.active());
            }
        }
        CHECK(pounces >= 4 && pounces <= 30); // a handful of strikes in ~32 s of play
        CHECK(std::fabs(frames * 0.016f - LaserToy::kDuration) < 0.2f);
        CHECK(finishes == 1);                  // "finished" is reported exactly once
        CHECK(!toy.visible);
    }
    {
        Rng a(7), b(7);
        LaserToy x, y;
        x.start(a);
        y.start(b);
        bool same = true;
        int strikes = 0;
        for (int i = 0; i < 400; ++i) {
            const bool px = x.step(0.016f, a);
            const bool py = y.step(0.016f, b);
            same = same && px == py && x.x == y.x && x.y == y.y;
            strikes += px ? 1 : 0;
        }
        CHECK(same);                          // deterministic for a seed
        CHECK(strikes >= 1);
    }
    {
        Rng rng(1);
        LaserToy toy;
        toy.start(rng);
        toy.stop();                           // user cancels (menu item, drag)
        CHECK(!toy.active() && !toy.visible && !toy.finished);
        int finishes = 0;
        for (int i = 0; i < 2000; ++i) if (toy.finished) ++finishes;
        CHECK(finishes == 0);
    }

    // ---- Rng
    {
        Rng rng(123);
        for (int i = 0; i < 20000; ++i) {
            const float u = rng.unit();
            CHECK(u >= 0.0f && u < 1.0f);
            const int n = rng.below(5);
            CHECK(n >= 0 && n < 5);
        }
        CHECK(rng.below(0) == 0);
        Rng zero(0);                          // a zero seed is remade instead of sticking at 0
        CHECK(zero.unit() != 0.0f || zero.unit() != 0.0f);
    }

    if (g_failures == 0) std::printf("PASS: companion routine (night schedule, wake startle, idle fidgets, fidget showcase, the cat's own red-dot game, rest reminder, laser toy)\n");
    return g_failures == 0 ? 0 : 1;
}
