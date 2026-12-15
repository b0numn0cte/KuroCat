// player_mute_test.cpp — the master mute of the Windows key-sound player (KeySoundPlayer.hpp).
//
// While muted no key sound and no purr may reach the mixer: the audio worker thread then never
// wakes, so the audio device is never opened and nothing of the cat touches the audio endpoint
// (headphones included). Nothing is played here — the muted player is the point of the test.
//
// Build & run (Windows, MinGW):
//   g++ -std=c++17 -O2 -I shared -I windows/src tests/key-sound/player_mute_test.cpp -o player_mute_test.exe -lwinmm
// Build & run (Windows, MSVC):
//   cl /nologo /std:c++17 /O2 /EHsc /utf-8 /I shared /I windows/src tests/key-sound/player_mute_test.cpp /Fe:player_mute_test.exe winmm.lib
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include "KeySoundPlayer.hpp"

#include <cstdio>

static int failures = 0;
#define CHECK(cond, msg)                                    \
    do {                                                    \
        if (!(cond)) {                                      \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); \
            ++failures;                                     \
        }                                                   \
    } while (0)

int main() {
    KeySoundPlayer p;
    p.configure(1, 80);        // linear switch, loud
    p.configurePurr(2, 80);    // purr always on
    p.setMuted(true);
    CHECK(p.idle(), "muting an idle player must keep it idle");

    // Every way a sound can start while the cat is muted.
    p.keyDown(false); p.keyUp(false);
    p.keyDown(true); p.keyUp(true);
    p.preview();
    p.previewPurr();
    // Fully asleep and petted at the same time is the loudest purr there is.
    p.updatePurrMood(1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f);
    // Changing the sound settings while muted must not bring anything back either.
    p.configure(4, 100);
    p.configurePurr(1, 100);
    p.updatePurrMood(1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f);
    CHECK(p.idle(), "a muted player queued sound, so the audio device would be opened");

    p.setMuted(false);
    CHECK(p.idle(), "unmuting brought back sound that was queued while muted");

    p.setMuted(true);
    p.keyDown(false);
    p.updatePurrMood(1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f);
    CHECK(p.idle(), "muting a second time did not hold");

    if (failures == 0) {
        std::printf("PASS: a muted key-sound player queues no sound (the audio device is never opened)\n");
    }
    return failures == 0 ? 0 : 1;
}
