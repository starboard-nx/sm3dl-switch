#!/usr/bin/env bash
# Thin per-game build wrapper for starboard-nx/sm3dl-switch.
# Delegates directly to the pinned deps/starboard-ctr/kit/build.sh with
# SM3DL's starboard-game.json and identity variables pre-configured.
set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)
CTR_KIT="$ROOT/deps/starboard-ctr/kit"

if [ ! -f "$CTR_KIT/build.sh" ]; then
  echo "error: deps/starboard-ctr is not initialised; run:" >&2
  echo "  git submodule update --init --recursive" >&2
  exit 2
fi

export STARBOARD_TITLE_NAME="Super Mario 3D Land"
export STARBOARD_TITLE_SLUG="sm3dl"
export STARBOARD_SD_DIR="switch/sm3dl"
export STARBOARD_NRO_NAME="sm3dl.nro"
export STARBOARD_PLUGIN_NAME="sm3dl_title_aot.so"
export STARBOARD_MANIFEST_NAME="sm3dl_native_process_manifest.json"
export STARBOARD_GAME_CONFIG="${STARBOARD_GAME_CONFIG:-$ROOT/kit/starboard-game.json}"
export STARBOARD_SUPPORTED_JSON="${STARBOARD_SUPPORTED_JSON:-$ROOT/kit/supported.json}"
export STARBOARD_CONFIG_DEFAULTS_DIR="${STARBOARD_CONFIG_DEFAULTS_DIR:-$ROOT/kit/config-defaults}"

# If a host-built starboard-recomp exists in deps/starboard-recomp, expose it automatically.
RECOMP_REL="$ROOT/deps/starboard-recomp/target/release"
if [ -z "${HOST_SM3DL_AOT_GEN:-}" ] && [ -x "$RECOMP_REL/sm3dl-aot-gen" ]; then
  export HOST_SM3DL_AOT_GEN="$RECOMP_REL/sm3dl-aot-gen"
fi
if [ -z "${HOST_STARBOARD_KIT_TOOLS:-}" ] && [ -x "$RECOMP_REL/starboard-kit-tools" ]; then
  export HOST_STARBOARD_KIT_TOOLS="$RECOMP_REL/starboard-kit-tools"
fi

exec bash "$CTR_KIT/build.sh" "$@"
