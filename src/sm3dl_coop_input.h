#pragma once
// Player 2's controller, translated into Super Mario 3D Land's native button
// bits and calibrated circle-pad floats once per game frame.

#include "sm3dl_coop_hooks.h"
#include "starboard_coop_input.h"

#include <array>
#include <cmath>
#include <cstdint>

namespace Sm3dlSwitch {

namespace coop_input {

struct HidToGame {
    uint32_t Hid;
    uint32_t Game;
};

// Named SM3DL internal controller bits (matching Controller::mHold at +0x110).
inline constexpr uint32_t kGameBtnA = 0x1U;
inline constexpr uint32_t kGameBtnB = 0x2U;
inline constexpr uint32_t kGameBtnX = 0x8U;
inline constexpr uint32_t kGameBtnY = 0x10U;
inline constexpr uint32_t kGameBtnStart = 0x800U;
inline constexpr uint32_t kGameBtnSelect = 0x1000U;
inline constexpr uint32_t kGameBtnL = 0x2000U;
inline constexpr uint32_t kGameBtnR = 0x4000U;
inline constexpr uint32_t kGameBtnFaceMask = kGameBtnA | kGameBtnB | kGameBtnX | kGameBtnY;

// HID bit -> the game's controller bit. ZL and ZR count as L and R, matching
// Player 1's default shoulder mapping.
inline constexpr std::array<HidToGame, 19> kHidToGame{{
    {1U << 0U, kGameBtnA},          // A
    {1U << 1U, kGameBtnB},          // B
    {1U << 2U, kGameBtnSelect},     // Select
    {1U << 3U, kGameBtnStart},      // Start
    {1U << 4U, 0x80000U},           // D-pad right
    {1U << 5U, 0x40000U},           // D-pad left
    {1U << 6U, 0x10000U},           // D-pad up
    {1U << 7U, 0x20000U},           // D-pad down
    {1U << 8U, kGameBtnR},          // R
    {1U << 9U, kGameBtnL},          // L
    {1U << 10U, kGameBtnX},         // X
    {1U << 11U, kGameBtnY},         // Y
    {1U << 12U, 0x80U},             // HID bit 12
    {1U << 14U, kGameBtnL},         // ZL, as L
    {1U << 15U, kGameBtnR},         // ZR, as R
    {1U << 28U, 0x800000U},         // circle pad right
    {1U << 29U, 0x400000U},         // circle pad left
    {1U << 30U, 0x100000U},         // circle pad up
    {1U << 31U, 0x200000U},         // circle pad down
}};

inline constexpr float kStickInner = 40.0F;
inline constexpr float kStickOuter = 145.0F;

} // namespace coop_input

[[nodiscard]] constexpr uint32_t Sm3dlCoopGameBitsFromHid(uint32_t hid) noexcept {
    uint32_t game = 0U;
    for (const auto& e : coop_input::kHidToGame) {
        if ((hid & e.Hid) != 0U) {
            game |= e.Game;
        }
    }
    return game;
}

struct Sm3dlCoopStick {
    float X = 0.0F;
    float Y = 0.0F;
};

[[nodiscard]] inline Sm3dlCoopStick Sm3dlCoopStickFromCirclePad(int16_t x, int16_t y) noexcept {
    const float fx = static_cast<float>(x);
    const float fy = static_cast<float>(y);
    const float length = std::sqrt(fx * fx + fy * fy);
    if (!(length > coop_input::kStickInner)) {
        return {};
    }
    const float clipped = std::fmin(length, coop_input::kStickOuter);
    const float magnitude =
        (clipped - coop_input::kStickInner) / (coop_input::kStickOuter - coop_input::kStickInner);
    return {fx / length * magnitude, fy / length * magnitude};
}

[[nodiscard]] inline sm3dl::coop::Port1Frame Sm3dlCoopPort1FromInput(
    const StarboardCtr::CoopPortInput& in) noexcept {
    sm3dl::coop::Port1Frame frame;
    frame.Present = in.Joined && in.Connected;
    frame.Joined = in.Joined;
    frame.Connected = in.Connected;
    if (!frame.Present) {
        return frame;
    }
    frame.GameBits = Sm3dlCoopGameBitsFromHid(in.GuestButtons);
    const Sm3dlCoopStick stick = Sm3dlCoopStickFromCirclePad(in.CirclePadX, in.CirclePadY);
    frame.StickX = stick.X;
    frame.StickY = stick.Y;
    return frame;
}

[[nodiscard]] inline sm3dl::coop::Port1Frame Sm3dlCoopReadPort1(void* /*context*/) noexcept {
    return Sm3dlCoopPort1FromInput(StarboardCtr::ReadCoopPort(1U));
}

} // namespace Sm3dlSwitch
