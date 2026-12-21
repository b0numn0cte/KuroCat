#pragma once
// Pure C++17 keyboard lifecycle arbitration; no Win32 dependencies.
#include <cstdint>
#include <unordered_map>
#include <vector>
#include <deque>
#include <algorithm>
#include <cmath>

namespace wininput {
inline bool validPacket(unsigned scan, unsigned vk) {
    return scan != 0xff && vk < 0xff;
}
inline unsigned normalizeScan(unsigned scan, bool e0, bool e1) {
    return (scan & 0xff) | (e1 ? 0xe100 : e0 ? 0xe000 : 0);
}
// Resolve only main-zone keys through the active layout; keep modifiers on their side-specific VK.
template<class Key, class ScanToKey, class ScanToVk>
unsigned asyncVirtualKey(Key key, unsigned fallback, ScanToKey scanToKey, ScanToVk scanToVk) {
    for (unsigned scan = 0x01; scan <= 0x35; ++scan) {
        if (scan == 0x1d || scan == 0x2a) continue; // left Control / Shift
        if (scanToKey(scan) == key) {
            const unsigned vk = scanToVk(scan);
            return vk ? vk : fallback;
        }
    }
    return fallback;
}
template<class Key> class KeyboardState {
    struct Hold { unsigned scan; bool owner; };
    struct Stamp {
        bool valid = false;
        uint32_t tick = 0;
        double received = -100;
        unsigned scan = 0, vk = 0;
    };
    struct State {
        std::unordered_map<uintptr_t, Hold> raw;
        bool hook = false, hookOwner = false, async = false;
        std::deque<Stamp> rawDown, hookDown;
        double released = -100, changed = -100;
        double lastRawDownTime = -100;
        uintptr_t lastRawDownDevice = 0;
    };
    std::unordered_map<Key, State> states_;
    double lastAnyRawDownTime_ = -100;
    double lastRawTypingTime_ = -100;
    static bool active(const State& s) {
        for (auto& h : s.raw) if (h.second.owner) return true;
        return (s.hook && s.hookOwner) || s.async;
    }
    static bool matches(const Stamp& s, uint32_t tick, double now, unsigned scan, unsigned vk) {
        // Signed subtraction also handles GetTickCount's 32-bit wraparound.
        // Match primarily on system-mapped vkCode so registry Scancode Map / remapper
        // MakeCode divergence between Raw Input and WH_KEYBOARD_LL still deduplicates.
        const bool keyMatch = (vk != 0 && s.vk == vk) || (s.scan == scan && s.vk == vk);
        return s.valid && std::abs(static_cast<int32_t>(tick - s.tick)) <= 80
            && std::abs(now - s.received) < 1.0 && keyMatch;
    }
public:
    static constexpr double kRawActiveHookSuppressWindowSec = 0.12;
    static constexpr double kRawTypingAliveWindowSec = 0.50;
    static constexpr double kMirrorDeviceDedupWindowSec = 0.030;

    bool active(Key key) const {
        auto it = states_.find(key);
        return it != states_.end() && active(it->second);
    }

    // Returns true when a delayed WH_KEYBOARD_LL key-down should be suppressed because
    // Raw Input is actively delivering keyboard events around the same timestamp
    // (eliminates ~40ms hook re-triggers and Scancode Map / remapper double bubbles).
    bool shouldSuppressHookDown(Key key, double hookReceived, bool isTypingKey) const {
        auto it = states_.find(key);
        if (it != states_.end() && it->second.lastRawDownTime > -50.0 &&
            std::fabs(hookReceived - it->second.lastRawDownTime) <= kRawActiveHookSuppressWindowSec) {
            return true;
        }
        // If Raw Input is proven alive for typing keys and delivered a key-down right around
        // this hook event (even under a different pre-remap key), suppress the hook duplicate.
        if (isTypingKey && lastRawTypingTime_ > -50.0 &&
            (hookReceived - lastRawTypingTime_) <= kRawTypingAliveWindowSec &&
            lastAnyRawDownTime_ > -50.0 &&
            std::fabs(hookReceived - lastAnyRawDownTime_) <= kRawActiveHookSuppressWindowSec) {
            return true;
        }
        return false;
    }

    void event(Key key, bool raw, uintptr_t device, bool down, unsigned scan,
               unsigned vk, uint32_t tick, double now, bool isTypingKey = false) {
        auto& s = states_[key];
        bool was = active(s);
        if (down) {
            bool repeated = raw ? s.raw.count(device) != 0 : s.hook;
            if (!repeated) {
                auto& other = raw ? s.hookDown : s.rawDown;
                auto& own = raw ? s.rawDown : s.hookDown;
                while (!other.empty() && now - other.front().received > 1.0) other.pop_front();
                while (!own.empty() && now - own.front().received > 1.0) own.pop_front();
                // Match closest event time, retaining older rapid taps until their other source arrives.
                auto match = other.end();
                for (auto it = other.begin(); it != other.end(); ++it)
                    if (matches(*it, tick, now, scan, vk) && (match == other.end()
                        || std::abs(static_cast<int32_t>(tick - it->tick)) < std::abs(static_cast<int32_t>(tick - match->tick)))) match = it;
                bool duplicate = match != other.end();
                // Also deduplicate mirror/filter HID devices echoing the exact same physical press
                // from a different Raw Input device handle within 30 ms (same-device rapid taps unaffected).
                bool mirrorDup = raw && !was && s.lastRawDownTime > -50.0
                    && s.lastRawDownDevice != device
                    && std::fabs(now - s.lastRawDownTime) <= kMirrorDeviceDedupWindowSec;
                bool owner = (!duplicate && !mirrorDup) || was;
                if (raw) {
                    s.raw[device] = {scan, owner};
                    s.lastRawDownTime = now;
                    s.lastRawDownDevice = device;
                    lastAnyRawDownTime_ = now;
                    if (isTypingKey) lastRawTypingTime_ = now;
                    // Transfer a fallback hold to Raw Input, leaving source state intact.
                    if (owner) s.hookOwner = false;
                } else {
                    s.hook = true;
                    s.hookOwner = owner && s.raw.empty();
                }
                if (duplicate) other.erase(match);
                else own.push_back({true, tick, now, scan, vk});
            }
        } else if (raw) {
            auto it = s.raw.find(device);
            if (it != s.raw.end() && it->second.scan == scan) s.raw.erase(it);
        } else {
            s.hook = false;
            s.hookOwner = false;
        }
        s.changed = now;
        if (was && !active(s)) s.released = now;
    }
    void poll(Key key, bool down, double now) {
        auto& s = states_[key];
        bool was = active(s);
        if (down) {
            if (!was && now - s.released >= .08 && now - s.changed >= .08) s.async = true;
        } else {
            s.async = false;
            // Only polling may repair missed releases, after a source quiet period.
            if (now - s.changed > .20) {
                s.raw.clear(); s.hook = s.hookOwner = false;
            }
        }
        if (was && !active(s)) s.released = now;
    }
    std::vector<Key> removeDevice(uintptr_t device, double now) {
        std::vector<Key> changed;
        for (auto& entry : states_) {
            auto& s = entry.second;
            if (s.raw.erase(device)) {
                s.changed = now;
                if (!active(s)) s.released = now;
                changed.push_back(entry.first);
            }
        }
        return changed;
    }
    void reset() {
        states_.clear();
        lastAnyRawDownTime_ = -100;
        lastRawTypingTime_ = -100;
    }
};
} // namespace wininput
