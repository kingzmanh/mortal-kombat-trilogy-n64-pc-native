// WAV-writing audio plugin for mupen64plus (reference recordings only, never part of the port).
// Writes every buffer the game hands to the N64 audio interface (AI) to M64P_WAV (16-bit stereo),
// the same point our port's MKT_AUDIO_DUMP records, so the two files compare sample for sample.
// Nothing is played. Build (x64): cl /nologo /O2 /LD m64p_wav_audio.c /Fe:mupen64plus-audio-wav.dll

#include <stdio.h>
#include <stdlib.h>

#define EXPORT __declspec(dllexport)

typedef struct {
    unsigned char* RDRAM;
    unsigned char* DMEM;
    unsigned char* IMEM;
    unsigned int* MI_INTR_REG;
    unsigned int* AI_DRAM_ADDR_REG;
    unsigned int* AI_LEN_REG;
    unsigned int* AI_CONTROL_REG;
    unsigned int* AI_STATUS_REG;
    unsigned int* AI_DACRATE_REG;
    unsigned int* AI_BITRATE_REG;
    void (*CheckInterrupts)(void);
} AUDIO_INFO;

static AUDIO_INFO ai;
static FILE* out;
static unsigned rate = 22050, bytes;

static void header(void) {
    unsigned v;
    unsigned short h;
    fseek(out, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, out); v = 36 + bytes; fwrite(&v, 4, 1, out); fwrite("WAVEfmt ", 1, 8, out);
    v = 16; fwrite(&v, 4, 1, out); h = 1; fwrite(&h, 2, 1, out); h = 2; fwrite(&h, 2, 1, out);
    fwrite(&rate, 4, 1, out); v = rate * 4; fwrite(&v, 4, 1, out); h = 4; fwrite(&h, 2, 1, out); h = 16; fwrite(&h, 2, 1, out);
    fwrite("data", 1, 4, out); fwrite(&bytes, 4, 1, out);
    fseek(out, 0, SEEK_END);
}

EXPORT int PluginGetVersion(int* type, int* version, int* api, const char** name, int* caps) {
    if (type) *type = 3;               // M64PLUGIN_AUDIO
    if (version) *version = 0x010000;
    if (api) *api = 0x020000;
    if (name) *name = "WAV writer (reference recordings)";
    if (caps) *caps = 0;
    return 0;
}
EXPORT int PluginStartup(void* core, void* ctx, void* debug) {
    (void)core; (void)ctx; (void)debug;
    const char* path = getenv("M64P_WAV");
    if (path) { out = fopen(path, "wb"); if (out) header(); }
    return 0;
}
EXPORT int PluginShutdown(void) { if (out) { header(); fclose(out); out = NULL; } return 0; }
EXPORT int InitiateAudio(AUDIO_INFO info) { ai = info; return 1; }
EXPORT void AiDacrateChanged(int system) {
    unsigned clock = system == 1 ? 49656530u : system == 2 ? 48628316u : 48681812u;   // PAL, MPAL, NTSC
    rate = clock / (*ai.AI_DACRATE_REG + 1);
    if (out) header();
}
EXPORT void AiLenChanged(void) {
    if (!out) return;
    unsigned addr = *ai.AI_DRAM_ADDR_REG & 0xFFFFFF, len = *ai.AI_LEN_REG & 0x3FFF8;
    // mupen64plus keeps RDRAM as native 32-bit words: one stereo frame = right at +0, left at +2
    for (unsigned i = 0; i + 4 <= len; i += 4) {
        short* w = (short*)(ai.RDRAM + addr + i);
        short frame[2] = { w[1], w[0] };
        fwrite(frame, 2, 2, out);
    }
    bytes += len & ~3u;
    if ((bytes & 0xFFFF) < (len & ~3u)) header();   // keep the file valid if the run is stopped
}
EXPORT unsigned AiReadLength(void) { return 0; }
EXPORT void ProcessAList(void) {}
EXPORT int RomOpen(void) { return 1; }
EXPORT void RomClosed(void) { if (out) { header(); fflush(out); } }
EXPORT void SetSpeedFactor(int percent) { (void)percent; }
EXPORT void VolumeMute(void) {}
EXPORT void VolumeUp(void) {}
EXPORT void VolumeDown(void) {}
EXPORT int VolumeGetLevel(void) { return 0; }
EXPORT void VolumeSetLevel(int level) { (void)level; }
EXPORT const char* VolumeGetString(void) { return "WAV"; }
