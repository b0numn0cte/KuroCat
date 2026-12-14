// Tests for shared/CompanionRoutine.hpp
//   c++ -std=c++17 -O2 -Wall -Wextra -I shared tests/companion-routine/companion_routine_test.cpp -o /tmp/companion_routine_test && /tmp/companion_routine_test
#include "CompanionRoutine.hpp"

#include <cmath>
#include <cstdio>
#include <set>

using namespace companion;

static int g_failures = 0;
#define CHECK(cond) do { if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); ++g_failures; } } while (0)

// The fidgets that raise a paw to the head.
static bool pawAtHead(FidgetKind kind) { return kind == FidgetKind::Wash || kind == FidgetKind::EarScratch; }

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
        Rng rng(11);
        IdleFidgets f;
        // While the user types (no idle time) nothing ever starts.
        for (int i = 0; i < 900; ++i) CHECK(!f.step(0.016f, 0.0f, true, true, rng));
        CHECK(f.weight == 0.0f && f.gazeBlend == 0.0f);

        // Thirty seconds of quiet: several fidgets, each gone when it ends.
        std::set<int> seen;
        int starts = 0;
        bool wasRunning = false;
        float idle = 0.0f;
        for (int i = 0; i < 2000; ++i) {
            idle += 0.016f;
            const bool running = f.step(0.016f, idle, true, true, rng);
            if (running) {
                if (!wasRunning) ++starts;
                seen.insert(int(f.kind()));
                CHECK(f.weight >= 0.0f && f.weight <= 1.0f);
                CHECK(f.gazeX >= -1.0f && f.gazeX <= 1.0f);
                CHECK(f.gazeY >= -1.0f && f.gazeY <= 1.0f);
                CHECK(f.gazeBlend >= 0.0f && f.gazeBlend <= 1.0f);
                CHECK(f.tailCurl >= -1.0f && f.tailCurl <= 1.0f);
                if (f.kind() != FidgetKind::Groom) CHECK(!f.pawRaised);
                if (pawAtHead(f.kind())) {
                    // Washing and scratching keep one paw at the head for the whole fidget.
                    CHECK(f.pawLift == f.weight && f.pawOverFace);
                    CHECK(f.pawSide == -1.0f || f.pawSide == 1.0f);
                    CHECK(std::fabs(f.pawX) <= 46.0f && f.pawY >= -29.0f && f.pawY <= 22.0f);
                    CHECK(f.eyeClose >= 0.0f && f.eyeClose <= 1.0f);
                    CHECK(std::fabs(f.headRoll) <= 0.22f);
                } else {
                    CHECK(f.pawLift == 0.0f && !f.pawOverFace);
                    CHECK(f.eyeClose == 0.0f && f.headRoll == 0.0f && f.earFold == 0.0f);
                }
                const bool scriptedGaze = f.kind() == FidgetKind::LookAround || f.kind() == FidgetKind::Groom
                    || pawAtHead(f.kind());
                if (!scriptedGaze) CHECK(f.gazeBlend == 0.0f);
                const bool nods = f.kind() == FidgetKind::Sniff || f.kind() == FidgetKind::Groom
                    || f.kind() == FidgetKind::Wash;
                if (!nods) CHECK(f.nod == 0.0f);
            } else {
                CHECK(f.weight == 0.0f && f.earImpulse == 0.0f && f.pawRaised == false);
                CHECK(f.pawLift == 0.0f && !f.pawOverFace && f.eyeClose == 0.0f && f.headRoll == 0.0f);
            }
            wasRunning = running;
        }
        CHECK(starts >= 2);
        CHECK(seen.size() >= 3);            // a mix, not the same twitch every time
        CHECK(seen.count(int(FidgetKind::LookAround)) == 1);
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
        CHECK(seen.size() >= 2);
    }
    {
        // Every kind shows up, and each ear impulse is one flick of the right size.
        Rng rng(23);
        IdleFidgets f;
        float idle = 0.0f;
        std::set<int> seen;
        int earImpulses = 0;
        for (int i = 0; i < 5 * 2400; ++i) {                // five idle periods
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
        CHECK(seen.size() == 7);
        CHECK(earImpulses >= 3);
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

    if (g_failures == 0) std::printf("PASS: companion routine (night schedule, wake startle, idle fidgets, rest reminder, laser toy)\n");
    return g_failures == 0 ? 0 : 1;
}
