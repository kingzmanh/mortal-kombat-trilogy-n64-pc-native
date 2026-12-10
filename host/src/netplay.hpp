// Online versus: delay-based lockstep over TCP, one step per game logic tick.
//
// Both PCs run the whole game from boot. Every logic tick the game builds both players' raw pad
// words (func_80082B3C: controller 0 -> P1 0x8014C376, controller 1 -> P2 0x8014C374); a hook right
// after it (mkt.toml) calls mkt_net_tick, which sends this PC's own pad for tick t + delay, waits
// for the partner's pad for tick t and writes both words. The host is player 1, the guest player 2.
// The random seed the game takes from the clock at each reset comes from the host instead, so both
// copies make the same choices. Every 2 seconds both compare a hash of the game state.
#pragma once

#include <cstdint>
#include <string>

namespace mkt::net {
    inline constexpr int default_port = 7848;
    inline constexpr int default_delay = 3;   // ticks of input delay (~50 ms)

    bool active();          // a partner is connected (lockstep running)
    bool is_host();
    // Host: listen and wait for the partner (blocks, `timeout_s` 0 = forever). Guest: connect.
    // Both return false with the reason printed if it didn't work.
    bool host(int port, int delay, int timeout_s);
    bool join(const std::string& address, int timeout_s);
    // Host in steps (the waiting dialog): listen, then poll until a partner has connected.
    bool host_listen(int port, int delay);
    bool host_poll(int wait_ms);
    void close();
    const char* status();   // short text for the window title / log
    uint32_t desyncs();
    // Tests only: listen on 127.0.0.1 (no firewall prompt).
    void set_loopback_only(bool on);
}
