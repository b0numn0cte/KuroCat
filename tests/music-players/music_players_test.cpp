// Build & run:
//   c++ -std=c++17 -O2 -I shared tests/music-players/music_players_test.cpp -o /tmp/music_players_test && /tmp/music_players_test
// Windows fallback list (generated from shared/music-players.json). Browsers are deliberately not
// listed: they are covered by SMTC, not by exe name.
#include "MusicPlayers.hpp"

#include <cstdio>

static int failures = 0;
static void check(bool ok, const char* what) {
    if (!ok) { std::printf("FAIL: %s\n", what); ++failures; }
}

int main() {
    using kuro_music::isFallbackMusicExe;
    check(isFallbackMusicExe("cloudmusic.exe"), "NetEase Cloud Music matches");
    check(isFallbackMusicExe("AppleMusic.EXE"), "match is case-insensitive");
    check(isFallbackMusicExe("YouTube Music.exe"), "names with spaces match");
    check(!isFallbackMusicExe("KuroCat.exe"), "KuroCat never matches");
    check(!isFallbackMusicExe("chrome.exe"), "browsers are not in the list");
    check(!isFallbackMusicExe("spotify"), "no partial matches");
    check(!isFallbackMusicExe(""), "empty name never matches");

    // Music workstations (DAW list from the same file) match by prefix: the executable carries its version.
    using kuro_music::isDawProcess;
    check(isDawProcess("Ableton Live 12 Suite.exe"), "Ableton Live matches with its version");
    check(isDawProcess("FL64.exe"), "FL Studio 64-bit build matches");
    check(isDawProcess("Cubase13.exe"), "Cubase matches with its version");
    check(isDawProcess("Studio One 6.exe"), "Studio One matches with its version");
    check(isDawProcess("Pro Tools.exe"), "Pro Tools matches");
    check(isDawProcess("reaper"), "Linux process names match");
    check(isDawProcess("LMMS.exe"), "match is case-insensitive");
    check(!isDawProcess(""), "empty process name never matches");
    check(!isDawProcess("KuroCat.exe"), "KuroCat never matches");
    check(!isDawProcess("chrome.exe"), "browsers are not workstations");
    check(!isDawProcess("spotify.exe"), "music players are not workstations");
    check(!isDawProcess("reasonablygood.exe"), "a longer word that merely starts alike does not match");
    if (failures == 0) std::printf("PASS: music-player fallback list\n");
    return failures == 0 ? 0 : 1;
}
