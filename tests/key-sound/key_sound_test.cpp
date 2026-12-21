// Build & run:
//   c++ -std=c++17 -O2 -I shared tests/key-sound/key_sound_test.cpp -o /tmp/key_sound_test && /tmp/key_sound_test [wav_dir]
// With a directory argument the test also writes one sample WAV per switch type there.
#include "KeySound.hpp"

#include <cstdio>
#include <cstring>
#include <string>

using namespace keysound;

static int failures = 0;
#define CHECK(cond, ...)                                  \
    do {                                                  \
        if (!(cond)) {                                    \
            std::printf("FAIL %s:%d: ", __FILE__, __LINE__); \
            std::printf(__VA_ARGS__);                     \
            std::printf("\n");                            \
            ++failures;                                   \
        }                                                 \
    } while (0)

static float peakOf(const std::vector<float>& s) {
    float p = 0;
    for (float v : s) p = std::max(p, std::fabs(v));
    return p;
}

static void writeWav(const std::string& path, const std::vector<int16_t>& pcm) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return;
    const uint32_t dataBytes = static_cast<uint32_t>(pcm.size() * 2);
    const uint32_t riff = 36 + dataBytes, fmtLen = 16, rate = kSampleRate, byteRate = kSampleRate * 2;
    const uint16_t pcmFmt = 1, ch = 1, align = 2, bits = 16;
    std::fwrite("RIFF", 1, 4, f); std::fwrite(&riff, 4, 1, f); std::fwrite("WAVEfmt ", 1, 8, f);
    std::fwrite(&fmtLen, 4, 1, f); std::fwrite(&pcmFmt, 2, 1, f); std::fwrite(&ch, 2, 1, f);
    std::fwrite(&rate, 4, 1, f); std::fwrite(&byteRate, 4, 1, f); std::fwrite(&align, 2, 1, f);
    std::fwrite(&bits, 2, 1, f); std::fwrite("data", 1, 4, f); std::fwrite(&dataBytes, 4, 1, f);
    std::fwrite(pcm.data(), 2, pcm.size(), f);
    std::fclose(f);
}

int main(int argc, char** argv) {
    // Off renders nothing.
    CHECK(synthesize(Profile::Off, true, false, 1).samples.empty(), "Off must be silent");
    CHECK(profileFromInt(7) == Profile::Off && profileFromInt(-1) == Profile::Off, "out-of-range -> Off");
    CHECK(profileFromInt(3) == Profile::Clicky, "3 -> Clicky");
    CHECK(profileFromInt(4) == Profile::Mahjong, "4 -> Mahjong");

    for (int p = 1; p <= 4; ++p) {
        for (int kind = 0; kind < 4; ++kind) {
            const bool down = (kind & 1) == 0, wide = (kind & 2) != 0;
            Clip a = synthesize(static_cast<Profile>(p), down, wide, 3);
            Clip b = synthesize(static_cast<Profile>(p), down, wide, 3);
            Clip c = synthesize(static_cast<Profile>(p), down, wide, 4);
            CHECK(!a.samples.empty(), "profile %d kind %d empty", p, kind);
            CHECK(a.samples.size() < static_cast<size_t>(kSampleRate / 5), "clip too long");
            CHECK(a.samples == b.samples, "profile %d kind %d not deterministic", p, kind);
            CHECK(a.samples != c.samples, "profile %d kind %d variants identical", p, kind);
            const float peak = peakOf(a.samples);
            const float maxAllowed = down ? 0.365f : 0.185f;
            const float minExpected = down ? 0.10f : 0.04f;
            CHECK(peak >= minExpected && peak <= maxAllowed, "profile %d kind %d peak %.3f", p, kind, peak);
            CHECK(std::fabs(a.samples.back()) < 0.01f, "profile %d kind %d ends on a click", p, kind);
            for (float v : a.samples) {
                if (!std::isfinite(v)) { CHECK(false, "non-finite sample"); break; }
            }
        }
        // Release is quieter than press.
        CHECK(peakOf(synthesize(static_cast<Profile>(p), false, false, 1).samples)
                  < peakOf(synthesize(static_cast<Profile>(p), true, false, 1).samples),
              "profile %d release not quieter", p);
    }

    // Bank: Off returns no clip, a real profile always does.
    KeySoundBank bank;
    bank.setProfile(Profile::Off);
    CHECK(bank.pick(true, false) == nullptr, "Off bank picked a clip");
    bank.setProfile(Profile::Clicky);
    for (int i = 0; i < 50; ++i) CHECK(bank.pick(i % 2 == 0, i % 3 == 0) != nullptr, "bank missing clip");

    // Mixer: a burst of 40 keys stays bounded and drains back to idle.
    KeySoundMixer mixer;
    CHECK(mixer.idle(), "new mixer not idle");
    for (int i = 0; i < 40; ++i) mixer.trigger(bank.pick(true, false), 1.0f);
    std::vector<float> buf(480);
    bool sounded = mixer.render(buf.data(), 480);
    CHECK(sounded, "mixer silent after trigger");
    CHECK(peakOf(buf) <= 1.0f, "limiter let a 40-key burst past full scale");
    for (int i = 0; i < 100 && !mixer.idle(); ++i) mixer.render(buf.data(), 480);
    CHECK(mixer.idle(), "mixer never drained");
    CHECK(!mixer.render(buf.data(), 480) && peakOf(buf) == 0.0f, "idle mixer not silent");
    mixer.trigger(nullptr, 1.0f);
    mixer.trigger(bank.pick(true, false), 0.0f);
    CHECK(mixer.idle(), "null clip / zero gain should not add voices");

    CHECK(volumeGain(0) == 0.0f && volumeGain(100) == 1.0f && volumeGain(150) == 1.0f, "volume curve ends");
    CHECK(volumeGain(50) > 0.2f && volumeGain(50) < 0.3f, "volume curve midpoint");

    // Cat purr mood state rules & continuous procedural synthesis.
    CHECK(purrModeFromInt(1) == PurrMode::PetOrSleep && purrModeFromInt(-1) == PurrMode::PetOrSleep,
          "invalid purrMode should default to PetOrSleep");
    CHECK(purrTargetLevel(PurrMode::Off, 1.0f, 1.0f, 1.0f, 0.0f, 0.0f, 0.0f) == 0.0f, "Off purr must be 0");
    CHECK(purrTargetLevel(PurrMode::PetOrSleep, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f) == 0.0f,
          "PetOrSleep idle must be 0");
    CHECK(purrTargetLevel(PurrMode::PetOrSleep, 0.8f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f) > 0.7f,
          "PetOrSleep petting should purr");
    CHECK(purrTargetLevel(PurrMode::PetOrSleep, 0.0f, 0.9f, 0.8f, 0.0f, 0.0f, 0.0f) > 0.7f,
          "PetOrSleep sleeping should purr");
    CHECK(purrTargetLevel(PurrMode::Ambient, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f) > 0.5f,
          "Ambient mode should purr gently while calm");
    CHECK(purrTargetLevel(PurrMode::Ambient, 0.9f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f) > 0.9f,
          "Ambient mode boosts when petting");
    CHECK(purrTargetLevel(PurrMode::Ambient, 0.9f, 1.0f, 1.0f, 0.25f, 0.0f, 0.0f) == 0.0f,
          "Anger must stop purring");
    CHECK(purrTargetLevel(PurrMode::Ambient, 0.9f, 1.0f, 1.0f, 0.0f, 0.25f, 0.0f) == 0.0f,
          "Dizzy must stop purring");
    CHECK(purrTargetLevel(PurrMode::PetOrSleep, 0.9f, 1.0f, 1.0f, 0.0f, 0.0f, 0.25f) == 0.0f,
          "Scruff dizzy must stop purring");

    KeySoundMixer purrMixer;
    purrMixer.setPurr(1.0f, volumeGain(70));
    CHECK(!purrMixer.idle(), "mixer must become active when purr starts");
    float purrPeak = 0.0f;
    for (int i = 0; i < 60; ++i) {
        CHECK(purrMixer.render(buf.data(), 480), "purr must render audio");
        purrPeak = std::max(purrPeak, peakOf(buf));
    }
    CHECK(purrPeak > 0.01f && purrPeak <= 1.0f, "purr peak out of expected bounds %.4f", purrPeak);
    purrMixer.setPurr(0.0f, volumeGain(70));
    for (int i = 0; i < 100 && !purrMixer.idle(); ++i) purrMixer.render(buf.data(), 480);
    CHECK(purrMixer.idle(), "purr never faded back to idle after stop");
    purrMixer.triggerPurrPreview(volumeGain(60));
    CHECK(!purrMixer.idle(), "purr preview should activate mixer");
    for (int i = 0; i < 250 && !purrMixer.idle(); ++i) purrMixer.render(buf.data(), 480);
    CHECK(purrMixer.idle(), "purr preview did not drain");

    // Zero purr volume must fade out and release the audio device (idle == true) even with active target.
    purrMixer.setPurr(1.0f, volumeGain(70));
    for (int i = 0; i < 20; ++i) purrMixer.render(buf.data(), 480);
    CHECK(!purrMixer.idle(), "purr must be active before muting volume");
    purrMixer.setPurr(1.0f, volumeGain(0));
    for (int i = 0; i < 100 && !purrMixer.idle(); ++i) purrMixer.render(buf.data(), 480);
    CHECK(purrMixer.idle(), "zero purr volume must drain back to idle instead of holding device open");

    // Optional listening samples: "hello world" typed at ~9 keys/s, release 70 ms after press.
    if (argc > 1) {
        const char* names[] = {"", "linear", "tactile", "clicky", "mahjong"};
        const char* text = "hello world";
        for (int p = 1; p <= 4; ++p) {
            KeySoundBank b;
            b.setProfile(static_cast<Profile>(p));
            KeySoundMixer m;
            std::vector<int16_t> pcm;
            const int step = kSampleRate / 9, chunk = 240;
            const int total = step * static_cast<int>(std::strlen(text)) + kSampleRate / 2;
            for (int pos = 0; pos < total; pos += chunk) {
                for (size_t k = 0; k < std::strlen(text); ++k) {
                    const int downAt = static_cast<int>(k) * step, upAt = downAt + kSampleRate * 7 / 100;
                    const bool wide = text[k] == ' ';
                    if (downAt >= pos && downAt < pos + chunk) m.trigger(b.pick(true, wide), volumeGain(70));
                    if (upAt >= pos && upAt < pos + chunk) m.trigger(b.pick(false, wide), volumeGain(70));
                }
                std::vector<int16_t> part(chunk);
                m.renderS16(part.data(), chunk);
                pcm.insert(pcm.end(), part.begin(), part.end());
            }
            writeWav(std::string(argv[1]) + "/keysound-" + names[p] + ".wav", pcm);
        }
        {
            KeySoundMixer m;
            m.setPurr(1.0f, volumeGain(70));
            std::vector<int16_t> pcm;
            const int chunk = 480, total = kSampleRate * 5;
            for (int pos = 0; pos < total; pos += chunk) {
                std::vector<int16_t> part(chunk);
                m.renderS16(part.data(), chunk);
                pcm.insert(pcm.end(), part.begin(), part.end());
            }
            writeWav(std::string(argv[1]) + "/cat-purr.wav", pcm);
        }
    }

    // Variants must not repeat for any press/release and key-width bank.
    for (int kind = 0; kind < 4; ++kind) {
        KeySoundBank bank;
        bank.setProfile(Profile::Mahjong);
        ClipPtr previous;
        for (int i = 0; i < 1000; ++i) {
            auto clip = bank.pick((kind & 1) == 0, (kind & 2) != 0);
            CHECK(clip && clip != previous, "consecutive variant repeated");
            previous = clip;
        }
    }
    // Chunking must preserve exact oscillator/filter/PCM continuity.
    {
        KeySoundMixer whole, chunks;
        whole.setPurr(0.58f, volumeGain(55));
        chunks.setPurr(0.58f, volumeGain(55));
        std::vector<int16_t> a(48000), b(48000);
        whole.renderS16(a.data(), 48000);
        for (int i = 0; i < 48000; i += 480) chunks.renderS16(b.data() + i, 480);
        CHECK(a == b, "purr changes at chunk boundaries");
        int peak = 0, jump = 0;
        for (int i = 1; i < 48000; ++i) {
            peak = std::max(peak, std::abs((int)a[i]));
            jump = std::max(jump, std::abs((int)a[i] - a[i - 1]));
        }
        CHECK(peak > 10 && peak < 12000 && jump < 1000, "purr level or continuity invalid");
        CHECK(purrTargetLevel(PurrMode::Ambient, 0, 0, 0, 0, 0, 0) > 0, "ambient baseline");
        chunks.setPurr(0, volumeGain(55)); // Explicit suppression bypasses Ambient mood policy.
        std::vector<int16_t> tail(48000);
        chunks.renderS16(tail.data(), 48000);
        CHECK(chunks.idle(), "suppressed ambient purr did not drain");
        chunks.renderS16(tail.data(), 48000);
        CHECK(std::all_of(tail.begin(), tail.end(), [](int16_t v) { return v == 0; }), "hidden purr still audible");
    }

    // Issue #99: PurrSynth 32Hz HPF + headroom limiter防削波 & 960-frame (20ms) chunk continuity.
    {
        KeySoundMixer whole, chunks960;
        whole.setPurr(1.0f, volumeGain(100));
        chunks960.setPurr(1.0f, volumeGain(100));
        std::vector<float> fWhole(48000 * 3), fChunk(48000 * 3);
        whole.render(fWhole.data(), static_cast<int>(fWhole.size()));
        for (size_t i = 0; i < fChunk.size(); i += 960) {
            chunks960.render(fChunk.data() + i, 960);
        }
        bool allFinite = true;
        float maxDiff = 0.0f, maxAbs = 0.0f;
        double dcSum = 0.0;
        for (size_t i = 0; i < fWhole.size(); ++i) {
            if (!std::isfinite(fWhole[i]) || !std::isfinite(fChunk[i])) { allFinite = false; break; }
            maxDiff = std::max(maxDiff, std::fabs(fWhole[i] - fChunk[i]));
            maxAbs = std::max(maxAbs, std::fabs(fWhole[i]));
            dcSum += fWhole[i];
        }
        CHECK(allFinite, "purr output contains NaN/Inf");
        CHECK(maxDiff < 1e-6f, "purr 960-frame chunking drifted (%.6f)", maxDiff);
        CHECK(maxAbs > 0.02f && maxAbs <= 0.75f, "purr max-volume peak %.4f exceeds headroom limiter", maxAbs);
        const double dcOffset = std::fabs(dcSum / static_cast<double>(fWhole.size()));
        CHECK(dcOffset < 0.005, "32Hz HPF failed to reject DC offset (%.6f)", dcOffset);
    }

    // Issue #173: ~350 ms zero-asset dual-tone wind-chime synthesis validation.
    {
        Clip c1 = synthesizeChime();
        Clip c2 = synthesizeChime();
        CHECK(c1.samples == c2.samples, "chime synthesis must be deterministic");
        const size_t expectedLen = static_cast<size_t>(0.35f * kSampleRate);
        CHECK(c1.samples.size() == expectedLen, "chime length %zu != %zu", c1.samples.size(), expectedLen);
        bool allFinite = true;
        for (float v : c1.samples) {
            if (!std::isfinite(v)) { allFinite = false; break; }
        }
        CHECK(allFinite, "chime contains NaN/Inf");
        const float peak = peakOf(c1.samples);
        CHECK(peak >= 0.15f && peak <= 0.43f, "chime peak %.4f out of pleasant range", peak);
        CHECK(std::fabs(c1.samples.back()) < 0.01f, "chime tail does not fade out smoothly");
        // Verify both tones (note 1: 0..100ms, note 2: 120..300ms) have clear energy
        float note1Peak = 0.0f, note2Peak = 0.0f;
        for (size_t i = 0; i < static_cast<size_t>(0.10f * kSampleRate); ++i) note1Peak = std::max(note1Peak, std::fabs(c1.samples[i]));
        for (size_t i = static_cast<size_t>(0.12f * kSampleRate); i < static_cast<size_t>(0.30f * kSampleRate); ++i) note2Peak = std::max(note2Peak, std::fabs(c1.samples[i]));
        CHECK(note1Peak >= 0.12f && note2Peak >= 0.12f, "chime dual-tone peaks too low (%.3f, %.3f)", note1Peak, note2Peak);

        // Chime plays cleanly through mixer and drains back to idle so audio device closes
        KeySoundMixer chimeMixer;
        chimeMixer.trigger(std::make_shared<const Clip>(c1), 0.85f);
        CHECK(!chimeMixer.idle(), "chime must activate mixer");
        std::vector<float> tmp(960);
        for (int i = 0; i < 40 && !chimeMixer.idle(); ++i) chimeMixer.render(tmp.data(), 960);
        CHECK(chimeMixer.idle(), "chime did not drain back to idle");
    }

    if (failures) {
        std::printf("FAIL: %d key sound check(s) failed\n", failures);
        return 1;
    }
    std::printf("PASS: key sounds — 4 switch types (incl. mahjong) x press/release x normal/wide render, deterministic, bounded; mixer & purr drain cleanly\n");
    return 0;
}
