#pragma once

// Thin non-template entry point for Super Mario 3D Land's built-in cheats
// provider. Keeps sm3dl_switch_hooks.h (and therefore sm3dl_native_game.cpp)
// free of the 2,500-line template implementation in sm3dl_cheats.h.

#include "starboard_title_hooks.h"

namespace Sm3dlSwitch {

[[nodiscard]] bool IsSm3dlGameplayHapticsSuppressed() noexcept;
[[nodiscard]] StarboardCtr::TitleCheatsProvider MakeSm3dlCheatsProvider() noexcept;
void Sm3dlInstallGraphicsDefaultsOutOfLine();

} // namespace Sm3dlSwitch
