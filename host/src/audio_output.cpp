// SDL2 sound output. The game's audio thread hands over each buffer the audio
// microcode mixed (osAiSetNextBuffer) and paces itself by how much is still queued
// (osAiGetLength), so the SDL device runs in queue mode.
//
// Timing: MKT's audio thread hands the audio interface the buffer of the previous frame's audio
// task right after sending that task to the RSP, counting on the AI reading it only when the
// buffer playing now ends. The runtime runs RSP tasks on their own thread, so the buffer is often
// still being written when osAiSetNextBuffer comes; copying it then mixed old and new samples
// (a constant "shhh" of fragments). Each audio buffer belongs to one task (the task block is 8
// bytes after the buffer's info block, func_80088FB0), so a buffer is held while its task is
// submitted and not finished (mkt_rsp_task_submit / task_done), and queued in order after.

#include <chrono>
#include <cstdio>
#include <deque>
#include <mutex>
#include <vector>

#include <SDL.h>

#include "recompui/config.h"

#include "mkt.hpp"

namespace {
    constexpr int channels = 2;
    std::mutex audio_mutex;
    SDL_AudioDeviceID device = 0;
    std::vector<float> convert_buffer;
    uint32_t last_buffer_frames = 0;
    uint32_t output_frequency = 22050;

    // Audio buffers whose task is submitted and not finished (host pointers into RDRAM).
    std::vector<const int16_t*> busy;
    struct Pending {
        int16_t* samples;
        size_t count;
        std::chrono::steady_clock::time_point since;
    };
    std::deque<Pending> pending;
    size_t held_total = 0, late_total = 0;
    uint8_t* rdram_base = nullptr;

    bool is_busy(const int16_t* p) {
        for (const int16_t* b : busy) if (b == p) return true;
        return false;
    }

    void open_device(uint32_t frequency) {
        if (!SDL_WasInit(SDL_INIT_AUDIO) && SDL_InitSubSystem(SDL_INIT_AUDIO) != 0) {
            std::fprintf(stderr, "[audio] SDL audio init failed: %s\n", SDL_GetError());
            return;
        }
        if (device != 0) {
            SDL_CloseAudioDevice(device);
            device = 0;
        }
        SDL_AudioSpec want{};
        want.freq = (int)frequency;
        want.format = AUDIO_F32SYS;
        want.channels = channels;
        want.samples = 256;
        device = SDL_OpenAudioDevice(nullptr, 0, &want, nullptr, 0);
        if (device == 0) {
            std::fprintf(stderr, "[audio] SDL_OpenAudioDevice failed: %s\n", SDL_GetError());
            return;
        }
        SDL_PauseAudioDevice(device, 0);
    }

    // Copies one finished buffer to the dump and the device (audio_mutex held).
    void output(int16_t* samples, size_t sample_count) {
        // MKT_TRACE_AUDIO_RACE=1: did the previous buffer still change after we copied it?
        static const bool race_trace = SDL_getenv("MKT_TRACE_AUDIO_RACE") != nullptr;
        if (race_trace) {
            static int16_t* prev_ptr = nullptr;
            static std::vector<int16_t> prev_copy;
            static size_t checked = 0, changed = 0;
            if (prev_ptr != nullptr) {
                size_t diff = 0;
                for (size_t i = 0; i < prev_copy.size(); i++) diff += prev_ptr[i] != prev_copy[i];
                checked++;
                changed += diff != 0;
                if (checked % 300 == 0) {
                    std::printf("[audio-race] %zu of %zu buffers changed after we copied them; %zu held for their task, %zu sent late\n",
                        changed, checked, held_total, late_total);
                }
            }
            prev_ptr = samples;
            prev_copy.assign(samples, samples + sample_count);
        }
        mkt::audio_dump(samples, sample_count);
        if (device == 0) {
            return;
        }
        // RDRAM holds native-endian 32-bit words, so each stereo frame's two 16-bit samples
        // read back swapped: [i + 1] is the left channel and [i] the right.
        const float scale = static_cast<float>(recompui::config::sound::get_main_volume()) / (100.0f * 32768.0f);
        convert_buffer.resize(sample_count);
        for (size_t i = 0; i + 1 < sample_count; i += channels) {
            convert_buffer[i + 0] = samples[i + 1] * scale;
            convert_buffer[i + 1] = samples[i + 0] * scale;
        }
        last_buffer_frames = (uint32_t)(sample_count / channels);
        SDL_QueueAudio(device, convert_buffer.data(), (Uint32)(sample_count * sizeof(float)));
    }

    // Sends the held buffers whose task has finished, in order (audio_mutex held). A buffer whose
    // task never reports back (should not happen) goes out after 100 ms rather than block the sound.
    void flush() {
        auto now = std::chrono::steady_clock::now();
        while (!pending.empty()) {
            Pending& p = pending.front();
            if (is_busy(p.samples)) {
                if (now - p.since < std::chrono::milliseconds(100)) break;
                late_total++;
            }
            output(p.samples, p.count);
            pending.pop_front();
        }
    }
}

// Hook in func_80081AA0 before osSpTaskStartGo: every RSP task the game starts.
extern "C" void mkt_rsp_task_submit(uint8_t* rdram, uint32_t task_vaddr) {
    if (task_vaddr < 0x80000008u || task_vaddr >= 0x80800000u) return;
    uint32_t type = *(uint32_t*)(rdram + (task_vaddr - 0x80000000u));
    if (type != 2) return;   // M_AUDTASK
    uint32_t buffer = *(uint32_t*)(rdram + (task_vaddr - 8 - 0x80000000u));
    if (buffer < 0x80000000u || buffer >= 0x80800000u) return;
    std::lock_guard lock{audio_mutex};
    rdram_base = rdram;
    const int16_t* p = (const int16_t*)(rdram + (buffer - 0x80000000u));
    if (!is_busy(p)) busy.push_back(p);
}

// SP task thread, after an audio task ran (task_block = the OSTask in RDRAM): its buffer is complete.
void mkt::audio::task_done(const uint8_t* task_block) {
    std::lock_guard lock{audio_mutex};
    if (rdram_base == nullptr) return;
    uint32_t buffer = *(const uint32_t*)(task_block - 8);
    if (buffer < 0x80000000u || buffer >= 0x80800000u) return;
    const int16_t* p = (const int16_t*)(rdram_base + (buffer - 0x80000000u));
    for (size_t i = 0; i < busy.size(); i++) {
        if (busy[i] == p) {
            busy.erase(busy.begin() + (long)i);
            break;
        }
    }
    flush();
}

void mkt::audio::set_frequency(uint32_t frequency) {
    std::lock_guard lock{audio_mutex};
    std::printf("[audio] output frequency %u Hz\n", frequency);
    output_frequency = frequency ? frequency : 22050;
    open_device(frequency);
}

void mkt::audio::queue_samples(int16_t* samples, size_t sample_count) {
    // A frame is a few hundred samples; anything far larger is a broken length (never read it).
    if (sample_count == 0 || sample_count > 0x8000) {
        return;
    }
    std::lock_guard lock{audio_mutex};
    if (is_busy(samples) || !pending.empty()) {
        held_total += is_busy(samples);
        pending.push_back({ samples, sample_count, std::chrono::steady_clock::now() });
        flush();
    } else {
        output(samples, sample_count);
    }
    // MKT_TRACE_AUDIO=1: what is still queued.
    static const bool trace = SDL_getenv("MKT_TRACE_AUDIO") != nullptr;
    static uint64_t window = 0;
    if (trace && device != 0) {
        uint64_t now = SDL_GetTicks64();
        if (window == 0) window = now;
        if (now - window >= 1000) {
            std::printf("[audio] queued %u frames, %zu buffers held\n",
                SDL_GetQueuedAudioSize(device) / (unsigned)(channels * sizeof(float)), pending.size());
            window = now;
        }
    }
}

size_t mkt::audio::get_frames_remaining() {
    std::lock_guard lock{audio_mutex};
    if (device == 0) {
        return 0;
    }
    // MKT sizes each audio frame as (target - osAiGetLength): on hardware AI_LEN is at most what is
    // left of the buffer playing now. The SDL queue holds more than that (device buffering), and a
    // reported length above the game's target makes the size negative: it wraps to a huge 16-bit
    // count and the audio code then reads and writes far past its buffers. Report the queue (plus
    // buffers held for their task) above a ~40 ms cushion, never more than one buffer, as AI_LEN would.
    uint32_t queued = SDL_GetQueuedAudioSize(device) / (channels * sizeof(float));
    for (const Pending& p : pending) queued += (uint32_t)(p.count / channels);
    uint32_t cushion = output_frequency / 25;
    uint32_t over = queued > cushion ? queued - cushion : 0;
    return over < last_buffer_frames ? over : last_buffer_frames;
}
