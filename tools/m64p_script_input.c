// Scripted controller plugin for mupen64plus (reference recordings only, never part of the port).
// Reads the same MKT_INPUT_SCRIPT format as the port (host/src/input_script.cpp, port 1 only):
//   "<vi>:<buttons>" (6 VIs) or "<vi>-<vi>:<buttons>", buttons A B Z L R START DU DD DL DR CU CD CL CR.
// The "VI" here is the number of controller-1 reads (the game reads the pads once per frame).
// Build (x64 Native Tools prompt): cl /nologo /O2 /LD m64p_script_input.c /Fe:mupen64plus-input-script.dll

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#define EXPORT __declspec(dllexport)

typedef struct { int Present; int RawData; int Plugin; int Type; } CONTROL;
typedef struct { CONTROL* Controls; } CONTROL_INFO;
typedef union { unsigned int Value; } BUTTONS;

typedef struct { unsigned from, to; unsigned short word; } Step;
static Step steps[4096];
static int nsteps;
static unsigned reads;
static LARGE_INTEGER t0, freq;

static void load(void) {
    const char* env = getenv("MKT_INPUT_SCRIPT");
    if (!env) return;
    char* text = _strdup(env);
    char* ctx = NULL;
    for (char* item = strtok_s(text, ",", &ctx); item && nsteps < 4096; item = strtok_s(NULL, ",", &ctx)) {
        char* colon = strchr(item, ':');
        if (!colon) continue;
        *colon = 0;
        Step s = { 0 };
        s.from = (unsigned)strtoul(item, NULL, 10);
        char* dash = strchr(item, '-');
        s.to = dash ? (unsigned)strtoul(dash + 1, NULL, 10) : s.from + 6;
        char* bctx = NULL;
        for (char* n = strtok_s(colon + 1, "+", &bctx); n; n = strtok_s(NULL, "+", &bctx)) {
            static const struct { const char* name; unsigned short bit; } map[] = {
                {"A", 0x8000}, {"B", 0x4000}, {"Z", 0x2000}, {"START", 0x1000}, {"DU", 0x0800}, {"DD", 0x0400},
                {"DL", 0x0200}, {"DR", 0x0100}, {"L", 0x0020}, {"R", 0x0010}, {"CU", 0x0008}, {"CD", 0x0004},
                {"CL", 0x0002}, {"CR", 0x0001} };
            for (int i = 0; i < 14; i++) if (!strcmp(n, map[i].name)) s.word |= map[i].bit;
        }
        steps[nsteps++] = s;
    }
    free(text);
}

EXPORT int PluginGetVersion(int* type, int* version, int* api, const char** name, int* caps) {
    if (type) *type = 4;               // M64PLUGIN_INPUT
    if (version) *version = 0x010000;
    if (api) *api = 0x020100;
    if (name) *name = "MKT script input (reference recordings)";
    if (caps) *caps = 0;
    return 0;
}
EXPORT int PluginStartup(void* core, void* ctx, void* debug) { (void)core; (void)ctx; (void)debug; load(); return 0; }
EXPORT int PluginShutdown(void) {
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    double s = (double)(t.QuadPart - t0.QuadPart) / (double)freq.QuadPart;
    fprintf(stderr, "[script-input] %u controller reads in %.1f s (%.1f per second)\n", reads, s, s > 0 ? reads / s : 0.0);
    return 0;
}
EXPORT void InitiateControllers(CONTROL_INFO info) {
    for (int i = 0; i < 4; i++) {
        info.Controls[i].Present = i == 0;
        info.Controls[i].RawData = 0;
        info.Controls[i].Plugin = 1;   // PLUGIN_NONE
        info.Controls[i].Type = 0;
    }
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&t0);
}
EXPORT void GetKeys(int control, BUTTONS* keys) {
    keys->Value = 0;
    if (control != 0) return;
    unsigned vi = reads++;
    unsigned short w = 0;
    for (int i = 0; i < nsteps; i++) if (vi >= steps[i].from && vi < steps[i].to) w |= steps[i].word;
    // N64 pad word (A B Z Start Du Dd Dl Dr | - - L R Cu Cd Cl Cr) -> mupen64plus BUTTONS bit order
    keys->Value = (unsigned)((w >> 8) | ((w & 0xFF) << 8));
}
EXPORT void ControllerCommand(int control, unsigned char* command) { (void)control; (void)command; }
EXPORT void ReadController(int control, unsigned char* command) { (void)control; (void)command; }
EXPORT int RomOpen(void) { return 1; }
EXPORT void RomClosed(void) {}
EXPORT void SDL_KeyDown(int keymod, int keysym) { (void)keymod; (void)keysym; }
EXPORT void SDL_KeyUp(int keymod, int keysym) { (void)keymod; (void)keysym; }
