# sm3dl-switch Architecture

Thin per-game Nintendo Switch port repository for *Super Mario 3D Land* (EUR v0, USA v0.3.0, JPN v0), built on `deps/starboard-ctr` (shared 3DS runtime) and `deps/starboard-recomp` (ARM32-to-AArch64 static recompiler).

## Source Map

| File | Responsibility |
| --- | --- |
| `src/sm3dl_switch_hooks.h` | `RegisterSm3dlTitleHooks()`: title identity, `SelectSm3dlProfile`, `MiiSaveSlots` layout, Settings menu theme/rows, 154-entry DSP haptic table, and cheat hook registration |
| `src/sm3dl_cheats.h` | Verified EUR/USA/JPN signatures, RAM-only built-in cheats, stage/world tracking (`CurrentStageName`), course timer suppression, and repeat Star Medal HUD pulse events |
| `tests/sm3dl_cheats_tests.cpp` | Host unit tests for signatures, stage tracking, and cheat hooks |
| `kit/starboard-game.json` | Title metadata, supported dump hashes, and setup defaults |

## Common Developer Commands

```bash
# Run host unit tests
deps/starboard-ctr/tools/dev/starboard-dev.sh test sm3dl

# Incremental Switch emu/console NRO build + ELF hygiene check
deps/starboard-ctr/tools/dev/starboard-dev.sh build sm3dl emu
deps/starboard-ctr/tools/dev/starboard-dev.sh check-elf sm3dl emu

# Hidden macOS Ryujinx smoke run with 1-shot 2D UI draw dump & annotated PNG
deps/starboard-ctr/tools/dev/run-ryujinx.sh \
  --game sm3dl --nro /path/to/sm3dl-emu-dev.nro \
  --frames 180 --shots 60:60 --dump-ui-draws 120 --config hitch_threshold_ms=17.0

# Inspect exact 3DS .bclyt bottom/top UI bounds directly from romfs.bin
python3 deps/starboard-ctr/tools/dev/inspect_3ds_layouts.py /path/to/romfs.bin --screen bottom
```
