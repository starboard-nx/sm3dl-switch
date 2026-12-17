# Corresponding source

The Super Mario 3D Land port is built from [starboard-nx/sm3dl-switch](https://github.com/starboard-nx/sm3dl-switch)
and its two submodules, at the commits this repository pins:

| Program | Built from |
| --- | --- |
| `sm3dl.nro` (the Switch program; no game code) | this repository and [`deps/starboard-ctr`](https://github.com/starboard-nx/starboard-ctr) |
| `sm3dl-switch-setup` | [`deps/starboard-recomp`](https://github.com/starboard-nx/starboard-recomp), with `kit/starboard-game.json` |
| `starboard-shader-pack` (host shader precompiler bundled in setup archives) | [`deps/starboard-ctr`](https://github.com/starboard-nx/starboard-ctr) (`tools/starboard-shader-pack`) |
| `sm3dl_title_aot.so` (the title plugin) | built on the player's computer from the player's own copy of the game |

All three repositories are licensed GPL-3.0-or-later (full text in
[`LICENSES/GPL-3.0.txt`](LICENSES/GPL-3.0.txt)). The third-party components of `sm3dl.nro` and
`sm3dl-switch-setup`, and their licence texts, are listed in [`LICENSES/README.md`](LICENSES/README.md).

No game files, game code, game assets or keys are distributed. The title plugin
contains code translated from the player's game; no licence in these
repositories covers that part, and it stays on the player's computer and SD card.

Each release names the commit it was built from (in its release notes and
`sm3dl-switch-release.json`) and embeds the release version (shown in the
Homebrew Menu and in the in-game settings menu). The release workflow
(`.github/workflows/release.yml`) sets SOURCE_DATE_EPOCH to the commit's time, so
building that commit again with the same kit image gives a byte-identical `sm3dl.nro`. Anyone who distributes a
program built from this source must offer its corresponding source as section 6
of the GPL requires.

This code descends from [TriAevum](https://github.com/coccofresco/TriAevum) by [coccofresco](https://github.com/coccofresco) and [Gustavo Henrique Rocha](https://github.com/GustavoHenriqueRocha), whose history and credits are kept.
