# Mortal Kombat Trilogy PC: port notes

Mortal Kombat Trilogy (USA) (Rev 2), N64, Midway 1996/97. ROM 12 MiB big-endian `.z64`,
SHA-1 11f2488b21f9f7185c25905dd02c2955c35ad5c1, XXH3-64 0x37E3D9F33F9D7F7E, header
`MortalKombatTrilogy` / `NMKE` rev 2, CIC 6102, libultra 2.0D.

## How it is built
1. `tools/mktsyms.py baserom.z64 recomp/n64sym_good.txt,recomp/names_manual.txt recomp/mkt.syms.toml`
   splits the code into functions (`tools/splitter.py`, the WildWaters splitter made reusable):
   the main segment and every overlay that holds code, read from the game's overlay tables.
2. Names: `recomp/n64sym_good.txt` = n64sym (`Tools/N64 tools/n64sym`, MIT, analysis only) filtered
   to real function starts, unique names, more than 4 instructions; `recomp/names_manual.txt` adds
   and corrects by hand. Our SDK copy is libultra 2.0L; MKT's 2.0D was compiled too differently for
   `tools/libsig.py` (8 exact hits) or shape matching.
3. `N64Recomp mkt.toml` -> `RecompiledFuncs/`; `RSPRecomp recomp/aspMain.toml` (stock aspMain,
   byte-identical to WildWaters').
4. `build.cmd` (RT64 window build) / `build.cmd headless` (test build, no window or sound).

## Memory layout
- Entry 0x80001000: clears BSS 0x800FA5F0 (+0x1BB170), sp 0x802578C0, jumps to 0x80080B1C.
- Main segment ROM 0x1000 at 0x80001000: CPU code to 0x8009F260, then rspboot, Fast3D 2.0D,
  aspMain, then data to 0x800FA5F0.
- Overlay table A 0x800A1F60 (32 x {romStart, romEnd, vramStart, vramEnd, bssStart, bssEnd}),
  table B 0x800A27D4 (15, data only). 24 overlays hold code, mostly at 0x803F0F30 (stage / mode),
  0x803E1540 and 0x802B5B80. A20 and A21 open with pointer tables; their code is at the end.

## What the runtime needed
- **Overlays**: every overlay is loaded by func_80082EE0(rom, ram, size, flags), which reads the
  cartridge in 0x6000-byte pieces. A hook at its start (host/src/overlays.cpp) unloads overlay code
  the DMA overwrites and loads every code section inside the ROM range.
- **Polling loops**: game threads spin on words other threads change; the runtime only switches
  threads in OS calls. `tools/spinloops.py` finds fixed-address polling loops; each gets a hook calling
  mkt_spin (yield_self_1ms). Hooks go on the instruction the loop branches back to
  (func_8008140C loops to 0x80081474, not 0x80081470). The main loop's frame-slot wait is 0x80013F94.
- **Midway processes**: game objects run as cooperative processes switched by hand-written
  save/restore/swap/exec (0x80080964 / 0x8008099C / 0x800809F8 / 0x80080A84) that return through a
  saved $ra on another stack. host/src/midway_procs.cpp runs each context on a Windows fiber with its
  own recomp_context; a block that the game rewrote (new or retargeted process) starts a fresh fiber.
- **libultra leftovers**: three copies of the disable/restore-interrupt pair (two stubbed), exceptasm
  pieces ignored, RDB debug writers and __osSyncPutChars stubbed, __d_to_ull renamed (no runtime copy).
- **Audio**: empty audio tasks (data_size 0) end at once (aspMain would jump through garbage). The game
  sizes each frame as target - osAiGetLength; the host reports the SDL queue above a ~40 ms cushion,
  at most one buffer, as AI_LEN would (a larger value made the size negative and broke the audio code).
- **Audio buffer timing** (the "shhh" fix, 2026-12-10): func_80088FB0 hands the AI the buffer of the
  previous frame's audio task right after sending that task, because on hardware the AI reads it only
  when the playing buffer ends. The runtime runs RSP tasks on their own thread and copied the buffer at
  osAiSetNextBuffer, while the task was still writing it: old and new samples mixed, heard as a constant
  hiss of sound fragments. Each buffer belongs to one task (OSTask = buffer info block + 8), so a hook
  before osSpTaskStartGo (func_80081AA0, mkt_rsp_task_submit) marks the buffer busy, the aspMain wrapper
  (main.cpp) releases it when the task ends, and audio_output.cpp queues held buffers in order then.
  Result: the boot sound is the emulator's sample for sample (max difference 1); MKT_TRACE_AUDIO_RACE=1
  counts buffers that change after being copied (2 of 7200, at startup).
- Reference recordings: tools/m64p_wav_audio.c (mupen64plus audio plugin writing the AI buffers to
  M64P_WAV) and tools/m64p_script_input.c (MKT_INPUT_SCRIPT for mupen64plus), with mupen64plus 2.6.0 in
  Tools/N64 tools (reference only), --gfx dummy: no window, no sound. Our side: MKT_AUDIO_DUMP=<wav>.

## Controls
Fights use each player's Kontrol Konfigure table (options: Up + Start on the title, carousel ->
KONTROL KONFIGURE; P1 0x80169FB0, P2 0x80169FD8, edited by func_80010830). Defaults, both players:
A Low Punch, B High Punch, C-up High Kick, C-right Low Kick, C-left and R Block, C-down and L Run.
Switch bits: 0x04 Run, 0x08 Block, 0x10 HP, 0x20 HK, 0x40 LK, 0x80 LP, 0x100 (Z), 0x800 Start/pause,
0x1000 Up, 0x2000 Right, 0x4000 Down, 0x8000 Left. Outside modes 2/7 (0x80169924) the fixed table at
0x80169F60 is used (menus): A Run, B Block, C-left HP... (MKT_TRACE_SWITCHES=1 logs the words).
PC defaults (host/src/config.cpp, arcade layout HP BL HK / LP RN LK): pad Y HP, X LP, B HK, A LK,
RB/RT Block, LB/LT Run; keyboard U HP, J LP, O HK, L LK, I/Space Block, K/Shift Run, arrows/WASD move.

## Coverage so far (2026-12-10)
- Stable: 10 min and 25 min bot runs, 60 fps (35,974 VIs / 600 s), clean quit.
- Every fight-stage overlay loaded and played: MKT_TEST_STAGES=n replaces the arena argument of
  func_80008E30 (arena u16 0x802576C6; arena -> stage 0x800A2260; stage -> overlay 0x800A2424), arenas
  0-26 = overlays A00-A21 (A16 stage 0 also loads data overlay A31 via func_8000CCCC). Don't change the
  arena inside func_80009080: its caller has already picked the stage descriptor (crash = test artifact).
- Modes: 1P tower (several stages in a row), versus, 2 on 2 / 3 on 3 (team select data A22, A23).
- Hidden games (func_80039CFC, before each next match; both players in: u16 0x80169938 and 0x80169BD0
  == 1; match counter u16 0x802576BC; a new versus game resets the counter to 1 in func_80038914):
  counter 50 -> A29 at 0x802B5B80 = Pong ("You have reached the outer limits of the tournament..."),
  counter 100 -> A30 at 0x803E1540 = a Galaga-style shooter. Both played, then back to the fights.
  MKT_TEST_MATCHES=n sets the counter inside that check once both players are in.
- 8 Player Kombat: 8 fighters picked, "Battle 1" screen, MK Trilogy Tournament bracket advancing
  through fights.
- Every code overlay (24) has now loaded and run. The overlay hook only accepts an overlay at its
  linked address (8 Player streams an asset block that covers A30's ROM bytes into 0x801DC9C8).

## Online versus (host/src/netplay.cpp, mpdialogs.cpp, lan.c)
- Delay-based lockstep over TCP (port 7848, magic MKTNET01, ROM XXH3 checked), one step per game logic
  tick: hook after func_80082B3C in func_80014450 swaps both raw pad words (P1 0x8014C376 = host,
  P2 0x8014C374 = guest; each PC's own controller arrives in the P1 slot). Input delay 3 ticks.
- No state transfer (process fibers live outside RDRAM): the host waits for the partner, both boot
  together; both report two controllers (no "only 1 controller" notice).
- Determinism fixes: random seed at each reset (func_80014824 -> func_8006E384, from osGetTime) =
  host seed + reset count (the jal's delay slot reads $t2); the game timer u16 0x8012C6A4 (= counter
  0x802AC74C * 55 / 60, advanced by the video-frame handler func_800816F0 while s16 0x801B3D00 < 3)
  follows the lockstep tick (set at the tick hook, and put back in the handler at 0x8008174C); the
  scheduler's frames-elapsed u16 0x8012C69C is 1 at func_8005A8D8.
- State hash every 120 ticks over game globals / fighters / match variables, leaving out the graphics
  frame slots (0x80169BC0-0x80169C6F), OS message queues (0x80169CF8-0x80169E07, 0x80169E60-0x80169F9F)
  and 0x80169A80 (written outside the logic tick). MKT_NET_DUMP=<dir> writes the hashed bytes, all of
  RDRAM and the per-tick inputs of each side for diffing.
- UI: --mp host|join (Host / Join dialogs, LAN + Radmin finder on UDP 7847 with magic "MKT ", waiting
  box); --host [PORT] / --join ADDR[:PORT] / --delay N / --loopback for tests; --mp-selftest.

## Shutdown
librecomp releases RDRAM while a game thread may still run recompiled code; host/src/main.cpp's crash
handler parks a thread that faults on released RDRAM (process is exiting). Other faults still crash and
are logged. MKT_EXIT_STACK=1 prints the stack of a std::exit (e.g. "Failed to find function").

## Libraries
SDL2 2.32.10 (official VC build, N64 tools\SDL2-2.32.10) instead of RT64's bundled 2.26.3; RT64's static
library keeps its own 2.26.3 headers (SDL2 ABI is stable). SDL3 isn't usable while RT64/RecompFrontend
are SDL2. assets/controllerdb.txt = SDL_GameControllerDB 2026-12-03 + 48 N64 pad entries
(tools/merge_controllerdb.py). N64Recomp / N64ModernRuntime / rt64 / RecompFrontend / n64sym checked
up to date with upstream on 2026-12-10.

## Testing (hidden, muted)
- `tools/run_test.ps1 -Name x -Seconds N -Script "VI-VI:START,..." -Shots @(10,20)` (window build,
  off-screen, dummy audio; first run on a new install: `-Rom <path>`). `tools/capture.ps1` grabs frames.
- `tools/botscript.py SECONDS [--p2]` writes a fight-bot script.
- Test switches: MKT_TEST_GOD=1 (P1 health full), MKT_TEST_P2WEAK=1 (P2 at one point).
- Traces: MKT_TRACE (trace points), MKT_TRACE_DMA, MKT_TRACE_OVERLAYS, MKT_TRACE_PROCS,
  MKT_TRACE_SWITCHES, MKT_TRACE_AUDIO, MKT_STACKS=1 (every thread's stack before a --seconds quit).
- Known: quitting a --seconds run can fault in a polling thread after the runtime frees memory.
