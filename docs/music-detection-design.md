# Headphones detection (`autoHeadphonesOnMusic`)

The cat wears headphones while media is **playing**: music apps and browsers count. Idle DAWs and KuroCat alone do not trigger it. On Windows, global SMTC Playing can combine with audible calls or games while a muted media tab remains Playing.

Full research, with sources and the alternatives considered: [PR #95 comment](https://github.com/chanke17/KuroCat/pull/95#issuecomment-7329272310).

## Why not "is an output stream open?"

v1.7.1 and earlier asked Core Audio, WASAPI or ALSA whether a device or app was outputting audio. A DAW keeps its audio engine running while silent, so opening GarageBand or Logic put the headphones on. v1.7.1 then added an allowlist of player apps, which also shut out browsers.

Measured on macOS 27.2 (2026-12-01):

| Action | System Now Playing | Core Audio "running output" |
| --- | --- | --- |
| Apple Music play → pause | playing → paused | running → gone |
| GarageBand idle or playing | nothing | running the whole time |
| Safari YouTube | `com.apple.WebKit.GPU` (parent Safari) playing | `com.apple.WebKit.GPU` |
| Chrome YouTube | `com.google.Chrome` playing | `com.google.Chrome.helper` |

## Rule per platform

All three use the system's own "Now Playing" state, the thing the play/pause key controls. None of them shows a permission prompt, and KuroCat itself is always excluded. The existing 0.8 s sustain and 1.8 s release grace are unchanged.

| Platform | Signal | Fallback |
| --- | --- | --- |
| macOS (`Sources/NowPlayingMonitor.swift`) | Now Playing through `third_party/mediaremote-adapter`: `playing == true` and `playbackRate > 0` | v1.7.1 list check, run on every poll as on Windows. It covers a listed player hidden behind another Now Playing app, and the times the stream isn't running: during the first self-test, while it restarts (2 s doubling to 60 s), after a failed self-test (retried with backoff up to 10 min) or after 3 exits in a row without output |
| Windows (`windows/src/Smtc.cpp`) | An audio session with peak > 0, while SMTC reports some app Playing | The session's exe is in the list (players without SMTC; Windows 7/8; MinGW builds; the first polls while SMTC is still being requested) |
| Linux (`linux/src/main.cpp`) | Any MPRIS player with `PlaybackStatus == "Playing"` | none |

Details that matter:
- **Audibility.** Only Windows checks that sound is actually coming out (session peak). On macOS and Linux a muted or silent tab that reports Playing still counts.
- **One app at a time on macOS.** Now Playing reports a single app. If you pause a Safari video while Spotify keeps playing, Now Playing may stay on Safari; the list check still catches Spotify, but an unlisted second source (another browser) is missed.
- **macOS.** Safari briefly reports `playing: true` with rate 0 right after a pause, so the rate check matters. The stream runs with `--allow-missing-title`, so untagged files count too. Quitting KuroCat sends the stream SIGTERM, which it handles by exiting. If KuroCat is killed instead, the orphaned stream exits on the next Now Playing change, when its write to the closed pipe fails. The stream doesn't always send an explicit "stopped"; it may switch to another app or to `null`, so always read the latest full snapshot (`--no-diff`). Don't cross-check against Core Audio: process names differ (Chrome vs `Chrome.helper`, Firefox's plugin-container).
- **Windows.** SMTC is loaded from `combase.dll` at runtime, so the exe has no static WinRT imports and still starts on Windows 7 SP1. The session-manager request never blocks: it stays pending and is checked on each poll, and a failed request is retried. The SMTC objects are released on the polling thread before it uninitializes COM. SMTC sessions aren't matched to audio sessions by app ID (unverified IDs): while anything reports Playing, any audible session counts, including a call or game.

## Fallback list

The list is `shared/music-players.json`, the single source for macOS bundle IDs and Windows exe names. `python3 scripts/gen-music-players.py` writes it into marked blocks in `shared/MusicPlayers.hpp` and `Sources/AppDelegate.swift`, and `--check` (run in CI) fails if those blocks are stale. A `daws` block next to it lists digital audio workstations for the composing state below, with macOS bundle IDs, Windows and Linux process names.

Take identifiers from a primary source (for macOS, the app's Info.plist or its Homebrew cask) and don't add guessed variants; a player has more than one only for separate executables (iTunes vs Apple Music, PotPlayer's 32/64-bit builds, MediaMonkey's engine). A missing entry only loses a fallback case.

## Composing state

A DAW in front is a different case from playback: the user is making music and nothing has to be playing. So the cat has a separate `isComposing` state, independent of `autoHeadphonesOnMusic`: when a DAW is the frontmost application, it wears headphones, nods and taps its paws to a slow beat. The check runs about twice a second and changes nothing else.

- **Matching.** macOS compares the frontmost app's bundle ID exactly. Windows and Linux take the process executable's name in lower case and match a listed name from the start, up to the end of the name or a separator (a dot or a space), so `cubase` covers `Cubase13.exe`, while `reasonablygood.exe` is not Reason. Windows reads the foreground window's process; Linux reads `_NET_ACTIVE_WINDOW` → `_NET_WM_PID` → `/proc/<pid>/comm` and `/proc/<pid>/exe`. Wayland does not expose the frontmost window, so the state is never shown there.
- **Checked identifiers.** `com.ableton.live` and `com.cockos.reaper` match Homebrew's cask metadata. The others (`com.apple.logic10`, `com.apple.garageband`, `com.apple.mainstage`, `com.image-line.flstudio`, `com.bitwig.studio`, `com.presonus.studioone`, `com.adobe.audition`, and the Windows and Linux process names) were written from memory and have not been checked against a primary source. Confirm them on a real machine before relying on them. A missing or wrong entry only loses the composing pose for that app.

## Known trade-offs

- **Private Apple API.** The adapter depends on one. If a macOS update blocks it, KuroCat is left with the list, which is narrower but never shows wrong headphones. See `third_party/mediaremote-adapter/VENDORED.md` for updating.
- **GarageBand playback.** It never registers with Now Playing, so it doesn't show headphones. The composing state below covers DAWs.
- **Linux.** Any MPRIS source counts, including KDE Connect mirroring a phone's player. KuroCat is excluded by process ID only; it does not register an MPRIS player itself.
- **Fallback gaps on macOS.** Browsers aren't on the list, so while the stream isn't running (the first self-test, up to 8 s after launch; a restart, usually 2 s) browser playback has no headphones.
- **A hung or stale adapter stream.** The stream writes only when something changes, and closing a browser tab can clear MediaRemote without emitting a stop line. While `isPlaying` is true, `NowPlayingMonitor` runs a single controlled `get --no-artwork --allow-missing-title` snapshot every 4 s (with a finite timeout and generation check) to reconcile stale `playing == true` back to `false` without dropping headphones during a long song; if the stream pipe hits EOF or a read error, `playing` clears immediately, the broken stream is terminated, and it restarts with backoff.
- **Build.** `build.sh` needs `cmake` to build the adapter.
