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
    const sm3dl::coop::CoopHudSnapshot& snap, float partnerHeadAspect = 0.0F) noexcept;
// World Map 'x N' shift (3DS px before ClampCtrHudScale) that leaves P2's head
// the game's own icon-to-'x' gap; 21.5 when P1's icon was not measured.
[[nodiscard]] float Sm3dlCoopMapLivesValueShift(bool iconValid, float livesIconHeightFrac, float headAspect,
                                                float hudScale) noexcept;
// Bottom-left vertical toast lift (720p logical px) that keeps bottom-left
// status toasts flush left while stacking cleanly above the in-course Reserve
// Item ring; 0 outside active courses or when the gameplay HUD is hidden.
[[nodiscard]] float Sm3dlCoopToastBottomLeftLift720p(bool inCourseHudVisible, float hudScale) noexcept;
void RenderSm3dlCoopOverlayForTest(StarboardCtr::TitleOverlayCanvas& canvas,
                                   const sm3dl::coop::CoopHudSnapshot& snap,
                                   double seconds, float cameraZoom = 1.0F) noexcept;

} // namespace Sm3dlSwitch
