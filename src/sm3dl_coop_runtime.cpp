// Out-of-line runtime wiring for Super Mario 3D Land 3D World-style couch co-op.
#include "sm3dl_coop.h"

#include "sm3dl_coop_input.h"
#include "sm3dl_coop_probe.h"
#include "starboard_hd_rumble.h"
#include "starboard_title_ui_i18n.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <span>
#include <string>

namespace Sm3dlSwitch {
namespace {

struct Sm3dlCoopRuntimeState {
    Sm3dlCoopRuntimeState() noexcept {
        Engine.SetEnabled(false);
        Engine.SetPort1(sm3dl::coop::Port1Frame{0U, 0.0F, 0.0F, false, false, false});
    }
    sm3dl::coop::CoopHooks Engine{};
    sm3dl::coop::CoopProbe Probe{};
    bool ProbeChecked = false;
    bool ProbeEnabled = false;
    std::mutex HudLock{};
    sm3dl::coop::CoopHudSnapshot LatestHudSnapshot{};
    sm3dl::coop::CoopHudSnapshot VisPrevHudSnapshot{};
    sm3dl::coop::CoopHudSnapshot VisCurrHudSnapshot{};
    uint64_t LastPublishedHudSeq = 0U;
    bool DelayedPipeline = false;
    bool HasVisCurr = false;
    std::atomic<uint32_t> HudFastFlagsBits{1U << 9U}; // P2Luigi=true default
    std::atomic<uint8_t> ModeMarker{0U};
    std::atomic<uint8_t> PortsAsked{0xFFU};  // what SetCoopExtraPorts last got
};

inline uint32_t PackHudFastFlags(const sm3dl::coop::CoopHudSnapshot& snap) noexcept {
    const Sm3dlCoopHudFastFlags f = Sm3dlCoopFastFlagsFromSnapshot(snap);
    uint32_t bits = 0U;
    if (f.Enabled) bits |= (1U << 0U);
    if (f.InCourse) bits |= (1U << 1U);
    if (f.HudInPlay) bits |= (1U << 2U);
    if (f.CamValid) bits |= (1U << 3U);
    if (f.InPause) bits |= (1U << 4U);
    if (f.InMap) bits |= (1U << 5U);
    if (f.Port1Joined) bits |= (1U << 6U);
    if (f.Port1Connected) bits |= (1U << 7U);
    if (f.SitsOut) bits |= (1U << 8U);
    if (f.P2Luigi) bits |= (1U << 9U);
    if (f.HasBubble) bits |= (1U << 10U);
    if (f.SameChar) bits |= (1U << 11U);
    if (f.NearOffscreenRisk) bits |= (1U << 12U);
    bits |= (static_cast<uint32_t>(f.PopBurstSeq16) << 16U);
    return bits;
}

inline void PublishHudFastFlagsLocked(Sm3dlCoopRuntimeState& s) noexcept {
    const auto& active = (s.DelayedPipeline && s.HasVisCurr) ? s.VisCurrHudSnapshot : s.LatestHudSnapshot;
    s.HudFastFlagsBits.store(PackHudFastFlags(active), std::memory_order_relaxed);
}

// Controller 2 is Player 2's only while co-op can run. On an unknown or
// modified game image the engine fails closed, the setting stays without
// effect, and the second controller stays with the runtime.
inline bool CoopCanRun(const Sm3dlCoopRuntimeState& state) noexcept {
    return state.Engine.Enabled() &&
           state.Engine.Support() != sm3dl::coop::BuildSupport::Unsupported;
}

inline void SyncCoopExtraPorts(Sm3dlCoopRuntimeState& state) noexcept {
    const uint8_t want = CoopCanRun(state) ? 1U : 0U;
    if (state.PortsAsked.exchange(want, std::memory_order_relaxed) != want) {
        StarboardCtr::SetCoopExtraPorts(want);
    }
}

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

void OnSm3dlCoopHapticMask(uint8_t mask, void* /*context*/) noexcept {
#if defined(__SWITCH__)
    StarboardCtr::HdRumble::SetActiveHapticPlayerMask(mask);
#else
    (void)mask;
#endif
}

void OnSm3dlCoopEvent(sm3dl::coop::CoopEvent ev, void* /*context*/) noexcept {
#if defined(__SWITCH__)
    const uint8_t mask = CoopState().Engine.LastEventPlayerMask();
    switch (ev) {
        case sm3dl::coop::CoopEvent::ManualBubble:
            StarboardCtr::HdRumble::TriggerPresetForPlayer(mask, StarboardCtr::HdRumblePreset::CrispSnap, 0.55F, 0.55F);
            break;
        case sm3dl::coop::CoopEvent::RescueBubble:
            StarboardCtr::HdRumble::TriggerPresetForPlayer(mask, StarboardCtr::HdRumblePreset::WarpShimmer, 0.50F, 0.50F);
            break;
        case sm3dl::coop::CoopEvent::DeathBubble:
            StarboardCtr::HdRumble::TriggerPresetForPlayer(mask, StarboardCtr::HdRumblePreset::DamageHit, 0.72F, 0.72F);
            break;
        case sm3dl::coop::CoopEvent::PoppedByButton:
        case sm3dl::coop::CoopEvent::PoppedByTouch:
            StarboardCtr::HdRumble::TriggerPresetForPlayer(mask, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.72F, 0.72F);
            break;
        case sm3dl::coop::CoopEvent::PlayerBounce:
            StarboardCtr::HdRumble::TriggerPresetForPlayer(mask, StarboardCtr::HdRumblePreset::CrispSnap, 0.62F, 0.62F);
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

void Sm3dlCoopOnVisualFrameCommitted(bool delayedPipeline) noexcept {
    auto& s = CoopState();
    const std::lock_guard<std::mutex> lock(s.HudLock);
    s.DelayedPipeline = delayedPipeline;
    const auto& eng = s.Engine.HudSnapshot();
    const auto& fresh =
        (eng.FrameSeq >= s.LatestHudSnapshot.FrameSeq) ? eng : s.LatestHudSnapshot;
    if (&fresh != &s.LatestHudSnapshot) {
        s.LatestHudSnapshot = fresh;
    }
    s.LastPublishedHudSeq = s.LatestHudSnapshot.FrameSeq;
    if (!s.LatestHudSnapshot.InCourse) {
        s.VisPrevHudSnapshot = {};
        s.VisCurrHudSnapshot = {};
        s.HasVisCurr = false;
        PublishHudFastFlagsLocked(s);
        return;
    }
    if (!s.HasVisCurr) {
        s.VisPrevHudSnapshot = {};
        s.VisCurrHudSnapshot = s.LatestHudSnapshot;
        s.HasVisCurr = true;
    } else if (s.LatestHudSnapshot.FrameSeq != s.VisCurrHudSnapshot.FrameSeq) {
        s.VisPrevHudSnapshot = s.VisCurrHudSnapshot;
        s.VisCurrHudSnapshot = s.LatestHudSnapshot;
    } else {
        // Duplicate/stationary commit (no new OnV6 snapshot): collapse Prev -> Curr
        // so the next interpolated frame (alpha=0.5) holds monotonically at Curr
        // instead of snapping backwards toward Step N-2.
        s.VisPrevHudSnapshot = s.VisCurrHudSnapshot;
    }
    PublishHudFastFlagsLocked(s);
}

Sm3dlCoopHudFastFlags Sm3dlCoopReadHudFastFlags() noexcept {
    const uint32_t bits = CoopState().HudFastFlagsBits.load(std::memory_order_relaxed);
    Sm3dlCoopHudFastFlags out{};
    out.Enabled = (bits & (1U << 0U)) != 0U;
    out.InCourse = (bits & (1U << 1U)) != 0U;
    out.HudInPlay = (bits & (1U << 2U)) != 0U;
    out.CamValid = (bits & (1U << 3U)) != 0U;
    out.InPause = (bits & (1U << 4U)) != 0U;
    out.InMap = (bits & (1U << 5U)) != 0U;
    out.Port1Joined = (bits & (1U << 6U)) != 0U;
    out.Port1Connected = (bits & (1U << 7U)) != 0U;
    out.SitsOut = (bits & (1U << 8U)) != 0U;
    out.P2Luigi = (bits & (1U << 9U)) != 0U;
    out.HasBubble = (bits & (1U << 10U)) != 0U;
    out.SameChar = (bits & (1U << 11U)) != 0U;
    out.NearOffscreenRisk = (bits & (1U << 12U)) != 0U;
    out.PopBurstSeq16 = static_cast<uint16_t>((bits >> 16U) & 0xFFFFU);
    return out;
}

sm3dl::coop::CoopHudSnapshot Sm3dlCoopReadHudSnapshot(float visualAlpha) noexcept {
    sm3dl::coop::CoopHudSnapshot prev{};
    sm3dl::coop::CoopHudSnapshot curr{};
    bool delayed = false;
    {
        auto& s = CoopState();
        const std::lock_guard<std::mutex> lock(s.HudLock);
        delayed = s.DelayedPipeline && s.HasVisCurr;
        if (!delayed) {
            return s.LatestHudSnapshot;
        }
        prev = s.VisPrevHudSnapshot;
        curr = s.VisCurrHudSnapshot;
    }
    if (visualAlpha >= 0.999F || visualAlpha < 0.0F ||
        !prev.InCourse || !curr.InCourse || !prev.CamValid || !curr.CamValid ||
        curr.StepSeq < prev.StepSeq || (curr.StepSeq - prev.StepSeq) > 2U) {
        return curr;
    }
    namespace sc = starboard::coop;
    const auto lerpVec = [visualAlpha](sc::Vec3 a, sc::Vec3 b) noexcept -> sc::Vec3 {
        return a + (b - a) * visualAlpha;
    };
    const auto canBlend = [](sc::Vec3 a, sc::Vec3 b, float maxJump) noexcept -> bool {
        return sc::Length(b - a) <= maxJump;
    };
    const bool camBlended =
        canBlend(prev.CamEye, curr.CamEye, 600.0F) &&
        canBlend(prev.CamTarget, curr.CamTarget, 600.0F);
    if (!camBlended) {
        // On a camera cut / warp jump (> 600u), keep 3D actor & bubble positions
        // locked to the post-cut camera instead of projecting half-blended world
        // coordinates through the snapped camera for one frame.
        return curr;
    }
    curr.CamEye = lerpVec(prev.CamEye, curr.CamEye);
    curr.CamTarget = lerpVec(prev.CamTarget, curr.CamTarget);
    curr.CamUp = lerpVec(prev.CamUp, curr.CamUp);
    curr.CamFovY = prev.CamFovY + (curr.CamFovY - prev.CamFovY) * visualAlpha;
    if (prev.BubblePosValid && curr.BubblePosValid &&
        prev.BubbledPlayer != 0U && prev.BubbledPlayer == curr.BubbledPlayer &&
        canBlend(prev.BubblePos, curr.BubblePos, 700.0F)) {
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
    SyncCoopExtraPorts(s);
    const auto& next = s.Engine.HudSnapshot();
    if (next.FrameSeq != s.LastPublishedHudSeq || (!next.InCourse && s.HasVisCurr)) {
        const std::lock_guard<std::mutex> lock(s.HudLock);
        s.LatestHudSnapshot = next;
        s.LastPublishedHudSeq = next.FrameSeq;
        if (!next.InCourse) {
            s.VisPrevHudSnapshot = {};
            s.VisCurrHudSnapshot = {};
            s.HasVisCurr = false;
        }
        UpdateCoopModeMarker(s, CoopCanRun(s), next);
        PublishHudFastFlagsLocked(s);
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
    auto& s = CoopState();
    StarboardCtr::SetCoopMotionOwnerPort(0U);
    s.Engine.NoteStateRestored(nullptr);
    const std::lock_guard<std::mutex> lock(s.HudLock);
    s.VisPrevHudSnapshot = {};
    s.VisCurrHudSnapshot = {};
    s.HasVisCurr = false;
    s.LastPublishedHudSeq = 0U;
    PublishHudFastFlagsLocked(s);
}

size_t Sm3dlCoopSaveStateBlob(uint8_t* out, size_t capacity) noexcept {
    if (out == nullptr || capacity < sizeof(sm3dl::coop::PersistBlock)) {
        return 0U;
    }
    const auto& engine = CoopState().Engine;
    if (engine.Player2() == 0U && engine.MapPlayer2() == 0U &&
        engine.MapCategoryAdded() == 0U && engine.CourseCategoryAdded() == 0U) {
        return 0U;
    }
    const sm3dl::coop::PersistBlock block = engine.SaveState();
    std::memcpy(out, &block, sizeof(block));
    return sizeof(block);
}

void Sm3dlCoopNoteStateRestoredWithBlob(const uint8_t* data, size_t size) noexcept {
    auto& s = CoopState();
    StarboardCtr::SetCoopMotionOwnerPort(0U);
    if (data != nullptr && size == sizeof(sm3dl::coop::PersistBlock)) {
        sm3dl::coop::PersistBlock block{};
        std::memcpy(&block, data, sizeof(block));
        s.Engine.NoteStateRestored(&block);
    } else {
        s.Engine.NoteStateRestored(nullptr);
    }
    const std::lock_guard<std::mutex> lock(s.HudLock);
    s.VisPrevHudSnapshot = {};
    s.VisCurrHudSnapshot = {};
    s.HasVisCurr = false;
    s.LastPublishedHudSeq = 0U;
    PublishHudFastFlagsLocked(s);
}

bool Sm3dlCoopOnSettingChanged(std::string_view key, int valueIndex) noexcept {
    auto& s = CoopState();
    if (key == "coop_enabled") {
        s.Engine.SetEnabled(valueIndex == 1);
        if (valueIndex != 1) {
            StarboardCtr::SetCoopMotionOwnerPort(0U);
        }
        SyncCoopExtraPorts(s);
        {
            const std::lock_guard<std::mutex> lock(s.HudLock);
            const bool canRun = CoopCanRun(s);
            s.LatestHudSnapshot.Enabled = canRun;
            if (s.HasVisCurr) {
                s.VisCurrHudSnapshot.Enabled = canRun;
            }
            s.LastPublishedHudSeq = 0U;
            UpdateCoopModeMarker(s, canRun, s.LatestHudSnapshot);
            PublishHudFastFlagsLocked(s);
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
    CoopState().Engine.SetHapticMaskCallback(&OnSm3dlCoopHapticMask, nullptr);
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
    p.SaveStateBlob = &Sm3dlCoopSaveStateBlob;
    p.NoteStateRestoredWithBlob = [](const uint8_t* data, size_t size) noexcept {
        if (const auto fn = CoopWrappedProvider().NoteStateRestored) {
            fn();
        }
        Sm3dlCoopNoteStateRestoredWithBlob(data, size);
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
        if (s.Engine.Enabled() && !CoopCanRun(s)) {
            const int n = std::snprintf(out, size, "coop=0 coop_build=unsupported");
            return n > 0 ? static_cast<size_t>(n) : 0U;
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

namespace {
using StarboardCtr::TitleUiTranslationEntry;
constexpr TitleUiTranslationEntry kTitleUi_de[] = {
    {"8-way (Original)", "8-Wege (Original)"},
    {"Always show coins", "M\xC3\xBCnzen immer anzeigen"},
    {"Analog movement", "Analoge Steuerung"},
    {"Assist option: No damage protects Player 2 from enemy hits", "Hilfsfunktion: Ohne Schaden sch\xC3\xBCtzt Spieler 2 vor Gegnern"},
    {"Boomerang", "Bumerangblume"},
    {"Fire Flower", "Feuerblume"},
    {"Freeze", "Anhalten"},
    {"Freeze + hide", "Anhalten + ausblenden"},
    {"Freeze timer", "Zeit anhalten"},
    {"Full 360", "Volle 360\xC2\xB0"},
    {"Full 360-degree analog stick movement instead of 8-way snapping", "Freie 360\xC2\xB0-Analogstick-Steuerung statt 8-Wege-Raster"},
    {"Ignore enemy and spike damage (pits and lava still kill)", "Schaden durch Gegner und Stacheln ignorieren (Abgr\xC3\xBCnde und Lava bleiben t\xC3\xB6""dlich)"},
    {"Infinite lives", "Unendliche Leben"},
    {"Invincible", "Unverwundbar"},
    {"Keep the coin counter visible in courses", "M\xC3\xBCnzz\xC3\xA4hler in Kursen dauerhaft einblenden"},
    {"Keep this item continuously available in the reserve slot", "Dieses Item dauerhaft im Reservefeld bereithalten"},
    {"Keep your lives at 99", "Leben dauerhaft bei 99 halten"},
    {"Mario & Luigi couch co-op (press L+R or SL+SR on controller 2)", "Mario & Luigi lokal zusammen (L+R oder SL+SR auf Controller 2 dr\xC3\xBC""cken)"},
    {"Mushroom", "Super-Pilz"},
    {"No damage", "Ohne Schaden"},
    {"P-Wing", "P-Fl\xC3\xBCgel"},
    {"Player 2 damage", "Spieler-2-Schaden"},
    {"Propeller Box", "Propeller-Box"},
    {"Reserve item", "Reserve-Item"},
    {"Statue Leaf", "Statuenblatt"},
    {"Stop the timer from counting down, or hide it", "Countdown der Zeit anhalten oder ausblenden"},
    {"Super Leaf", "Superblatt"},
    {"Super Star", "Superstern"},
    {"Two-player co-op (Experimental)", "2-Spieler-Koop (experimentell)"},
};
constexpr TitleUiTranslationEntry kTitleUi_fr[] = {
    {"8-way (Original)", "8 directions (original)"},
    {"Always show coins", "Toujours afficher les pi\xC3\xA8""ces"},
    {"Analog movement", "D\xC3\xA9placement analogique"},
    {"Assist option: No damage protects Player 2 from enemy hits", "Aide : Sans d\xC3\xA9g\xC3\xA2ts prot\xC3\xA8ge le joueur 2 des coups ennemis"},
    {"Boomerang", "Fleur boomerang"},
    {"Fire Flower", "Fleur de feu"},
    {"Freeze", "Figer"},
    {"Freeze + hide", "Figer + masquer"},
    {"Freeze timer", "Figer le chrono"},
    {"Full 360", "360\xC2\xB0 complet"},
    {"Full 360-degree analog stick movement instead of 8-way snapping", "D\xC3\xA9placement libre \xC3\xA0 360\xC2\xB0 au stick au lieu des 8 directions"},
    {"Ignore enemy and spike damage (pits and lava still kill)", "Ignorer les d\xC3\xA9g\xC3\xA2ts ennemis et piques (trous et lave restent mortels)"},
    {"Infinite lives", "Vies infinies"},
    {"Invincible", "Invincible"},
    {"Keep the coin counter visible in courses", "Garder le compteur de pi\xC3\xA8""ces visible dans les stages"},
    {"Keep this item continuously available in the reserve slot", "Garder cet objet disponible en permanence en r\xC3\xA9serve"},
    {"Keep your lives at 99", "Garder vos vies \xC3\xA0 99"},
    {"Mario & Luigi couch co-op (press L+R or SL+SR on controller 2)", "Coop locale Mario & Luigi (appuyez sur L+R ou SL+SR sur la manette 2)"},
    {"Mushroom", "Super champi"},
    {"No damage", "Sans d\xC3\xA9g\xC3\xA2ts"},
    {"P-Wing", "Aile P"},
    {"Player 2 damage", "D\xC3\xA9g\xC3\xA2ts joueur 2"},
    {"Propeller Box", "Bo\xC3\xAEte \xC3\xA0 h\xC3\xA9lice"},
    {"Reserve item", "Objet en r\xC3\xA9serve"},
    {"Statue Leaf", "Feuille statue"},
    {"Stop the timer from counting down, or hide it", "Arr\xC3\xAAter le compte \xC3\xA0 rebours ou le masquer"},
    {"Super Leaf", "Super feuille"},
    {"Super Star", "Super \xC3\xA9toile"},
    {"Two-player co-op (Experimental)", "Coop \xC3\xA0 2 joueurs (exp\xC3\xA9rimental)"},
};
constexpr TitleUiTranslationEntry kTitleUi_es[] = {
    {"8-way (Original)", "8 direcciones (original)"},
    {"Always show coins", "Mostrar siempre las monedas"},
    {"Analog movement", "Movimiento anal\xC3\xB3gico"},
    {"Assist option: No damage protects Player 2 from enemy hits", "Ayuda: Sin da\xC3\xB1o protege al jugador 2 de los golpes enemigos"},
    {"Boomerang", "Flor bumer\xC3\xA1n"},
    {"Fire Flower", "Flor de fuego"},
    {"Freeze", "Congelar"},
    {"Freeze + hide", "Congelar + ocultar"},
    {"Freeze timer", "Congelar tiempo"},
    {"Full 360", "360\xC2\xB0 completo"},
    {"Full 360-degree analog stick movement instead of 8-way snapping", "Movimiento anal\xC3\xB3gico libre de 360\xC2\xB0 en lugar de 8 direcciones"},
    {"Ignore enemy and spike damage (pits and lava still kill)", "Ignora el da\xC3\xB1o de enemigos y pinchos (abismos y lava siguen matando)"},
    {"Infinite lives", "Vidas infinitas"},
    {"Invincible", "Invencible"},
    {"Keep the coin counter visible in courses", "Mantiene visible el contador de monedas en los niveles"},
    {"Keep this item continuously available in the reserve slot", "Mantiene este objeto siempre disponible en la reserva"},
    {"Keep your lives at 99", "Mantiene tus vidas en 99"},
    {"Mario & Luigi couch co-op (press L+R or SL+SR on controller 2)", "Cooperativo local Mario y Luigi (pulsa L+R o SL+SR en el mando 2)"},
    {"Mushroom", "Superchampi\xC3\xB1\xC3\xB3n"},
    {"No damage", "Sin da\xC3\xB1o"},
    {"P-Wing", "Ala P"},
    {"Player 2 damage", "Da\xC3\xB1o del jugador 2"},
    {"Propeller Box", "Caja helic\xC3\xB3ptero"},
    {"Reserve item", "Objeto de reserva"},
    {"Statue Leaf", "Hoja estatua"},
    {"Stop the timer from counting down, or hide it", "Detiene la cuenta atr\xC3\xA1s del tiempo o la oculta"},
    {"Super Leaf", "Superhoja"},
    {"Super Star", "Superestrella"},
    {"Two-player co-op (Experimental)", "Cooperativo (2 jugadores, experimental)"},
};
constexpr TitleUiTranslationEntry kTitleUi_it[] = {
    {"8-way (Original)", "8 direzioni (originale)"},
    {"Always show coins", "Mostra sempre le monete"},
    {"Analog movement", "Movimento analogico"},
    {"Assist option: No damage protects Player 2 from enemy hits", "Aiuto: Nessun danno protegge il giocatore 2 dai nemici"},
    {"Boomerang", "Fiore boomerang"},
    {"Fire Flower", "Fiore di fuoco"},
    {"Freeze", "Blocca"},
    {"Freeze + hide", "Blocca + nascondi"},
    {"Freeze timer", "Blocca timer"},
    {"Full 360", "360\xC2\xB0 completo"},
    {"Full 360-degree analog stick movement instead of 8-way snapping", "Movimento analogico libero a 360\xC2\xB0 invece di 8 direzioni"},
    {"Ignore enemy and spike damage (pits and lava still kill)", "Ignora danni di nemici e spuntoni (dirupi e lava restano letali)"},
    {"Infinite lives", "Vite infinite"},
    {"Invincible", "Invincibile"},
    {"Keep the coin counter visible in courses", "Mantiene visibile il contatore delle monete nei livelli"},
    {"Keep this item continuously available in the reserve slot", "Mantiene questo strumento sempre pronto nello slot riserva"},
    {"Keep your lives at 99", "Mantiene le vite a 99"},
    {"Mario & Luigi couch co-op (press L+R or SL+SR on controller 2)", "Co-op locale Mario e Luigi (premi L+R o SL+SR sul controller 2)"},
    {"Mushroom", "Super Fungo"},
    {"No damage", "Nessun danno"},
    {"P-Wing", "Ala P"},
    {"Player 2 damage", "Danni giocatore 2"},
    {"Propeller Box", "Blocco elica"},
    {"Reserve item", "Strumento di riserva"},
    {"Statue Leaf", "Foglia statua"},
    {"Stop the timer from counting down, or hide it", "Ferma il conto alla rovescia o nascondilo"},
    {"Super Leaf", "Super Foglia"},
    {"Super Star", "Super Stella"},
    {"Two-player co-op (Experimental)", "Co-op 2 giocatori (sperimentale)"},
};
constexpr TitleUiTranslationEntry kTitleUi_nl[] = {
    {"8-way (Original)", "8 richtingen (origineel)"},
    {"Always show coins", "Munten altijd tonen"},
    {"Analog movement", "Analoge besturing"},
    {"Assist option: No damage protects Player 2 from enemy hits", "Hulpoptie: Geen schade beschermt speler 2 tegen vijanden"},
    {"Boomerang", "Boemerangbloem"},
    {"Fire Flower", "Vuurbloem"},
    {"Freeze", "Bevriezen"},
    {"Freeze + hide", "Bevriezen + verbergen"},
    {"Freeze timer", "Timer bevriezen"},
    {"Full 360", "Volledige 360\xC2\xB0"},
    {"Full 360-degree analog stick movement instead of 8-way snapping", "Vrije 360\xC2\xB0-besturing met de stick in plaats van 8 richtingen"},
    {"Ignore enemy and spike damage (pits and lava still kill)", "Negeer schade van vijanden en stekels (kuilen en lava blijven dodelijk)"},
    {"Infinite lives", "Oneindige levens"},
    {"Invincible", "Onkwetsbaar"},
    {"Keep the coin counter visible in courses", "Houd de muntenteller zichtbaar in levels"},
    {"Keep this item continuously available in the reserve slot", "Houd dit item altijd beschikbaar in het reservevak"},
    {"Keep your lives at 99", "Houd je levens op 99"},
    {"Mario & Luigi couch co-op (press L+R or SL+SR on controller 2)", "Mario & Luigi lokale co-op (druk op L+R of SL+SR op controller 2)"},
    {"Mushroom", "Superpaddenstoel"},
    {"No damage", "Geen schade"},
    {"P-Wing", "P-vleugel"},
    {"Player 2 damage", "Schade speler 2"},
    {"Propeller Box", "Propellerdoos"},
    {"Reserve item", "Reserve-item"},
    {"Statue Leaf", "Standbeeldblad"},
    {"Stop the timer from counting down, or hide it", "Stop het aftellen van de timer of verberg deze"},
    {"Super Leaf", "Superblad"},
    {"Super Star", "Superster"},
    {"Two-player co-op (Experimental)", "Co-op voor 2 spelers (experimenteel)"},
};
constexpr TitleUiTranslationEntry kTitleUi_pt[] = {
    {"8-way (Original)", "8 dire\xC3\xA7\xC3\xB5""es (original)"},
    {"Always show coins", "Mostrar sempre as moedas"},
    {"Analog movement", "Movimento anal\xC3\xB3gico"},
    {"Assist option: No damage protects Player 2 from enemy hits", "Ajuda: Sem dano protege o jogador 2 de golpes inimigos"},
    {"Boomerang", "Flor Bumerangue"},
    {"Fire Flower", "Flor de Fogo"},
    {"Freeze", "Congelar"},
    {"Freeze + hide", "Congelar + ocultar"},
    {"Freeze timer", "Congelar tempo"},
    {"Full 360", "360\xC2\xB0 completo"},
    {"Full 360-degree analog stick movement instead of 8-way snapping", "Movimento anal\xC3\xB3gico livre de 360\xC2\xB0 em vez de 8 dire\xC3\xA7\xC3\xB5""es"},
    {"Ignore enemy and spike damage (pits and lava still kill)", "Ignora dano de inimigos e espinhos (abismos e lava continuam mortais)"},
    {"Infinite lives", "Vidas infinitas"},
    {"Invincible", "Invenc\xC3\xADvel"},
    {"Keep the coin counter visible in courses", "Mant\xC3\xA9m o contador de moedas vis\xC3\xADvel nos n\xC3\xADveis"},
    {"Keep this item continuously available in the reserve slot", "Mant\xC3\xA9m este item sempre dispon\xC3\xADvel na reserva"},
    {"Keep your lives at 99", "Mant\xC3\xA9m as tuas vidas em 99"},
    {"Mario & Luigi couch co-op (press L+R or SL+SR on controller 2)", "Cooperativo local Mario e Luigi (prime L+R ou SL+SR no comando 2)"},
    {"Mushroom", "Super Cogumelo"},
    {"No damage", "Sem dano"},
    {"P-Wing", "Asa P"},
    {"Player 2 damage", "Dano do jogador 2"},
    {"Propeller Box", "Caixa H\xC3\xA9lice"},
    {"Reserve item", "Item de reserva"},
    {"Statue Leaf", "Folha Est\xC3\xA1tua"},
    {"Stop the timer from counting down, or hide it", "Para a contagem decrescente ou oculta o tempo"},
    {"Super Leaf", "Super Folha"},
    {"Super Star", "Super Estrela"},
    {"Two-player co-op (Experimental)", "Cooperativo (2 jogadores, experimental)"},
};
constexpr TitleUiTranslationEntry kTitleUi_ru[] = {
    {"8-way (Original)", "8 \xD0\xBD\xD0\xB0\xD0\xBF\xD1\x80\xD0\xB0\xD0\xB2\xD0\xBB\xD0\xB5\xD0\xBD\xD0\xB8\xD0\xB9 (\xD0\xBE\xD1\x80\xD0\xB8\xD0\xB3\xD0\xB8\xD0\xBD\xD0\xB0\xD0\xBB)"},
    {"Always show coins", "\xD0\x92\xD1\x81\xD0\xB5\xD0\xB3\xD0\xB4\xD0\xB0 \xD0\xBF\xD0\xBE\xD0\xBA\xD0\xB0\xD0\xB7\xD1\x8B\xD0\xB2\xD0\xB0\xD1\x82\xD1\x8C \xD0\xBC\xD0\xBE\xD0\xBD\xD0\xB5\xD1\x82\xD1\x8B"},
    {"Analog movement", "\xD0\x90\xD0\xBD\xD0\xB0\xD0\xBB\xD0\xBE\xD0\xB3\xD0\xBE\xD0\xB2\xD0\xBE\xD0\xB5 \xD0\xB4\xD0\xB2\xD0\xB8\xD0\xB6\xD0\xB5\xD0\xBD\xD0\xB8\xD0\xB5"},
    {"Assist option: No damage protects Player 2 from enemy hits", "\xD0\x9F\xD0\xBE\xD0\xBC\xD0\xBE\xD1\x89\xD1\x8C: \xC2\xAB\xD0\x91\xD0\xB5\xD0\xB7 \xD1\x83\xD1\x80\xD0\xBE\xD0\xBD\xD0\xB0\xC2\xBB \xD0\xB7\xD0\xB0\xD1\x89\xD0\xB8\xD1\x89\xD0\xB0\xD0\xB5\xD1\x82 2-\xD0\xB3\xD0\xBE \xD0\xB8\xD0\xB3\xD1\x80\xD0\xBE\xD0\xBA\xD0\xB0 \xD0\xBE\xD1\x82 \xD0\xB2\xD1\x80\xD0\xB0\xD0\xB3\xD0\xBE\xD0\xB2"},
    {"Boomerang", "\xD0\x91\xD1\x83\xD0\xBC\xD0\xB5\xD1\x80\xD0\xB0\xD0\xBD\xD0\xB3"},
    {"Fire Flower", "\xD0\x9E\xD0\xB3\xD0\xBD\xD0\xB5\xD0\xBD\xD0\xBD\xD1\x8B\xD0\xB9 \xD1\x86\xD0\xB2\xD0\xB5\xD1\x82\xD0\xBE\xD0\xBA"},
    {"Freeze", "\xD0\x97\xD0\xB0\xD0\xBC\xD0\xBE\xD1\x80\xD0\xBE\xD0\xB7\xD0\xB8\xD1\x82\xD1\x8C"},
    {"Freeze + hide", "\xD0\x97\xD0\xB0\xD0\xBC\xD0\xBE\xD1\x80\xD0\xBE\xD0\xB7\xD0\xB8\xD1\x82\xD1\x8C + \xD1\x81\xD0\xBA\xD1\x80\xD1\x8B\xD1\x82\xD1\x8C"},
    {"Freeze timer", "\xD0\x97\xD0\xB0\xD0\xBC\xD0\xBE\xD1\x80\xD0\xBE\xD0\xB7\xD0\xB8\xD1\x82\xD1\x8C \xD1\x82\xD0\xB0\xD0\xB9\xD0\xBC\xD0\xB5\xD1\x80"},
    {"Full 360", "\xD0\x9F\xD0\xBE\xD0\xBB\xD0\xBD\xD1\x8B\xD0\xB5 360\xC2\xB0"},
    {"Full 360-degree analog stick movement instead of 8-way snapping", "\xD0\xA1\xD0\xB2\xD0\xBE\xD0\xB1\xD0\xBE\xD0\xB4\xD0\xBD\xD0\xBE\xD0\xB5 \xD0\xB4\xD0\xB2\xD0\xB8\xD0\xB6\xD0\xB5\xD0\xBD\xD0\xB8\xD0\xB5 \xD0\xBD\xD0\xB0 360\xC2\xB0 \xD0\xB2\xD0\xBC\xD0\xB5\xD1\x81\xD1\x82\xD0\xBE 8 \xD0\xBD\xD0\xB0\xD0\xBF\xD1\x80\xD0\xB0\xD0\xB2\xD0\xBB\xD0\xB5\xD0\xBD\xD0\xB8\xD0\xB9"},
    {"Ignore enemy and spike damage (pits and lava still kill)", "\xD0\x98\xD0\xB3\xD0\xBD\xD0\xBE\xD1\x80\xD0\xB8\xD1\x80\xD0\xBE\xD0\xB2\xD0\xB0\xD1\x82\xD1\x8C \xD1\x83\xD1\x80\xD0\xBE\xD0\xBD \xD0\xBE\xD1\x82 \xD0\xB2\xD1\x80\xD0\xB0\xD0\xB3\xD0\xBE\xD0\xB2 \xD0\xB8 \xD1\x88\xD0\xB8\xD0\xBF\xD0\xBE\xD0\xB2 (\xD1\x8F\xD0\xBC\xD1\x8B \xD0\xB8 \xD0\xBB\xD0\xB0\xD0\xB2\xD0\xB0 \xD0\xBE\xD0\xBF\xD0\xB0\xD1\x81\xD0\xBD\xD1\x8B)"},
    {"Infinite lives", "\xD0\x91\xD0\xB5\xD1\x81\xD0\xBA\xD0\xBE\xD0\xBD\xD0\xB5\xD1\x87\xD0\xBD\xD1\x8B\xD0\xB5 \xD0\xB6\xD0\xB8\xD0\xB7\xD0\xBD\xD0\xB8"},
    {"Invincible", "\xD0\x9D\xD0\xB5\xD1\x83\xD1\x8F\xD0\xB7\xD0\xB2\xD0\xB8\xD0\xBC\xD0\xBE\xD1\x81\xD1\x82\xD1\x8C"},
    {"Keep the coin counter visible in courses", "\xD0\xA1\xD1\x87\xD1\x91\xD1\x82\xD1\x87\xD0\xB8\xD0\xBA \xD0\xBC\xD0\xBE\xD0\xBD\xD0\xB5\xD1\x82 \xD0\xB2\xD1\x81\xD0\xB5\xD0\xB3\xD0\xB4\xD0\xB0 \xD0\xB2\xD0\xB8\xD0\xB4\xD0\xB5\xD0\xBD \xD0\xBD\xD0\xB0 \xD1\x83\xD1\x80\xD0\xBE\xD0\xB2\xD0\xBD\xD1\x8F\xD1\x85"},
    {"Keep this item continuously available in the reserve slot", "\xD0\x9F\xD0\xBE\xD1\x81\xD1\x82\xD0\xBE\xD1\x8F\xD0\xBD\xD0\xBD\xD0\xBE \xD0\xB4\xD0\xB5\xD1\x80\xD0\xB6\xD0\xB0\xD1\x82\xD1\x8C \xD1\x8D\xD1\x82\xD0\xBE\xD1\x82 \xD0\xBF\xD1\x80\xD0\xB5\xD0\xB4\xD0\xBC\xD0\xB5\xD1\x82 \xD0\xB2 \xD0\xB7\xD0\xB0\xD0\xBF\xD0\xB0\xD1\x81\xD0\xBD\xD0\xBE\xD0\xB9 \xD1\x8F\xD1\x87\xD0\xB5\xD0\xB9\xD0\xBA\xD0\xB5"},
    {"Keep your lives at 99", "\xD0\x92\xD1\x81\xD0\xB5\xD0\xB3\xD0\xB4\xD0\xB0 \xD1\x81\xD0\xBE\xD1\x85\xD1\x80\xD0\xB0\xD0\xBD\xD1\x8F\xD1\x82\xD1\x8C 99 \xD0\xB6\xD0\xB8\xD0\xB7\xD0\xBD\xD0\xB5\xD0\xB9"},
    {"Mario & Luigi couch co-op (press L+R or SL+SR on controller 2)", "\xD0\x9B\xD0\xBE\xD0\xBA\xD0\xB0\xD0\xBB\xD1\x8C\xD0\xBD\xD1\x8B\xD0\xB9 \xD0\xBA\xD0\xBE\xD0\xBE\xD0\xBF \xD0\x9C\xD0\xB0\xD1\x80\xD0\xB8\xD0\xBE \xD0\xB8 \xD0\x9B\xD1\x83\xD0\xB8\xD0\xB4\xD0\xB6\xD0\xB8 (\xD0\xBD\xD0\xB0\xD0\xB6\xD0\xBC\xD0\xB8\xD1\x82\xD0\xB5 L+R \xD0\xB8\xD0\xBB\xD0\xB8 SL+SR \xD0\xBD\xD0\xB0 2-\xD0\xBC \xD0\xBA\xD0\xBE\xD0\xBD\xD1\x82\xD1\x80\xD0\xBE\xD0\xBB\xD0\xBB\xD0\xB5\xD1\x80\xD0\xB5)"},
    {"Mushroom", "\xD0\xA1\xD1\x83\xD0\xBF\xD0\xB5\xD1\x80\xD0\xB3\xD1\x80\xD0\xB8\xD0\xB1"},
    {"No damage", "\xD0\x91\xD0\xB5\xD0\xB7 \xD1\x83\xD1\x80\xD0\xBE\xD0\xBD\xD0\xB0"},
    {"P-Wing", "P-\xD0\xBA\xD1\x80\xD1\x8B\xD0\xBB\xD0\xBE"},
    {"Player 2 damage", "\xD0\xA3\xD1\x80\xD0\xBE\xD0\xBD 2-\xD0\xB3\xD0\xBE \xD0\xB8\xD0\xB3\xD1\x80\xD0\xBE\xD0\xBA\xD0\xB0"},
    {"Propeller Box", "\xD0\x9A\xD0\xBE\xD1\x80\xD0\xBE\xD0\xB1\xD0\xBA\xD0\xB0-\xD0\xBF\xD1\x80\xD0\xBE\xD0\xBF\xD0\xB5\xD0\xBB\xD0\xBB\xD0\xB5\xD1\x80"},
    {"Reserve item", "\xD0\x97\xD0\xB0\xD0\xBF\xD0\xB0\xD1\x81\xD0\xBD\xD0\xBE\xD0\xB9 \xD0\xBF\xD1\x80\xD0\xB5\xD0\xB4\xD0\xBC\xD0\xB5\xD1\x82"},
    {"Statue Leaf", "\xD0\x9B\xD0\xB8\xD1\x81\xD1\x82-\xD1\x81\xD1\x82\xD0\xB0\xD1\x82\xD1\x83\xD1\x8F"},
    {"Stop the timer from counting down, or hide it", "\xD0\x9E\xD1\x81\xD1\x82\xD0\xB0\xD0\xBD\xD0\xBE\xD0\xB2\xD0\xB8\xD1\x82\xD1\x8C \xD0\xB8\xD0\xBB\xD0\xB8 \xD1\x81\xD0\xBA\xD1\x80\xD1\x8B\xD1\x82\xD1\x8C \xD1\x82\xD0\xB0\xD0\xB9\xD0\xBC\xD0\xB5\xD1\x80 \xD1\x83\xD1\x80\xD0\xBE\xD0\xB2\xD0\xBD\xD1\x8F"},
    {"Super Leaf", "\xD0\xA1\xD1\x83\xD0\xBF\xD0\xB5\xD1\x80\xD0\xBB\xD0\xB8\xD1\x81\xD1\x82"},
    {"Super Star", "\xD0\xA1\xD1\x83\xD0\xBF\xD0\xB5\xD1\x80\xD0\xB7\xD0\xB2\xD0\xB5\xD0\xB7\xD0\xB4\xD0\xB0"},
    {"Two-player co-op (Experimental)", "\xD0\x9A\xD0\xBE\xD0\xBE\xD0\xBF\xD0\xB5\xD1\x80\xD0\xB0\xD1\x82\xD0\xB8\xD0\xB2 \xD0\xBD\xD0\xB0 \xD0\xB4\xD0\xB2\xD0\xBE\xD0\xB8\xD1\x85 (\xD1\x8D\xD0\xBA\xD1\x81\xD0\xBF\xD0\xB5\xD1\x80\xD0\xB8\xD0\xBC\xD0\xB5\xD0\xBD\xD1\x82\xD0\xB0\xD0\xBB\xD1\x8C\xD0\xBD\xD0\xBE)"},
};
constexpr TitleUiTranslationEntry kTitleUi_ja[] = {
    {"8-way (Original)", "8\xE6\x96\xB9\xE5\x90\x91\xEF\xBC\x88\xE3\x82\xAA\xE3\x83\xAA\xE3\x82\xB8\xE3\x83\x8A\xE3\x83\xAB\xEF\xBC\x89"},
    {"Always show coins", "\xE3\x82\xB3\xE3\x82\xA4\xE3\x83\xB3\xE6\x95\xB0\xE3\x82\x92\xE5\xB8\xB8\xE3\x81\xAB\xE8\xA1\xA8\xE7\xA4\xBA"},
    {"Analog movement", "\xE3\x82\xA2\xE3\x83\x8A\xE3\x83\xAD\xE3\x82\xB0\xE7\xA7\xBB\xE5\x8B\x95"},
    {"Assist option: No damage protects Player 2 from enemy hits", "\xE3\x82\xA2\xE3\x82\xB7\xE3\x82\xB9\xE3\x83\x88\xE6\xA9\x9F\xE8\x83\xBD\xEF\xBC\x9A\xE3\x83\x80\xE3\x83\xA1\xE3\x83\xBC\xE3\x82\xB8\xE3\x81\xAA\xE3\x81\x97\xE3\x81\xA7""2P\xE3\x82\x92\xE6\x95\xB5\xE3\x81\xAE\xE6\x94\xBB\xE6\x92\x83\xE3\x81\x8B\xE3\x82\x89\xE4\xBF\x9D\xE8\xAD\xB7"},
    {"Boomerang", "\xE3\x83\x96\xE3\x83\xBC\xE3\x83\xA1\xE3\x83\xA9\xE3\x83\xB3\xE3\x83\x95\xE3\x83\xA9\xE3\x83\xAF\xE3\x83\xBC"},
    {"Fire Flower", "\xE3\x83\x95\xE3\x82\xA1\xE3\x82\xA4\xE3\x82\xA2\xE3\x83\x95\xE3\x83\xA9\xE3\x83\xAF\xE3\x83\xBC"},
    {"Freeze", "\xE5\x81\x9C\xE6\xAD\xA2"},
    {"Freeze + hide", "\xE5\x81\x9C\xE6\xAD\xA2\xEF\xBC\x8B\xE9\x9D\x9E\xE8\xA1\xA8\xE7\xA4\xBA"},
    {"Freeze timer", "\xE5\x88\xB6\xE9\x99\x90\xE6\x99\x82\xE9\x96\x93\xE5\x81\x9C\xE6\xAD\xA2"},
    {"Full 360", "360\xE5\xBA\xA6\xE5\xAF\xBE\xE5\xBF\x9C"},
    {"Full 360-degree analog stick movement instead of 8-way snapping", "8\xE6\x96\xB9\xE5\x90\x91\xE8\xA3\x9C\xE6\xAD\xA3\xE3\x82\x92\xE5\xA4\x96\xE3\x81\x97""360\xE5\xBA\xA6\xE8\x87\xAA\xE7\x94\xB1\xE3\x81\xAB\xE7\xA7\xBB\xE5\x8B\x95\xE3\x81\x97\xE3\x81\xBE\xE3\x81\x99"},
    {"Ignore enemy and spike damage (pits and lava still kill)", "\xE6\x95\xB5\xE3\x82\x84\xE3\x83\x88\xE3\x82\xB2\xE3\x81\xAE\xE3\x83\x80\xE3\x83\xA1\xE3\x83\xBC\xE3\x82\xB8\xE3\x82\x92\xE7\x84\xA1\xE5\x8A\xB9\xE5\x8C\x96\xEF\xBC\x88\xE8\x90\xBD\xE4\xB8\x8B\xE3\x81\xA8\xE6\xBA\xB6\xE5\xB2\xA9\xE3\x81\xAF\xE9\x99\xA4\xE3\x81\x8F\xEF\xBC\x89"},
    {"Infinite lives", "\xE6\xAE\x8B\xE6\xA9\x9F\xE7\x84\xA1\xE9\x99\x90"},
    {"Invincible", "\xE7\x84\xA1\xE6\x95\xB5"},
    {"Keep the coin counter visible in courses", "\xE3\x82\xB3\xE3\x83\xBC\xE3\x82\xB9\xE4\xB8\xAD\xE3\x81\xA7\xE3\x82\xB3\xE3\x82\xA4\xE3\x83\xB3\xE3\x82\xAB\xE3\x82\xA6\xE3\x83\xB3\xE3\x82\xBF\xE3\x83\xBC\xE3\x82\x92\xE5\xB8\xB8\xE3\x81\xAB\xE8\xA1\xA8\xE7\xA4\xBA\xE3\x81\x97\xE3\x81\xBE\xE3\x81\x99"},
    {"Keep this item continuously available in the reserve slot", "\xE6\x8C\x87\xE5\xAE\x9A\xE3\x82\xA2\xE3\x82\xA4\xE3\x83\x86\xE3\x83\xA0\xE3\x82\x92\xE3\x82\xB9\xE3\x83\x88\xE3\x83\x83\xE3\x82\xAF\xE6\x9E\xA0\xE3\x81\xAB\xE5\xB8\xB8\xE6\x99\x82\xE8\xA3\x9C\xE5\x85\x85\xE3\x81\x97\xE3\x81\xBE\xE3\x81\x99"},
    {"Keep your lives at 99", "\xE6\xAE\x8B\xE6\xA9\x9F\xE3\x82\x92\xE5\xB8\xB8\xE3\x81\xAB""99\xE3\x81\xAB\xE4\xBF\x9D\xE3\x81\xA1\xE3\x81\xBE\xE3\x81\x99"},
    {"Mario & Luigi couch co-op (press L+R or SL+SR on controller 2)", "\xE3\x83\x9E\xE3\x83\xAA\xE3\x82\xAA\xEF\xBC\x86\xE3\x83\xAB\xE3\x82\xA4\xE3\x83\xBC\xE3\x82\xB8\xE5\x8D\x94\xE5\x8A\x9B\xE3\x83\x97\xE3\x83\xAC\xE3\x82\xA4\xEF\xBC\x88""2P\xE3\x82\xB3\xE3\x83\xB3\xE3\x83\x88\xE3\x83\xAD\xE3\x83\xBC\xE3\x83\xA9\xE3\x83\xBC\xE3\x81\xA7L+R\xE3\x81\xBE\xE3\x81\x9F\xE3\x81\xAFSL+SR\xEF\xBC\x89"},
    {"Mushroom", "\xE3\x82\xB9\xE3\x83\xBC\xE3\x83\x91\xE3\x83\xBC\xE3\x82\xAD\xE3\x83\x8E\xE3\x82\xB3"},
    {"No damage", "\xE3\x83\x80\xE3\x83\xA1\xE3\x83\xBC\xE3\x82\xB8\xE3\x81\xAA\xE3\x81\x97"},
    {"P-Wing", "P\xE3\x82\xA6\xE3\x82\xA4\xE3\x83\xB3\xE3\x82\xB0"},
    {"Player 2 damage", "2P\xE3\x81\xAE\xE3\x83\x80\xE3\x83\xA1\xE3\x83\xBC\xE3\x82\xB8"},
    {"Propeller Box", "\xE3\x83\x97\xE3\x83\xAD\xE3\x83\x9A\xE3\x83\xA9\xE3\x83\x9C\xE3\x83\x83\xE3\x82\xAF\xE3\x82\xB9"},
    {"Reserve item", "\xE3\x82\xB9\xE3\x83\x88\xE3\x83\x83\xE3\x82\xAF\xE3\x82\xA2\xE3\x82\xA4\xE3\x83\x86\xE3\x83\xA0"},
    {"Statue Leaf", "\xE5\x9C\xB0\xE8\x94\xB5\xE3\x81\x93\xE3\x81\xAE\xE3\x81\xAF"},
    {"Stop the timer from counting down, or hide it", "\xE3\x82\xB3\xE3\x83\xBC\xE3\x82\xB9\xE3\x81\xAE\xE5\x88\xB6\xE9\x99\x90\xE6\x99\x82\xE9\x96\x93\xE3\x82\x92\xE5\x81\x9C\xE6\xAD\xA2\xE3\x81\xBE\xE3\x81\x9F\xE3\x81\xAF\xE9\x9D\x9E\xE8\xA1\xA8\xE7\xA4\xBA\xE3\x81\xAB\xE3\x81\x97\xE3\x81\xBE\xE3\x81\x99"},
    {"Super Leaf", "\xE3\x82\xB9\xE3\x83\xBC\xE3\x83\x91\xE3\x83\xBC\xE3\x81\x93\xE3\x81\xAE\xE3\x81\xAF"},
    {"Super Star", "\xE3\x82\xB9\xE3\x83\xBC\xE3\x83\x91\xE3\x83\xBC\xE3\x82\xB9\xE3\x82\xBF\xE3\x83\xBC"},
    {"Two-player co-op (Experimental)", "2\xE4\xBA\xBA\xE5\x8D\x94\xE5\x8A\x9B\xE3\x83\x97\xE3\x83\xAC\xE3\x82\xA4\xEF\xBC\x88\xE8\xA9\xA6\xE9\xA8\x93\xE7\x9A\x84\xEF\xBC\x89"},
};
constexpr TitleUiTranslationEntry kTitleUi_ko[] = {
    {"8-way (Original)", "8\xEB\xB0\xA9\xED\x96\xA5 (\xEC\x9B\x90\xEB\xB3\xB8)"},
    {"Always show coins", "\xEC\xBD\x94\xEC\x9D\xB8 \xED\x95\xAD\xEC\x83\x81 \xED\x91\x9C\xEC\x8B\x9C"},
    {"Analog movement", "\xEC\x95\x84\xEB\x82\xA0\xEB\xA1\x9C\xEA\xB7\xB8 \xEC\x9D\xB4\xEB\x8F\x99"},
    {"Assist option: No damage protects Player 2 from enemy hits", "\xEC\x96\xB4\xEC\x8B\x9C\xEC\x8A\xA4\xED\x8A\xB8 \xEC\x98\xB5\xEC\x85\x98: '\xED\x94\xBC\xED\x95\xB4 \xEC\x97\x86\xEC\x9D\x8C'\xEC\x9D\x80 2P\xEB\xA5\xBC \xEC\xA0\x81\xEC\x9D\x98 \xEA\xB3\xB5\xEA\xB2\xA9\xEC\x9C\xBC\xEB\xA1\x9C\xEB\xB6\x80\xED\x84\xB0 \xEB\xB3\xB4\xED\x98\xB8\xED\x95\xA9\xEB\x8B\x88\xEB\x8B\xA4"},
    {"Boomerang", "\xEB\xB6\x80\xEB\xA9\x94\xEB\x9E\x91\xED\x94\x8C\xEB\x9D\xBC\xEC\x9B\x8C"},
    {"Fire Flower", "\xED\x8C\x8C\xEC\x9D\xB4\xEC\x96\xB4\xED\x94\x8C\xEB\x9D\xBC\xEC\x9B\x8C"},
    {"Freeze", "\xEC\xA0\x95\xEC\xA7\x80"},
    {"Freeze + hide", "\xEC\xA0\x95\xEC\xA7\x80 + \xEC\x88\xA8\xEA\xB8\xB0\xEA\xB8\xB0"},
    {"Freeze timer", "\xED\x83\x80\xEC\x9D\xB4\xEB\xA8\xB8 \xEC\xA0\x95\xEC\xA7\x80"},
    {"Full 360", "360\xEB\x8F\x84 \xEC\x9E\x90\xEC\x9C\xA0"},
    {"Full 360-degree analog stick movement instead of 8-way snapping", "8\xEB\xB0\xA9\xED\x96\xA5 \xEA\xB3\xA0\xEC\xA0\x95 \xEB\x8C\x80\xEC\x8B\xA0 360\xEB\x8F\x84 \xEC\x9E\x90\xEC\x9C\xA0 \xEC\x8A\xA4\xED\x8B\xB1 \xEC\x9D\xB4\xEB\x8F\x99"},
    {"Ignore enemy and spike damage (pits and lava still kill)", "\xEC\xA0\x81\xEA\xB3\xBC \xEA\xB0\x80\xEC\x8B\x9C \xED\x94\xBC\xED\x95\xB4 \xEB\xAC\xB4\xEC\x8B\x9C (\xEB\x82\x99\xEC\x82\xAC\xEC\x99\x80 \xEC\x9A\xA9\xEC\x95\x94\xEC\x9D\x80 \xEC\xA0\x9C\xEC\x99\xB8)"},
    {"Infinite lives", "\xEB\xAC\xB4\xED\x95\x9C \xEB\xAA\xA9\xEC\x88\xA8"},
    {"Invincible", "\xEB\xAC\xB4\xEC\xA0\x81"},
    {"Keep the coin counter visible in courses", "\xEC\xBD\x94\xEC\x8A\xA4 \xEC\x95\x88\xEC\x97\x90\xEC\x84\x9C \xEC\xBD\x94\xEC\x9D\xB8 \xEC\xB9\xB4\xEC\x9A\xB4\xED\x84\xB0\xEB\xA5\xBC \xED\x95\xAD\xEC\x83\x81 \xED\x91\x9C\xEC\x8B\x9C"},
    {"Keep this item continuously available in the reserve slot", "\xEC\xA7\x80\xEC\xA0\x95\xED\x95\x9C \xEC\x95\x84\xEC\x9D\xB4\xED\x85\x9C\xEC\x9D\x84 \xEC\x98\x88\xEB\xB9\x84 \xEC\x8A\xAC\xEB\xA1\xAF\xEC\x97\x90 \xED\x95\xAD\xEC\x83\x81 \xEC\x9C\xA0\xEC\xA7\x80"},
    {"Keep your lives at 99", "\xEB\x82\xA8\xEC\x9D\x80 \xEB\xAA\xA9\xEC\x88\xA8\xEC\x9D\x84 \xED\x95\xAD\xEC\x83\x81 99\xEB\xA1\x9C \xEC\x9C\xA0\xEC\xA7\x80"},
    {"Mario & Luigi couch co-op (press L+R or SL+SR on controller 2)", "\xEB\xA7\x88\xEB\xA6\xAC\xEC\x98\xA4 & \xEB\xA3\xA8\xEC\x9D\xB4\xEC\xA7\x80 2\xEC\x9D\xB8 \xED\x98\x91\xEB\x8F\x99 (2P \xEC\xBB\xA8\xED\x8A\xB8\xEB\xA1\xA4\xEB\x9F\xAC\xEC\x97\x90\xEC\x84\x9C L+R \xEB\x98\x90\xEB\x8A\x94 SL+SR)"},
    {"Mushroom", "\xEC\x8A\x88\xED\x8D\xBC\xEB\xB2\x84\xEC\x84\xAF"},
    {"No damage", "\xED\x94\xBC\xED\x95\xB4 \xEC\x97\x86\xEC\x9D\x8C"},
    {"P-Wing", "P\xEC\x9C\x99"},
    {"Player 2 damage", "2P \xED\x94\xBC\xED\x95\xB4"},
    {"Propeller Box", "\xED\x94\x84\xEB\xA1\x9C\xED\x8E\xA0\xEB\x9F\xAC\xEB\xB0\x95\xEC\x8A\xA4"},
    {"Reserve item", "\xEC\x98\x88\xEB\xB9\x84 \xEC\x95\x84\xEC\x9D\xB4\xED\x85\x9C"},
    {"Statue Leaf", "\xEC\xA7\x80\xEC\x9E\xA5\xEB\x82\x98\xEB\xAD\x87\xEC\x9E\x8E"},
    {"Stop the timer from counting down, or hide it", "\xEC\xA0\x9C\xED\x95\x9C \xEC\x8B\x9C\xEA\xB0\x84 \xEC\xB9\xB4\xEC\x9A\xB4\xED\x8A\xB8\xEB\x8B\xA4\xEC\x9A\xB4\xEC\x9D\x84 \xEB\xA9\x88\xEC\xB6\x94\xEA\xB1\xB0\xEB\x82\x98 \xEC\x88\xA8\xEA\xB9\x81\xEB\x8B\x88\xEB\x8B\xA4"},
    {"Super Leaf", "\xEC\x8A\x88\xED\x8D\xBC\xEB\x82\x98\xEB\xAD\x87\xEC\x9E\x8E"},
    {"Super Star", "\xEC\x8A\x88\xED\x8D\xBC\xEC\x8A\xA4\xED\x83\x80"},
    {"Two-player co-op (Experimental)", "2\xEC\x9D\xB8 \xED\x98\x91\xEB\x8F\x99 \xED\x94\x8C\xEB\xA0\x88\xEC\x9D\xB4 (\xEC\x8B\xA4\xED\x97\x98\xEC\xA0\x81)"},
};
constexpr TitleUiTranslationEntry kTitleUi_zh_Hans[] = {
    {"8-way (Original)", "8\xE6\x96\xB9\xE5\x90\x91\xEF\xBC\x88\xE5\x8E\x9F\xE7\x89\x88\xEF\xBC\x89"},
    {"Always show coins", "\xE5\xA7\x8B\xE7\xBB\x88\xE6\x98\xBE\xE7\xA4\xBA\xE9\x87\x91\xE5\xB8\x81"},
    {"Analog movement", "\xE6\x91\x87\xE6\x9D\x86\xE8\x87\xAA\xE7\x94\xB1\xE7\xA7\xBB\xE5\x8A\xA8"},
    {"Assist option: No damage protects Player 2 from enemy hits", "\xE8\xBE\x85\xE5\x8A\xA9\xE9\x80\x89\xE9\xA1\xB9\xEF\xBC\x9A\xE6\x97\xA0\xE4\xBC\xA4\xE6\xA8\xA1\xE5\xBC\x8F\xE5\x8F\xAF\xE4\xBF\x9D\xE6\x8A\xA4 2P \xE5\x85\x8D\xE5\x8F\x97\xE6\x95\x8C\xE4\xBA\xBA\xE6\x94\xBB\xE5\x87\xBB"},
    {"Boomerang", "\xE5\x9B\x9E\xE6\x97\x8B\xE9\x95\x96\xE8\x8A\xB1"},
    {"Fire Flower", "\xE7\x81\xAB\xE7\x84\xB0\xE8\x8A\xB1"},
    {"Freeze", "\xE5\x86\xBB\xE7\xBB\x93"},
    {"Freeze + hide", "\xE5\x86\xBB\xE7\xBB\x93\xE5\xB9\xB6\xE9\x9A\x90\xE8\x97\x8F"},
    {"Freeze timer", "\xE5\x86\xBB\xE7\xBB\x93\xE8\xAE\xA1\xE6\x97\xB6\xE5\x99\xA8"},
    {"Full 360", "360\xE5\xBA\xA6\xE5\x85\xA8\xE5\x90\x91"},
    {"Full 360-degree analog stick movement instead of 8-way snapping", "\xE4\xBD\xBF\xE7\x94\xA8""360\xE5\xBA\xA6\xE8\x87\xAA\xE7\x94\xB1\xE6\x91\x87\xE6\x9D\x86\xE7\xA7\xBB\xE5\x8A\xA8\xE4\xBB\xA3\xE6\x9B\xBF""8\xE6\x96\xB9\xE5\x90\x91\xE5\x90\xB8\xE9\x99\x84"},
    {"Ignore enemy and spike damage (pits and lava still kill)", "\xE5\x85\x8D\xE7\x96\xAB\xE6\x95\x8C\xE4\xBA\xBA\xE5\x92\x8C\xE5\xB0\x96\xE5\x88\xBA\xE4\xBC\xA4\xE5\xAE\xB3\xEF\xBC\x88\xE6\x8E\x89\xE8\x90\xBD\xE4\xB8\x8E\xE5\xB2\xA9\xE6\xB5\x86\xE4\xBB\x8D\xE8\x87\xB4\xE5\x91\xBD\xEF\xBC\x89"},
    {"Infinite lives", "\xE6\x97\xA0\xE9\x99\x90\xE7\x94\x9F\xE5\x91\xBD"},
    {"Invincible", "\xE6\x97\xA0\xE6\x95\x8C"},
    {"Keep the coin counter visible in courses", "\xE5\x9C\xA8\xE5\x85\xB3\xE5\x8D\xA1\xE4\xB8\xAD\xE5\xA7\x8B\xE7\xBB\x88\xE6\x98\xBE\xE7\xA4\xBA\xE9\x87\x91\xE5\xB8\x81\xE8\xAE\xA1\xE6\x95\xB0"},
    {"Keep this item continuously available in the reserve slot", "\xE5\x9C\xA8\xE5\x82\xA8\xE5\xA4\x87\xE6\xA0\x8F\xE4\xB8\xAD\xE6\x8C\x81\xE7\xBB\xAD\xE4\xBF\x9D\xE7\x95\x99\xE6\xAD\xA4\xE9\x81\x93\xE5\x85\xB7"},
    {"Keep your lives at 99", "\xE5\xB0\x86\xE7\x94\x9F\xE5\x91\xBD\xE6\x95\xB0\xE4\xBF\x9D\xE6\x8C\x81\xE5\x9C\xA8 99"},
    {"Mario & Luigi couch co-op (press L+R or SL+SR on controller 2)", "\xE9\xA9\xAC\xE5\x8A\x9B\xE6\xAC\xA7\xE4\xB8\x8E\xE8\xB7\xAF\xE6\x98\x93\xE5\x90\x89\xE6\x9C\xAC\xE5\x9C\xB0\xE5\x8F\x8C\xE4\xBA\xBA\xE5\x90\x88\xE4\xBD\x9C\xEF\xBC\x88""2P \xE6\x89\x8B\xE6\x9F\x84\xE6\x8C\x89 L+R \xE6\x88\x96 SL+SR\xEF\xBC\x89"},
    {"Mushroom", "\xE8\xB6\x85\xE7\xBA\xA7\xE8\x98\x91\xE8\x8F\x87"},
    {"No damage", "\xE6\x97\xA0\xE4\xBC\xA4"},
    {"P-Wing", "P\xE7\xBF\x85\xE8\x86\x80"},
    {"Player 2 damage", "2P \xE4\xBC\xA4\xE5\xAE\xB3"},
    {"Propeller Box", "\xE8\x9E\xBA\xE6\x97\x8B\xE6\xA1\xA8\xE7\xAE\xB1"},
    {"Reserve item", "\xE5\x82\xA8\xE5\xA4\x87\xE9\x81\x93\xE5\x85\xB7"},
    {"Statue Leaf", "\xE5\x9C\xB0\xE8\x97\x8F\xE6\xA0\x91\xE5\x8F\xB6"},
    {"Stop the timer from counting down, or hide it", "\xE5\x81\x9C\xE6\xAD\xA2\xE5\x85\xB3\xE5\x8D\xA1\xE5\x80\x92\xE8\xAE\xA1\xE6\x97\xB6\xE6\x88\x96\xE9\x9A\x90\xE8\x97\x8F\xE8\xAE\xA1\xE6\x97\xB6\xE5\x99\xA8"},
    {"Super Leaf", "\xE8\xB6\x85\xE7\xBA\xA7\xE6\xA0\x91\xE5\x8F\xB6"},
    {"Super Star", "\xE6\x97\xA0\xE6\x95\x8C\xE6\x98\x9F"},
    {"Two-player co-op (Experimental)", "\xE5\x8F\x8C\xE4\xBA\xBA\xE5\x90\x88\xE4\xBD\x9C\xE6\xA8\xA1\xE5\xBC\x8F\xEF\xBC\x88\xE5\xAE\x9E\xE9\xAA\x8C\xE6\x80\xA7\xEF\xBC\x89"},
};
constexpr TitleUiTranslationEntry kTitleUi_zh_Hant[] = {
    {"8-way (Original)", "8\xE6\x96\xB9\xE5\x90\x91\xEF\xBC\x88\xE5\x8E\x9F\xE7\x89\x88\xEF\xBC\x89"},
    {"Always show coins", "\xE5\xA7\x8B\xE7\xB5\x82\xE9\xA1\xAF\xE7\xA4\xBA\xE9\x87\x91\xE5\xB9\xA3"},
    {"Analog movement", "\xE6\x90\x96\xE6\xA1\xBF\xE8\x87\xAA\xE7\x94\xB1\xE7\xA7\xBB\xE5\x8B\x95"},
    {"Assist option: No damage protects Player 2 from enemy hits", "\xE8\xBC\x94\xE5\x8A\xA9\xE9\x81\xB8\xE9\xA0\x85\xEF\xBC\x9A\xE7\x84\xA1\xE5\x82\xB7\xE6\xA8\xA1\xE5\xBC\x8F\xE5\x8F\xAF\xE4\xBF\x9D\xE8\xAD\xB7 2P \xE5\x85\x8D\xE5\x8F\x97\xE6\x95\xB5\xE4\xBA\xBA\xE6\x94\xBB\xE6\x93\x8A"},
    {"Boomerang", "\xE8\xBF\xB4\xE5\x8A\x9B\xE9\x8F\xA2\xE8\x8A\xB1"},
    {"Fire Flower", "\xE7\x81\xAB\xE7\x84\xB0\xE8\x8A\xB1"},
    {"Freeze", "\xE5\x87\x8D\xE7\xB5\x90"},
    {"Freeze + hide", "\xE5\x87\x8D\xE7\xB5\x90\xE4\xB8\xA6\xE9\x9A\xB1\xE8\x97\x8F"},
    {"Freeze timer", "\xE5\x87\x8D\xE7\xB5\x90\xE8\xA8\x88\xE6\x99\x82\xE5\x99\xA8"},
    {"Full 360", "360\xE5\xBA\xA6\xE5\x85\xA8\xE5\x90\x91"},
    {"Full 360-degree analog stick movement instead of 8-way snapping", "\xE4\xBD\xBF\xE7\x94\xA8""360\xE5\xBA\xA6\xE8\x87\xAA\xE7\x94\xB1\xE6\x90\x96\xE6\xA1\xBF\xE7\xA7\xBB\xE5\x8B\x95\xE5\x8F\x96\xE4\xBB\xA3""8\xE6\x96\xB9\xE5\x90\x91\xE5\x90\xB8\xE9\x99\x84"},
    {"Ignore enemy and spike damage (pits and lava still kill)", "\xE5\x85\x8D\xE7\x96\xAB\xE6\x95\xB5\xE4\xBA\xBA\xE8\x88\x87\xE5\xB0\x96\xE5\x88\xBA\xE5\x82\xB7\xE5\xAE\xB3\xEF\xBC\x88\xE6\x8E\x89\xE8\x90\xBD\xE8\x88\x87\xE7\x86\x94\xE5\xB2\xA9\xE4\xBB\x8D\xE8\x87\xB4\xE5\x91\xBD\xEF\xBC\x89"},
    {"Infinite lives", "\xE7\x84\xA1\xE9\x99\x90\xE7\x94\x9F\xE5\x91\xBD"},
    {"Invincible", "\xE7\x84\xA1\xE6\x95\xB5"},
    {"Keep the coin counter visible in courses", "\xE5\x9C\xA8\xE9\x97\x9C\xE5\x8D\xA1\xE4\xB8\xAD\xE5\xA7\x8B\xE7\xB5\x82\xE9\xA1\xAF\xE7\xA4\xBA\xE9\x87\x91\xE5\xB9\xA3\xE8\xA8\x88\xE6\x95\xB8"},
    {"Keep this item continuously available in the reserve slot", "\xE5\x9C\xA8\xE5\x84\xB2\xE5\x82\x99\xE6\xAC\x84\xE4\xB8\xAD\xE6\x8C\x81\xE7\xBA\x8C\xE4\xBF\x9D\xE7\x95\x99\xE6\xAD\xA4\xE9\x81\x93\xE5\x85\xB7"},
    {"Keep your lives at 99", "\xE5\xB0\x87\xE7\x94\x9F\xE5\x91\xBD\xE6\x95\xB8\xE4\xBF\x9D\xE6\x8C\x81\xE5\x9C\xA8 99"},
    {"Mario & Luigi couch co-op (press L+R or SL+SR on controller 2)", "\xE7\x91\xAA\xE5\x88\xA9\xE6\xAD\x90\xE8\x88\x87\xE8\xB7\xAF\xE6\x98\x93\xE5\x90\x89\xE6\x9C\xAC\xE6\xA9\x9F\xE9\x9B\x99\xE4\xBA\xBA\xE5\x90\x88\xE4\xBD\x9C\xEF\xBC\x88""2P \xE6\x8E\xA7\xE5\x88\xB6\xE5\x99\xA8\xE6\x8C\x89 L+R \xE6\x88\x96 SL+SR\xEF\xBC\x89"},
    {"Mushroom", "\xE8\xB6\x85\xE7\xB4\x9A\xE8\x98\x91\xE8\x8F\x87"},
    {"No damage", "\xE7\x84\xA1\xE5\x82\xB7"},
    {"P-Wing", "P\xE7\xBF\x85\xE8\x86\x80"},
    {"Player 2 damage", "2P \xE5\x82\xB7\xE5\xAE\xB3"},
    {"Propeller Box", "\xE8\x9E\xBA\xE6\x97\x8B\xE6\xA7\xB3\xE7\xAE\xB1"},
    {"Reserve item", "\xE5\x84\xB2\xE5\x82\x99\xE9\x81\x93\xE5\x85\xB7"},
    {"Statue Leaf", "\xE5\x9C\xB0\xE8\x97\x8F\xE6\xA8\xB9\xE8\x91\x89"},
    {"Stop the timer from counting down, or hide it", "\xE5\x81\x9C\xE6\xAD\xA2\xE9\x97\x9C\xE5\x8D\xA1\xE5\x80\x92\xE6\x95\xB8\xE6\x88\x96\xE9\x9A\xB1\xE8\x97\x8F\xE8\xA8\x88\xE6\x99\x82\xE5\x99\xA8"},
    {"Super Leaf", "\xE8\xB6\x85\xE7\xB4\x9A\xE6\xA8\xB9\xE8\x91\x89"},
    {"Super Star", "\xE7\x84\xA1\xE6\x95\xB5\xE6\x98\x9F"},
    {"Two-player co-op (Experimental)", "\xE9\x9B\x99\xE4\xBA\xBA\xE5\x90\x88\xE4\xBD\x9C\xE6\xA8\xA1\xE5\xBC\x8F\xEF\xBC\x88\xE5\xAF\xA6\xE9\xA9\x97\xE6\x80\xA7\xEF\xBC\x89"},
};
constexpr StarboardCtr::TitleUiLanguageTables kTitleUiTables{
    .De = kTitleUi_de, .Fr = kTitleUi_fr, .Es = kTitleUi_es, .It = kTitleUi_it,
    .Nl = kTitleUi_nl, .Pt = kTitleUi_pt, .Ru = kTitleUi_ru, .Ja = kTitleUi_ja,
    .Ko = kTitleUi_ko, .ZhHans = kTitleUi_zh_Hans, .ZhHant = kTitleUi_zh_Hant,
};
static_assert(StarboardCtr::ValidateTitleUiLanguageTables(kTitleUiTables, true));
} // namespace

const char* TranslateSm3dlUiText(std::string_view enText, std::string_view langCode) noexcept {
    return StarboardCtr::LookupTitleUiText(enText, langCode, kTitleUiTables);
}

} // namespace Sm3dlSwitch
