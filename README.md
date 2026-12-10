# Mortal Kombat Trilogy (N64) — PC native

Mortal Kombat Trilogy (Nintendo 64, USA Rev 2) running as a Windows program.
The game's MIPS code, the main program and all 24 code overlays, is translated to C ahead of time with N64Recomp and compiled into `MKTrilogyPC.exe`.
The N64 operating system is replaced by N64ModernRuntime, the graphics are drawn by RT64 (Direct3D 12) at your screen's resolution, and the audio microcode is recompiled with RSPRecomp.
No game data is included: you supply your own ROM.

| | |
|---|---|
| ![Title menu](docs/title.png) | ![Kitana in the Temple](docs/kitana.png) |
| ![Goro's Lair](docs/goros-lair.png) | ![The hidden Pong game](docs/pong.png) |

Features:
- The original game, unchanged: every mode (1-player tower, versus, 2 on 2, 3 on 3, 8 Player Kombat) and both hidden games.
- Two players on one PC, or online versus over LAN or Radmin VPN (games are found automatically).
- High-resolution rendering, any controller SDL2 knows, keyboard, fullscreen.

## Install

Run `MKT-PC-Native-Setup.exe`. It asks for your own Mortal Kombat Trilogy (USA) N64 ROM, Rev 2 (often named "V1.2"; `.z64`, `.n64` or `.v64`), checks it and stores it with the game's data. Nothing else is needed: the Visual C++ runtime is included.

Without the installer: start `MKTrilogyPC.exe` and pick the ROM in the launcher, or run `MKTrilogyPC.exe --import <rom>` once.

The ROM, settings and saves are kept in `%LOCALAPPDATA%\MKTrilogyPC` (uninstalling leaves them there).

## Play

Default controls follow the game's own Kontrol Konfigure layout (both players, changeable in the game's options and in the launcher's Controls menu):

| N64 | Does | Keyboard | Controller (by position) |
| --- | --- | --- | --- |
| Stick / D-pad | Move | arrows or WASD | D-pad or left stick |
| A | Low Punch | J | left (X on Xbox) |
| B | High Punch | U | top (Y on Xbox) |
| C-right | Low Kick | L | bottom (A on Xbox) |
| C-up | High Kick | O | right (B on Xbox) |
| C-left / R | Block | I / Space | right shoulder / right trigger |
| C-down / L | Run | K / Left Shift | left shoulder / left trigger |
| Start | Start, join, pause | Enter | Start |

| Key | Does |
|---|---|
| Alt+Enter or F11 | Fullscreen |
| Esc | The launcher menu (graphics, sound, controls) |

Player 2 presses Start to join a fight, the same as on the console.
Hidden games: after 50 versus matches in a row (without leaving versus), the game offers Pong; after 100, a space shooter.

## Controllers

Any controller SDL2 recognises works: Xbox, PlayStation, Switch Pro, N64-style USB pads and the pads in the SDL_GameControllerDB list bundled in `assets/controllerdb.txt`.
Each player's device is picked in the launcher's Controls menu.

## Online play

Online play is the game's own 2-player versus with the second player on another PC. Every PC needs the game with its own ROM.

> **Note:** online play has only been tested with two copies of the game on the same PC so far (10 minutes, no desync). It has not yet been tested between two different PCs over a network.

1. One person starts **Mortal Kombat Trilogy - host an online game** (or `Host Online.bat`). The dialog shows this PC's address (the Radmin VPN one when Radmin is running) with a Copy button, the port and the input delay. Windows may ask to allow the game through the firewall: allow it.
2. The other starts **Mortal Kombat Trilogy - join an online game** (or `Join Online.bat`). Games hosted on the same network or the same Radmin VPN network appear in the list by themselves and fill in the address; you can also type any address.
3. The game starts on both PCs at the same moment. The host is player 1, the partner player 2; each plays with their own controller or keyboard.

- Only the controls travel over the network (lockstep): both PCs run the whole game. The input delay (3 frames, about 50 ms, by default) hides the network delay; both sides use the host's value.
- Every 2 seconds both PCs compare a fingerprint of the game's state; a difference is reported in the log.
- The random numbers and the game's clocks are shared, so both PCs play exactly the same fight.
- If the connection drops, the other player's controls are released and you keep playing alone.
- A waiting host announces itself by UDP broadcast (port 7847) on every network adapter. The game connection is TCP port 7848 (changeable in the Host dialog); over the internet without Radmin VPN the host must forward it.

Command line: `MKTrilogyPC.exe --mp host|join` (the dialogs), `--host [PORT]`, `--join IP[:PORT]`, `--delay N`.

## Build

Needs Visual Studio 2022 or later with the C++ x64 tools (CMake and Ninja come with it), Python 3 with `capstone`, and your ROM as `baserom.z64` in this folder.
The libraries are checked out side by side in one folder (pass it as `N64_TOOLS`, default `..\..\Tools\N64 tools`):

| Folder | Source | Commit used |
|---|---|---|
| `N64ModernRuntime` (with its `N64Recomp` submodule) | github.com/N64Recomp/N64ModernRuntime | e4342ae |
| `N64Recomp` (the recompiler, built separately) | github.com/N64Recomp/N64Recomp | 598ce20 |
| `rt64` | github.com/rt64/rt64 | d9817c6 |
| `RecompFrontend` | github.com/N64Recomp/RecompFrontend | 2ddbfc8 |
| `SDL2-2.32.10` | SDL2-devel-2.32.10-VC.zip from libsdl.org | 2.32.10 |

```
python tools/mktsyms.py baserom.z64 recomp/n64sym_good.txt,recomp/names_manual.txt recomp/mkt.syms.toml
N64Recomp mkt.toml
RSPRecomp recomp/aspMain.toml
build.cmd
"%LOCALAPPDATA%\Programs\Inno Setup 6\ISCC.exe" installer\mkt.iss
```

`RecompiledFuncs/` is made from the ROM, so it is not in this repository. `build.cmd headless` makes a test build with no window, renderer or sound.

## How it is put together

| Part | What it is |
|---|---|
| `tools/mktsyms.py`, `tools/splitter.py` | Finds every function in the main segment and in each overlay that holds code (read from the game's two overlay tables) and writes the N64Recomp symbol file |
| `recomp/` | Function names (n64sym's libultra matches plus our own), the RSP microcode settings |
| `mkt.toml` | N64Recomp settings: stubs, ignored functions and the hooks below |
| `host/src/main.cpp` | Program start, ROM check, crash log |
| `host/src/overlays.cpp` | The game loads overlays with its own DMA routine; a hook there swaps the recompiled overlay code in and out |
| `host/src/midway_procs.cpp` | Midway's cooperative process system (hand-written stack switching) run on Windows fibers |
| `host/src/ultra_extras.cpp` | Polling-loop yields (found by `tools/spinloops.py`) and test switches |
| `host/src/audio_output.cpp` | Sound output through SDL2, with the audio-length report the game's mixer expects |
| `host/src/config.cpp`, `frontend.cpp` | Default controls, launcher, RT64 settings |
| `host/src/netplay.cpp`, `lan.c`, `mpdialogs.cpp` | Online lockstep, finding games on the network, Host and Join dialogs |
| `installer/mkt.iss` | The Windows installer |

`NOTES.md` has the details: memory layout, what the runtime needed, the controls tables, coverage and the online determinism fixes.

## Testing

Test runs are hidden and muted (`tools/run_test.ps1` starts the window build off-screen with dummy audio; `tools/botscript.py` writes a fighting-bot input script).
Checked: 10- and 25-minute bot runs at 60 fps; every fight stage (all 22 stage overlays); 1-player tower, versus, 2 on 2, 3 on 3 and 8 Player Kombat; both hidden games; two copies online for 10 minutes with no desync.

```
MKTrilogyPC.exe --mp-selftest              # creates the Host and Join dialogs unseen; a game announced on this PC must be listed
MKTrilogyPC.exe --host 17855 --loopback    # with: --join 127.0.0.1:17855 - two copies in lockstep
MKTrilogyPC.exe --import FILE              # checks a ROM and stores it
```

The exe icon (`host/res/mkt.ico`) is the game's own "Mortal Kombat Trilogy" title logo.

## Credits

Mortal Kombat Trilogy is by Midway. This port is built on [N64Recomp](https://github.com/N64Recomp/N64Recomp) (MIT), [N64ModernRuntime](https://github.com/N64Recomp/N64ModernRuntime) (GPL-3.0), [RecompFrontend](https://github.com/N64Recomp/RecompFrontend) (GPL-3.0), [RT64](https://github.com/rt64/rt64) (MIT) and SDL2 (zlib); n64sym (MIT) helped name the libultra functions. Because the program links GPL-3.0 code, this repository is GPL-3.0 (`LICENSE`); `licenses/` lists every component and its licence.
