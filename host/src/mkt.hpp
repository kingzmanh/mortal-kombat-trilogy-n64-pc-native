// MKT PC: shared declarations for the host program.
#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

#include "librecomp/game.hpp"
#include "ultramodern/input.hpp"
#include "ultramodern/renderer_context.hpp"

namespace mkt {
    inline constexpr const char* program_name = "Mortal Kombat Trilogy PC";
    inline constexpr const char8_t* program_id = u8"MKTrilogyPC";
    inline constexpr const char8_t* game_id = u8"mkt.n64.us.rev2";
    // XXH3-64 of Mortal Kombat Trilogy (USA) (Rev 2), big-endian .z64
    // (SHA-1 11f2488b21f9f7185c25905dd02c2955c35ad5c1).
    inline constexpr uint64_t rom_hash = 0x37E3D9F33F9D7F7EULL;

    // null_renderer.cpp: draws nothing (headless test runs).
    std::unique_ptr<ultramodern::renderer::RendererContext> create_null_renderer(
        uint8_t* rdram, ultramodern::renderer::WindowHandle window_handle, bool developer_mode);

    const char* rom_error_text(recomp::RomValidationError error);

    // frame_limit.cpp: optional display-list pacing (MKT_FPS=n, off by default).
    void frame_limit();

    // overlays.cpp: the recompiled code sections, and swapping overlay code in and out
    // when the game DMAs an overlay (hook on the game's DMA routine).
    void register_overlays();

    // input_script.cpp: MKT_INPUT_SCRIPT test input, ORed into the ports. True if a script is active.
    bool script_input(int port, uint32_t vi, uint16_t* buttons, float* x, float* y);
    uint32_t last_activity_vi();
    bool script_uses_port(int port);
    // main.cpp: VIs since boot.
    uint32_t current_vi();

    // audio_dump.cpp: MKT_AUDIO_DUMP=<file.wav> records the game's audio output.
    void audio_dump(const int16_t* samples, size_t sample_count);
    void audio_dump_frequency(uint32_t frequency);

#if defined(MKT_RT64)
    namespace frontend {
        inline int window_width = 0;
        inline int window_height = 0;
        void init(recomp::GameEntry& game);
        void set_callbacks(recomp::Configuration& cfg);
        ultramodern::input::connected_device_info_t get_connected_device_info(int controller_num);
    }
    namespace audio {
        void queue_samples(int16_t* samples, size_t sample_count);
        size_t get_frames_remaining();
        void set_frequency(uint32_t frequency);
        // SP task thread: an audio task (its OSTask in RDRAM) has finished; its buffer may play.
        void task_done(const uint8_t* task_block);
    }
    void init_config();
    // profiler.cpp: MKT_PROFILE_GFX=1 samples the renderer thread inside send_dl.
    void profiler_enter();
    void profiler_leave();
    // config.cpp: General > Two-player mode.
    bool two_player_mode();
#endif
}
