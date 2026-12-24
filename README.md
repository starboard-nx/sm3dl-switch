# sm3dl-switch

An unofficial native Nintendo Switch port of *Super Mario 3D Land*, built with [starboard-recomp](https://github.com/starboard-nx/starboard-recomp) and [starboard-ctr](https://github.com/starboard-nx/starboard-ctr).

> [!IMPORTANT]
> **No game files are included.** You must supply a decrypted copy of your own legally dumped game:
> - **Europe** Rev 0 / Rev 1 / Rev 2 (`CTR-P-AREP`)
> - **North America** Rev 0 / Rev 1 (`CTR-P-AREE`)
> - **Japan** Rev 0 / Rev 1 / Rev 2 (`CTR-P-AREJ`)
> - **Korea** (`CTR-P-AREK`)
> - **Taiwan** (`CTR-P-AREW`)
> - **China** (`CTR-N-JREC`)
>
> Accepted formats: `.3ds`, `.cci`, `.cia`, `.cxi`, or an extracted folder. Encrypted dumps are rejected.

## Features

| | |
| --- | --- |
| **Performance** | Locked 1080p60 docked and 720p60 handheld with true 60 FPS 2D UI/menus, low input latency, and fast stage loading |
| **Visuals** | Native 16:9 widescreen with massively extended draw distance (no pop-in), 16:9 cutscene photo cards, a 3D-only Remaster Look on by default (FXAA, CAS sharpening and a neutral vibrance/bloom grade that keeps the original palette and leaves the HUD untouched; toggle it under **Display**), full Henriko 4K texture pack coverage (legacy-hash files included), Distance Fog slider, and Hide HUD |
| **Single-Screen UI** | Redesigned *Super Mario 3D World*-style HUD with full controller navigation for File Select, World Map, Reserve Item, and Photo Album |
| **Controls** | True 360-degree analog movement, Joy-Con and Pro Controller with custom remapping, right-stick camera, unified Invert Aim, handheld and docked gyro binocular aiming, and tuned HD Rumble |
| **Co-op** | Very experimental two-player local co-op as Mario and Luigi (**Settings > Controls**), with drop-in and drop-out, shared camera, shared lives, and bubbles |
| **Extras** | Save states (`L3 + L` / `L3 + R`), multi-pack [Azahar](https://github.com/azahar-emu/azahar)/Citra HD textures (`textures/`), LayeredFS mods (`mods/`), cheats (`cheats/`), in-game settings & updater (**Hold L3 + R3**), and settings menus in 12 languages |

## What you need

- A modded Nintendo Switch running **[Atmosphère](https://github.com/Atmosphere-NX/Atmosphere)** and the **[Homebrew Menu](https://github.com/switchbrew/nx-hbmenu)**
- A **decrypted** dump of your own copy of *Super Mario 3D Land* ([dumping guide](https://3ds.hacks.guide/dumping-titles-and-game-cartridges.html))
- A Windows, macOS, or Linux computer

## Installation

1. **Download and extract**
   - Grab the latest archive for your OS from [Releases](https://github.com/starboard-nx/sm3dl-switch/releases/latest) and extract it to a folder.

2. **Run `sm3dl-switch-setup`**
   - Place your decrypted `.3ds`, `.cci`, `.cia`, or `.cxi` file in that folder and run `sm3dl-switch-setup` (or drag your dump onto it).

3. **Copy to your SD card**
   - Copy the generated `sd/switch` folder to the root of your Switch SD card and merge it with your existing `switch` folder.

4. **Launch with title override**
   - Hold **R** while starting any installed Switch game to open the Homebrew Menu with full RAM, then launch **Super Mario 3D Land**.
   - Do not launch from the **Album** (applet mode), as the port requires full memory.

> [!NOTE]
> On first run, your OS may warn that `sm3dl-switch-setup` is unsigned:
> - **Windows:** click **More info**, then **Run anyway**.
> - **macOS:** open **System Settings > Privacy & Security** and click **Open Anyway**.

## SD card layout

When installation is done, your SD card should look like this:

```text
sdmc:/
└── switch/
    └── sm3dl/
        ├── sm3dl.nro
        ├── resources.o2r
        ├── version.txt
        ├── boot-status.txt
        ├── config/
        ├── cheats/
        ├── mods/
        ├── textures/
        ├── game/
        │   ├── code.bin
        │   ├── exheader.bin
        │   ├── icon.jpg
        │   ├── romfs.bin
        │   ├── sm3dl_native_process_manifest.json
        │   └── sm3dl_title_aot.so
        ├── savedata/
        ├── savestates/
        ├── shadercache/
        └── logs/
```

## Updating

Hold **L3 + R3** in-game and select **Update game** to download and install the latest `sm3dl.nro` directly on the Switch. Your saves, settings, shader cache, and compiled game module are kept.

## Troubleshooting

- **Exits right after launching:** open the Homebrew Menu using title override (hold **R** while starting a game), not the Album.
- **Setup says the dump is encrypted:** decrypt your dump with [GodMode9](https://github.com/d0k3/GodMode9) following the [3DS dumping guide](https://3ds.hacks.guide/dumping-titles-and-game-cartridges.html).
- **First launch takes a moment:** PC setup precompiles Switch shaders into `shadercache/` automatically. If that step was skipped or the cache was cleared, the Switch compiles them once on first launch and resumes if you close early.
- **Black screen or graphics issues:** create `sdmc:/switch/sm3dl/config/renderer` containing `opengl` to fall back from [`deko3d`](https://github.com/devkitPro/deko3d), and open an issue with `sdmc:/switch/sm3dl/logs/` and `sdmc:/switch/sm3dl/boot-status.txt`.

<details>
<summary>Building from source</summary>

Needs [Podman](https://podman.io) or [Docker](https://www.docker.com), and [Rust](https://rustup.rs). See the [starboard-ctr kit README](https://github.com/starboard-nx/starboard-ctr/blob/main/kit/README.md) for options.

```bash
git clone --recursive https://github.com/starboard-nx/sm3dl-switch.git
cd sm3dl-switch
kit/build.sh "/path/to/your-game.3ds"
```

On Windows with Docker Desktop, run `kit\build.cmd "C:\path\to\your-game.3ds"` or drag your dump onto `kit\build.cmd`.

</details>

---

> [!NOTE]
> Developed with assistance from Claude and Gemini.

Licensed under [GPL-3.0-or-later](LICENSE). See [LICENSES/README.md](LICENSES/README.md) for third-party notices and [SOURCE_OFFER.md](SOURCE_OFFER.md) for corresponding source. Not affiliated with Nintendo.
