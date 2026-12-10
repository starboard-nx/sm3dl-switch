# sm3dl-switch

An unofficial native port of the Nintendo 3DS game *Super Mario 3D Land* to the
Nintendo Switch homebrew environment. It is built on your own computer from your own
legally dumped, decrypted copy of the game through static recompilation: rather than
emulating the 3DS CPU at runtime, the build kit translates the game's ARM32
executable into native AArch64 code (straight to object files by default; C++ in the
slower optional builds) and links it against a Switch runtime using `libnx` and
`deko3d`.

## Features

- Native Switch execution through static recompilation (ARM32 to AArch64) with
  full controller support (Joy-Con and Pro Controller, handheld and docked).
- Native `deko3d` GPU backend with widescreen presentation, single-screen HUD
  layout, 60 pictures per second by frame interpolation (on by default; the game's
  logic runs at its own 30 steps per second), and an in-game settings menu.
- On-console GPU shader compilation on first use (cached on the SD card; no
  prebuilt shader pack is required).
- Fast, dependency-free setup (`sm3dl-switch-setup`) that compiles your dump's
  native title plugin locally in about a second, plus an opt-in one-tap
  **Check for updates** row in the Switch settings menu (no network activity
  until you choose it; HTTPS GitHub release allowlist, SHA-256 verification on
  SD, ABI check, and automatic relaunch).

## Important

We do not condone piracy. This repository contains **no ROMs, no game files, no
game code, no game assets, no firmware, no encryption keys, and no decryption
tools**. All game-specific outputs — translated code (`sm3dl_title_aot.so`),
game assets, the Homebrew Menu icon and title, and cached shaders — are
generated locally on your own computer or console from your own decrypted copy
of the game and are never distributed.

You must supply a legally dumped, decrypted copy of your own game to set up and
run this port. At the moment only the European release (v0) is supported; the
setup tool and build kit check the version and tell you if yours is a different
one.

This is an independent community project. It is not affiliated with, sponsored by,
or endorsed by Nintendo. *Super Mario 3D Land*, Nintendo 3DS, and Nintendo Switch
are trademarks of Nintendo.

## Quick Setup (No Dependencies)

If a release archive with `sm3dl-switch-setup` and the dump-free Switch runtime
(`sm3dl.nro`, containing zero game code or assets) is available on the Releases
page, you do not need Docker, Podman, Python, or a compiler:

```bash
sm3dl-switch-setup "/path/to/your game.3ds"   # or .cci, .cia, .cxi, or extracted folder
```

In about 1 second, `sm3dl-switch-setup` verifies your dump locally, compiles
your native AArch64 title plugin (`sm3dl_title_aot.so`), and writes a ready-to-copy
`switch/sm3dl/` folder (inside `out/` by default). Copy `out/switch` to the root
of your Switch SD card (merging into `/switch/sm3dl/`) and launch from the
Homebrew Menu using title override (hold **R** while starting any game) for full
memory.

To update later, open the in-game settings menu (hold **L3 + R3**) and choose
**Check for updates** — when a compatible runtime update is available, one tap
downloads, verifies, installs, and relaunches the game while keeping your saves,
settings, shaders, and locally compiled title plugin untouched.

## Building from Source

To build everything from source (or build a single static `.nro`), use the
self-contained build kit in [`kit/`](kit/README.md) with your own decrypted dump
(`.3ds`, `.cci`, `.cia`, `.cxi`, or an extracted folder with `code.bin`,
`exheader.bin`, `romfs.bin`, and `exefs/`). Everything runs locally inside a
container with devkitPro's Switch toolchain; nothing is uploaded.

- **Linux, macOS, or Windows (WSL2)** with Podman or Docker:

  ```bash
  kit/build.sh "/path/to/your game.3ds"
  ```

- **Windows** with Docker Desktop (WSL2 backend): double-click `kit\build.cmd`
  (or drag your dump onto it), or run from Command Prompt / PowerShell:

  ```bat
  kit\build.cmd "C:\path\to\your game.3ds"
  ```

The default kit build takes under 10 seconds (see [`kit/README.md`](kit/README.md),
"How long it takes"; the first run also prepares the toolchain). Copy
`out/sd/switch` to your Switch SD card's `switch` folder and launch the port
from the Homebrew Menu using title override (hold **R** while starting a game)
for full memory. See [`kit/README.md`](kit/README.md) for full prerequisites,
build options (`JOBS`, `NO_PREBUILT=1`, `PLUGIN_MODE=1`, `SEND_TO`), in-game
settings, and troubleshooting.

## Credits and Licences

This port is licensed under the GNU General Public License, version 3 or later
([`LICENSES/GPL-3.0.txt`](LICENSES/GPL-3.0.txt)). Full third-party notices and
component licences are collected in [`LICENSES/README.md`](LICENSES/README.md).

This codebase builds on the work of several upstream projects and authors:

- **coccofresco** and **Gustavo Henrique Rocha** — original 3DS static
  recompilation runtime, PICA frontend, and Switch port foundation.
- **Azahar** and **Citra** contributors (GPL-2.0-or-later) — PICA shader
  decompiler, DSP audio HLE, Y2R service logic, input mapping adaptations, and
  open-source replacement system archives.
- **nihstro** (BSD-3-Clause) — PICA shader instruction definitions.
- **libultraship** / **HarbourMasters** (MIT) — application host and graphics
  framework foundation.
- **devkitPro** and **switchbrew** — `devkitA64`, `libnx` (ISC), `deko3d` (zlib),
  and `uam`.
- **SDL2** & **SDL_GameControllerDB** (zlib), **Dear ImGui** (MIT),
  **Zstandard** (BSD-3-Clause), **nlohmann/json** (MIT), and **sys-clk** IPC
  definitions.
- **SwitchWaker** (MPL-2.0) and **Chronicle** — Switch threading and guard-page
  diagnostic techniques documented in [`LICENSES/README.md`](LICENSES/README.md).
