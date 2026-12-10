// Online versus (see netplay.hpp). Transport and lockstep follow our SNES ports' netplay.c;
// the step is the game's logic tick instead of an emulated frame, and there is no state transfer:
// both PCs boot the game together.
#include <winsock2.h>
#include <ws2tcpip.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <vector>

#include "recomp.h"

#include "mkt.hpp"
#include "netplay.hpp"

extern "C" void yield_self_1ms(uint8_t* rdram);

namespace {
    enum : uint8_t { MSG_HELLO = 1, MSG_START = 2, MSG_INPUT = 3, MSG_HASH = 4, MSG_BYE = 5 };
    constexpr char MAGIC[8] = { 'M', 'K', 'T', 'N', 'E', 'T', '0', '1' };
    constexpr uint32_t HASH_EVERY = 120;   // ticks (~2 s)
    constexpr unsigned RING = 256;
    constexpr uint32_t P1_WORD = 0x8014C376, P2_WORD = 0x8014C374;

    enum class State { Off, Playing, Lost };
    State state = State::Off;
    bool host_side = false;
    bool loopback_only = false;
    int delay = mkt::net::default_delay;
    uint32_t seed = 0, resets = 0;
    SOCKET sock = INVALID_SOCKET, listen_sock = INVALID_SOCKET;
    uint32_t tick = 0, sent_upto = 0;
    uint16_t local[RING], remote[RING];
    bool have_remote[RING];
    uint32_t my_hash[64], their_hash[64], my_hash_tick[64], their_hash_tick[64];
    uint32_t desync_count = 0;
    uint32_t game_clock = 0;   // online: the video-frame counter the game's timers derive from
    std::vector<uint8_t> rx;
    char status_text[160] = "offline";

    bool wsa() {
        static bool done = false, ok = false;
        if (!done) {
            WSADATA w;
            ok = WSAStartup(MAKEWORD(2, 2), &w) == 0;
            done = true;
        }
        return ok;
    }

    void set_mode(SOCKET s, bool nonblock, int timeout_ms) {
        int one = 1;
        setsockopt(s, IPPROTO_TCP, TCP_NODELAY, (const char*)&one, sizeof one);
        u_long nb = nonblock ? 1 : 0;
        ioctlsocket(s, FIONBIO, &nb);
        DWORD t = (DWORD)timeout_ms;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&t, sizeof t);
    }

    bool send_all(SOCKET s, const void* data, int len) {
        const char* p = (const char*)data;
        while (len > 0) {
            int k = send(s, p, len, 0);
            if (k == SOCKET_ERROR) {
                if (WSAGetLastError() == WSAEWOULDBLOCK) { Sleep(1); continue; }
                return false;
            }
            p += k;
            len -= k;
        }
        return true;
    }

    bool recv_all(SOCKET s, void* data, int len) {
        char* p = (char*)data;
        while (len > 0) {
            int k = recv(s, p, len, 0);
            if (k <= 0) return false;
            p += k;
            len -= k;
        }
        return true;
    }

    bool send_msg(uint8_t type, const void* payload, uint32_t len) {
        uint8_t h[5] = { type, (uint8_t)len, (uint8_t)(len >> 8), (uint8_t)(len >> 16), (uint8_t)(len >> 24) };
        return send_all(sock, h, 5) && (len == 0 || send_all(sock, payload, (int)len));
    }

    bool recv_msg(SOCKET s, uint8_t* type, std::vector<uint8_t>& payload) {
        uint8_t h[5];
        if (!recv_all(s, h, 5)) return false;
        *type = h[0];
        uint32_t len = h[1] | (h[2] << 8) | (h[3] << 16) | ((uint32_t)h[4] << 24);
        if (len > (1u << 20)) return false;
        payload.resize(len);
        return len == 0 || recv_all(s, payload.data(), (int)len);
    }

    void lose(const char* why) {
        if (state == State::Playing) std::printf("[online] connection lost (%s) - the other player's controls are released\n", why);
        if (sock != INVALID_SOCKET) closesocket(sock);
        sock = INVALID_SOCKET;
        state = State::Lost;
        std::snprintf(status_text, sizeof status_text, "partner disconnected");
    }

    void pump() {
        if (state != State::Playing) return;
        uint8_t buf[4096];
        for (;;) {
            int k = recv(sock, (char*)buf, sizeof buf, 0);
            if (k == 0) { lose("partner closed the game"); return; }
            if (k == SOCKET_ERROR) {
                if (WSAGetLastError() == WSAEWOULDBLOCK) break;
                lose("network error");
                return;
            }
            rx.insert(rx.end(), buf, buf + k);
        }
        size_t off = 0;
        while (rx.size() - off >= 5) {
            const uint8_t* h = rx.data() + off;
            uint32_t len = h[1] | (h[2] << 8) | (h[3] << 16) | ((uint32_t)h[4] << 24);
            if (rx.size() - off - 5 < len) break;
            const uint8_t* p = h + 5;
            if (h[0] == MSG_INPUT && len == 6) {
                uint32_t t; uint16_t w;
                std::memcpy(&t, p, 4);
                std::memcpy(&w, p + 4, 2);
                remote[t % RING] = w;
                have_remote[t % RING] = true;
            } else if (h[0] == MSG_HASH && len == 8) {
                uint32_t t, v;
                std::memcpy(&t, p, 4);
                std::memcpy(&v, p + 4, 4);
                unsigned i = (t / HASH_EVERY) & 63;
                their_hash_tick[i] = t;
                their_hash[i] = v;
            } else if (h[0] == MSG_BYE) {
                lose("partner left");
                return;
            }
            off += 5 + len;
        }
        rx.erase(rx.begin(), rx.begin() + (ptrdiff_t)off);
    }

    void begin(SOCKET s) {
        sock = s;
        set_mode(sock, true, 0);
        state = State::Playing;
        tick = 0;
        rx.clear();
        desync_count = 0;
        resets = 0;
        game_clock = 0;
        std::memset(have_remote, 0, sizeof have_remote);
        std::memset(my_hash_tick, 0xFF, sizeof my_hash_tick);
        std::memset(their_hash_tick, 0xFF, sizeof their_hash_tick);
        // Nobody has input for the first `delay` ticks yet: both sides use 0 there.
        for (int t = 0; t < delay; t++) {
            local[t % RING] = 0;
            remote[t % RING] = 0;
            have_remote[t % RING] = true;
        }
        sent_upto = (uint32_t)delay;
        std::snprintf(status_text, sizeof status_text, "online - player %d", host_side ? 1 : 2);
        std::printf("[online] connected: player %d, input delay %d ticks\n", host_side ? 1 : 2, delay);
    }

    uint16_t& word(uint8_t* rdram, uint32_t addr) {
        return *reinterpret_cast<uint16_t*>(rdram + ((addr - 0x80000000u) ^ 2));
    }

    // The game state both copies must agree on: game globals (pads, fighters, round state) and the
    // random generator / match variables. Audio buffers and thread stacks are left out (they depend
    // on each PC's sound device timing).
    uint32_t state_hash(uint8_t* rdram) {
        // Left out: graphics frame slots (0x80169BC0-0x80169C5F, 0x80169C64-0x80169C6F) and the OS message
        // queues of the frame worker (0x80169CF8-0x80169E07) and the controller / timer threads
        // (0x80169E60-0x80169F9F): they follow each PC's own video and sound timing.
        static const uint32_t ranges[][2] = {
            { 0x8014C300, 0x8014C400 },   // pads, switch words, current process, animation counter
            { 0x80169800, 0x80169A80 },   // P1 fighter (health, meters, history, object)
            { 0x80169A84, 0x80169BC0 },   // (0x80169A80: set outside the logic tick, read at a varying moment)
            { 0x80169C60, 0x80169C64 },   // P2 health
            { 0x80169C70, 0x80169CF8 },   // P2 fighter
            { 0x80169E08, 0x80169E60 },   // P2 switch tables
            { 0x80169FA0, 0x8016A000 },   // both players' controller setups
            { 0x80257600, 0x80257800 },   // match variables, random generator
        };
        uint32_t h = 2166136261u;
        static const char* dump = std::getenv("MKT_NET_DUMP");   // tests: folder for the hashed bytes
        FILE* f = nullptr;
        if (dump) {
            char path[512];
            std::snprintf(path, sizeof path, "%s/%s_%06u.bin", dump, host_side ? "host" : "guest", tick);
            f = std::fopen(path, "wb");
        }
        for (const auto& r : ranges) {
            for (uint32_t a = r[0]; a < r[1]; a++) {
                uint8_t b = rdram[(a - 0x80000000u) ^ 3];
                h = (h ^ b) * 16777619u;
                if (f) std::fputc(b, f);
            }
        }
        if (f) {
            std::fclose(f);
            // and all of RDRAM in N64 byte order, to find which areas differ
            char path[512];
            std::snprintf(path, sizeof path, "%s/%s_%06u_ram.bin", dump, host_side ? "host" : "guest", tick);
            if (FILE* g = std::fopen(path, "wb")) {
                for (uint32_t a = 0; a < 0x420000; a++) std::fputc(rdram[a ^ 3], g);
                std::fclose(g);
            }
        }
        return h;
    }
}

bool mkt::net::active() { return state == State::Playing; }
bool mkt::net::is_host() { return host_side; }
const char* mkt::net::status() { return status_text; }
uint32_t mkt::net::desyncs() { return desync_count; }
void mkt::net::set_loopback_only(bool on) { loopback_only = on; }

bool mkt::net::host_listen(int port, int delay_ticks) {
    if (!wsa()) return false;
    host_side = true;
    delay = delay_ticks < 1 ? 1 : (delay_ticks > 30 ? 30 : delay_ticks);
    listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listen_sock == INVALID_SOCKET) return false;
    int one = 1;
    setsockopt(listen_sock, SOL_SOCKET, SO_REUSEADDR, (const char*)&one, sizeof one);
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_port = htons((u_short)port);
    a.sin_addr.s_addr = htonl(loopback_only ? INADDR_LOOPBACK : INADDR_ANY);
    if (bind(listen_sock, (sockaddr*)&a, sizeof a) || listen(listen_sock, 1)) {
        std::printf("[online] cannot listen on port %d (error %d)\n", port, WSAGetLastError());
        closesocket(listen_sock);
        listen_sock = INVALID_SOCKET;
        return false;
    }
    std::printf("[online] hosting on port %d, waiting for player 2\n", port);
    return true;
}

bool mkt::net::host_poll(int wait_ms) {
    if (listen_sock == INVALID_SOCKET) return false;
    fd_set r;
    FD_ZERO(&r);
    FD_SET(listen_sock, &r);
    timeval tv{ wait_ms / 1000, (wait_ms % 1000) * 1000 };
    if (select(0, &r, nullptr, nullptr, &tv) != 1) return false;
    SOCKET c = accept(listen_sock, nullptr, nullptr);
    if (c == INVALID_SOCKET) return false;
    set_mode(c, false, 5000);
    uint8_t type = 0;
    std::vector<uint8_t> p;
    bool ok = recv_msg(c, &type, p) && type == MSG_HELLO && p.size() == 16 && !std::memcmp(p.data(), MAGIC, 8);
    uint64_t their_rom = 0;
    if (ok) std::memcpy(&their_rom, p.data() + 8, 8);
    if (!ok || their_rom != mkt::rom_hash) {
        std::printf("[online] rejected a connection (%s)\n", ok ? "different ROM" : "not this game");
        closesocket(c);
        return false;
    }
    std::random_device rd;
    seed = rd() ^ (uint32_t)std::chrono::steady_clock::now().time_since_epoch().count();
    uint8_t st[5];
    st[0] = (uint8_t)delay;
    std::memcpy(st + 1, &seed, 4);
    sock = c;
    if (!send_msg(MSG_START, st, 5)) {
        closesocket(c);
        sock = INVALID_SOCKET;
        return false;
    }
    closesocket(listen_sock);
    listen_sock = INVALID_SOCKET;
    begin(c);
    return true;
}

bool mkt::net::host(int port, int delay_ticks, int timeout_s) {
    if (!host_listen(port, delay_ticks)) return false;
    auto start = std::chrono::steady_clock::now();
    while (!host_poll(200)) {
        if (timeout_s > 0 && std::chrono::steady_clock::now() - start > std::chrono::seconds(timeout_s)) {
            std::printf("[online] nobody joined within %d s\n", timeout_s);
            close();
            return false;
        }
    }
    return true;
}

bool mkt::net::join(const std::string& address, int timeout_s) {
    if (!wsa()) return false;
    host_side = false;
    std::string host = address, port = std::to_string(default_port);
    size_t colon = host.rfind(':');
    if (colon != std::string::npos) {
        port = host.substr(colon + 1);
        host = host.substr(0, colon);
    }
    addrinfo hints{}, * res = nullptr;
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(host.c_str(), port.c_str(), &hints, &res) || !res) {
        std::printf("[online] cannot find %s\n", host.c_str());
        return false;
    }
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    std::printf("[online] connecting to %s:%s ...\n", host.c_str(), port.c_str());
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
    connect(s, res->ai_addr, (int)res->ai_addrlen);
    freeaddrinfo(res);
    fd_set w;
    FD_ZERO(&w);
    FD_SET(s, &w);
    timeval tv{ timeout_s > 0 ? timeout_s : 10, 0 };
    if (select(0, nullptr, &w, nullptr, &tv) != 1) {
        std::printf("[online] no answer from %s:%s\n", host.c_str(), port.c_str());
        closesocket(s);
        return false;
    }
    set_mode(s, false, 15000);
    uint8_t hello[16];
    std::memcpy(hello, MAGIC, 8);
    std::memcpy(hello + 8, &mkt::rom_hash, 8);
    sock = s;
    uint8_t type = 0;
    std::vector<uint8_t> p;
    if (!send_msg(MSG_HELLO, hello, 16) || !recv_msg(s, &type, p) || type != MSG_START || p.size() != 5) {
        std::printf("[online] the host did not accept (is it running the same game?)\n");
        closesocket(s);
        sock = INVALID_SOCKET;
        return false;
    }
    delay = p[0];
    std::memcpy(&seed, p.data() + 1, 4);
    begin(s);
    return true;
}

void mkt::net::close() {
    if (sock != INVALID_SOCKET && state == State::Playing) {
        set_mode(sock, false, 1000);
        send_msg(MSG_BYE, nullptr, 0);
    }
    if (sock != INVALID_SOCKET) closesocket(sock);
    if (listen_sock != INVALID_SOCKET) closesocket(listen_sock);
    sock = listen_sock = INVALID_SOCKET;
    state = State::Off;
}

// Hook after func_80082B3C in the game's logic tick (func_80014450): this PC's own controller is in
// the P1 slot (it is controller 1 here); swap in both players' pads for this tick.
extern "C" void mkt_net_tick(uint8_t* rdram) {
    static const bool trace = std::getenv("MKT_TRACE") != nullptr;
    static uint32_t calls = 0;
    if (trace && ++calls % 600 == 0) std::printf("[tick] %u logic ticks at VI %u\n", calls, mkt::current_vi());
    if (state == State::Off) return;
    uint16_t& p1 = word(rdram, P1_WORD);
    uint16_t& p2 = word(rdram, P2_WORD);
    uint16_t mine_now = p1;
    if (state != State::Playing) {
        // Partner gone: this PC keeps its own player, the other side stands still.
        if (!host_side) { p2 = mine_now; p1 = 0; } else { p2 = 0; }
        return;
    }
    // Our pad for tick + delay is sampled now and sent once.
    while (sent_upto <= tick + (uint32_t)delay) {
        uint32_t t = sent_upto++;
        local[t % RING] = mine_now;
        uint8_t m[6];
        std::memcpy(m, &t, 4);
        std::memcpy(m + 4, &mine_now, 2);
        if (!send_msg(MSG_INPUT, m, 6)) { lose("send failed"); return; }
    }
    // Wait for the partner's pad for this tick (other game threads keep running meanwhile).
    auto wait_start = std::chrono::steady_clock::now();
    for (;;) {
        pump();
        if (state != State::Playing) { mkt_net_tick(rdram); return; }
        if (have_remote[tick % RING]) break;
        if (std::chrono::steady_clock::now() - wait_start > std::chrono::seconds(10)) { lose("partner not responding"); mkt_net_tick(rdram); return; }
        yield_self_1ms(rdram);
    }
    // The game's timers (move windows, press stamps: u16 0x8012C6A4, ~55 per second) come from a
    // counter the video-frame handler (func_800816F0) advances each frame while the mode (s16
    // 0x801B3D00) is below 3: u16 0x802AC74C, and 0x8012C6A4 = counter * 55 / 60. Online they follow
    // the lockstep tick instead, the same on both PCs whatever each one's frame timing.
    if ((int16_t)word(rdram, 0x801B3D00) < 3) game_clock++;
    word(rdram, 0x802AC74C) = (uint16_t)game_clock;
    word(rdram, 0x8012C6A4) = (uint16_t)((uint16_t)game_clock * 55u / 60u);
    uint16_t mine = local[tick % RING], theirs = remote[tick % RING];
    have_remote[tick % RING] = false;
    p1 = host_side ? mine : theirs;
    p2 = host_side ? theirs : mine;
    static FILE* inlog = [] {
        const char* d = std::getenv("MKT_NET_DUMP");
        if (!d) return (FILE*)nullptr;
        char path[512];
        std::snprintf(path, sizeof path, "%s/%s_inputs.txt", d, host_side ? "host" : "guest");
        return std::fopen(path, "w");
    }();
    if (inlog) { std::fprintf(inlog, "%u %04X %04X %u\n", tick, p1, p2, game_clock); std::fflush(inlog); }
    // Compare the game state every couple of seconds (hash of the state after the previous ticks).
    if (tick % HASH_EVERY == 0) {
        uint32_t h = state_hash(rdram);
        unsigned i = (tick / HASH_EVERY) & 63;
        my_hash_tick[i] = tick;
        my_hash[i] = h;
        uint8_t m[8];
        std::memcpy(m, &tick, 4);
        std::memcpy(m + 4, &h, 4);
        send_msg(MSG_HASH, m, 8);
    }
    for (unsigned i = 0; i < 64; i++) {
        if (my_hash_tick[i] == 0xFFFFFFFFu || my_hash_tick[i] != their_hash_tick[i]) continue;
        if (my_hash[i] != their_hash[i]) {
            desync_count++;
            std::printf("[online] DESYNC at tick %u (the two games differ)\n", my_hash_tick[i]);
            std::snprintf(status_text, sizeof status_text, "online - DESYNC at tick %u", my_hash_tick[i]);
        }
        my_hash_tick[i] = their_hash_tick[i] = 0xFFFFFFFFu;
    }
    tick++;
}

// Hook in func_80014824 (game reset) before it seeds the random generator from osGetTime: online,
// both PCs use the host's seed (a different one each reset, the same on both sides).
extern "C" void mkt_net_seed(recomp_context* ctx) {
    if (state == State::Off) return;
    // At 0x800148AC: a1 already holds the low half; the jal's delay slot makes a0 = t2 >> 16.
    uint32_t s = seed + resets++ * 0x9E3779B9u;
    ctx->r5 = (gpr)(int32_t)(int16_t)(s & 0xFFFF);
    ctx->r10 = (gpr)(int32_t)(s & 0xFFFF0000u);
}

// Hook at the start of func_8005A8D8 (the process scheduler's first step): it adds the video frames
// elapsed since the last run (u16 0x8012C69C, zeroed right after) to an animation counter. Online
// that is always one frame, as when the game keeps up on the console.
extern "C" void mkt_net_frames(uint8_t* rdram) {
    if (state == State::Off) return;
    word(rdram, 0x8012C69C) = 1;
}

// Hook in the video-frame handler (see mkt.toml): online, the frame counter the game timer is computed
// from stays at the lockstep value.
extern "C" void mkt_net_vi(uint8_t* rdram) {
    if (state == State::Off) return;
    word(rdram, 0x802AC74C) = (uint16_t)game_clock;
}
