#pragma once

// Super Mario 3D World-style native couch co-op overlay for Super Mario 3D Land.
// Implemented out-of-line in sm3dl_coop_overlay.cpp for fast incremental rebuilds.

#include "starboard_title_overlay.h"

namespace sm3dl::coop {
struct CoopHudSnapshot;
}

namespace Sm3dlSwitch {

[[nodiscard]] StarboardCtr::TitleNativeOverlayProvider MakeSm3dlCoopOverlayProvider() noexcept;
[[nodiscard]] StarboardCtr::TitleOverlayInputResult EvaluateSm3dlCoopOverlayInputForTest(
    const StarboardCtr::TitleOverlayInput& input,
    const sm3dl::coop::CoopHudSnapshot& snap) noexcept;
void RenderSm3dlCoopOverlayForTest(StarboardCtr::TitleOverlayCanvas& canvas,
                                   const sm3dl::coop::CoopHudSnapshot& snap,
                                   double seconds) noexcept;

} // namespace Sm3dlSwitch
