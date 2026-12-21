// Lightweight entry point header for SM3DL couch co-op hook wrapping.
// Keeping this decoupled from sm3dl_coop_hooks.h prevents editing co-op logic
// from recompiling sm3dl_native_game.cpp on incremental Switch builds.
#pragma once

#include "starboard_title_hooks.h"

namespace Sm3dlSwitch {

[[nodiscard]] StarboardCtr::TitleCheatsProvider WithSm3dlCoop(
    const StarboardCtr::TitleCheatsProvider& base) noexcept;

} // namespace Sm3dlSwitch
