# Super Mario 3D Land — Nintendo Switch Port

A native Nintendo Switch port of *Super Mario 3D Land* built locally from your own
legally dumped, decrypted copy of the Nintendo 3DS game through static recompilation.
Rather than emulating the 3DS CPU at runtime, the build kit translates the game's
ARM32 executable into native AArch64 C++ and links it against a Switch runtime using
`libnx` and `deko3d`.

## Features

- Native Switch execution through static recompilation (ARM32 to AArch64) with
  full controller support (Joy-Con and Pro Controller, handheld and docked).
- Native `deko3d` GPU backend with widescreen presentation, single-screen HUD
  layout, optional 60 FPS frame interpolation, and an in-game settings menu.
- On-console GPU shader compilation on first use (cached on the SD card; no
  prebuilt shader pack is required).

## Important

We do not condone piracy. This repository contains **no ROMs, no game files, no
game code, no game assets, no firmware, no encryption keys, and no decryption
tools**. No prebuilt Switch executable (`.nro`) is distributed here.

You must supply a legally dumped, decrypted copy of your own game to build and
run this port.

This is an independent community project. It is not affiliated with, sponsored by,
or endorsed by Nintendo. *Super Mario 3D Land*, Nintendo 3DS, and Nintendo Switch
are trademarks of Nintendo.

## Building

A self-contained build kit (`kit/`) is being finalised to build the Switch
executable and SD card layout directly from your decrypted dump on your own
computer. Once merged, building will be a single script invocation (`kit/build.sh`)
that extracts what is needed locally, generates and compiles the AArch64 code,
and prepares the `sdmc:/switch/sm3dl/` folder for your console.

All game-specific outputs — translated code, game assets, the homebrew menu icon,
and cached shaders — are generated locally on your computer or console and are
never part of this repository.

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
