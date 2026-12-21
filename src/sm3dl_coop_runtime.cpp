// Out-of-line runtime wiring for Super Mario 3D Land 3D World-style couch co-op.
#include "sm3dl_coop.h"

#include "sm3dl_coop_input.h"
#include "sm3dl_coop_probe.h"
#include "starboard_hd_rumble.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <span>
#include <string>

namespace Sm3dlSwitch {
namespace {

struct Sm3dlCoopRuntimeState {
    Sm3dlCoopRuntimeState() noexcept { Engine.SetEnabled(false); }
    sm3dl::coop::CoopHooks Engine{};
    sm3dl::coop::CoopProbe Probe{};
    bool ProbeChecked = false;
    bool ProbeEnabled = false;
    std::mutex HudLock{};
    sm3dl::coop::CoopHudSnapshot PrevHudSnapshot{};
    sm3dl::coop::CoopHudSnapshot HudSnapshot{};
    std::atomic<uint8_t> ModeMarker{0U};
};

inline void UpdateCoopModeMarker(Sm3dlCoopRuntimeState& state,
                                 bool enabled,
                                 const sm3dl::coop::CoopHudSnapshot& snap) noexcept {
    uint8_t mode = 0U;
    if (enabled) {
        if (snap.BubbledPlayer != 0U) {
            mode = 3U;
        } else if (snap.InCourse && snap.State == sm3dl::coop::P2State::Active) {
            mode = 2U;
        } else {
            mode = 1U;
        }
    }
    state.ModeMarker.store(mode, std::memory_order_relaxed);
}

inline const char* CoopModeMarkerName(uint8_t mode) noexcept {
    switch (mode) {
        case 1U: return "coop_enabled";
        case 2U: return "coop_active";
        case 3U: return "coop_bubble";
        default: return "solo";
    }
}

Sm3dlCoopRuntimeState& CoopState() noexcept {
    static Sm3dlCoopRuntimeState* state = new Sm3dlCoopRuntimeState();
    return *state;
}

bool CheckCoopProbeEnabled(Sm3dlCoopRuntimeState& state) noexcept {
    if (state.ProbeChecked) {
        return state.ProbeEnabled;
    }
    state.ProbeChecked = true;
    if (const char* env = std::getenv("SM3DL_COOP_PROBE"); env != nullptr && env[0] == '1') {
        state.ProbeEnabled = true;
        return true;
    }
#if defined(__SWITCH__)
    std::ifstream in("sdmc:/switch/sm3dl/config/coop_probe");
    if (in) {
        std::string val;
        if (std::getline(in, val) && !val.empty() && val[0] == '1') {
            state.ProbeEnabled = true;
        }
    }
#endif
    return state.ProbeEnabled;
}

void OnSm3dlCoopEvent(sm3dl::coop::CoopEvent ev, void* /*context*/) noexcept {
#if defined(__SWITCH__)
    switch (ev) {
        case sm3dl::coop::CoopEvent::ManualBubble:
            StarboardCtr::HdRumble::TriggerPreset(StarboardCtr::HdRumblePreset::CrispSnap, 0.55F, 0.55F);
            break;
        case sm3dl::coop::CoopEvent::RescueBubble:
            StarboardCtr::HdRumble::TriggerPreset(StarboardCtr::HdRumblePreset::WarpShimmer, 0.50F, 0.50F);
            break;
        case sm3dl::coop::CoopEvent::DeathBubble:
            StarboardCtr::HdRumble::TriggerPreset(StarboardCtr::HdRumblePreset::DamageHit, 0.72F, 0.72F);
            break;
        case sm3dl::coop::CoopEvent::PoppedByButton:
        case sm3dl::coop::CoopEvent::PoppedByTouch:
            StarboardCtr::HdRumble::TriggerPreset(StarboardCtr::HdRumblePreset::PowerUpSweep, 0.72F, 0.72F);
            break;
        case sm3dl::coop::CoopEvent::PlayerBounce:
            StarboardCtr::HdRumble::TriggerPreset(StarboardCtr::HdRumblePreset::CrispSnap, 0.62F, 0.62F);
            break;
        default:
            break;
    }
#else
    (void)ev;
#endif
}

StarboardCtr::TitleCheatsProvider& CoopWrappedProvider() noexcept {
    static StarboardCtr::TitleCheatsProvider base{};
    return base;
}

struct Sm3dlCoopCombinedRows {
    std::array<StarboardCtr::TitleCheatRowSpec, 24> Rows{};
    std::size_t Count = 0;
};

Sm3dlCoopCombinedRows& CoopCombinedRows() noexcept {
    static Sm3dlCoopCombinedRows rows{};
    return rows;
}

bool WrappedWantsUpdate() noexcept {
    const auto& base = CoopWrappedProvider();
    return base.Update != nullptr && (base.ShouldUpdate == nullptr || base.ShouldUpdate());
}

} // namespace

sm3dl::coop::CoopHudSnapshot Sm3dlCoopReadHudSnapshot(float visualAlpha) noexcept {
    sm3dl::coop::CoopHudSnapshot prev{};
    sm3dl::coop::CoopHudSnapshot curr{};
    {
        auto& s = CoopState();
        const std::lock_guard<std::mutex> lock(s.HudLock);
        prev = s.PrevHudSnapshot;
        curr = s.HudSnapshot;
    }
    if (visualAlpha >= 0.999F || visualAlpha < 0.0F ||
        !prev.InCourse || !curr.InCourse || !prev.CamValid || !curr.CamValid ||
        prev.StepSeq == 0U || curr.StepSeq != prev.StepSeq + 1U) {
        return curr;
    }
    namespace sc = starboard::coop;
    const auto lerpVec = [visualAlpha](sc::Vec3 a, sc::Vec3 b) noexcept -> sc::Vec3 {
        return a + (b - a) * visualAlpha;
    };
    const auto canBlend = [](sc::Vec3 a, sc::Vec3 b, float maxJump) noexcept -> bool {
        return sc::Length(b - a) <= maxJump;
    };
    if (canBlend(prev.CamEye, curr.CamEye, 600.0F) &&
        canBlend(prev.CamTarget, curr.CamTarget, 600.0F)) {
        curr.CamEye = lerpVec(prev.CamEye, curr.CamEye);
        curr.CamTarget = lerpVec(prev.CamTarget, curr.CamTarget);
        curr.CamUp = lerpVec(prev.CamUp, curr.CamUp);
        curr.CamFovY = prev.CamFovY + (curr.CamFovY - prev.CamFovY) * visualAlpha;
    }
    if (prev.BubblePosValid && curr.BubblePosValid &&
        prev.BubbledPlayer != 0U && prev.BubbledPlayer == curr.BubbledPlayer &&
        canBlend(prev.BubblePos, curr.BubblePos, 400.0F)) {
        curr.BubblePos = lerpVec(prev.BubblePos, curr.BubblePos);
    }
    if (prev.P1PosValid && curr.P1PosValid &&
        prev.BubbledPlayer != 1U && curr.BubbledPlayer != 1U &&
        canBlend(prev.P1Pos, curr.P1Pos, 300.0F)) {
        curr.P1Pos = lerpVec(prev.P1Pos, curr.P1Pos);
    }
    if (prev.P2PosValid && curr.P2PosValid &&
        prev.State == sm3dl::coop::P2State::Active &&
        curr.State == sm3dl::coop::P2State::Active &&
        canBlend(prev.P2Pos, curr.P2Pos, 300.0F)) {
        curr.P2Pos = lerpVec(prev.P2Pos, curr.P2Pos);
    }
    return curr;
}

bool Sm3dlCoopHandlesPc(uint32_t pc) noexcept {
    return CoopState().Engine.HandlesPc(pc);
}

bool Sm3dlCoopExecuteHook(uint32_t pc, StarboardCtr::TitleCheatGuestState& state,
                          const StarboardCtr::TitleCheatMemory& memory,
                          uint32_t* nextPc) noexcept {
    auto mem = memory;
    return CoopState().Engine.ExecuteHook(pc, state.r, mem, nextPc);
}

bool Sm3dlCoopWantsUpdate() noexcept {
    return CoopState().Engine.WantsUpdate();
}

void Sm3dlCoopUpdate(const StarboardCtr::TitleCheatMemory& memory) noexcept {
    auto& s = CoopState();
    auto mem = memory;
    s.Engine.Update(mem);
    {
        const std::lock_guard<std::mutex> lock(s.HudLock);
        const auto next = s.Engine.HudSnapshot();
        if (!next.InCourse) {
            s.PrevHudSnapshot = {};
        } else if (next.StepSeq != s.HudSnapshot.StepSeq) {
            s.PrevHudSnapshot = s.HudSnapshot;
        }
        s.HudSnapshot = next;
        UpdateCoopModeMarker(s, s.Engine.Enabled(), next);
    }
    if (CheckCoopProbeEnabled(s)) {
        const auto sample = s.Probe.Sample(mem, s.Engine);
        char line[768];
        if (s.Probe.FormatLiveLine(sample, line, sizeof(line), 60U) > 0) {
            std::fprintf(stderr, "%s\n", line);
            std::fflush(stderr);
        }
    }
}

void Sm3dlCoopNoteStateRestored() noexcept {
    CoopState().Engine.NoteStateRestored(nullptr);
}

bool Sm3dlCoopOnSettingChanged(std::string_view key, int valueIndex) noexcept {
    auto& s = CoopState();
    if (key == "coop_enabled") {
        s.Engine.SetEnabled(valueIndex == 1);
        StarboardCtr::SetCoopExtraPorts(valueIndex == 1 ? 1U : 0U);
        {
            const std::lock_guard<std::mutex> lock(s.HudLock);
            s.HudSnapshot.Enabled = (valueIndex == 1);
            UpdateCoopModeMarker(s, valueIndex == 1, s.HudSnapshot);
        }
        return true;
    }
    if (key == "coop_p2_damage") {
        s.Engine.SetPlayer2TakesDamage(valueIndex == 0);
        return true;
    }
    return false;
}

void Sm3dlCoopSetPort1Source(sm3dl::coop::CoopHooks::Port1Source source,
                             void* context) noexcept {
    CoopState().Engine.SetPort1Source(source, context);
}

StarboardCtr::TitleCheatsProvider WithSm3dlCoop(
    const StarboardCtr::TitleCheatsProvider& base) noexcept {
    auto& rows = CoopCombinedRows();
    if (base.Rows.size() + kSm3dlCoopRows.size() > rows.Rows.size()) {
        return base;
    }
    CoopWrappedProvider() = base;
    Sm3dlCoopSetPort1Source(&Sm3dlCoopReadPort1, nullptr);
    CoopState().Engine.SetEventCallback(&OnSm3dlCoopEvent, nullptr);
    rows.Count = 0;
    for (const auto& row : base.Rows) {
        rows.Rows[rows.Count++] = row;
    }
    for (const auto& row : kSm3dlCoopRows) {
        rows.Rows[rows.Count++] = row;
    }
    StarboardCtr::TitleCheatsProvider p = base;
    p.Rows = std::span<const StarboardCtr::TitleCheatRowSpec>(rows.Rows.data(), rows.Count);
    p.OnSettingChanged = [](std::string_view key, int valueIndex) noexcept {
        if (Sm3dlCoopOnSettingChanged(key, valueIndex)) {
            return;
        }
        if (const auto fn = CoopWrappedProvider().OnSettingChanged) {
            fn(key, valueIndex);
        }
    };
    p.ShouldUpdate = []() noexcept { return WrappedWantsUpdate() || Sm3dlCoopWantsUpdate(); };
    p.ResetIdleState = base.ResetIdleState;
    p.Update = [](const StarboardCtr::TitleCheatMemory& memory) noexcept {
        const auto& wrapped = CoopWrappedProvider();
        if (WrappedWantsUpdate()) {
            wrapped.Update(memory);
        } else if (wrapped.ResetIdleState != nullptr) {
            wrapped.ResetIdleState();
        }
        Sm3dlCoopUpdate(memory);
    };
    p.NoteStateRestored = []() noexcept {
        if (const auto fn = CoopWrappedProvider().NoteStateRestored) {
            fn();
        }
        Sm3dlCoopNoteStateRestored();
    };
    p.HandlesPc = [](uint32_t pc) noexcept {
        const auto fn = CoopWrappedProvider().HandlesPc;
        return Sm3dlCoopHandlesPc(pc) || (fn != nullptr && fn(pc));
    };
    p.ExecuteHook = [](uint32_t pc, StarboardCtr::TitleCheatGuestState& state,
                       const StarboardCtr::TitleCheatMemory& memory, uint32_t* nextPc) noexcept {
        if (Sm3dlCoopHandlesPc(pc)) {
            return Sm3dlCoopExecuteHook(pc, state, memory, nextPc);
        }
        const auto fn = CoopWrappedProvider().ExecuteHook;
        return fn != nullptr && fn(pc, state, memory, nextPc);
    };
    p.CurrentModeMarker = []() noexcept -> const char* {
        return CoopModeMarkerName(CoopState().ModeMarker.load(std::memory_order_relaxed));
    };
    p.FormatPerfMetrics = [](char* out, size_t size) noexcept -> size_t {
        if (out == nullptr || size == 0U) {
            return 0U;
        }
        const auto& s = CoopState();
        const auto& jit = s.Engine.CameraJitter();
        if (!s.Engine.Enabled() && jit.Steps == 0U) {
            return 0U;
        }
        const int n = std::snprintf(
            out, size,
            "coop=%u coop_cam_steps=%llu coop_cam_max=%.1f coop_cam_jumps=%llu coop_cam_flips=%llu",
            s.Engine.Enabled() ? 1U : 0U,
            static_cast<unsigned long long>(jit.Steps),
            static_cast<double>(jit.MaxStepDelta),
            static_cast<unsigned long long>(jit.JumpEvents),
            static_cast<unsigned long long>(jit.JitterFlips));
        return n > 0 ? static_cast<size_t>(n) : 0U;
    };
    return p;
}

const sm3dl::coop::HookStats& Sm3dlCoopStats() noexcept {
    return CoopState().Engine.Stats();
}

sm3dl::coop::P2State Sm3dlCoopPlayer2State() noexcept {
    return CoopState().Engine.State();
}

} // namespace Sm3dlSwitch
