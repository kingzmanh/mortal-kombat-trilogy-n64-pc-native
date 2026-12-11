// libultra functions the game may call that N64ModernRuntime skips without providing.

#include <cstdint>
#include <cstring>

#include "recomp.h"
#include "mkt.hpp"

// osDpGetCounters(u32 counters[4]): RDP clock, command-busy, pipe-busy and TMEM-busy
// counters, read by the game's debug performance display. There is no RDP on PC:
// report an idle RDP. The clock counter must not be 0: the HUD divides the busy
// counters by it (func_80009470), which on x86 is a divide-by-zero trap.
extern "C" void osDpGetCounters_recomp(uint8_t* rdram, recomp_context* ctx) {
    gpr counters = ctx->r4;
    MEM_W(0, counters) = 0x100000; // clock
    MEM_W(4, counters) = 0;        // command busy
    MEM_W(8, counters) = 0;        // pipe busy
    MEM_W(12, counters) = 0;       // TMEM busy
}


// Polling loops (hooks in mkt.toml): let the other game threads run, as the N64's
// interrupts and higher-priority threads would while the loop spins.
extern "C" void yield_self_1ms(uint8_t* rdram);
extern "C" void mkt_spin(uint8_t* rdram) {
    yield_self_1ms(rdram);
}

// MKT_TRACE=1: trace points (hooks in mkt.toml) print their first passes, then every 100th.
#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <string>
extern "C" void mkt_trace(const char* tag) {
    static const bool on = std::getenv("MKT_TRACE") != nullptr;
    if (!on) return;
    static std::mutex m;
    static std::map<std::string, unsigned> counts;
    std::lock_guard<std::mutex> lock(m);
    unsigned n = ++counts[tag];
    if (n <= 3 || n % 100 == 0) std::printf("[trace] %s #%u\n", tag, n);
}

// MKT_TRACE=1: the five frame-slot words func_8008140C waits on (all must go negative).
#include <chrono>
extern "C" void mkt_trace_slots(uint8_t* rdram) {
    static const bool on = std::getenv("MKT_TRACE") != nullptr;
    static auto last = std::chrono::steady_clock::now() - std::chrono::seconds(2);
    if (!on) return;
    auto now = std::chrono::steady_clock::now();
    if (now - last < std::chrono::seconds(1)) return;
    last = now;
    const uint32_t a[5] = { 0x80169BCC, 0x80169BD4, 0x80169BDC, 0x80169BE4, 0x80169BF0 };
    std::printf("[slots]");
    for (uint32_t x : a) std::printf(" %d", (int)MEM_W(0, (gpr)(int32_t)x));
    std::printf("  (0x80169B40 = %d)\n", (int)MEM_W(0, (gpr)(int32_t)0x80169B40));
}

// MKT_TRACE=1: the VI handler's view (osViGetCurrentFramebuffer vs the game's two buffers).
extern "C" void mkt_trace_fb(uint8_t* rdram, uint32_t cur) {
    static const bool on = std::getenv("MKT_TRACE") != nullptr;
    static unsigned n = 0;
    if (!on || (++n > 5 && n % 120 != 0)) return;
    std::printf("[vi] #%u current fb 0x%08X  fb0 0x%08X fb1 0x%08X  shown %d pending %d\n", n, cur,
        (uint32_t)MEM_W(0, (gpr)(int32_t)0x80169C10), (uint32_t)MEM_W(0, (gpr)(int32_t)0x80169C18),
        (int)MEM_W(0, (gpr)(int32_t)0x80169BFC), (int)MEM_W(0, (gpr)(int32_t)0x80169BF0));
}

// MKT_TRACE_SWITCHES=1: the game's switch words (P1 u16 0x8014C376, P2 0x8014C374) when they change.
// Bits: 0x0004 Run, 0x0008 Block, 0x0010 HP, 0x0020 HK, 0x0040 LK, 0x0080 LP, 0x1000 Up,
// 0x2000 Right, 0x4000 Down, 0x8000 Left.
extern "C" void mkt_trace_switches(uint8_t* rdram) {
    static const bool on = std::getenv("MKT_TRACE_SWITCHES") != nullptr;
    static uint32_t last = 0xFFFFFFFF;
    if (!on) return;
    uint32_t w = (uint32_t)MEM_W(0, (gpr)(int32_t)0x8014C374);
    if (w != last) {
        last = w;
        std::printf("[switch] P1 %04X P2 %04X\n", w & 0xFFFF, w >> 16);
    }
}

// Test switches for unattended runs (never on in normal play): MKT_TEST_GOD=1 keeps player 1's
// health full, MKT_TEST_P2WEAK=1 keeps player 2 at one point, so a bot climbs the tower quickly
// and every stage overlay gets loaded.
extern "C" void mkt_test_cheats(uint8_t* rdram) {
    static const bool god = std::getenv("MKT_TEST_GOD") != nullptr;
    static const bool weak = std::getenv("MKT_TEST_P2WEAK") != nullptr;
    if (!god && !weak) return;
    auto health = [&](uint32_t a) -> int16_t& { return *reinterpret_cast<int16_t*>(rdram + ((a - 0x80000000u) ^ 2)); };
    int16_t& p1 = health(0x8016998C);
    int16_t& p2 = health(0x80169C60);
    if (god && p1 > 0 && p1 < 0xA6) p1 = 0xA6;
    if (weak && p2 > 1 && p2 <= 0xA6) p2 = 1;
}

// MKT_TEST_STAGES=1: each fight's arena (argument of func_80008E30) is replaced by the next fight
// arena, so test runs load every stage overlay. Arena -> stage table 0x800A2260, stage -> overlay
// table 0x800A2424. Menus and select screens use arenas above 28 and are left alone.
extern "C" uint32_t mkt_test_stage(uint8_t* rdram, uint32_t arena) {
    static const bool on = std::getenv("MKT_TEST_STAGES") != nullptr;
    if (std::getenv("MKT_TRACE") != nullptr) {
        std::printf("[stage] arena %u (VI %u)\n", arena & 0xFFFF, mkt::current_vi());
    }
    if (!on || (arena & 0xFFFF) > 28 || mkt::current_vi() < 3000) return arena;
    static const uint16_t arenas[] = { 0, 2, 3, 4, 5, 7, 8, 9, 10, 11, 12, 14, 15, 16, 17, 18, 19, 20, 21, 22, 23, 26 };
    static size_t next = (size_t)std::atoi(std::getenv("MKT_TEST_STAGES"));   // MKT_TEST_STAGES=n starts at entry n
    uint16_t a = arenas[next++ % (sizeof(arenas) / sizeof(arenas[0]))];
    std::printf("[stage] test arena %u (game chose %u)\n", (unsigned)a, arena & 0xFFFF);
    return a;
}

// MKT_TEST_MATCHES=n: the hidden-game check func_80039CFC (before each next match) gets the
// two-player match counter u16 0x802576BC = n once both players are in (u16 0x80169938 and
// 0x80169BD0 == 1). n = 50 / 100 opens overlay A29 / A30. Test runs only.
extern "C" void mkt_test_matches(uint8_t* rdram) {
    static const char* env = std::getenv("MKT_TEST_MATCHES");
    static bool done = false;
    auto h = [&](uint32_t a) -> uint16_t& { return *reinterpret_cast<uint16_t*>(rdram + ((a - 0x80000000u) ^ 2)); };
    if (std::getenv("MKT_TRACE") != nullptr) {
        std::printf("[matches] check: counter %u, players %u/%u, flag %u (VI %u)\n", h(0x802576BC), h(0x80169938),
            h(0x80169BD0), h(0x802576A4), mkt::current_vi());
    }
    if (!env || done || h(0x80169938) != 1 || h(0x80169BD0) != 1) return;
    h(0x802576BC) = (uint16_t)std::atoi(env);
    done = true;
    std::printf("[test] match counter set to %d\n", std::atoi(env));
}

#if !defined(MKT_RT64)
// Test build (no sound output): the RSP task-submit hook has nothing to do.
extern "C" void mkt_rsp_task_submit(uint8_t*, uint32_t) {}
#endif
