#include "../../windows/src/KeyboardState.hpp"
#include <cassert>
#include <iostream>
using Model = wininput::KeyboardState<int>;
struct Test {
    Model m; int presses = 0;
    void e(bool raw, bool down, unsigned tick, double received, uintptr_t device = 1) {
        bool was = m.active(1);
        m.event(1, raw, device, down, 30, 65, tick, received);
        if (m.active(1) && !was) ++presses;
    }
};
int main() {
    { // Colemak: physical E resolves to VK F, physical F to VK T.
      auto scanToKey = [](unsigned scan) { return scan == 0x12 ? 1 : scan == 0x21 ? 2 : 0; };
      auto layoutVk = [](unsigned scan) -> unsigned { return scan == 0x12 ? 70 : scan == 0x21 ? 84 : 0; };
      const unsigned eVk = wininput::asyncVirtualKey(1, 69, scanToKey, layoutVk);
      const unsigned fVk = wininput::asyncVirtualKey(2, 70, scanToKey, layoutVk);
      assert(eVk == 70 && fVk == 84);
      assert(wininput::asyncVirtualKey(1, 69, scanToKey, [](unsigned) { return 0u; }) == 69);
      assert(wininput::asyncVirtualKey(3, 112, scanToKey, layoutVk) == 112);
      Model m;
      m.event(1, true, 1, true, 0x12, 69, 100, 1);
      m.event(1, false, 0, true, 0x12, 69, 100, 1.01);
      m.poll(1, eVk == 70, 1.3);
      m.poll(2, fVk == 70, 1.3);
      assert(m.active(1) && !m.active(2)); // no phantom F or premature E release
      m.event(1, true, 1, false, 0x12, 69, 110, 1.31);
      m.event(1, false, 0, false, 0x12, 69, 110, 1.32);
      assert(!m.active(1));
    }
    { Test t;
      t.e(false,true,100,1); t.e(false,false,110,1.01);
      t.e(true,true,100,1.1); t.e(true,false,110,1.11);
      assert(t.presses == 1 && !t.m.active(1)); }
    { Test t;
      t.e(true,true,100,1); t.e(false,true,100,1.01);
      t.e(false,false,110,1.02); t.e(true,true,100,1.03);
      assert(t.presses == 1 && t.m.active(1));
      t.e(true,false,110,1.04); assert(!t.m.active(1)); }
    for (bool raw : {false,true}) {
      Test t; t.e(raw,true,100,1); t.e(raw,false,101,1.001);
      t.e(raw,true,102,1.002); t.e(raw,false,103,1.003);
      assert(t.presses == 2 && !t.m.active(1));
    }
    { Test t; t.e(true,true,100,1,1); t.e(true,true,100,1,2);
      t.m.removeDevice(1,1.01); assert(t.m.active(1));
      t.m.removeDevice(2,1.02); assert(!t.m.active(1));
      t.m.poll(1,true,1.03); assert(!t.m.active(1));
      t.e(false,true,100,1.04); assert(t.presses == 1); }
    { Test t; t.e(true,true,100,1); t.e(true,false,110,1.01);
      t.m.poll(1,true,1.02); assert(!t.m.active(1));
      t.m.poll(1,true,1.2); assert(t.m.active(1));
      t.m.poll(1,false,1.3); assert(!t.m.active(1)); }
    { Test t; t.e(false,true,100,1); t.e(true,true,100,1.05);
      t.e(false,false,110,1.06); assert(t.m.active(1) && t.presses == 1);
      t.e(true,false,110,1.07); assert(!t.m.active(1));
      t.m.reset(); assert(!t.m.active(1)); }
    { Test t;
      t.e(true,true,100,1); t.e(true,false,101,1.001);
      t.e(true,true,104,1.004); t.e(true,false,105,1.005);
      t.e(false,true,100,1.04); t.e(false,false,101,1.041);
      t.e(false,true,104,1.044); t.e(false,false,105,1.045);
      assert(t.presses == 2 && !t.m.active(1)); }
    assert(!wininput::validPacket(0xff,65));
    assert(!wininput::validPacket(30,0xff));
    assert(!wininput::validPacket(30,0x100));
    assert(wininput::validPacket(30,65));
    assert(wininput::normalizeScan(0x11d,true,false) == 0xe01d);
    assert(wininput::normalizeScan(0x45,true,true) == 0xe145);

    // Issue #112 + #75: Scancode Map / Colemak MakeCode vs vkCode divergence & 40ms hook replay dedup.
    {
      // Raw Input delivers mapped 'F' (key=2, scan=0x21, vk='F'), Hook delivers 40ms later with
      // pre-remap scan=0x12 and skewed tick (+60ms). Must fire ONCE and suppress hook duplicate!
      Model m;
      int presses = 0;
      auto pushRaw = [&](int key, bool down, unsigned scan, unsigned vk, uint32_t tick, double t, uintptr_t dev = 1, bool typing = true) {
        bool was = m.active(key);
        m.event(key, true, dev, down, scan, vk, tick, t, typing);
        if (m.active(key) && !was) ++presses;
      };
      auto pushHook = [&](int key, bool down, unsigned scan, unsigned vk, uint32_t tick, double recv, bool typing = true) {
        if (down && m.shouldSuppressHookDown(key, recv, typing)) return;
        bool was = m.active(key);
        m.event(key, false, 0, down, scan, vk, tick, recv, typing);
        if (m.active(key) && !was) ++presses;
      };
      pushRaw(2, true, 0x21, 'F', 1000, 1.000);
      pushRaw(2, false, 0x21, 'F', 1025, 1.025);
      // 40ms-delayed hook replay with diverging scanCode (0x12) and +60ms tick skew
      pushHook(2, true, 0x12, 'F', 1060, 1.002);
      pushHook(2, false, 0x12, 'F', 1085, 1.027);
      // Even if a remapper emitted pre-remap key=1 ('E') on Hook at the same timestamp while Raw is active:
      pushHook(1, true, 0x12, 'E', 1000, 1.001);
      pushHook(1, false, 0x12, 'E', 1025, 1.026);
      assert(presses == 1 && !m.active(1) && !m.active(2));
    }
    {
      // Cross-source matches() deduplicates when Hook arrives before Raw even with differing scanCode & 60ms skew
      Model m;
      int presses = 0;
      auto step = [&](bool raw, bool down, unsigned scan, unsigned vk, uint32_t tick, double t) {
        bool was = m.active(2);
        m.event(2, raw, raw ? 1 : 0, down, scan, vk, tick, t, true);
        if (m.active(2) && !was) ++presses;
      };
      step(false, true, 0x12, 'F', 1000, 1.000);
      step(false, false, 0x12, 'F', 1015, 1.015);
      step(true, true, 0x21, 'F', 1060, 1.050);
      step(true, false, 0x21, 'F', 1075, 1.065);
      assert(presses == 1 && !m.active(2));
    }
    {
      // Dual-HID mirror device echoing the exact same physical press within 30ms fires only ONCE
      Model m;
      int presses = 0;
      auto rawEv = [&](uintptr_t dev, bool down, uint32_t tick, double t) {
        bool was = m.active(1);
        m.event(1, true, dev, down, 0x1E, 'A', tick, t, true);
        if (m.active(1) && !was) ++presses;
      };
      rawEv(101, true, 500, 2.000);
      rawEv(101, false, 505, 2.005);
      rawEv(202, true, 508, 2.008);
      rawEv(202, false, 513, 2.013);
      assert(presses == 1 && !m.active(1));
    }
    {
      // Cloud desktop fallback: Raw Input only delivers modifier (not typing key), Hook must still deliver typing key!
      Model m;
      m.event(99, true, 1, true, 0x1D, 0xA2, 500, 3.000, false); // Left Control via Raw
      assert(!m.shouldSuppressHookDown(1, 3.005, true));
      m.event(1, false, 0, true, 0x1E, 'A', 505, 3.005, true);
      assert(m.active(1));
      m.event(1, false, 0, false, 0x1E, 'A', 520, 3.020, true);
      assert(!m.active(1));
    }

    std::cout << "win-input lifecycle tests passed\n";
}
