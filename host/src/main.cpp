// MKT PC: native Windows port of Mortal Kombat Trilogy (N64, USA Rev 2). The game's MIPS
// code is statically recompiled to C (N64Recomp, main segment + overlays); libultra is
// replaced by N64ModernRuntime, the display lists are drawn by RT64, and the audio
// microcode is recompiled by RSPRecomp.
//
// Usage: MKTrilogyPC [--rom <rom.z64>] [--seconds N] [--headless]
//   --rom PATH   the game's ROM; needed once, it is then kept with the game's data
//   --seconds N  start the game directly and quit after N seconds (test runs)
//   --headless   no window, renderer, input or sound (test runs)

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

#include "recomp.h"
#include "librecomp/game.hpp"
#include "librecomp/rsp.hpp"
#include "ultramodern/ultramodern.hpp"

#include "mkt.hpp"
#include "netplay.hpp"
#include "mpdialogs.hpp"

#if defined(MKT_RT64)
#include "nfd.h"
#include "recompui/program_config.h"
#include "util/file.h"
#endif

#if defined(_WIN32)
#include <Windows.h>
#include <DbgHelp.h>
#include <csignal>

static uint8_t* crash_rdram = nullptr;

static void crash_write(const std::string& text) {
    std::fputs(text.c_str(), stderr);
    std::fflush(stderr);
    wchar_t exe[MAX_PATH];
    DWORD len = GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::filesystem::path log = (len > 0 && len < MAX_PATH) ? std::filesystem::path(exe).parent_path() / "crash.log"
                                                              : std::filesystem::path("crash.log");
    if (FILE* f = _wfopen(log.c_str(), L"a")) {
        std::fputs(text.c_str(), f);
        std::fputs("\n", f);
        std::fclose(f);
    }
}

static std::string stack_text(void* const* frames, USHORT count) {
    std::string out;
    HANDLE process = GetCurrentProcess();
    SymInitialize(process, nullptr, TRUE);
    alignas(SYMBOL_INFO) char buffer[sizeof(SYMBOL_INFO) + 256];
    SYMBOL_INFO* symbol = reinterpret_cast<SYMBOL_INFO*>(buffer);
    symbol->SizeOfStruct = sizeof(SYMBOL_INFO);
    symbol->MaxNameLen = 255;
    char line[512];
    for (USHORT i = 0; i < count; i++) {
        DWORD64 offset = 0;
        if (SymFromAddr(process, (DWORD64)frames[i], &offset, symbol)) {
            std::snprintf(line, sizeof(line), "  %s+0x%llx\n", symbol->Name, (unsigned long long)offset);
        } else {
            std::snprintf(line, sizeof(line), "  %p\n", frames[i]);
        }
        out += line;
    }
    return out;
}

static LONG WINAPI crash_handler(EXCEPTION_POINTERS* info) {
    // Quitting: librecomp joins its own threads and releases RDRAM while a game thread may still
    // be running recompiled code (it only stops game threads at OS calls). A fault on RDRAM that is
    // no longer allocated can only be that: park the thread quietly, the process is exiting anyway.
    if (crash_rdram != nullptr && info->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION &&
        info->ExceptionRecord->NumberParameters >= 2) {
        uintptr_t fault = (uintptr_t)info->ExceptionRecord->ExceptionInformation[1];
        MEMORY_BASIC_INFORMATION mbi{};
        if (fault >= (uintptr_t)crash_rdram && fault < (uintptr_t)crash_rdram + 0x20000000u &&
            VirtualQuery((void*)fault, &mbi, sizeof(mbi)) != 0) {
            if (mbi.State == MEM_FREE) {
                for (;;) Sleep(INFINITE);
            }
            char line[160];
            std::snprintf(line, sizeof(line), "[host] RDRAM fault: page state 0x%lX protect 0x%lX\n", mbi.State, mbi.Protect);
            std::fputs(line, stderr);
        }
    }
    char head[256];
    std::snprintf(head, sizeof(head), "[host] exception 0x%08lX at %p\n", info->ExceptionRecord->ExceptionCode,
        info->ExceptionRecord->ExceptionAddress);
    std::string report = head;
    if (info->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && info->ExceptionRecord->NumberParameters >= 2) {
        uintptr_t fault = (uintptr_t)info->ExceptionRecord->ExceptionInformation[1];
        std::snprintf(head, sizeof(head), "[host] %s %p (N64 address 0x%08X)\n",
            info->ExceptionRecord->ExceptionInformation[0] ? "writing" : "reading", (void*)fault,
            crash_rdram ? (uint32_t)(fault - (uintptr_t)crash_rdram + 0x80000000u) : 0u);
        report += head;
    }
    void* frames[32];
    frames[0] = info->ExceptionRecord->ExceptionAddress;
    USHORT count = 1 + CaptureStackBackTrace(0, 31, frames + 1, nullptr);
    report += stack_text(frames, count);
    crash_write(report);
    return EXCEPTION_CONTINUE_SEARCH;
}

static void abort_handler(int) {
    void* frames[40];
    USHORT count = CaptureStackBackTrace(1, 40, frames, nullptr);
    crash_write("[host] abort() (the console output just before gives the reason)\n" + stack_text(frames, count));
}

// librecomp calls std::exit when a jump target has no recompiled function ("Failed to find
// function"): atexit runs on that thread, so its stack shows the game function that jumped.
static void exit_stack() {
    static bool done = false;
    if (done) return;
    done = true;
    void* frames[40];
    USHORT count = CaptureStackBackTrace(1, 40, frames, nullptr);
    crash_write("[host] exit() called from:\n" + stack_text(frames, count));
}

static void install_crash_handler() {
    if (std::getenv("MKT_EXIT_STACK") != nullptr) std::atexit(exit_stack);
    SetUnhandledExceptionFilter(crash_handler);
    std::signal(SIGABRT, abort_handler);
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
}

#include <TlHelp32.h>
// MKT_STACKS=1 with --seconds: before quitting, print every thread's call stack (recompiled
// functions are named func_<vram>), to see where game threads wait or spin.
static void dump_all_stacks() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    HANDLE process = GetCurrentProcess();
    SymInitialize(process, nullptr, TRUE);
    THREADENTRY32 te{ sizeof(te) };
    DWORD self = GetCurrentThreadId(), pid = GetCurrentProcessId();
    for (BOOL ok = Thread32First(snap, &te); ok; ok = Thread32Next(snap, &te)) {
        if (te.th32OwnerProcessID != pid || te.th32ThreadID == self) continue;
        HANDLE th = OpenThread(THREAD_ALL_ACCESS, FALSE, te.th32ThreadID);
        if (!th) continue;
        SuspendThread(th);
        CONTEXT c{};
        c.ContextFlags = CONTEXT_FULL;
        if (GetThreadContext(th, &c)) {
            STACKFRAME64 sf{};
            sf.AddrPC.Offset = c.Rip; sf.AddrPC.Mode = AddrModeFlat;
            sf.AddrFrame.Offset = c.Rbp; sf.AddrFrame.Mode = AddrModeFlat;
            sf.AddrStack.Offset = c.Rsp; sf.AddrStack.Mode = AddrModeFlat;
            std::string out = "[stacks] thread " + std::to_string(te.th32ThreadID) + "\n";
            alignas(SYMBOL_INFO) char buffer[sizeof(SYMBOL_INFO) + 256];
            SYMBOL_INFO* sym = reinterpret_cast<SYMBOL_INFO*>(buffer);
            for (int i = 0; i < 24; i++) {
                if (!StackWalk64(IMAGE_FILE_MACHINE_AMD64, process, th, &sf, &c, nullptr,
                        SymFunctionTableAccess64, SymGetModuleBase64, nullptr) || sf.AddrPC.Offset == 0) break;
                sym->SizeOfStruct = sizeof(SYMBOL_INFO);
                sym->MaxNameLen = 255;
                DWORD64 off = 0;
                char line[400];
                if (SymFromAddr(process, sf.AddrPC.Offset, &off, sym)) {
                    std::snprintf(line, sizeof(line), "    %s+0x%llx\n", sym->Name, (unsigned long long)off);
                } else {
                    std::snprintf(line, sizeof(line), "    %p\n", (void*)sf.AddrPC.Offset);
                }
                out += line;
            }
            std::fputs(out.c_str(), stdout);
        }
        ResumeThread(th);
        CloseHandle(th);
    }
    CloseHandle(snap);
}
#else
static uint8_t* crash_rdram = nullptr;
static void install_crash_handler() {}
static void dump_all_stacks() {}
#endif

extern "C" void recomp_entrypoint(uint8_t* rdram, recomp_context* ctx);
// libultra's stock aspMain audio microcode, recompiled by RSPRecomp (recomp/aspMain.toml).
RspExitReason aspMain(uint8_t* rdram, uint32_t ucode_addr);

namespace {
    std::atomic<uint32_t> vi_count{0};
    bool headless = true;

    void on_init(uint8_t* rdram, recomp_context* ctx) {
        crash_rdram = rdram;
        // osCicId as IPL3 leaves it (CIC-NUS-6102, the usual one for this era).
        constexpr int32_t osCicId = (int32_t)0x80000310;
        MEM_W(osCicId, 0) = 6102;
    }

    // MKT sometimes starts an audio task with an empty command list (data_size 0). On the RSP
    // the task just ends; aspMain would read whatever DMEM holds and jump through it.
    RspExitReason empty_audio_task(uint8_t*, uint32_t) { return RspExitReason::Broke; }

    // The audio task the SP task thread is about to run (get_rsp_microcode and the run happen on
    // that thread, one after the other); when it ends, its buffer may be played (audio_output.cpp).
    const OSTask* running_audio_task = nullptr;

    void audio_task_finished() {
#if defined(MKT_RT64)
        if (running_audio_task != nullptr) {
            mkt::audio::task_done((const uint8_t*)running_audio_task);
        }
#endif
    }

    RspExitReason run_aspMain(uint8_t* rdram, uint32_t ucode_addr) {
        RspExitReason r = aspMain(rdram, ucode_addr);
        audio_task_finished();
        return r;
    }

    RspExitReason run_empty_audio_task(uint8_t* rdram, uint32_t ucode_addr) {
        RspExitReason r = empty_audio_task(rdram, ucode_addr);
        audio_task_finished();
        return r;
    }

    RspUcodeFunc* get_rsp_microcode(const OSTask* task) {
        if (task->t.type == M_AUDTASK) {
            running_audio_task = task;
            if (task->t.data_size == 0) {
                return run_empty_audio_task;
            }
            return run_aspMain;
        }
        std::fprintf(stderr, "[host] no RSP microcode for task type %u\n", (unsigned)task->t.type);
        return nullptr;
    }

    void null_queue_samples(int16_t* samples, size_t count) { mkt::audio_dump(samples, count); }
    size_t null_frames_remaining() { return 0; }
    void null_set_frequency(uint32_t frequency) { mkt::audio_dump_frequency(frequency); }
    void null_poll_input() {}
    bool null_get_input(int port, uint16_t* buttons, float* x, float* y) {
        *buttons = 0; *x = 0.0f; *y = 0.0f;
        if (mkt::net::active() && port != 0) return true;   // online: the partner's pad comes over the network
        return mkt::script_input(port, vi_count.load(), buttons, x, y) || port == 0;
    }
    void null_set_rumble(int, bool) {}
    ultramodern::input::connected_device_info_t null_device_info(int port) {
        if (port == 0 || mkt::script_uses_port(port) || (mkt::net::active() && port == 1)) {
            return { ultramodern::input::Device::Controller, ultramodern::input::Pak::None };
        }
        return { ultramodern::input::Device::None, ultramodern::input::Pak::None };
    }
    ultramodern::renderer::WindowHandle null_create_window(void*) { return {}; }

    void vi_callback() { ++vi_count; }
    void message_box(const char* msg) { std::fprintf(stderr, "[host] %s\n", msg); }

    std::filesystem::path exe_directory(const char* argv0) {
#if defined(_WIN32)
        wchar_t buffer[MAX_PATH];
        DWORD length = GetModuleFileNameW(nullptr, buffer, MAX_PATH);
        if (length > 0 && length < MAX_PATH) {
            return std::filesystem::path(buffer).parent_path();
        }
#endif
        return std::filesystem::absolute(argv0).parent_path();
    }
}

uint32_t mkt::current_vi() { return vi_count.load(); }

const char* mkt::rom_error_text(recomp::RomValidationError error) {
    switch (error) {
    case recomp::RomValidationError::FailedToOpen: return "The file couldn't be opened.";
    case recomp::RomValidationError::NotARom: return "The file isn't an N64 ROM.";
    case recomp::RomValidationError::IncorrectRom:
    case recomp::RomValidationError::IncorrectVersion:
        return "This isn't Mortal Kombat Trilogy (USA) (Rev 2) for the N64 (SHA-1 11f2488b21f9f7185c25905dd02c2955c35ad5c1).";
    default: return "The ROM couldn't be loaded.";
    }
}

int main(int argc, char** argv) {
#if defined(_WIN32) && defined(MKT_RT64)
    // The window build has no console (a Windows program). MKT_CONSOLE=1 opens one for the log.
    if (std::getenv("MKT_CONSOLE") != nullptr && AllocConsole()) {
        FILE* f = nullptr;
        freopen_s(&f, "CONOUT$", "w", stdout);
        freopen_s(&f, "CONOUT$", "w", stderr);
    }
#endif
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    install_crash_handler();
    std::filesystem::path rom_path, import_path;
    int seconds = 0;
    // Online versus: --host [PORT] / --join ADDRESS[:PORT], --delay N (ticks), --loopback (tests).
    bool net_host = false, net_loopback = false;
    int net_port = mkt::net::default_port, net_delay = mkt::net::default_delay, net_wait = 0;
    std::string net_join;
    int mp_mode = 0;   // --mp host|join: the Host / Join dialogs first (1 host, 2 join)
#if defined(MKT_RT64)
    headless = false;
#endif
    for (int i = 1; i < argc; i++) {
        if (std::strcmp(argv[i], "--rom") == 0 && i + 1 < argc) {
            rom_path = argv[++i];
        } else if (std::strcmp(argv[i], "--import") == 0 && i + 1 < argc) {
            import_path = argv[++i];
        } else if (std::strcmp(argv[i], "--seconds") == 0 && i + 1 < argc) {
            seconds = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--headless") == 0) {
            headless = true;
        } else if (std::strcmp(argv[i], "--host") == 0) {
            net_host = true;
            if (i + 1 < argc && argv[i + 1][0] != '-') net_port = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--join") == 0 && i + 1 < argc) {
            net_join = argv[++i];
        } else if (std::strcmp(argv[i], "--delay") == 0 && i + 1 < argc) {
            net_delay = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--net-wait") == 0 && i + 1 < argc) {
            net_wait = std::atoi(argv[++i]);
        } else if (std::strcmp(argv[i], "--mp-selftest") == 0) {
            return mkt::mp::selftest();
        } else if (std::strcmp(argv[i], "--mp") == 0 && i + 1 < argc) {
            mp_mode = std::strcmp(argv[++i], "join") == 0 ? 2 : 1;
        } else if (std::strcmp(argv[i], "--loopback") == 0) {
            net_loopback = true;
        } else if (argv[i][0] != '-' && rom_path.empty()) {
            rom_path = argv[i];
        }
    }
    // Test runs started from scripts can force headless mode without a flag.
    if (std::getenv("MKT_HEADLESS") != nullptr) {
        headless = true;
    }

    std::filesystem::current_path(exe_directory(argv[0]));
#if defined(MKT_RT64)
    if (!headless) {
        recompui::programconfig::set_program_id(mkt::program_id);
        recomp::register_config_path(recompui::file::get_app_folder_path());
    } else
#endif
    {
        recomp::register_config_path(exe_directory(argv[0]) / "mkt_data");
    }
    std::filesystem::create_directories(recomp::get_config_path());
    bool online = net_host || !net_join.empty() || mp_mode != 0;
    bool start_directly = headless || seconds > 0 || online;
    recomp::GameEntry game{};
    game.rom_hash = mkt::rom_hash;
    game.internal_name = "MortalKombatTrilogy "; // ROM header name (20 characters)
    game.display_name = "Mortal Kombat Trilogy";
    game.game_id = mkt::game_id;
    game.mod_game_id = "mkt";
    game.save_type = recomp::SaveType::AllowAll;
    game.is_enabled = true;
    game.entrypoint_address = (gpr)(int32_t)0x80001000u;
    game.entrypoint = recomp_entrypoint;
    game.on_init_callback = on_init;
#if defined(MKT_RT64)
    if (!headless && import_path.empty()) {
        mkt::frontend::init(game);
    }
#endif
    recomp::register_game(game);

    // --import FILE (the installer): check the ROM and keep it with the game's data, no window.
    // Exit code 0 = it is Mortal Kombat Trilogy (USA) Rev 2 and was stored.
    if (!import_path.empty()) {
        recomp::RomValidationError result = recomp::select_rom(import_path, mkt::game_id);
        std::printf("[import] %s\n", result == recomp::RomValidationError::Good ? "ROM stored" : mkt::rom_error_text(result));
        return result == recomp::RomValidationError::Good ? EXIT_SUCCESS : EXIT_FAILURE;
    }
    mkt::register_overlays();

    if (!rom_path.empty()) {
        recomp::RomValidationError result = recomp::select_rom(rom_path, mkt::game_id);
        if (result != recomp::RomValidationError::Good) {
            std::fprintf(stderr, "[host] %s\n", mkt::rom_error_text(result));
            return EXIT_FAILURE;
        }
    } else {
        recomp::check_all_stored_roms();
        if (start_directly && !recomp::is_rom_valid(mkt::game_id)) {
            std::fprintf(stderr, "[host] No ROM yet: run once with --rom <path to the Mortal Kombat Trilogy ROM>.\n");
#if defined(MKT_RT64)
            if (!headless) {
                MessageBoxA(nullptr, "The game's ROM is not set up yet. Start Mortal Kombat Trilogy once and pick your ROM in the launcher.",
                    "Mortal Kombat Trilogy", MB_OK | MB_ICONWARNING);
            }
#endif
            return EXIT_FAILURE;
        }
    }

    bool connected = false;
    if (mp_mode != 0) {
        // The Host / Join dialogs connect before the game boots; cancelling just closes the program.
        if (!mkt::mp::connect(mp_mode == 2, recomp::get_config_path() / "online.txt")) {
            return EXIT_SUCCESS;
        }
        connected = true;
    }

    std::vector<char*> runtime_argv{ argv[0] };
    if (start_directly) {
        runtime_argv.push_back((char*)"--game");
        runtime_argv.push_back((char*)"mkt");
    }

    recomp::Configuration cfg{};
    cfg.argc = (int)runtime_argv.size();
    cfg.argv = runtime_argv.data();
    cfg.project_version = recomp::Version{ 0, 1, 0 };
    cfg.rsp_callbacks.get_rsp_microcode = get_rsp_microcode;
    cfg.audio_callbacks = { null_queue_samples, null_frames_remaining, null_set_frequency };
    cfg.renderer_callbacks.create_render_context = mkt::create_null_renderer;
    cfg.input_callbacks = { null_poll_input, null_get_input, null_set_rumble, null_device_info };
    cfg.gfx_callbacks = { nullptr, null_create_window, nullptr };
    cfg.events_callbacks = { vi_callback, nullptr };
    cfg.error_handling_callbacks = { message_box };
#if defined(MKT_RT64)
    if (!headless) {
        cfg.audio_callbacks = { mkt::audio::queue_samples, mkt::audio::get_frames_remaining, mkt::audio::set_frequency };
        mkt::frontend::set_callbacks(cfg);
    }
#endif

    // Online: connect before the game boots (both PCs start it together, the host waits for the partner).
    if (online && !connected) {
        mkt::net::set_loopback_only(net_loopback);
        bool ok = net_host ? mkt::net::host(net_port, net_delay, net_wait) : mkt::net::join(net_join, net_wait > 0 ? net_wait : 10);
        if (!ok) {
            message_box(net_host ? "Nobody joined the game." : "Could not join the game (see the log for the reason).");
            return EXIT_FAILURE;
        }
    }

    std::thread timer;
    if (seconds > 0) {
        timer = std::thread([seconds] {
            std::this_thread::sleep_for(std::chrono::seconds(seconds));
            std::printf("[host] %d seconds elapsed, %u VIs; quitting\n", seconds, vi_count.load());
            if (std::getenv("MKT_STACKS") != nullptr) {
                dump_all_stacks();
            }
            ultramodern::quit();
        });
    }

    recomp::start(cfg);
    if (online) {
        std::printf("[online] %s, %u desyncs\n", mkt::net::status(), mkt::net::desyncs());
        mkt::net::close();
    }

#if defined(MKT_RT64)
    if (!headless) {
        NFD_Quit();
    }
#endif
    if (timer.joinable()) {
        timer.join();
    }
    return EXIT_SUCCESS;
}
