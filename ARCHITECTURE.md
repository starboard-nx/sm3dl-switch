# sm3dl-switch Architecture

Thin per-game Nintendo Switch port repository for *Super Mario 3D Land* (Europe, North America, Japan, Korea, Taiwan, China), built on `deps/starboard-ctr` (shared 3DS runtime) and `deps/starboard-recomp` (ARM32-to-AArch64 static recompiler).

## Source Map

| File | Responsibility |
| --- | --- |
| `src/sm3dl_switch_hooks.h` | `RegisterSm3dlTitleHooks()`: title identity, `SelectSm3dlProfile`, `MiiSaveSlots` layout, Settings menu theme/rows, 154-entry DSP haptic table, cheats, and co-op provider/overlay registration |
| `src/sm3dl_cheats_entry.h` | Lightweight declaration header (`MakeSm3dlCheatsProvider`, `IsSm3dlGameplayHapticsSuppressed`) included by `sm3dl_switch_hooks.h` so cheat edits do not recompile `sm3dl_native_game.cpp` |
| `src/sm3dl_cheats.h` / `src/sm3dl_cheats_runtime.cpp` | Verified EUR/USA/JPN signatures (built-in cheats are off on Korea / Taiwan / China), RAM-only built-in cheats, stage/world tracking (`CurrentStageName`), course timer suppression, repeat Star Medal HUD pulse events, and out-of-line runtime provider (~1.9s cold compile) |
| `src/sm3dl_coop_entry.h` | Lightweight declaration header (`WithSm3dlCoop`) included by `sm3dl_switch_hooks.h` so co-op edits do not recompile `sm3dl_native_game.cpp` |
| `src/sm3dl_coop.h` / `src/sm3dl_coop_runtime.cpp` | Out-of-line SM3DL co-op runtime wiring, settings rows (`Two-player co-op (Experimental)`, `Player 2 damage`), Mario+Luigi / Luigi+Mario auto-pairing (`P2Character::AutoPartner`), HD Rumble events, interpolated HUD snapshots, and optional probe logging (`config/coop_probe=1`) |
| `src/sm3dl_coop_build.h` | Compile-time verified EUR/JPN and USA (`EU - 8`) guest addresses, a separate Korea / Taiwan / China table, 13 ExecuteTable capacity patches, 15 `GrabFilter` vtable slots, `ResourceSystem` category helpers, and region-invariant `PlayerTrigger`/`PlayerSeKeeper`/`PlayerAnimator` offsets |
| `src/sm3dl_coop_hooks.h` | Core 2-player hook engine (V1-V8): P2 spawn/despawn, `SceneHeapResource` opposite-character category lifecycle, `ScopeP2` `SaveFile::mIsLuigi` swap for authentic Luigi/Mario animations and voice lines, 3D World player-to-player head-stomp bounce + solid bump, bubble enter/pop SFX and character voice lines, shared camera framing, smooth soap-bubble glide/touch-pop/revive, shared lives + native HUD refresh, and P1-dead HUD suppression |
| `src/sm3dl_coop_input.h` | Maps universal `StarboardCtr::CoopPortInput` port 1 to SM3DL shadow controller bits and circle pad axes |
| `src/sm3dl_coop_overlay.h` / `src/sm3dl_coop_overlay.cpp` | Out-of-line native 3D World-style HUD (painted Nintendo Mario/Luigi head icons from `PictureFont20.bcfnt` with `CourseSelectMario.szs` fallback, clean single-pass `MarioFont32`, precomputed volumetric Fresnel soap bubble + glossy `(A)` pop cap, unified glossy `P1`/`P2` overhead badge, angled `[L]`+`[R]` Join Pill, and off-screen edge medallion) |
| `src/sm3dl_coop_probe.h` | Read-only diagnostic sampler for `COOP_PROBE` verification runs |
| `tests/sm3dl_*_tests.cpp` | Host unit tests for cheats (`sm3dl_cheats_tests`), co-op hooks (`sm3dl_coop_hooks_tests`), overlay rendering (`sm3dl_coop_overlay_tests`), provider wiring (`sm3dl_coop_provider_tests`), and route-A integration (`sm3dl_coop_route_a_tests`) |
| `kit/starboard-game.json` | Title metadata, supported dump hashes, and setup defaults |

## Common Developer Commands

```bash
# Run host unit tests
deps/starboard-ctr/tools/dev/starboard-dev.sh test sm3dl

# Incremental Switch emu/console NRO build + ELF hygiene check
deps/starboard-ctr/tools/dev/starboard-dev.sh build sm3dl emu
deps/starboard-ctr/tools/dev/starboard-dev.sh check-elf sm3dl emu

# Hidden macOS Ryujinx smoke run (auto-uses freshly staged dev NRO, --crop-ui crops, structured telemetry)
deps/starboard-ctr/tools/dev/run-ryujinx.sh \
  --game sm3dl --frames 180 --shots 60:60 \
  --crop-ui join_pill:1420,900,480,170 --dump-ui-draws 120 --config hitch_threshold_ms=17.0

# Inspect exact 3DS .bclyt bottom/top UI bounds directly from romfs.bin
python3 deps/starboard-ctr/tools/dev/inspect_3ds_layouts.py /path/to/romfs.bin --screen bottom
```
