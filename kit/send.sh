#!/usr/bin/env bash
# Thin per-game Wi-Fi transfer wrapper for starboard-nx/sm3dl-switch.
# Delegates directly to deps/starboard-ctr/kit/send.sh with SM3DL defaults.
set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)
CTR_KIT="$ROOT/deps/starboard-ctr/kit"

if [ ! -f "$CTR_KIT/send.sh" ]; then
  echo "error: deps/starboard-ctr is not initialised; run:" >&2
  echo "  git submodule update --init --recursive" >&2
  exit 2
fi

export STARBOARD_TITLE_NAME="Super Mario 3D Land"
export STARBOARD_TITLE_SLUG="sm3dl"
export STARBOARD_SD_DIR="switch/sm3dl"
export STARBOARD_NRO_NAME="sm3dl.nro"

exec bash "$CTR_KIT/send.sh" "$@"
