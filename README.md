# sm3dl-switch

An unofficial native Nintendo Switch port of *Super Mario 3D Land*, built with [starboard-recomp](https://github.com/starboard-nx/starboard-recomp) and [starboard-ctr](https://github.com/starboard-nx/starboard-ctr).

> [!IMPORTANT]
> **No game files are included.** You must supply a decrypted copy of your own legally dumped game:
> - **Europe** v0 (`CTR-P-AREP`)
> - **Japan** v0 (`CTR-P-AREJ`)
> - **North America** v0.3.0 (`CTR-P-AREE`)
>
> Accepted formats: `.3ds`, `.cci`, `.cia`, `.cxi`, or an extracted folder. Encrypted dumps are rejected.

## Features

| | |
| --- | --- |
| **Display** | 1080p60 docked, 720p60 handheld, widescreen, single-screen HUD |
| **Controls** | Joy-Con and Pro Controller, right-stick camera, map and item shortcuts |
| **In-Game Menu** | Hold **L3 + R3** for graphics, controls, audio, and update settings |
| **Updates** | Check for and install new releases directly from the in-game menu |

## What you need

- A modded Nintendo Switch running **[Atmosphère](https://github.com/Atmosphere-NX/Atmosphere)** and the **[Homebrew Menu](https://github.com/switchbrew/nx-hbmenu)**
- A **decrypted** dump of your own copy of *Super Mario 3D Land* (see [Making a decrypted dump](#making-a-decrypted-dump) below)
- A Windows, macOS, or Linux computer

## Installation

1. **Download and extract**
   - Grab the latest archive for your OS from [Releases](https://github.com/starboard-nx/sm3dl-switch/releases) and extract it to a folder.

2. **Run `sm3dl-switch-setup`**
   - Place your decrypted `.3ds`, `.cci`, `.cia`, or `.cxi` file in that folder and double-click `sm3dl-switch-setup` (or drag your dump onto it).
   - Or from a terminal: `./sm3dl-switch-setup "/path/to/your-game.3ds"`

3. **Copy to your SD card**
   - Copy the generated `sd/switch` folder to the root of your Switch SD card and **merge** it with your existing `switch` folder.

4. **Launch with title override**
   - Hold **R** while starting any installed Switch game to open the Homebrew Menu with full RAM, then launch **Super Mario 3D Land**.
   - Do not launch from the **Album** (applet mode), as the port requires full memory.

> [!NOTE]
> On first run, your OS may warn that `sm3dl-switch-setup` is unsigned:
> - **Windows:** click **More info**, then **Run anyway**.
> - **macOS:** open **System Settings → Privacy & Security** and click **Open Anyway**.

## SD card layout

When installation is done, your SD card should look like this:

```text
sdmc:/
└── switch/
    └── sm3dl/
        ├── sm3dl.nro
        ├── resources.o2r
        ├── version.txt
        ├── config/
        ├── game/
        │   ├── code.bin
        │   ├── exheader.bin
        │   ├── icon.jpg
        │   ├── romfs.bin
        │   ├── sm3dl_native_process_manifest.json
        │   └── sm3dl_title_aot.so
        ├── savedata/
        ├── shadercache/
        └── logs/
```

## Making a decrypted dump

On a 3DS with [GodMode9](https://github.com/d0k3/GodMode9) (hold **Start** while powering on):

- **Cartridge:** open `[C:] GAMECART`, press **A** on `<TitleID>.trim.3ds`, and choose **Copy to 0:/gm9/out**. If `sm3dl-switch-setup` says the file is encrypted, press **A** on the copied file in `0:/gm9/out` and choose GodMode9's decrypt option.
- **Installed copy:** press **Home**, choose **Title manager** → `[A:] SD CARD` → the game → **Manage Title...** → **Build CIA (standard)**. A standard CIA is decrypted.

Copy the output file from `0:/gm9/out/` on your 3DS SD card to your computer and pass it to `sm3dl-switch-setup`.

## Controls

| Input | Action |
| --- | --- |
| **Left Stick / D-Pad** | Move |
| **Right Stick** | Camera |
| **L / R** | Switch world tabs on the map |
| **Minus / Plus** | Menu / Pause |
| **Hold L3 + R3** | Open port settings &amp; updater |

## Updating

Open the in-game menu (**hold L3 + R3**) and select **Update game** to check for and install the latest `sm3dl.nro` directly on the Switch. Your saves (`savedata/`), settings (`config/`), shader cache (`shadercache/`), and compiled game module (`game/sm3dl_title_aot.so`) stay untouched.

## Troubleshooting

- **Exits right after launching:** launch the Homebrew Menu using **title override** (hold **R** while starting a game), not the Album.
- **Setup says the dump is encrypted:** re-dump or decrypt the file in GodMode9 (see [Making a decrypted dump](#making-a-decrypted-dump)).
- **Brief pauses in a new level:** shaders compile once the first time an area or effect is seen and are saved to `shadercache/`, so later runs are smooth.
- **Black screen or graphics issues:** create a file named `sdmc:/switch/sm3dl/config/renderer` containing `opengl` to fall back from [`deko3d`](https://github.com/devkitPro/deko3d), and open an issue with the files in `sdmc:/switch/sm3dl/logs/` and `sdmc:/switch/sm3dl/boot-status.txt`.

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

Licensed under [GPL-3.0-or-later](LICENSE) · [Third-party notices](LICENSES/README.md) · [Corresponding source](SOURCE_OFFER.md). Not affiliated with Nintendo.
