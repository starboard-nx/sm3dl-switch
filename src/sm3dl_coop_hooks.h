// sm3dl_coop_hooks.h: Super Mario 3D Land couch co-op hook engine (V1-V8)
// with Super Mario 3D World-style floating bubble, manual bubble-up (L+R),
// jump/touch-to-pop by Player 1, and live 3D HUD/camera snapshot publishing.
#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <span>
#include <type_traits>

#include "sm3dl_coop_build.h"
#include "starboard_coop.h"

namespace sm3dl::coop {

namespace sc = starboard::coop;

static_assert(kCoopBuilds[0].LookAtCalcView.Original == kCoopBuilds[0].LookAtCalcViewSub.Original);
static_assert(kCoopBuilds[1].LookAtCalcView.Original == kCoopBuilds[1].LookAtCalcViewSub.Original);
static_assert(kCoopBuilds[2].LookAtCalcView.Original == kCoopBuilds[2].LookAtCalcViewSub.Original);

inline constexpr uint32_t kVtMovement = 0x1CU;      // PlayerActor vtable offsets
inline constexpr uint32_t kVtAttackSensor = 0x30U;
inline constexpr uint32_t kVtReceiveMsg = 0x34U;
inline constexpr uint32_t kVtInit = 0x60U;
inline constexpr uint32_t kVtCtrlUpdate = 0xCU;     // Controller vtable offsets
inline constexpr uint32_t kVtCtrlSample = 0x14U;
inline constexpr uint32_t kVtCalcView = 0x4U;       // LookAtCamera vtable offset
inline constexpr uint32_t kSceneRegister = 6U;      // course scene in r6 at PlayerActor::init
inline constexpr uint32_t kP2BlockSize = kPlayerActorSize + kControllerSize;
static_assert(kPlayerActorSize % 4U == 0U, "the shadow must stay word aligned");

// Internal SM3DL controller button bits used for co-op bubble actions.
inline constexpr uint32_t kGameFaceButtonsMask = 0x1BU; // A (0x1) | B (0x2) | X (0x8) | Y (0x10)
inline constexpr uint32_t kGameBubbleChordMask = 0x6000U; // L (0x2000) | R (0x4000)

inline constexpr sc::FramingParams kGameFraming = [] {
    sc::FramingParams p;
    p.FollowWeight = 1.0F;
    p.MaxExtraDistance = 540.0F;
    p.ZoomOutTime = 0.35F;
    p.ZoomInTime = 1.15F;
    p.TargetTime = 0.42F;
    p.LeashDistance = 1850.0F;
    p.OffscreenGraceSeconds = 2.5F;
    p.PreserveAnchorOffset = true;
    return p;
}();

enum class P2Character : uint8_t {
    AutoPartner = 0, // Mario + Luigi, or Luigi + Mario when P1 is Luigi
    Luigi = 1,
    Mario = 2,
};

struct HookConfig {
    uint32_t PcBase = 0xFFFF0300U;        // co-op synthetic PC range (64 PCs)
    P2Character P2Char = P2Character::AutoPartner; // extensible for future playable models
    bool Player2Luigi = true;             // legacy test toggle when P2Char == AutoPartner
    bool Player2TakesDamage = true;       // false: P2's damage check always says "no damage"
    float GameStepSeconds = 1.0F / 30.0F; // 1/60 in Enhanced 60 mode
    float SpawnOffsetX = 96.0F;           // where P2 appears relative to P1 at course entry
    float ReviveOffsetX = 0.0F;           // explicit X offset for unit tests (0 = use camera-side ReviveSideOffset)
    float ReviveSideOffset = 82.0F;       // pop out beside P1 with clear space between outstretched hands
    float ReviveOffsetY = 36.0F;          // gentle hop-down height above P1 on bubble pop-out
    uint32_t ReviveInvulnSteps = 60U;     // 2.0s post-bubble spawn protection (3D World style)
    uint32_t ReviveGraceSteps = 12U;      // 0.4s post-pop grace skipping fall-ahead over shallow floor/water
    float LookAheadSteps = 2.0F;          // death-area look-ahead in game frames
    float FallExtraDrop = 24.0F;          // extra drop tested only during fast free-fall
    float FallDropMinSpeed = 18.0F;       // downward units/step before counting as fast free-fall
    float PlayerRadius = 60.0F;           // framing padding around each player
    float ReviveDelaySeconds = 1.0F;      // shortest time in bubble before button pop
    float TouchPopDelaySeconds = 0.70F;   // shortest time before P1 jumping into bubble pops it
    float BubbleHoverHeight = 205.0F;     // target Y above P1 feet while floating
    float BubbleHoverSideOffset = -112.0F; // lateral offset along camera-right so P1's head stays clear
    float BubbleTouchRadius = 128.0F;     // P1 torso distance to pop the floating bubble
    float BubbleJumpMinRise = 28.0F;      // P1 must rise above ground anchor to touch-pop
    float BubbleGlideFactor = 0.095F;     // exponential glide factor toward P1 per game step
    float BubbleMaxGlideSpeed = 62.0F;    // max world units/step during smooth glide
    float BubbleSnapDistance = 2600.0F;   // pull bubble nearer only if P1 warps to a distant sub-area
    uint32_t ReviveButtons = kGameFaceButtonsMask; // A/B/X/Y on P2's pad pop the bubble
    bool EnableManualBubble = true;       // L+R chord on P2's pad enters bubble immediately
    bool EnableTouchPop = true;           // P1 jumping into the bubble pops P2 out
    bool EnablePlayerInteraction = true;  // 3D World head-stomp bounce + solid side-by-side bump
    float PlayerSolidDistance = 78.0F;    // minimum XZ body separation (clears outstretched white gloves)
    float PlayerBounceRadiusXZ = 74.0F;   // horizontal head-stomp landing radius
    float PlayerMaxPushPerStep = 8.0F;    // max horizontal push-out per step (matches receivePush)
    uint32_t BounceCooldownSteps = 14U;   // short cooldown preventing double-bounce on one contact
    float FovY = 0.70F;                   // vertical FOV in radians (verified live via probes)
    float Aspect = 16.0F / 9.0F;
    // Logical 30 Hz in-play steps after a fresh V3 course spawn before showing
    // the co-op HUD, so the yellow "WORLD X-Y" intro curtain finishes sliding
    // completely off-screen before the P2 tag and bottom-right pills appear.
    uint32_t CourseIntroHudDelaySteps = 26U;
    // Pipes, warp boxes and doors only take Player 1 (Player 2's grabs are
    // filtered), so a jump of Player 1's own position in one step is a trip
    // only it could make: Player 1 then leads the camera and the leash for a
    // while, and Player 2 is brought along instead of Player 1 being pulled
    // back. 0 switches it off.
    // Why 600: the game's player constant table (267 values behind the
    // getters at 0x00328BAC..0x0032AE0C in the Europe image) was read from
    // the code image. Which value is which is not known; most lie below 60
    // and the rest are 70, 75, 80, 100, 150, 160 (twice), 200, 250, 1000 and
    // 1500. Taking 100 as the fastest per-step speed (the larger ones read as
    // distances), 600 leaves a factor of six. It also has to stay below the
    // leash distance: a jump short enough to be missed then leaves two
    // players who stood together inside the leash, so nobody is pulled.
    float P1WarpStepDistance = 600.0F;
    uint32_t P1WarpLeadSteps = 90U;       // 3.0s at 30 Hz; at most 255
    // Keep a copy of the engine's block in guest memory, right behind Player 2
    // and its shadow, so a save state carries it and a load continues where
    // the state left off (a bubbled Player 1 stays poppable, a death still
    // costs its life). Off: a load only finds Player 2 again.
    bool GuestMirror = true;
    sc::FramingParams Framing = kGameFraming;
};

struct Port1Frame {
    uint32_t GameBits = 0U;
    float StickX = 0.0F;
    float StickY = 0.0F;
    bool Present = true;    // seated and currently connected
    bool Joined = true;     // seated (even if temporarily disconnected during reconnect grace)
    bool Connected = true;
};

enum class P2State : uint8_t { None, Active, Hidden };

enum class BubbleReason : uint8_t { None, Waiting, Manual, Rescue, Death };

enum class CoopEvent : uint8_t {
    None,
    Spawned,
    ManualBubble,
    RescueBubble,
    DeathBubble,
    PoppedByButton,
    PoppedByTouch,
    PlayerBounce,
};

// Snapshot published on the game thread and read on the host render thread for
// the native 3D World HUD, 3D-projected floating bubble, and off-screen badge.
struct CoopHudSnapshot {
    bool Enabled = false;
    bool InCourse = false;
    bool InPlay = false;
    bool HudInPlay = false;
    bool Port1Joined = false;
    bool Port1Connected = false;
    bool P1Luigi = false;
    bool P2Luigi = true;
    bool P1IsSmall = false;
    bool P2IsSmall = false;
    uint8_t BubbledPlayer = 0U; // 0 = none, 1 = P1, 2 = P2
    bool BubbleHas3DModel = false;
    P2State State = P2State::None;
    BubbleReason Reason = BubbleReason::None;
    bool SitsOut = false;
    bool CanPopBubble = false;
    float HiddenSeconds = 0.0F;
    bool P1PosValid = false;
    sc::Vec3 P1Pos{};
    bool P2PosValid = false;
    sc::Vec3 P2Pos{};
    bool BubblePosValid = false;
    sc::Vec3 BubblePos{};
    bool CamValid = false;
    sc::Vec3 CamEye{};
    sc::Vec3 CamTarget{};
    sc::Vec3 CamUp{0.0F, 1.0F, 0.0F};
    float CamFovY = 0.70F;
    float CamAspect = 16.0F / 9.0F;
    uint32_t PopBurstSeq = 0U;
    sc::Vec3 PopBurstPos{};
    uint64_t StepSeq = 0U;
    uint64_t FrameSeq = 0U;
};

struct PersistBlock {
    static constexpr uint32_t kMagic = 0x504F4F43U; // "COOP"
    static constexpr uint32_t kVersion = 5U;
    uint32_t Magic = kMagic;
    uint32_t Version = kVersion;
    uint32_t P2 = 0U;
    uint32_t P1 = 0U;
    uint32_t Scene = 0U;
    uint32_t Basis = 0U;
    uint32_t HiddenFrames = 0U;
    uint8_t State = 0U;
    uint8_t Died = 0U;
    uint8_t WantBubble = 0U;
    uint8_t WantWarp = 0U;
    uint8_t HaveLastPos = 0U;
    uint8_t ChargePending = 0U;
    uint8_t SitsOut = 0U;
    uint8_t Luigi = 1U;
    uint8_t P1Flags = 0U;
    uint8_t P1LeadSteps = 0U;
    std::array<uint8_t, 2> Reserved{};
    sc::Vec3 LastPos{};
    sc::SharedCameraState Camera{};
};
static_assert(std::is_trivially_copyable_v<PersistBlock>);
static_assert(sizeof(PersistBlock) == 104U, "the block is stored as 104 bytes");
static_assert(sizeof(PersistBlock) % 4U == 0U, "the guest copy is written word by word");

// Player 2's allocation: the actor, its shadow controller, then the guest
// copy of the engine's block (HookConfig::GuestMirror).
inline constexpr uint32_t kP2MirrorOffset = kP2BlockSize;
inline constexpr uint32_t kP2MirrorWords = static_cast<uint32_t>(sizeof(PersistBlock) / 4U);
inline constexpr uint32_t kP2AllocSize = kP2BlockSize + static_cast<uint32_t>(sizeof(PersistBlock));

// Whether this game build is one the engine has addresses for. Korea, Taiwan
// and China are separate builds with their own code layout: there the engine
// patches nothing and the runtime leaves controller 2 alone.
enum class BuildSupport : uint8_t { NotChecked, Supported, Unsupported };

struct HookStats {
    uint64_t Frames = 0;
    uint64_t Ticks = 0;
    uint64_t TicksFromP2 = 0;
    uint64_t ShadowCreated = 0;
    uint64_t Spawned = 0;
    uint64_t SpawnSkippedScene = 0;
    uint64_t SceneUnknown = 0;
    uint64_t SceneEnded = 0;
    uint64_t SceneLost = 0;
    uint64_t SceneEndDeferred = 0;
    uint64_t CameraSettled = 0;
    uint64_t ScopesEntered = 0;
    uint64_t P1ScopesEntered = 0;
    uint64_t ScopeFaults = 0;
    uint64_t GrabsFiltered = 0;
    uint64_t CameraFramed = 0;
    uint64_t CameraOutOfPlay = 0;
    uint64_t DeathAreaAhead = 0;
    uint64_t DeadSeen = 0;
    uint64_t Hidden = 0;
    uint64_t ManualBubbles = 0;
    uint64_t Revived = 0;
    uint64_t TouchPops = 0;
    uint64_t Warped = 0;
    uint64_t PlayerBounces = 0;
    uint64_t PlayerBumps = 0;
    uint64_t LivesCharged = 0;
    uint64_t SatOut = 0;
    uint64_t ChainFaults = 0;
    uint64_t RestoreRejected = 0;
    uint64_t Relearnt = 0;
    uint64_t MirrorRestored = 0;
    uint64_t P1Jumps = 0;
    uint64_t P1BubblesDropped = 0;
};

class CoopHooks {
  public:
    enum Index : uint32_t {
        kV1 = 0,
        kV2,
        kV3, kV3AfterP1, kV3AfterAlloc, kV3AfterShadow, kV3AfterCtor, kV3AfterHolder, kV3AfterSave,
        kV3AfterCategory, kV3AfterBlock, kV3AfterP2, kV3AfterHide, kV3AfterHideModel,
        kV4, kV5Attack, kV5Receive, kScopePost,
        kTickAfterShadow, kTickAfterBounceSe, kTickAfterSquishSe, kTickAfterSquishAnim,
        kTickAfterArea, kTickAfterP1Area, kTickAfterDead, kTickAfterHide, kTickAfterHideModel,
        kTickAfterShowModelOnHide, kTickAfterBubbleEnterSe,
        kTickAfterAlive, kTickAfterShowModel, kTickAfterBubblePopSe, kTickAfterBubblePopVoice,
        kTickAfterShowBubbleModel, kTickAfterHideBubbleModel, kTickAfterLives, kTickAfterDec,
        kTickAfterRefreshLives,
        kV6,
        kV8, kV8AfterRemoveCategory,
        kV7First,
        kV7End = kV7First + 15U,
        // Added after the first co-op builds: appended, so every PC above
        // keeps its value (full save states hold them in the vtable slots).
        kTickAfterHolder = kV7End, kTickAfterSaveFile,
        kCount,
    };
    static_assert(kCount <= 64U, "co-op PC range holds 64 PCs");
    static constexpr std::size_t kSlotCount = 24U;

    using Port1Source = Port1Frame (*)(void* context) noexcept;
    using EventCallback = void (*)(CoopEvent event, void* context) noexcept;

    explicit CoopHooks(HookConfig config = {}) noexcept : mConfig(config) {}

    // ------------------------------------------------------------ lifecycle
    template <typename Memory>
    bool Install(Memory& memory) noexcept {
        if (mRestorePending) {
            ProcessRestore(memory);
        }
        if (mInstalled) {
            return true;
        }
        mBuild = DetectBuild(memory);
        if (mBuild == nullptr) {
            // Only a guest whose code can be read says anything about the build.
            uint32_t code = 0U;
            if (memory.Read32(kCoopBuilds[0].CtrlUpdate.Original, &code)) {
                mSupport = BuildSupport::Unsupported;
            }
            return false;
        }
        mSupport = BuildSupport::Supported;
        const auto specs = Specs();
        std::size_t applied = 0;
        for (; applied < specs.size(); ++applied) {
            if (sc::ApplySlotPatch(memory, specs[applied]) != sc::SlotState::Patched) {
                break;
            }
        }
        if (applied != specs.size()) {
            for (std::size_t i = 0; i < applied; ++i) {
                (void)sc::RevertSlotPatch(memory, specs[i]);
            }
            mBuild = nullptr;
            return false;
        }
        mInstalled = true;
        ApplyCapacityPatches(memory);
        return true;
    }

    template <typename Memory>
    bool Uninstall(Memory& memory) noexcept {
        if (!mInstalled) {
            return true;
        }
        if (mRestorePending || mP2 != 0U || mTick.Active() || mV3.Active() || mV8.Active()) {
            return false;
        }
        mScope.EndFrame(memory);
        RevertCapacityPatches(memory);
        for (const sc::SlotPatchSpec& spec : Specs()) {
            (void)sc::RevertSlotPatch(memory, spec);
        }
        mInstalled = false;
        ResetHostState();
        return true;
    }

    void SetEnabled(bool enabled) noexcept { mEnabled = enabled; }
    void SetPort1(const Port1Frame& frame) noexcept { mPort1 = frame; }
    void SetPort1Source(Port1Source source, void* context) noexcept {
        mPortSource = source;
        mPortContext = context;
    }
    void SetEventCallback(EventCallback callback, void* context) noexcept {
        mEventCallback = callback;
        mEventContext = context;
    }
    void SetPlayer2Character(P2Character character) noexcept {
        mConfig.P2Char = character;
        mConfig.Player2Luigi = (character != P2Character::Mario);
    }
    void SetPlayer2Luigi(bool luigi) noexcept {
        mConfig.P2Char = luigi ? P2Character::Luigi : P2Character::Mario;
        mConfig.Player2Luigi = luigi;
    }
    void SetPlayer2TakesDamage(bool takesDamage) noexcept { mConfig.Player2TakesDamage = takesDamage; }
    void SetCameraFovY(float fovY) noexcept {
        if (fovY > 0.1F && fovY < 2.8F) {
            mConfig.FovY = fovY;
        }
    }

    [[nodiscard]] PersistBlock SaveState() const noexcept {
        if (mRestorePending) {
            return mPendingHasBlock ? mPendingBlock : PersistBlock{};
        }
        PersistBlock b;
        b.P2 = mP2;
        b.P1 = mP1;
        b.Scene = mScene;
        b.Basis = mBasis;
        b.HiddenFrames = mHiddenFrames;
        b.State = static_cast<uint8_t>(mP2State);
        b.Died = mDied ? 1U : 0U;
        b.WantBubble = mWantBubble ? 1U : 0U;
        b.WantWarp = mWantWarp ? 1U : 0U;
        b.HaveLastPos = mHaveLastPos ? 1U : 0U;
        b.ChargePending = mChargePending ? 1U : 0U;
        b.SitsOut = mSitsOut ? 1U : 0U;
        b.Luigi = static_cast<uint8_t>((mP2Luigi ? 1U : 0U) | ((mP2CategoryAdded & 3U) << 1U) |
                                       (mP1Luigi ? 8U : 0U));
        b.P1Flags = static_cast<uint8_t>((mP1Bubbled ? 1U : 0U) | (mP1Died ? 2U : 0U) |
                                         (mWantP1Bubble ? 4U : 0U) | (mWantP1Warp ? 8U : 0U) |
                                         (mP1ChargePending ? 16U : 0U) | (mP1HaveLastPos ? 32U : 0U));
        b.P1LeadSteps = static_cast<uint8_t>(std::min<uint32_t>(mP1LeadSteps, 255U));
        b.Reserved = {};
        b.LastPos = mLastPos;
        b.Camera = mCamera.SaveState();
        return b;
    }

    template <typename Memory>
    void Update(Memory& memory) noexcept {
        if (mRestorePending) {
            ProcessRestore(memory);
        }
        ApplyInstallPolicy(memory);
        WriteMirror(memory);
        RefreshHudSnapshot(memory);
    }

    void NoteStateRestored(const PersistBlock* saved) noexcept {
        mRestorePending = true;
        mPendingHasBlock = saved != nullptr;
        mPendingBlock = saved != nullptr ? *saved : PersistBlock{};
    }

    template <typename Memory>
    void NoteStateRestored(Memory& memory, const PersistBlock* saved) noexcept {
        mRestorePending = false;
        ResetHostState();
        SyncSlots(memory);
        mRelearn = mBuild != nullptr;
        mLookSeen = 0U;
        if (saved == nullptr || mBuild == nullptr) {
            ApplyInstallPolicy(memory);
            RefreshHudSnapshot(memory);
            return;
        }
        const auto reject = [&]() noexcept {
            ++mStats.RestoreRejected;
            ApplyInstallPolicy(memory);
            RefreshHudSnapshot(memory);
        };
        if (!BlockFitsGuest(memory, *saved)) {
            return reject();
        }
        AdoptBlock(*saved);
        // Only a Player 2 this engine's layout made has room behind it.
        mMirrorOk = mP2 != 0U && MirrorFits(memory, mP2);
        mRelearn = mP2 == 0U;
        ApplyInstallPolicy(memory);
        RefreshHudSnapshot(memory);
    }

    template <typename Memory>
    bool QueryNoDamage(Memory& memory, uint32_t component, bool* noDamage) const noexcept {
        if (!mInstalled || mP2 == 0U || noDamage == nullptr) {
            return false;
        }
        const uint32_t holder = Word(memory, mP2 + kPlayerStateHolder);
        if (holder == 0U || component != Word(memory, holder + kStateHolderNoDamage)) {
            return false;
        }
        *noDamage = !mConfig.Player2TakesDamage;
        return true;
    }

    // ------------------------------------------------------------ dispatch
    [[nodiscard]] bool HandlesPc(uint32_t pc) const noexcept {
        return pc >= mConfig.PcBase && pc < Pc(kCount) && ((pc - mConfig.PcBase) & 3U) == 0U;
    }

    template <typename Memory>
    bool ExecuteHook(uint32_t pc, uint32_t* r, Memory& memory, uint32_t* nextPc) noexcept {
        if (!HandlesPc(pc) || r == nullptr || nextPc == nullptr) {
            return false;
        }
        if (mBuild == nullptr) {
            mBuild = DetectBuild(memory);
            if (mBuild == nullptr) {
                return false;
            }
        }
        const uint32_t index = (pc - mConfig.PcBase) / 4U;
        uint32_t next = 0U;
        if (mRestorePending) {
            if (index == kV3 && IsSceneCreation(r[14])) {
                ProcessRestore(memory);
            } else {
                next = EntryOriginal(index);
                if (next == 0U) {
                    ProcessRestore(memory);
                }
            }
            if (mBuild == nullptr) {
                return false;
            }
        }
        if (next != 0U) {
            // handled above
        } else if (index >= kV7End) {
            next = OnTick(index, r, memory);
            if (next == 0U && mTick.Active()) {
                ++mStats.ChainFaults;
                next = FinishTick(r, memory);
            }
        } else if (index >= kV7First) {
            next = OnGrab(index - kV7First, r);
        } else if (index == kV1) {
            next = OnV1(r, memory);
        } else if (index == kV2) {
            next = OnV2(r, memory);
        } else if (index <= kV3AfterHideModel) {
            next = OnV3(index, r, memory);
            if (next == 0U && mV3.Active()) {
                next = AbortV3(r, memory);
            }
        } else if (index <= kScopePost) {
            next = OnScope(index, r, memory);
        } else if (index <= kTickAfterRefreshLives) {
            next = OnTick(index, r, memory);
            if (next == 0U && mTick.Active()) {
                ++mStats.ChainFaults;
                next = FinishTick(r, memory);
            }
        } else if (index == kV6) {
            next = OnV6(r, memory);
        } else {
            next = OnV8(index, r, memory);
        }
        *nextPc = next;
        if (next != 0U) {
            r[15] = next;
        }
        return next != 0U;
    }

    // ------------------------------------------------------------ queries
    [[nodiscard]] uint32_t Player2() const noexcept { return mP2; }
    [[nodiscard]] uint32_t Player1() const noexcept { return mP1; }
    [[nodiscard]] uint32_t Shadow() const noexcept { return mShadow; }
    [[nodiscard]] uint32_t Scene() const noexcept { return mScene; }
    [[nodiscard]] P2State State() const noexcept { return mP2State; }
    [[nodiscard]] bool Player1Bubbled() const noexcept { return mP1Bubbled; }
    [[nodiscard]] BubbleReason CurrentBubbleReason() const noexcept { return mBubbleReason; }
    [[nodiscard]] sc::Vec3 BubblePos() const noexcept { return mBubblePos; }
    [[nodiscard]] const CoopHudSnapshot& HudSnapshot() const noexcept { return mHudSnapshot; }
    [[nodiscard]] const sc::CameraJitterStats& CameraJitter() const noexcept { return mCamera.JitterStats(); }
    [[nodiscard]] const HookStats& Stats() const noexcept { return mStats; }
    [[nodiscard]] const sc::GuestScope& Scope() const noexcept { return mScope; }
    [[nodiscard]] uint32_t Pc(uint32_t index) const noexcept { return mConfig.PcBase + 4U * index; }
    [[nodiscard]] const CoopBuild* Build() const noexcept { return mBuild; }
    [[nodiscard]] bool Installed() const noexcept { return mInstalled; }
    [[nodiscard]] bool Enabled() const noexcept { return mEnabled; }
    [[nodiscard]] BuildSupport Support() const noexcept { return mSupport; }
    [[nodiscard]] bool WantsUpdate() const noexcept {
        return mEnabled || mInstalled || mRestorePending || mRelearn;
    }

  private:
    // ------------------------------------------------------------ helpers
    void EmitEvent(CoopEvent ev) noexcept {
        if (mEventCallback != nullptr && ev != CoopEvent::None) {
            mEventCallback(ev, mEventContext);
        }
    }

    template <typename Memory>
    static bool Read(Memory& m, uint32_t addr, uint32_t* out) noexcept {
        return addr != 0U && m.Read32(addr, out);
    }
    template <typename Memory>
    static uint32_t Word(Memory& m, uint32_t addr) noexcept {
        uint32_t v = 0U;
        return Read(m, addr, &v) ? v : 0U;
    }
    template <typename Memory>
    static sc::Vec3 ReadVec(Memory& m, uint32_t addr) noexcept {
        return {std::bit_cast<float>(Word(m, addr)), std::bit_cast<float>(Word(m, addr + 4U)),
                std::bit_cast<float>(Word(m, addr + 8U))};
    }
    template <typename Memory>
    static bool WriteVec(Memory& m, uint32_t addr, sc::Vec3 v) noexcept {
        return addr != 0U && m.Write32(addr, std::bit_cast<uint32_t>(v.x)) &&
               m.Write32(addr + 4U, std::bit_cast<uint32_t>(v.y)) &&
               m.Write32(addr + 8U, std::bit_cast<uint32_t>(v.z));
    }
    template <typename Memory>
    static uint32_t TransAddr(Memory& m, uint32_t actor) noexcept {
        const uint32_t pose = Word(m, actor + kActorPoseKeeper);
        return pose == 0U ? 0U : pose + kPoseTrans;
    }
    template <typename Memory>
    static uint32_t Virtual(Memory& m, uint32_t object, uint32_t slotOffset) noexcept {
        const uint32_t vt = Word(m, object);
        return vt == 0U ? 0U : Word(m, vt + slotOffset);
    }
    [[nodiscard]] bool IsSceneCreation(uint32_t lr) const noexcept {
        return lr == mBuild->CourseInitReturnPc || lr == mBuild->TitleInitReturnPc ||
               lr == mBuild->ToadHouseInitReturnPc || lr == mBuild->CinemaInitReturnPc;
    }
    [[nodiscard]] bool Live() const noexcept { return mEnabled && mPort1.Present; }

    [[nodiscard]] uint32_t PlayerVt() const noexcept { return mBuild->PlayerInit.Slot - kVtInit; }
    [[nodiscard]] uint32_t CtrlVt() const noexcept { return mBuild->CtrlUpdate.Slot - kVtCtrlUpdate; }
    [[nodiscard]] uint32_t SceneVt() const noexcept { return mBuild->StageSceneDelete.Slot - kVtSceneDelete; }
    template <typename Memory>
    uint32_t Manager(Memory& m) const noexcept { return Word(m, mBuild->ControllerManagerPtr); }
    template <typename Memory>
    uint32_t PadArray(Memory& m) const noexcept {
        const uint32_t mgr = Manager(m);
        return mgr == 0U ? 0U : Word(m, mgr + kMgrControllerArray);
    }
    template <typename Memory>
    uint32_t Controller0(Memory& m) const noexcept {
        const uint32_t arr = PadArray(m);
        return arr == 0U ? 0U : Word(m, arr);
    }
    template <typename Memory>
    uint32_t App(Memory& m) const noexcept { return Word(m, mBuild->AppPtr); }
    template <typename Memory>
    bool IsP2Block(Memory& m, uint32_t p2) const noexcept {
        const uint32_t shadow = p2 + kPlayerActorSize;
        return Word(m, p2) == PlayerVt() && Word(m, shadow) == CtrlVt() &&
               Word(m, shadow + kCtrlManager) == Manager(m);
    }

    // Does a block (handed over with a state, or read from the guest copy)
    // describe objects this guest really holds?
    template <typename Memory>
    bool BlockFitsGuest(Memory& m, const PersistBlock& saved) const noexcept {
        if (saved.Magic != PersistBlock::kMagic || saved.Version != PersistBlock::kVersion ||
            saved.State > static_cast<uint8_t>(P2State::Hidden)) {
            return false;
        }
        if (saved.P2 != 0U && !IsP2Block(m, saved.P2)) {
            return false;
        }
        return (saved.P1 == 0U || Word(m, saved.P1) == PlayerVt()) &&
               (saved.Scene == 0U || Word(m, saved.Scene) == SceneVt());
    }

    void AdoptBlock(const PersistBlock& saved) noexcept {
        mP2 = saved.P2;
        mShadow = mP2 == 0U ? 0U : mP2 + kPlayerActorSize;
        mP1 = mP2 == 0U ? 0U : saved.P1;
        mScene = mP2 == 0U ? 0U : saved.Scene;
        mBasis = mP2 == 0U ? 0U : saved.Basis;
        mHiddenFrames = saved.HiddenFrames;
        mP2State = mP2 == 0U ? P2State::None : static_cast<P2State>(saved.State);
        mDied = saved.Died != 0U;
        mWantBubble = saved.WantBubble != 0U;
        mWantWarp = saved.WantWarp != 0U;
        mHaveLastPos = saved.HaveLastPos != 0U;
        mChargePending = saved.ChargePending != 0U;
        mSitsOut = saved.SitsOut != 0U;
        mP2Luigi = (saved.Luigi & 1U) != 0U;
        mP2CategoryAdded = static_cast<uint8_t>((saved.Luigi >> 1U) & 3U);
        mP1Luigi = (saved.Luigi & 8U) != 0U;
        mP1Bubbled = mP2 != 0U && (saved.P1Flags & 1U) != 0U;
        mP1Died = (saved.P1Flags & 2U) != 0U;
        mWantP1Bubble = (saved.P1Flags & 4U) != 0U;
        mWantP1Warp = (saved.P1Flags & 8U) != 0U;
        mP1ChargePending = (saved.P1Flags & 16U) != 0U;
        mP1HaveLastPos = (saved.P1Flags & 32U) != 0U;
        mP1LeadSteps = saved.P1LeadSteps;
        mP1TrackValid = false;
        mLastPos = saved.LastPos;
        mCamera.LoadState(saved.Camera);
        mBubbleReason = (mP1Bubbled || mP2State == P2State::Hidden)
                            ? (Live() ? BubbleReason::Manual : BubbleReason::Waiting)
                            : BubbleReason::None;
        mBubblePosValid = false;
    }

    // The guest copy of the block behind Player 2 (HookConfig::GuestMirror).
    template <typename Memory>
    bool ReadMirror(Memory& m, uint32_t p2, PersistBlock* out) const noexcept {
        std::array<uint32_t, kP2MirrorWords> words{};
        for (uint32_t i = 0; i < kP2MirrorWords; ++i) {
            if (!m.Read32(p2 + kP2MirrorOffset + 4U * i, &words[i])) {
                return false;
            }
        }
        std::memcpy(static_cast<void*>(out), words.data(), sizeof(PersistBlock));
        return true;
    }

    // A copy that names this very Player 2: only this layout writes one, so
    // the allocation has room for it.
    template <typename Memory>
    bool MirrorFits(Memory& m, uint32_t p2) const noexcept {
        PersistBlock b;
        return mConfig.GuestMirror && ReadMirror(m, p2, &b) && b.P2 == p2 && BlockFitsGuest(m, b);
    }

    template <typename Memory>
    void WriteMirror(Memory& m) noexcept {
        if (!mConfig.GuestMirror || !mMirrorOk || mP2 == 0U || mRestorePending || !CourseAlive(m)) {
            return;
        }
        const PersistBlock b = SaveState();
        std::array<uint32_t, kP2MirrorWords> words{};
        std::memcpy(words.data(), static_cast<const void*>(&b), sizeof(PersistBlock));
        for (uint32_t i = 0; i < kP2MirrorWords; ++i) {
            if (words[i] != mMirrorWords[i] || !mMirrorWritten) {
                (void)m.Write32(mP2 + kP2MirrorOffset + 4U * i, words[i]);
            }
        }
        mMirrorWords = words;
        mMirrorWritten = true;
    }

    template <typename Memory>
    const CoopBuild* DetectBuild(Memory& m) const noexcept {
        for (const CoopBuild& b : kCoopBuilds) {
            uint32_t code = 0U;
            if (!m.Read32(b.CtrlUpdate.Original, &code) || code != b.CodeCheckWord) {
                continue;
            }
            bool all = true;
            for (const sc::SlotPatchSpec& spec : SpecsFor(b)) {
                const sc::SlotState st = sc::ReadSlotState(m, spec);
                if (st != sc::SlotState::Unpatched && st != sc::SlotState::Patched) {
                    all = false;
                    break;
                }
            }
            if (all) {
                return &b;
            }
        }
        return nullptr;
    }

    // The table sits at another address in some builds (ExecuteTableShift).
    [[nodiscard]] sc::SlotPatchSpec CapacitySpec(const TableCapacityPatch& p) const noexcept {
        const uint32_t shift = mBuild == nullptr ? 0U : static_cast<uint32_t>(mBuild->ExecuteTableShift);
        return sc::SlotPatchSpec{p.Addr + shift, p.Original, p.Expanded};
    }

    template <typename Memory>
    void ApplyCapacityPatches(Memory& m) noexcept {
        if (mBuild == nullptr) {
            return;
        }
        for (const auto& p : kExecuteTableCapacityPatches) {
            (void)sc::ApplySlotPatch(m, CapacitySpec(p));
        }
    }

    template <typename Memory>
    void RevertCapacityPatches(Memory& m) noexcept {
        if (mBuild == nullptr) {
            return;
        }
        for (const auto& p : kExecuteTableCapacityPatches) {
            (void)sc::RevertSlotPatch(m, CapacitySpec(p));
        }
    }

    template <typename Memory>
    void SyncSlots(Memory& m) noexcept {
        mBuild = DetectBuild(m);
        mInstalled = false;
        if (mBuild == nullptr) {
            return;
        }
        std::size_t patched = 0;
        const auto specs = Specs();
        for (const sc::SlotPatchSpec& spec : specs) {
            patched += sc::ReadSlotState(m, spec) == sc::SlotState::Patched ? 1U : 0U;
        }
        if (patched == specs.size()) {
            mInstalled = true;
            ApplyCapacityPatches(m);
        } else if (patched != 0U) {
            for (const sc::SlotPatchSpec& spec : specs) {
                (void)sc::RevertSlotPatch(m, spec);
            }
        }
    }

    template <typename Memory>
    void ApplyInstallPolicy(Memory& m) noexcept {
        if (mEnabled || mP2 != 0U || mRelearn) {
            (void)Install(m);
        } else if (mInstalled) {
            (void)Uninstall(m);
        }
    }

    template <typename Memory>
    void ProcessRestore(Memory& m) noexcept {
        const PersistBlock block = mPendingBlock;
        NoteStateRestored(m, mPendingHasBlock ? &block : nullptr);
    }

    template <typename Memory>
    void RefreshHudSnapshot(Memory& m) noexcept {
        CoopHudSnapshot snap{};
        snap.Enabled = mEnabled && mSupport != BuildSupport::Unsupported;
        snap.InCourse = mP2 != 0U && mP1 != 0U;
        snap.Port1Joined = mPort1.Joined;
        snap.Port1Connected = mPort1.Connected;
        snap.P1Luigi = mP1Luigi;
        snap.P2Luigi = mP2 != 0U ? mP2Luigi : mConfig.Player2Luigi;
        snap.State = mP2State;
        snap.Reason = mBubbleReason;
        snap.SitsOut = mSitsOut;
        snap.HiddenSeconds = static_cast<float>(mHiddenFrames) * mConfig.GameStepSeconds;
        snap.BubbledPlayer =
            mP1Bubbled ? 1U
                       : ((mP2State == P2State::Hidden && Live() && !mSitsOut &&
                           mBubbleReason != BubbleReason::Waiting)
                              ? 2U
                              : 0U);
        snap.CanPopBubble = snap.InCourse &&
                            ((mP1Bubbled && snap.HiddenSeconds >= mConfig.ReviveDelaySeconds) ||
                             (mP2State == P2State::Hidden && Live() && !mSitsOut &&
                              snap.HiddenSeconds >= mConfig.ReviveDelaySeconds));
        if (snap.InCourse) {
            snap.InPlay = InPlay(m);
            snap.HudInPlay = HudInPlay(m);
            if (const uint32_t t1 = TransAddr(m, mP1); t1 != 0U) {
                snap.P1Pos = ReadVec(m, t1);
                snap.P1PosValid = true;
            }
            if (const uint32_t t2 = TransAddr(m, mP2); t2 != 0U) {
                snap.P2Pos = ReadVec(m, t2);
                snap.P2PosValid = true;
            }
            snap.P1IsSmall = IsActorMini(m, mP1);
            snap.P2IsSmall = IsPlayer2Mini(m);
            if (mP1Bubbled) {
                snap.BubbleHas3DModel = !mModelHidden && !IsActorModelHidden(m, mP1);
            } else {
                snap.BubbleHas3DModel = (mP2State == P2State::Hidden) && Live() &&
                                        (mBubbleReason != BubbleReason::Waiting) && !mModelHidden &&
                                        !IsActorModelHidden(m, mP2);
            }
            snap.BubblePosValid = mBubblePosValid;
            snap.BubblePos = mBubbleRenderPosValid ? mBubbleRenderPos : mBubblePos;
            snap.CamValid = mCamValid;
            snap.CamEye = mLastCamEye;
            snap.CamTarget = mLastCamTarget;
            snap.CamUp = mLastCamUp;
            snap.CamFovY = mLiveCamFovY > 0.1F ? mLiveCamFovY : mConfig.FovY;
            snap.CamAspect = mConfig.Aspect;
        }
        snap.PopBurstSeq = mPopBurstSeq;
        snap.PopBurstPos = mPopBurstPos;
        snap.StepSeq = mStats.Ticks;
        snap.FrameSeq = ++mHudSeq;
        mHudSnapshot = snap;
    }

    [[nodiscard]] uint32_t EntryOriginal(uint32_t index) const noexcept {
        if (index >= kV7First) {
            return index - kV7First < mBuild->GrabFilter.size()
                       ? mBuild->GrabFilter[index - kV7First].Original
                       : 0U;
        }
        switch (index) {
            case kV1: return mBuild->CtrlUpdate.Original;
            case kV2: return mBuild->CtrlSample.Original;
            case kV3: return mBuild->PlayerInit.Original;
            case kV4: return mBuild->PlayerMovement.Original;
            case kV5Attack: return mBuild->PlayerAttackSensor.Original;
            case kV5Receive: return mBuild->PlayerReceiveMsg.Original;
            case kV6: return mBuild->LookAtCalcView.Original;
            case kV8: return mBuild->StageSceneDelete.Original;
            default: return 0U;
        }
    }

    [[nodiscard]] std::array<sc::SlotPatchSpec, kSlotCount> Specs() const noexcept { return SpecsFor(*mBuild); }

    [[nodiscard]] std::array<sc::SlotPatchSpec, kSlotCount> SpecsFor(const CoopBuild& b) const noexcept {
        std::array<sc::SlotPatchSpec, kSlotCount> s{{
            {b.CtrlUpdate.Slot, b.CtrlUpdate.Original, Pc(kV1)},
            {b.CtrlSample.Slot, b.CtrlSample.Original, Pc(kV2)},
            {b.PlayerInit.Slot, b.PlayerInit.Original, Pc(kV3)},
            {b.PlayerMovement.Slot, b.PlayerMovement.Original, Pc(kV4)},
            {b.PlayerAttackSensor.Slot, b.PlayerAttackSensor.Original, Pc(kV5Attack)},
            {b.PlayerReceiveMsg.Slot, b.PlayerReceiveMsg.Original, Pc(kV5Receive)},
            {b.LookAtCalcView.Slot, b.LookAtCalcView.Original, Pc(kV6)},
            {b.LookAtCalcViewSub.Slot, b.LookAtCalcViewSub.Original, Pc(kV6)},
            {b.StageSceneDelete.Slot, b.StageSceneDelete.Original, Pc(kV8)},
        }};
        static_assert(kSlotCount == 9U + 15U);
        for (uint32_t i = 0; i < b.GrabFilter.size(); ++i) {
            s[9U + i] = {b.GrabFilter[i].Slot, b.GrabFilter[i].Original, Pc(kV7First + i)};
        }
        return s;
    }

    void ResetScene() noexcept {
        mRelearn = false;
        mP1 = 0U;
        mScene = 0U;
        mBasis = 0U;
        mP2 = 0U;
        mShadow = 0U;
        mP2State = P2State::None;
        mBubbleReason = BubbleReason::None;
        mPendingBubbleReason = BubbleReason::None;
        mBubblePos = {};
        mBubblePosValid = false;
        mBubbleRenderPos = {};
        mBubbleRenderPosValid = false;
        mModelHidden = false;
        mLastPopByTouch = false;
        mPrevManualBubbleChord = false;
        mPrevP1ManualBubbleChord = false;
        mP1Bubbled = false;
        mP1Died = false;
        mWantP1Bubble = false;
        mWantP1Warp = false;
        mP1ChargePending = false;
        mP1HaveLastPos = false;
        mP1LastPos = {};
        mP1SafePos = {};
        mP1SafePosValid = false;
        mP1ReviveGraceSteps = 0U;
        mP1TrackPos = {};
        mP1TrackValid = false;
        mP1LeadSteps = 0U;
        mBubbleActor = 0U;
        mHiddenFrames = 0U;
        mReviveGraceSteps = 0U;
        mWantBubble = false;
        mWantWarp = false;
        mDied = false;
        mHaveLastPos = false;
        mChargePending = false;
        mSitsOut = false;
        mCamPaired = false;
        mCamValid = false;
        mLiveCamFovY = 0.0F;
        mNeedsInitialOffset = false;
        mCourseIntroHudSteps = 0U;
        mEndPending = false;
        mP1Luigi = false;
        mP2CategoryAdded = 0U;
        mSaveFile = 0U;
        mSaveFileAsked = false;
        mBounceCooldownSteps = 0U;
        mHavePrevPlayerY = false;
        mPrevP1Y = 0.0F;
        mPrevP2Y = 0.0F;
        mBounceTop = 0U;
        mBounceBottom = 0U;
        mBounceBottomGrounded = false;
        mBounceFlagActive = false;
        mBounceFlagSaved = 0U;
        mP1World = {};
        mMirrorOk = false;
        mMirrorWritten = false;
        mCamera.Reset();
        mTickFrame = mFrameNo - 1U;
    }

    void ResetHostState() noexcept {
        ResetScene();
        mScope.Forget();
        mTick = {};
        mV3 = {};
        mV8 = {};
        mV3FlagWritten = false;
    }

    template <typename Memory>
    uint32_t SceneResourceHeap(Memory& m) const noexcept {
        const uint32_t app = App(m);
        const uint32_t hhPtr = app == 0U ? 0U : Word(m, app + kAppHeapHolder);
        const uint32_t hh = hhPtr == 0U ? 0U : Word(m, hhPtr);
        return hh == 0U ? 0U : Word(m, hh + kHeapHolderSceneResource);
    }

    [[nodiscard]] uint32_t CategoryNameStr(uint8_t tag) const noexcept {
        if (mBuild == nullptr) {
            return 0U;
        }
        return tag == 1U ? mBuild->LuigiCategoryStr : (tag == 2U ? mBuild->MarioCategoryStr : 0U);
    }

    template <typename Memory>
    bool IsActorDeadOrMissed(Memory& m, uint32_t actor) const noexcept {
        if (actor == 0U) {
            return false;
        }
        uint32_t flagWord = 0U;
        if (Read(m, actor + (kActorDeadFlag & ~3U), &flagWord) &&
            ((flagWord >> (8U * (kActorDeadFlag & 3U))) & 0xFFU) != 0U) {
            return true;
        }
        const uint32_t state = Word(m, actor + kPlayerStateObject);
        const uint32_t counter = state == 0U ? 0U : Word(m, state + 0x10U);
        return counter != 0U && Word(m, counter + 0x04U) != 0U;
    }

    template <std::size_t N>
    uint32_t Call(sc::GuestCallChain& chain, uint32_t* r, uint32_t target, uint32_t index,
                  const uint32_t (&args)[N]) noexcept {
        if (target == 0U) {
            return 0U;
        }
        return chain.Call(r, target, Pc(index), std::span<const uint32_t>(args, N));
    }
    uint32_t Call0(sc::GuestCallChain& chain, uint32_t* r, uint32_t target, uint32_t index) noexcept {
        if (target == 0U) {
            return 0U;
        }
        return chain.Call(r, target, Pc(index), {});
    }

    // ------------------------------------------------------------ V1 / V2
    template <typename Memory>
    uint32_t OnV1(uint32_t* r, Memory& m) noexcept {
        const uint32_t original = mBuild->CtrlUpdate.Original;
        if (r[0] != Controller0(m)) {
            return original;
        }
        (void)TakePendingEnd(m);
        ++mFrameNo;
        if (mScope.Depth() > 0U) {
            (void)mScope.EndFrame(m);
        }
        const bool p2Out = mP2 != 0U && mP2State == P2State::Active;
        if (!mEnabled && !p2Out) {
            return original;
        }
        ++mStats.Frames;
        if (mPortSource != nullptr) {
            mPort1 = mPortSource(mPortContext);
        }
        return original;
    }

    template <typename Memory>
    uint32_t OnV2(uint32_t* r, Memory& m) noexcept {
        const uint32_t self = r[0];
        if (mShadow == 0U || self != mShadow) {
            return mBuild->CtrlSample.Original;
        }
        const Port1Frame in = Live() ? mPort1 : Port1Frame{};
        bool ok = m.Write32(self + kCtrlHold, in.GameBits) &&
                  m.Write32(self + kCtrlStickX, std::bit_cast<uint32_t>(in.StickX)) &&
                  m.Write32(self + kCtrlStickY, std::bit_cast<uint32_t>(in.StickY));
        for (uint32_t a = kCtrlClearBegin; ok && a <= kCtrlClearEnd; a += 4U) {
            ok = m.Write32(self + a, 0U);
        }
        return r[14];
    }

    // ------------------------------------------------------------ tick
    template <typename Memory>
    uint32_t StartTick(uint32_t* r, Memory& m, bool forP2) noexcept {
        const uint32_t original = mBuild->PlayerMovement.Original;
        const bool p2Out = mP2State == P2State::Active;
        if (mShadow == 0U || mTick.Active() || (!mEnabled && !p2Out)) {
            return forP2 ? ScopeP2(r, m, original) : original;
        }
        if (!mTick.Begin(r, r[14], 64U)) {
            ++mStats.ChainFaults;
            return forP2 ? ScopeP2(r, m, original) : original;
        }
        ++mStats.Ticks;
        mTickFrame = mFrameNo;
        mTickForP2 = forP2;
        if (forP2) {
            ++mStats.TicksFromP2;
        }
        const uint32_t a[] = {mShadow};
        return Call(mTick, r, mBuild->CtrlUpdate.Original, kTickAfterShadow, a);
    }

    template <typename Memory>
    uint32_t OnTick(uint32_t index, uint32_t* r, Memory& m) noexcept {
        switch (index) {
            case kTickAfterShadow:
                (void)mTick.Returned(r);
                // After a load the save file is not known (it is no part of
                // the block): ask the game once, as the spawn did, so each
                // player keeps its own character's animations and voice.
                if (mSaveFile == 0U && !mSaveFileAsked && mP2 != 0U && mP1Luigi != mP2Luigi &&
                    mBuild->GetGameDataHolderPc != 0U && mBuild->GetCurrentSaveFilePc != 0U) {
                    mSaveFileAsked = true;
                    return Call0(mTick, r, mBuild->GetGameDataHolderPc, kTickAfterHolder);
                }
                return P2Checks(r, m);
            case kTickAfterHolder: {
                const uint32_t holder = mTick.Returned(r);
                if (holder == 0U) {
                    return P2Checks(r, m);
                }
                const uint32_t a[] = {holder};
                return Call(mTick, r, mBuild->GetCurrentSaveFilePc, kTickAfterSaveFile, a);
            }
            case kTickAfterSaveFile:
                mSaveFile = mTick.Returned(r);
                return P2Checks(r, m);
            case kTickAfterBounceSe:
                (void)mTick.Returned(r);
                EndBounceCharFlag(m);
                return BounceStepSquishSe(r, m);
            case kTickAfterSquishSe:
                (void)mTick.Returned(r);
                EndBounceCharFlag(m);
                return BounceStepSquishAnim(r, m);
            case kTickAfterSquishAnim:
                (void)mTick.Returned(r);
                EndBounceCharFlag(m);
                return ContinueP2PitCheck(r, m);
            case kTickAfterArea: {
                if (mTick.Returned(r) != 0U) {
                    ++mStats.DeathAreaAhead;
                    mWantBubble = true;
                    mPendingBubbleReason = BubbleReason::Rescue;
                }
                return CheckP1Pit(r, m);
            }
            case kTickAfterP1Area: {
                if (mTick.Returned(r) != 0U && mP2State == P2State::Active && !mWantBubble &&
                    !mP1Bubbled && Live() && !mSitsOut) {
                    ++mStats.DeathAreaAhead;
                    mWantP1Bubble = true;
                    mPendingBubbleReason = BubbleReason::Rescue;
                }
                return CheckP2Dead(r, m);
            }
            case kTickAfterDead:
                if (mTick.Returned(r) != 0U) {
                    if (mChargePending) {
                        mChargePending = false;
                        mSitsOut = true;
                        ++mStats.SatOut;
                    } else {
                        ++mStats.DeadSeen;
                        mDied = true;
                    }
                    mWantBubble = true;
                    mPendingBubbleReason = BubbleReason::Death;
                    return HideIfWanted(r, m);
                }
                if (mChargePending || mP1ChargePending) {
                    mChargePending = false;
                    mP1ChargePending = false;
                    return Call0(mTick, r, mBuild->GetLivesPc, kTickAfterLives);
                }
                return HideIfWanted(r, m);
            case kTickAfterHide: {
                (void)mTick.Returned(r);
                const uint32_t targetActor = mBubbleActor != 0U ? mBubbleActor : mP2;
                const bool hidingP1 = (targetActor == mP1);
                const BubbleReason nextReason = mPendingBubbleReason != BubbleReason::None
                                                    ? mPendingBubbleReason
                                                    : (Live() ? BubbleReason::Rescue : BubbleReason::Waiting);
                // Keep real 3D Mario/Luigi visible while floating in a live bubble
                // during active play; hide immediately if unjoined, sitting out, or cutscene.
                const bool hudActive = hidingP1 ? InActiveCoursePlayNerve(m) : InActiveHudPlay(m);
                if (!hidingP1 && (nextReason == BubbleReason::Waiting || mSitsOut || !hudActive)) {
                    if (const uint32_t mh = Word(m, targetActor + kPlayerModelHolder); mh != 0U) {
                        if (const uint32_t hideFn = Virtual(m, mh, kModelHolderHideSlot); hideFn != 0U) {
                            const uint32_t a[] = {mh};
                            return Call(mTick, r, hideFn, kTickAfterHideModel, a);
                        }
                    }
                    return CompleteTickHide(r, m, true);
                }
                // Clear any active damage-blink timer and call showModel() so entering a
                // live bubble on a blink-off frame never freezes an invisible 3D player.
                ClearActorInvuln(m, targetActor);
                if (const uint32_t mh = Word(m, targetActor + kPlayerModelHolder); mh != 0U) {
                    if (const uint32_t showFn = Virtual(m, mh, kModelHolderShowSlot); showFn != 0U) {
                        const uint32_t a[] = {mh};
                        return Call(mTick, r, showFn, kTickAfterShowModelOnHide, a);
                    }
                }
                return CompleteTickHide(r, m, false);
            }
            case kTickAfterHideModel: {
                (void)mTick.Returned(r);
                return CompleteTickHide(r, m, true);
            }
            case kTickAfterShowModelOnHide: {
                (void)mTick.Returned(r);
                return CompleteTickHide(r, m, false);
            }
            case kTickAfterBubbleEnterSe: {
                (void)mTick.Returned(r);
                EndBounceCharFlag(m);
                return FinishTick(r, m);
            }
            case kTickAfterShowBubbleModel: {
                (void)mTick.Returned(r);
                mModelHidden = false;
                return FinishTick(r, m);
            }
            case kTickAfterHideBubbleModel: {
                (void)mTick.Returned(r);
                mModelHidden = true;
                return FinishTick(r, m);
            }
            case kTickAfterAlive: {
                (void)mTick.Returned(r);
                const uint32_t targetActor = mBubbleActor != 0U ? mBubbleActor : mP2;
                if (const uint32_t mh = Word(m, targetActor + kPlayerModelHolder); mh != 0U) {
                    if (const uint32_t showFn = Virtual(m, mh, kModelHolderShowSlot); showFn != 0U) {
                        const uint32_t a[] = {mh};
                        return Call(mTick, r, showFn, kTickAfterShowModel, a);
                    }
                }
                return CompleteTickAlive(r, m);
            }
            case kTickAfterShowModel: {
                (void)mTick.Returned(r);
                return CompleteTickAlive(r, m);
            }
            case kTickAfterBubblePopSe: {
                (void)mTick.Returned(r);
                EndBounceCharFlag(m);
                const uint32_t targetActor = mBubbleActor != 0U ? mBubbleActor : mP2;
                if (targetActor != 0U) {
                    if (const uint32_t pc =
                            CallPlayerSe(r, m, targetActor, "SePvWarpStart", kTickAfterBubblePopVoice);
                        pc != 0U) {
                        return pc;
                    }
                }
                return FinishTick(r, m);
            }
            case kTickAfterBubblePopVoice: {
                (void)mTick.Returned(r);
                EndBounceCharFlag(m);
                return FinishTick(r, m);
            }
            case kTickAfterLives: {
                const auto lives = static_cast<int32_t>(mTick.Returned(r));
                if (lives <= 1) {
                    return HideIfWanted(r, m);
                }
                ++mStats.LivesCharged;
                return Call0(mTick, r, mBuild->DecLivesPc, kTickAfterDec);
            }
            case kTickAfterDec:
                (void)mTick.Returned(r);
                if (mBuild->RefreshLivesHudPc != 0U && InPlay(m)) {
                    return Call0(mTick, r, mBuild->RefreshLivesHudPc, kTickAfterRefreshLives);
                }
                return HideIfWanted(r, m);
            case kTickAfterRefreshLives:
                (void)mTick.Returned(r);
                return HideIfWanted(r, m);
            default:
                return 0U;
        }
    }

    template <typename Memory>
    uint32_t CompleteTickHide(uint32_t* r, Memory& m, bool modelHidden) noexcept {
        const uint32_t targetActor = mBubbleActor != 0U ? mBubbleActor : mP2;
        const bool hidingP1 = (targetActor == mP1);
        const uint32_t partnerActor = hidingP1 ? mP2 : mP1;
        if (hidingP1) {
            mP1Bubbled = true;
            mWantP1Bubble = false;
            mWantP1Warp = false;
            mP1HaveLastPos = false;
            mWantWarp = false;  // Player 2 is the only one out: nothing to bring it to
        } else {
            mP2State = P2State::Hidden;
            mWantBubble = false;
            mWantWarp = false;
            mHaveLastPos = false;
            // Player 1 can only be bubbled or brought along while Player 2 is
            // out. A request still open now would otherwise wait and fire,
            // with its reason long gone, the moment Player 2 pops out again.
            mWantP1Bubble = false;
            mWantP1Warp = false;
            mP1Died = false;
        }
        mModelHidden = modelHidden;
        mBubbleReason = mPendingBubbleReason != BubbleReason::None
                            ? mPendingBubbleReason
                            : (Live() ? BubbleReason::Rescue : BubbleReason::Waiting);
        mPendingBubbleReason = BubbleReason::None;
        // Anchor the floating bubble at the bubbled player's position (or above partner when waiting).
        const uint32_t partT = TransAddr(m, partnerActor);
        const uint32_t targT = TransAddr(m, targetActor);
        const float torsoOff = IsActorMini(m, targetActor) ? 52.0F : 76.0F;
        if (partT != 0U) {
            const sc::Vec3 partner = ReadVec(m, partT);
            mBubbleAnchorP1Y = partner.y;
            if (mBubbleReason == BubbleReason::Waiting || targT == 0U) {
                mBubblePos = partner;
                mBubblePos.y += mConfig.BubbleHoverHeight;
                mBubblePosValid = true;
            }
        }
        if (mBubbleReason != BubbleReason::Waiting && targT != 0U) {
            mBubblePos = ReadVec(m, targT);
            mBubblePos.y += torsoOff;
            mBubblePosValid = true;
        }
        mBubbleRenderPos = mBubblePos;
        mBubbleRenderPosValid = mBubblePosValid;
        if (!modelHidden && mBubbleReason != BubbleReason::Waiting && mBubbleRenderPosValid) {
            sc::Vec3 modelPos = mBubbleRenderPos;
            modelPos.y -= torsoOff;
            SyncActiveModelPos(m, targetActor, modelPos);
        }
        mHavePrevPlayerY = false;
        mHiddenFrames = 0U;
        ++mStats.Hidden;
        if (mBubbleReason == BubbleReason::Manual) {
            EmitEvent(CoopEvent::ManualBubble);
            if (targetActor != 0U) {
                if (const uint32_t pc =
                        CallPlayerSe(r, m, targetActor, "SeSyItemGoIntoStock", kTickAfterBubbleEnterSe);
                    pc != 0U) {
                    return pc;
                }
            }
        } else if (mBubbleReason == BubbleReason::Death) {
            EmitEvent(CoopEvent::DeathBubble);
        } else if (mBubbleReason == BubbleReason::Rescue) {
            EmitEvent(CoopEvent::RescueBubble);
        }
        return FinishTick(r, m);
    }

    template <typename Memory>
    uint32_t CompleteTickAlive(uint32_t* r, Memory& m) noexcept {
        const uint32_t targetActor = mBubbleActor != 0U ? mBubbleActor : mP2;
        const bool revivingP1 = (targetActor == mP1);
        const bool wasDead = revivingP1 ? mP1Died : mDied;
        const bool grantInvuln = wasDead || mBubbleReason == BubbleReason::Death ||
                                 mBubbleReason == BubbleReason::Rescue;
        if (revivingP1) {
            mP1Bubbled = false;
            mWantP1Bubble = false;
            mWantP1Warp = false;
            // "||": a life still owed from an earlier pop is not forgotten when
            // the player went back into a bubble before the charge was taken.
            mP1ChargePending = mP1ChargePending || mP1Died;
            mP1Died = false;
            mP1ReviveGraceSteps = mConfig.ReviveGraceSteps;
            mP1HaveLastPos = false;
        } else {
            mP2State = P2State::Active;
            mWantBubble = false;
            mWantWarp = false;
            mChargePending = mChargePending || mDied;
            mDied = false;
            mReviveGraceSteps = mConfig.ReviveGraceSteps;
        }
        mModelHidden = false;
        mBubbleReason = BubbleReason::None;
        mBubblePosValid = false;
        mBubbleRenderPosValid = false;
        ++mStats.Revived;
        mHavePrevPlayerY = false;
        if (grantInvuln && mConfig.ReviveInvulnSteps > 0U) {
            GrantActorInvuln(m, targetActor, mConfig.ReviveInvulnSteps);
        }
        EmitEvent(mLastPopByTouch ? CoopEvent::PoppedByTouch : CoopEvent::PoppedByButton);
        if (targetActor != 0U) {
            if (const uint32_t pc =
                    CallPlayerSe(r, m, targetActor, "SeSyItemGoOutOfStock", kTickAfterBubblePopSe);
                pc != 0U) {
                return pc;
            }
            if (const uint32_t pc =
                    CallPlayerSe(r, m, targetActor, "SePvWarpStart", kTickAfterBubblePopVoice);
                pc != 0U) {
                return pc;
            }
        }
        return FinishTick(r, m);
    }

    template <typename Memory>
    uint32_t P2Checks(uint32_t* r, Memory& m) noexcept {
        if (mP2 == 0U || mP1 == 0U) {
            return FinishTick(r, m);
        }
        if (mCourseIntroHudSteps > 0U && InPlay(m)) {
            --mCourseIntroHudSteps;
        }
        const uint32_t shadowHold = Word(m, mShadow + kCtrlHold);
        const bool manualChordHeld = (shadowHold & kGameBubbleChordMask) == kGameBubbleChordMask;
        const bool manualChordRising = manualChordHeld && !mPrevManualBubbleChord;
        mPrevManualBubbleChord = manualChordHeld;

        const uint32_t ctrl0 = Controller0(m);
        const uint32_t p1Hold = ctrl0 != 0U ? Word(m, ctrl0 + kCtrlHold) : 0U;
        const bool p1ManualChordHeld = (p1Hold & kGameBubbleChordMask) == kGameBubbleChordMask;
        const bool p1ManualChordRising = p1ManualChordHeld && !mPrevP1ManualBubbleChord;
        mPrevP1ManualBubbleChord = p1ManualChordHeld;

        // Track last known active P1 position for emergency drop-out wake-up.
        if (!mP1Bubbled && InPlay(m)) {
            if (const uint32_t p1t = TransAddr(m, mP1); p1t != 0U) {
                mP1SafePos = ReadVec(m, p1t);
                mP1SafePosValid = true;
            }
        }

        // Symmetric P1 bubble state (while P2 is active and equal):
        // P1 glides toward P2, P2 can jump-pop P1, or P1 can press A/B/X/Y to pop out beside P2.
        if (mP1Bubbled) {
            ++mHiddenFrames;
            const float hidden = static_cast<float>(mHiddenFrames) * mConfig.GameStepSeconds;
            const bool inPlay = InPlay(m);
            const bool partnerAlive = Live() && mP2State == P2State::Active && !mSitsOut &&
                                      !IsActorDeadOrMissed(m, mP2);
            // If the course leaves play (e.g. Mystery Box end, Time Up, or P2
            // finishing a boss arena) while P1 floats in a bubble, wake P1
            // immediately so the end sequence never waits forever on a dead P1.
            // Pause (CourseNervePlay + 0x10) is not an end sequence: keep P1 bubbled.
            const uint32_t nerve = CurrentSceneNerve(m);
            const bool courseLeftPlay =
                !InActiveCoursePlayNerve(m) && nerve != mBuild->CourseNervePlay + 0x10U;
            if (!partnerAlive || courseLeftPlay) {
                // Co-op ended or P2 dropped/died while P1 was bubbled: wake P1 immediately so
                // the course can never softlock with both players inactive.
                mLastPopByTouch = false;
                if (const uint32_t p2t = TransAddr(m, mP2); p2t != 0U && !IsActorDeadOrMissed(m, mP2)) {
                    (void)PlaceActorNextTo(m, mP1, mP2);
                } else if (mP1SafePosValid) {
                    const uint32_t p1t = TransAddr(m, mP1);
                    const sc::Vec3 oldP1 = p1t != 0U ? ReadVec(m, p1t) : mP1SafePos;
                    (void)SetPlayerPos(m, mP1, mP1SafePos, true);
                    mP1TrackValid = false;
                    mCamera.ShiftAnchor(mP1SafePos - oldP1);
                }
                ++mPopBurstSeq;
                mBubbleActor = mP1;
                const uint32_t a[] = {mP1};
                return Call(mTick, r, Virtual(m, mP1, kActorMakeAliveSlot), kTickAfterAlive, a);
            }
            const uint32_t p2t = TransAddr(m, mP2);
            bool touchPop = false;
            if (p2t != 0U) {
                const sc::Vec3 p2 = ReadVec(m, p2t);
                sc::Vec3 sideDir{1.0F, 0.0F, 0.0F};
                if (mCamValid) {
                    const sc::Vec3 back = mLastCamEye - mLastCamTarget;
                    const sc::Vec3 right = sc::Cross(mLastCamUp, back);
                    const float len = sc::Length(right);
                    if (len > 1e-4F) {
                        sideDir = right * (1.0F / len);
                    }
                }
                sc::Vec3 target = p2 + sideDir * mConfig.BubbleHoverSideOffset;
                target.y += mConfig.BubbleHoverHeight;
                if (!mBubblePosValid) {
                    mBubblePos = target;
                    mBubblePosValid = true;
                    mBubbleAnchorP1Y = p2.y;
                } else {
                    const sc::Vec3 delta = target - mBubblePos;
                    const float dist = sc::Length(delta);
                    if (dist > mConfig.BubbleSnapDistance) {
                        const float inv = 1.0F / dist;
                        mBubblePos = target - delta * (inv * (mConfig.BubbleSnapDistance * 0.45F));
                    } else if (dist > 1e-4F) {
                        float stepDist = dist * mConfig.BubbleGlideFactor;
                        if (mConfig.BubbleMaxGlideSpeed > 0.0F && stepDist > mConfig.BubbleMaxGlideSpeed) {
                            stepDist = mConfig.BubbleMaxGlideSpeed;
                        }
                        mBubblePos = mBubblePos + delta * (stepDist / dist);
                    }
                    if (p2.y < mBubbleAnchorP1Y) {
                        mBubbleAnchorP1Y = p2.y;
                    }
                }
                if (mConfig.EnableTouchPop && inPlay &&
                    hidden >= mConfig.TouchPopDelaySeconds &&
                    (p2.y - mBubbleAnchorP1Y) >= mConfig.BubbleJumpMinRise) {
                    sc::Vec3 p2Torso = p2;
                    p2Torso.y += 55.0F;
                    if (sc::Length(mBubblePos - p2Torso) <= mConfig.BubbleTouchRadius) {
                        touchPop = true;
                    }
                }
            }
            if (mBubblePosValid) {
                const float bobWorld = std::sin(hidden * 3.4F) * 14.0F;
                mBubbleRenderPos = mBubblePos;
                mBubbleRenderPos.y += bobWorld;
                mBubbleRenderPosValid = true;
            }
            const uint32_t p1Pressed =
                ctrl0 != 0U ? (Word(m, ctrl0 + kCtrlTrigger) & mConfig.ReviveButtons) : 0U;
            const bool buttonPop = hidden >= mConfig.ReviveDelaySeconds && p1Pressed != 0U;
            if (!inPlay || (!buttonPop && !touchPop)) {
                const bool showBubbleModel = InActiveCoursePlayNerve(m) && mBubbleRenderPosValid;
                if (showBubbleModel) {
                    sc::Vec3 modelPos = mBubbleRenderPos;
                    modelPos.y -= IsActorMini(m, mP1) ? 52.0F : 76.0F;
                    SyncActiveModelPos(m, mP1, modelPos);
                    if (mModelHidden || IsActorModelHidden(m, mP1)) {
                        if (const uint32_t mh = Word(m, mP1 + kPlayerModelHolder); mh != 0U) {
                            if (const uint32_t showFn = Virtual(m, mh, kModelHolderShowSlot); showFn != 0U) {
                                mBubbleActor = mP1;
                                const uint32_t a[] = {mh};
                                return Call(mTick, r, showFn, kTickAfterShowBubbleModel, a);
                            }
                        }
                        mModelHidden = false;
                    }
                } else if (!mModelHidden) {
                    if (const uint32_t mh = Word(m, mP1 + kPlayerModelHolder); mh != 0U) {
                        if (const uint32_t hideFn = Virtual(m, mh, kModelHolderHideSlot); hideFn != 0U) {
                            mBubbleActor = mP1;
                            const uint32_t a[] = {mh};
                            return Call(mTick, r, hideFn, kTickAfterHideBubbleModel, a);
                        }
                    }
                    mModelHidden = true;
                }
                return FinishTick(r, m);
            }
            mLastPopByTouch = touchPop && !buttonPop;
            if (mLastPopByTouch) {
                ++mStats.TouchPops;
            }
            (void)PlaceActorNextTo(m, mP1, mP2);
            ++mPopBurstSeq;
            mBubbleActor = mP1;
            const uint32_t a[] = {mP1};
            return Call(mTick, r, Virtual(m, mP1, kActorMakeAliveSlot), kTickAfterAlive, a);
        }

        if (mP2State == P2State::Hidden) {
            ++mHiddenFrames;
            const float hidden = static_cast<float>(mHiddenFrames) * mConfig.GameStepSeconds;
            const bool inPlay = InPlay(m);
            // Smoothly glide the floating 3D World bubble toward P1!
            const uint32_t p1t = TransAddr(m, mP1);
            bool touchPop = false;
            if (p1t != 0U) {
                const sc::Vec3 p1 = ReadVec(m, p1t);
                // Hover slightly above and off to P1's left along the camera right-axis so
                // the floating bubble never obscures Mario's face while staying easy to jump-pop.
                sc::Vec3 sideDir{1.0F, 0.0F, 0.0F};
                if (mCamValid) {
                    const sc::Vec3 back = mLastCamEye - mLastCamTarget;
                    const sc::Vec3 right = sc::Cross(mLastCamUp, back);
                    const float len = sc::Length(right);
                    if (len > 1e-4F) {
                        sideDir = right * (1.0F / len);
                    }
                }
                sc::Vec3 target = p1 + sideDir * mConfig.BubbleHoverSideOffset;
                target.y += mConfig.BubbleHoverHeight;
                if (!mBubblePosValid) {
                    mBubblePos = target;
                    mBubblePosValid = true;
                    mBubbleAnchorP1Y = p1.y;
                } else {
                    const sc::Vec3 delta = target - mBubblePos;
                    const float dist = sc::Length(delta);
                    if (dist > mConfig.BubbleSnapDistance) {
                        const float inv = 1.0F / dist;
                        mBubblePos = target - delta * (inv * (mConfig.BubbleSnapDistance * 0.45F));
                    } else if (dist > 1e-4F) {
                        float stepDist = dist * mConfig.BubbleGlideFactor;
                        if (mConfig.BubbleMaxGlideSpeed > 0.0F && stepDist > mConfig.BubbleMaxGlideSpeed) {
                            stepDist = mConfig.BubbleMaxGlideSpeed;
                        }
                        mBubblePos = mBubblePos + delta * (stepDist / dist);
                    }
                    if (p1.y < mBubbleAnchorP1Y) {
                        mBubbleAnchorP1Y = p1.y;
                    }
                }
                if (mConfig.EnableTouchPop && Live() && !mSitsOut && inPlay &&
                    hidden >= mConfig.TouchPopDelaySeconds &&
                    (p1.y - mBubbleAnchorP1Y) >= mConfig.BubbleJumpMinRise) {
                    sc::Vec3 p1Torso = p1;
                    p1Torso.y += 55.0F;
                    if (sc::Length(mBubblePos - p1Torso) <= mConfig.BubbleTouchRadius) {
                        touchPop = true;
                    }
                }
            }
            if (mBubblePosValid) {
                const float bobWorld = std::sin(hidden * 3.4F) * 14.0F;
                mBubbleRenderPos = mBubblePos;
                mBubbleRenderPos.y += bobWorld;
                mBubbleRenderPosValid = true;
            }
            const uint32_t pressed = Word(m, mShadow + kCtrlTrigger) & mConfig.ReviveButtons;
            const bool buttonPop = hidden >= mConfig.ReviveDelaySeconds && pressed != 0U;
            if (!Live() || mSitsOut || !inPlay || (!buttonPop && !touchPop)) {
                // Keep real 3D Luigi/Mario smoothly floating inside the soap bubble while
                // joined and in HUD play; hide the 3D model cleanly if P2 leaves, sits out,
                // or P1 enters death / TOO BAD! / Goal / warp cutscene so no frozen model
                // ever hangs mid-air without its soap bubble.
                const bool showBubbleModel = Live() && InActiveHudPlay(m) && !mSitsOut && mBubbleRenderPosValid;
                if (showBubbleModel) {
                    if (mBubbleReason == BubbleReason::Waiting) {
                        mBubbleReason = BubbleReason::Rescue;
                    }
                    sc::Vec3 modelPos = mBubbleRenderPos;
                    modelPos.y -= IsPlayer2Mini(m) ? 52.0F : 76.0F;
                    SyncActiveModelPos(m, mP2, modelPos);
                    if (mModelHidden || IsActorModelHidden(m, mP2)) {
                        if (const uint32_t mh = Word(m, mP2 + kPlayerModelHolder); mh != 0U) {
                            if (const uint32_t showFn = Virtual(m, mh, kModelHolderShowSlot); showFn != 0U) {
                                mBubbleActor = mP2;
                                const uint32_t a[] = {mh};
                                return Call(mTick, r, showFn, kTickAfterShowBubbleModel, a);
                            }
                        }
                        mModelHidden = false;
                    }
                } else {
                    if (!Live()) {
                        mBubbleReason = BubbleReason::Waiting;
                    }
                    if (!mModelHidden) {
                        if (const uint32_t mh = Word(m, mP2 + kPlayerModelHolder); mh != 0U) {
                            if (const uint32_t hideFn = Virtual(m, mh, kModelHolderHideSlot); hideFn != 0U) {
                                mBubbleActor = mP2;
                                const uint32_t a[] = {mh};
                                return Call(mTick, r, hideFn, kTickAfterHideBubbleModel, a);
                            }
                        }
                        mModelHidden = true;
                    }
                }
                return FinishTick(r, m);
            }
            mLastPopByTouch = touchPop && !buttonPop;
            if (mLastPopByTouch) {
                ++mStats.TouchPops;
            }
            (void)PlaceActorNextTo(m, mP2, mP1);
            ++mPopBurstSeq;
            mBubbleActor = mP2;
            const uint32_t a[] = {mP2};
            return Call(mTick, r, Virtual(m, mP2, kActorMakeAliveSlot), kTickAfterAlive, a);
        }
        if (!Live()) {
            mWantBubble = true;
            mPendingBubbleReason = BubbleReason::Waiting;
            return HideIfWanted(r, m);
        }
        // Apply clean side-by-side spawn offset on the first playable frame so
        // StageScene's course-start reset cannot leave P2 overlapping P1.
        if (mNeedsInitialOffset && InPlay(m)) {
            mNeedsInitialOffset = false;
            if (const uint32_t p1t = TransAddr(m, mP1); p1t != 0U) {
                sc::Vec3 at = ReadVec(m, p1t);
                at.x += mConfig.SpawnOffsetX;
                (void)SetPlayerPos(m, mP2, at, true);
                mHaveLastPos = false;
            }
        }
        // A bubble Player 1 is owed (a fatal hit taken last frame) comes first:
        // Player 2 stays out to pop it.
        if (mConfig.EnableManualBubble && manualChordRising && InPlay(m) && !mWantP1Bubble) {
            mWantBubble = true;
            mPendingBubbleReason = BubbleReason::Manual;
            ++mStats.ManualBubbles;
            return HideIfWanted(r, m);
        }
        if (mConfig.EnableManualBubble && p1ManualChordRising && InPlay(m) &&
            !IsActorDeadOrMissed(m, mP1) && !IsActorDeadOrMissed(m, mP2)) {
            mWantP1Bubble = true;
            mPendingBubbleReason = BubbleReason::Manual;
            ++mStats.ManualBubbles;
            return HideIfWanted(r, m);
        }
        if (mWantWarp && !InPlay(m)) {
            mWantWarp = false;
        }
        if (mWantP1Warp && !InPlay(m)) {
            mWantP1Warp = false;
        }
        if (mWantWarp && !mWantBubble && InPlay(m)) {
            mWantWarp = false;
            if (PlaceActorNextTo(m, mP2, mP1)) {
                ++mPopBurstSeq;
                ++mStats.Warped;
                mReviveGraceSteps = mConfig.ReviveGraceSteps;
            }
            mHaveLastPos = false;
            mHavePrevPlayerY = false;
            return FinishTick(r, m);
        }
        if (mWantP1Warp && !mWantP1Bubble && !mWantBubble && InPlay(m)) {
            mWantP1Warp = false;
            if (PlaceActorNextTo(m, mP1, mP2)) {
                ++mPopBurstSeq;
                ++mStats.Warped;
                mP1ReviveGraceSteps = mConfig.ReviveGraceSteps;
            }
            mP1HaveLastPos = false;
            mHavePrevPlayerY = false;
            return FinishTick(r, m);
        }
        if (mConfig.EnablePlayerInteraction && InPlay(m) && !mWantBubble && !mWantWarp &&
            !mWantP1Bubble && !mWantP1Warp &&
            !IsActorDeadOrMissed(m, mP1) && !IsActorDeadOrMissed(m, mP2)) {
            if (const uint32_t bouncePc = HandlePlayerInteraction(r, m); bouncePc != 0U) {
                return bouncePc;
            }
        }
        return ContinueP2PitCheck(r, m);
    }

    template <typename Memory>
    uint32_t ContinueP2PitCheck(uint32_t* r, Memory& m) noexcept {
        const uint32_t p2t = TransAddr(m, mP2);
        if (p2t == 0U) {
            return FinishTick(r, m);
        }
        const sc::Vec3 pos = ReadVec(m, p2t);
        if (mReviveGraceSteps > 0U) {
            --mReviveGraceSteps;
            mLastPos = pos;
            mHaveLastPos = true;
            return CheckP1Pit(r, m);
        }
        sc::Vec3 ahead = pos;
        if (mHaveLastPos) {
            const sc::Vec3 step = pos - mLastPos;
            ahead = pos + step * mConfig.LookAheadSteps;
            if (step.y < -mConfig.FallDropMinSpeed) {
                ahead.y -= mConfig.FallExtraDrop;
            }
        }
        mLastPos = pos;
        mHaveLastPos = true;
        if (!WriteVec(m, mTick.Scratch(), ahead)) {
            return HideIfWanted(r, m);
        }
        const uint32_t a[] = {mTick.Scratch()};
        return Call(mTick, r, mBuild->DeathAreaTestPc, kTickAfterArea, a);
    }

    template <typename Memory>
    uint32_t CheckP1Pit(uint32_t* r, Memory& m) noexcept {
        const uint32_t p1t = TransAddr(m, mP1);
        if (p1t == 0U || mP1Bubbled || mP2State != P2State::Active || mWantBubble || !Live() ||
            mSitsOut || !InPlay(m)) {
            return CheckP2Dead(r, m);
        }
        const sc::Vec3 pos = ReadVec(m, p1t);
        if (mP1ReviveGraceSteps > 0U) {
            --mP1ReviveGraceSteps;
            mP1LastPos = pos;
            mP1HaveLastPos = true;
            return CheckP2Dead(r, m);
        }
        sc::Vec3 step{};
        const bool hadLast = mP1HaveLastPos;
        if (hadLast) {
            step = pos - mP1LastPos;
        }
        mP1LastPos = pos;
        mP1HaveLastPos = true;
        // Only probe DeathArea for P1 when genuinely falling (never on standing play or
        // single-frame downward teleports out of a warp pipe/box).
        sc::Vec3 vel{};
        const bool velValid = ReadPlayerVelocity(m, mP1, &vel);
        if (velValid) {
            if (vel.y >= -0.5F) {
                return CheckP2Dead(r, m);
            }
        } else if (!hadLast || step.y >= -0.5F || step.y < -80.0F) {
            return CheckP2Dead(r, m);
        }
        const sc::Vec3 motion = velValid ? vel : step;
        sc::Vec3 ahead = pos + motion * mConfig.LookAheadSteps;
        if (motion.y < -mConfig.FallDropMinSpeed) {
            ahead.y -= mConfig.FallExtraDrop;
        }
        if (!WriteVec(m, mTick.Scratch(), ahead)) {
            return CheckP2Dead(r, m);
        }
        const uint32_t a[] = {mTick.Scratch()};
        return Call(mTick, r, mBuild->DeathAreaTestPc, kTickAfterP1Area, a);
    }

    template <typename Memory>
    bool WriteScratchSafeString(Memory& m, uint32_t scratch, const char* text) const noexcept {
        if (mBuild == nullptr || mBuild->SafeStringVtable == 0U || text == nullptr) {
            return false;
        }
        const uint32_t strAddr = scratch + 8U;
        if (!m.Write32(scratch, mBuild->SafeStringVtable) || !m.Write32(scratch + 4U, strAddr)) {
            return false;
        }
        // Pack null-terminated ASCII into little-endian words (max 52 bytes inside 64B scratch).
        std::size_t len = 0U;
        while (text[len] != '\0' && len < 51U) {
            ++len;
        }
        for (std::size_t off = 0U; off <= len; off += 4U) {
            uint32_t word = 0U;
            for (std::size_t b = 0U; b < 4U && (off + b) < len; ++b) {
                word |= static_cast<uint32_t>(static_cast<uint8_t>(text[off + b])) << (8U * b);
            }
            if (!m.Write32(strAddr + static_cast<uint32_t>(off), word)) {
                return false;
            }
        }
        return true;
    }

    template <typename Memory>
    void BeginBounceCharFlag(Memory& m, uint32_t actor) noexcept {
        if (mSaveFile == 0U || mP1Luigi == mP2Luigi || mBounceFlagActive) {
            return;
        }
        const bool wantLuigi = (actor == mP2) ? mP2Luigi : mP1Luigi;
        if (wantLuigi == mP1Luigi) {
            return;
        }
        uint32_t cur = 0U;
        if (!Read(m, mSaveFile + kSaveLuigiFlag, &cur)) {
            return;
        }
        mBounceFlagSaved = cur;
        if (m.Write32(mSaveFile + kSaveLuigiFlag, (cur & ~0xFFU) | (wantLuigi ? 1U : 0U))) {
            mBounceFlagActive = true;
        }
    }

    template <typename Memory>
    void EndBounceCharFlag(Memory& m) noexcept {
        if (mBounceFlagActive && mSaveFile != 0U) {
            (void)m.Write32(mSaveFile + kSaveLuigiFlag, mBounceFlagSaved);
            mBounceFlagActive = false;
        }
    }

    template <typename Memory>
    uint32_t CallPlayerSe(uint32_t* r, Memory& m, uint32_t actor, const char* seName,
                          uint32_t returnIndex) noexcept {
        const uint32_t seKeeper = Word(m, actor + kPlayerSeKeeper);
        const uint32_t startSeFn = seKeeper == 0U ? 0U : Virtual(m, seKeeper, kSeKeeperStartSeSlot);
        if (startSeFn == 0U || !WriteScratchSafeString(m, mTick.Scratch(), seName)) {
            return 0U;
        }
        BeginBounceCharFlag(m, actor);
        const uint32_t a[] = {seKeeper, mTick.Scratch()};
        const uint32_t pc = Call(mTick, r, startSeFn, returnIndex, a);
        if (pc == 0U) {
            EndBounceCharFlag(m);
        }
        return pc;
    }

    template <typename Memory>
    uint32_t CallPlayerAction(uint32_t* r, Memory& m, uint32_t actor, const char* actionName,
                              uint32_t returnIndex) noexcept {
        const uint32_t anim = Word(m, actor + kPlayerAnimator);
        const uint32_t startFn = anim == 0U ? 0U : Virtual(m, anim, kAnimatorStartActionSlot);
        if (startFn == 0U || !WriteScratchSafeString(m, mTick.Scratch(), actionName)) {
            return 0U;
        }
        BeginBounceCharFlag(m, actor);
        const uint32_t a[] = {anim, mTick.Scratch()};
        const uint32_t pc = Call(mTick, r, startFn, returnIndex, a);
        if (pc == 0U) {
            EndBounceCharFlag(m);
        }
        return pc;
    }

    template <typename Memory>
    uint32_t BounceStepSquishSe(uint32_t* r, Memory& m) noexcept {
        if (mBounceBottom != 0U) {
            if (const uint32_t pc = CallPlayerSe(r, m, mBounceBottom, "SePvSquat", kTickAfterSquishSe);
                pc != 0U) {
                return pc;
            }
        }
        return BounceStepSquishAnim(r, m);
    }

    template <typename Memory>
    uint32_t BounceStepSquishAnim(uint32_t* r, Memory& m) noexcept {
        if (mBounceBottom != 0U && mBounceBottomGrounded) {
            if (const uint32_t pc =
                    CallPlayerAction(r, m, mBounceBottom, "SquatLand", kTickAfterSquishAnim);
                pc != 0U) {
                return pc;
            }
        }
        return ContinueP2PitCheck(r, m);
    }

    template <typename Memory>
    bool ReadPlayerVelocity(Memory& m, uint32_t actor, sc::Vec3* out) const noexcept {
        const uint32_t holder = Word(m, actor + kPlayerStateHolder);
        const uint32_t prop = holder == 0U ? 0U : Word(m, holder + kStateHolderProp);
        if (prop == 0U) {
            return false;
        }
        *out = ReadVec(m, prop + kPropVelocity);
        return true;
    }

    template <typename Memory>
    void WritePlayerVelocity(Memory& m, uint32_t actor, sc::Vec3 vel) noexcept {
        const uint32_t holder = Word(m, actor + kPlayerStateHolder);
        const uint32_t prop = holder == 0U ? 0U : Word(m, holder + kStateHolderProp);
        if (prop != 0U) {
            (void)WriteVec(m, prop + kPropVelocity, vel);
        }
    }

    template <typename Memory>
    bool IsActorMini(Memory& m, uint32_t actor) const noexcept {
        if (actor == 0U) {
            return false;
        }
        if (const uint32_t holder = Word(m, actor + kPlayerStateHolder); holder != 0U) {
            if (const uint32_t figDir = Word(m, holder + kStateHolderFigureDirector); figDir != 0U) {
                return Word(m, figDir) == kFigureMini;
            }
        }
        if (const uint32_t mh = Word(m, actor + kPlayerModelHolder); mh != 0U) {
            return Word(m, mh + kModelHolderActiveIndex) == kFigureMini;
        }
        return false;
    }

    template <typename Memory>
    uint32_t HandlePlayerInteraction(uint32_t* r, Memory& m) noexcept {
        if (mBounceCooldownSteps > 0U) {
            --mBounceCooldownSteps;
        }
        const uint32_t p1t = TransAddr(m, mP1);
        const uint32_t p2t = TransAddr(m, mP2);
        if (p1t == 0U || p2t == 0U) {
            return 0U;
        }
        sc::Vec3 p1 = ReadVec(m, p1t);
        sc::Vec3 p2 = ReadVec(m, p2t);
        sc::Vec3 v1{};
        sc::Vec3 v2{};
        const bool v1Valid = ReadPlayerVelocity(m, mP1, &v1);
        const bool v2Valid = ReadPlayerVelocity(m, mP2, &v2);
        const bool havePrev = mHavePrevPlayerY;
        const float prevP1Y = mPrevP1Y;
        const float prevP2Y = mPrevP2Y;
        mPrevP1Y = p1.y;
        mPrevP2Y = p2.y;
        mHavePrevPlayerY = true;

        const float vy1 = v1Valid ? v1.y : (havePrev ? (p1.y - prevP1Y) : 0.0F);
        const float vy2 = v2Valid ? v2.y : (havePrev ? (p2.y - prevP2Y) : 0.0F);

        const float dx = p2.x - p1.x;
        const float dz = p2.z - p1.z;
        const float dxz = std::hypot(dx, dz);

        // 1. Super Mario 3D World head-stomp bounce (either brother jumping on the other's head).
        // Sets SM3DL's native PlayerTrigger bit 1 (Trample) so the bouncer executes SM3DL's real
        // PlayerActionTrample (velocity + jump-hold boost + TrampleJump anim + SePvTrampleJump voice),
        // plays the crisp stomp SFX, and gives the bottom brother a harmless SquatLand squish + voice.
        if (mBounceCooldownSteps == 0U && mReviveGraceSteps == 0U && dxz <= mConfig.PlayerBounceRadiusXZ) {
            auto tryHeadBounce = [&](uint32_t top, uint32_t bottom, sc::Vec3 topPos, sc::Vec3 botPos,
                                     float topVy, float botVy, float topPrevY,
                                     bool botVelValid, sc::Vec3 botVel) noexcept -> bool {
                const float botH = IsActorMini(m, bottom) ? 108.0F : 148.0F;
                const float dy = topPos.y - botPos.y;
                if (dy < botH * 0.42F || dy > botH + 28.0F) {
                    return false;
                }
                const bool descending = (topVy < -1.0F) || (havePrev && (topPos.y - topPrevY) < -0.75F);
                if (!descending || (topVy - botVy) >= -1.0F) {
                    return false;
                }
                if (const uint32_t holder = Word(m, top + kPlayerStateHolder); holder != 0U) {
                    if (const uint32_t trig = Word(m, holder + kStateHolderTrigger); trig != 0U) {
                        uint32_t bits = 0U;
                        if (Read(m, trig, &bits)) {
                            (void)m.Write32(trig, bits | (1U << kTriggerTrampleBit));
                        }
                    }
                }
                const float minClearY = botPos.y + botH * 0.85F;
                if (topPos.y < minClearY) {
                    topPos.y = minClearY;
                    (void)SetPlayerPos(m, top, topPos, false);
                }
                const bool botGrounded = std::fabs(botVy) < 3.5F;
                if (!botGrounded && botVelValid) {
                    botVel.y = std::min(botVel.y, -4.0F);
                    WritePlayerVelocity(m, bottom, botVel);
                }
                mBounceCooldownSteps = mConfig.BounceCooldownSteps;
                ++mStats.PlayerBounces;
                EmitEvent(CoopEvent::PlayerBounce);
                mBounceTop = top;
                mBounceBottom = bottom;
                mBounceBottomGrounded = botGrounded;
                return true;
            };
            if (tryHeadBounce(mP1, mP2, p1, p2, vy1, vy2, prevP1Y, v2Valid, v2) ||
                tryHeadBounce(mP2, mP1, p2, p1, vy2, vy1, prevP2Y, v1Valid, v1)) {
                if (const uint32_t pc =
                        CallPlayerSe(r, m, mBounceTop, "SeSyBeatEnemySequentially", kTickAfterBounceSe);
                    pc != 0U) {
                    return pc;
                }
                return BounceStepSquishSe(r, m);
            }
        }

        // 2. Side-by-side solid bump / push-out (keeps Mario & Luigi physically solid without
        // micro-jittering when walking closely side by side).
        const float minH = std::min(IsActorMini(m, mP1) ? 108.0F : 148.0F,
                                    IsActorMini(m, mP2) ? 108.0F : 148.0F);
        const float pen = mConfig.PlayerSolidDistance - dxz;
        if (std::fabs(p2.y - p1.y) < minH * 0.56F && pen > 4.0F) {
            float nx = 1.0F;
            float nz = 0.0F;
            if (dxz > 1e-3F) {
                nx = dx / dxz;
                nz = dz / dxz;
            } else if (mCamValid) {
                const sc::Vec3 right = sc::Cross(mLastCamUp, mLastCamEye - mLastCamTarget);
                const float rLen = std::hypot(right.x, right.z);
                if (rLen > 1e-3F) {
                    nx = right.x / rLen;
                    nz = right.z / rLen;
                }
            }
            const float halfPush = std::min((pen - 4.0F) * 0.35F, std::min(mConfig.PlayerMaxPushPerStep, 6.0F));
            p1.x -= nx * halfPush;
            p1.z -= nz * halfPush;
            p2.x += nx * halfPush;
            p2.z += nz * halfPush;
            (void)SetPlayerPos(m, mP1, p1, false);
            (void)SetPlayerPos(m, mP2, p2, false);
            if (v1Valid && v2Valid) {
                const float closing = (v1.x - v2.x) * nx + (v1.z - v2.z) * nz;
                if (closing > 2.5F) {
                    const float imp = std::min(closing * 0.55F, 5.5F);
                    v1.x -= nx * imp;
                    v1.z -= nz * imp;
                    v2.x += nx * imp;
                    v2.z += nz * imp;
                    WritePlayerVelocity(m, mP1, v1);
                    WritePlayerVelocity(m, mP2, v2);
                }
            }
            ++mStats.PlayerBumps;
        }
        return 0U;
    }

    template <typename Memory>
    bool SetPlayerPos(Memory& m, uint32_t actor, sc::Vec3 pos, bool zeroVelocity) noexcept {
        bool ok = false;
        if (const uint32_t t = TransAddr(m, actor); t != 0U) {
            ok = WriteVec(m, t, pos);
        }
        // SM3DL PlayerActor::movement copies PlayerProperty->mTrans
        // (**((actor)+0x74) + 0x00) back into mPoseKeeper->mTrans every frame,
        // so both must be updated when spawning, popping, or warping P2.
        if (const uint32_t holder = Word(m, actor + kPlayerStateHolder); holder != 0U) {
            if (const uint32_t prop = Word(m, holder); prop != 0U) {
                if (WriteVec(m, prop, pos)) {
                    ok = true;
                }
                if (zeroVelocity) {
                    (void)WriteVec(m, prop + 0x24U, sc::Vec3{0.0F, 0.0F, 0.0F});
                }
            }
        }
        // Also move the active PlayerModel child LiveActor immediately so it never
        // flashes for a single frame at the old location on bubble pop-out.
        SyncActiveModelPos(m, actor, pos);
        return ok;
    }

    template <typename Memory>
    void SyncActiveModelPos(Memory& m, uint32_t actor, sc::Vec3 pos) noexcept {
        if (const uint32_t mh = Word(m, actor + kPlayerModelHolder); mh != 0U) {
            const uint32_t idx = Word(m, mh + kModelHolderActiveIndex);
            if (idx < 8U) {
                if (const uint32_t model = Word(m, mh + kModelHolderArray + idx * 4U); model != 0U) {
                    if (const uint32_t mt = TransAddr(m, model); mt != 0U) {
                        (void)WriteVec(m, mt, pos);
                    }
                }
            }
        }
    }

    template <typename Memory>
    bool PlaceActorNextTo(Memory& m, uint32_t movingActor, uint32_t anchorActor) noexcept {
        const uint32_t anchorT = TransAddr(m, anchorActor);
        if (anchorT == 0U || movingActor == 0U) {
            return false;
        }
        sc::Vec3 oldMoving{};
        bool haveOldMoving = false;
        if (movingActor == mP1) {
            if (const uint32_t movingT = TransAddr(m, movingActor); movingT != 0U) {
                oldMoving = ReadVec(m, movingT);
                haveOldMoving = true;
            }
        }
        sc::Vec3 at = ReadVec(m, anchorT);
        if (mConfig.ReviveOffsetX != 0.0F) {
            at.x += mConfig.ReviveOffsetX;
        } else if (mConfig.ReviveSideOffset > 0.0F) {
            // Pop out just beside the active partner toward where the bubble was hovering so
            // Mario and Luigi never overlap or z-fight on pop-out while staying on solid ground.
            float sx = -1.0F;
            float sz = 0.0F;
            if (mBubblePosValid) {
                const float bx = mBubblePos.x - at.x;
                const float bz = mBubblePos.z - at.z;
                const float bl = std::hypot(bx, bz);
                if (bl > 1e-3F) {
                    sx = bx / bl;
                    sz = bz / bl;
                }
            } else if (mCamValid) {
                const sc::Vec3 right = sc::Cross(mLastCamUp, mLastCamEye - mLastCamTarget);
                const float rl = std::hypot(right.x, right.z);
                if (rl > 1e-3F) {
                    sx = -right.x / rl;
                    sz = -right.z / rl;
                }
            }
            at.x += sx * mConfig.ReviveSideOffset;
            at.z += sz * mConfig.ReviveSideOffset;
        }
        at.y += mConfig.ReviveOffsetY;
        const float centerOff = IsActorMini(m, movingActor) ? 52.0F : 76.0F;
        mPopBurstPos = at;
        mPopBurstPos.y += centerOff;
        const bool ok = SetPlayerPos(m, movingActor, at, true);
        if (movingActor == mP1) {
            mP1TrackValid = false;  // the engine's move, not a trip of Player 1's own
        }
        if (ok && movingActor == mP1 && haveOldMoving) {
            mCamera.ShiftAnchor(at - oldMoving);
        }
        return ok;
    }

    template <typename Memory>
    uint32_t CheckP2Dead(uint32_t* r, Memory& m) noexcept {
        const uint32_t state = Word(m, mP2 + kPlayerStateObject);
        if (state == 0U) {
            return HideIfWanted(r, m);
        }
        const uint32_t a[] = {state};
        return Call(mTick, r, Virtual(m, state, kStateIsDeadSlot), kTickAfterDead, a);
    }

    template <typename Memory>
    uint32_t HideIfWanted(uint32_t* r, Memory& m) noexcept {
        if (mWantBubble && mP2State == P2State::Active) {
            mBubbleActor = mP2;
            const uint32_t a[] = {mP2};
            return Call(mTick, r, Virtual(m, mP2, kActorMakeDeadSlot), kTickAfterHide, a);
        }
        // A bubble Player 1 was owed when the course left play (it took the
        // goal pole in the frame of the hit, or Player 2 ran off screen during
        // the goal sequence): dropped, like a pull that is no longer wanted.
        // Player 1 could not leave a bubble there, and the game needs it.
        if (mWantP1Bubble && !mP1Bubbled && !InActiveCoursePlayNerve(m)) {
            mWantP1Bubble = false;
            mP1Died = false;
            mPendingBubbleReason = BubbleReason::None;
            ++mStats.P1BubblesDropped;
        }
        if (mWantP1Bubble && !mP1Bubbled && mP2State == P2State::Active && Live() && !mSitsOut) {
            mBubbleActor = mP1;
            const uint32_t a[] = {mP1};
            return Call(mTick, r, Virtual(m, mP1, kActorMakeDeadSlot), kTickAfterHide, a);
        }
        return FinishTick(r, m);
    }

    template <typename Memory>
    uint32_t FinishTick(uint32_t* r, Memory& m) noexcept {
        EndBounceCharFlag(m);
        (void)mTick.Finish(r, true);
        WriteMirror(m);
        const uint32_t original = mBuild->PlayerMovement.Original;
        if (mTickForP2) {
            mTickForP2 = false;
            if (mP2 != 0U && r[0] == mP2 && mShadow != 0U) {
                return ScopeP2(r, m, original);
            }
        }
        return original;
    }

    // ------------------------------------------------------------ V3
    template <typename Memory>
    uint32_t OnV3(uint32_t index, uint32_t* r, Memory& m) noexcept {
        const uint32_t original = mBuild->PlayerInit.Original;
        if (index == kV3) {
            const uint32_t self = r[0];
            if (mV3.Active()) {
                return original;
            }
            if (IsSceneCreation(r[14])) {
                if (mScope.Depth() > 0U) {
                    (void)mScope.EndFrame(m);
                }
                if (!mTick.Active()) {
                    ResetScene();
                }
            }
            if (!mEnabled || mP2 != 0U) {
                return original;
            }
            if (r[14] != mBuild->CourseInitReturnPc) {
                ++mStats.SpawnSkippedScene;
                return original;
            }
            const uint32_t scene = r[kSceneRegister];
            mV3Scene = Word(m, scene) == SceneVt() ? scene : 0U;
            if (mV3Scene == 0U) {
                ++mStats.SceneUnknown;
            }
            mV3Basis = Word(m, self + kPlayerCameraBasis);
            if (!mV3.Begin(r, r[14], 16U)) {
                ++mStats.ChainFaults;
                return original;
            }
            const uint32_t a[] = {self, r[1], r[2]};
            return Call(mV3, r, original, kV3AfterP1, a);
        }
        switch (index) {
            case kV3AfterP1: {
                (void)mV3.Returned(r);
                const uint32_t a[] = {kP2AllocSize};
                return Call(mV3, r, mBuild->OperatorNewHeapPc, kV3AfterAlloc, a);
            }
            case kV3AfterAlloc: {
                mV3P2 = mV3.Returned(r);
                if (mV3P2 == 0U) {
                    return mV3.Finish(r, false);
                }
                const uint32_t a[] = {mV3P2 + kPlayerActorSize, Manager(m)};
                return Call(mV3, r, mBuild->ControllerCtorPc, kV3AfterShadow, a);
            }
            case kV3AfterShadow: {
                (void)mV3.Returned(r);
                const uint32_t a[] = {mV3P2, mV3Basis};
                return Call(mV3, r, mBuild->PlayerActorCtorPc, kV3AfterCtor, a);
            }
            case kV3AfterCtor:
                (void)mV3.Returned(r);
                return Call0(mV3, r, mBuild->GetGameDataHolderPc, kV3AfterHolder);
            case kV3AfterHolder: {
                const uint32_t a[] = {mV3.Returned(r)};
                return Call(mV3, r, mBuild->GetCurrentSaveFilePc, kV3AfterSave, a);
            }
            case kV3AfterSave: {
                mV3Save = mV3.Returned(r);
                if (mV3Save == 0U || !Read(m, mV3Save + kSaveLuigiFlag, &mV3OldFlagWord)) {
                    return 0U;
                }
                const bool p1IsLuigi = (mV3OldFlagWord & 0xFFU) != 0U;
                mV3P1Luigi = p1IsLuigi;
                if (mConfig.P2Char == P2Character::AutoPartner) {
                    mV3Luigi = mConfig.Player2Luigi ? !p1IsLuigi : false;
                } else {
                    mV3Luigi = (mConfig.P2Char == P2Character::Luigi);
                }
                const uint32_t flag = mV3Luigi ? 1U : 0U;
                if (!m.Write32(mV3Save + kSaveLuigiFlag, (mV3OldFlagWord & ~0xFFU) | flag)) {
                    return 0U;
                }
                mV3FlagWritten = true;
                // SM3DL only registers the active save character's ResourceCategory at boot
                // ("Mario" or "Luigi" on the 1.5 MB PlayerHeap). When P2 uses the other
                // character, register its category on SceneHeapResource so every Luigi/Mario
                // model and silhouette loads legally on all courses (including Mystery Box)
                // and remove it cleanly in V8 StageSceneDelete.
                const uint32_t sceneHeap = SceneResourceHeap(m);
                const uint8_t catTag = mV3Luigi ? 1U : 2U;
                const uint32_t catStr = CategoryNameStr(catTag);
                if (mV3Luigi != p1IsLuigi && mBuild->AddResourceCategoryPc != 0U &&
                    mBuild->SafeStringVtable != 0U && catStr != 0U && sceneHeap != 0U) {
                    const uint32_t s = mV3.Scratch();
                    if (m.Write32(s, mBuild->SafeStringVtable) && m.Write32(s + 4U, catStr)) {
                        mP2CategoryAdded = catTag;
                        const uint32_t a[] = {s, 24U, sceneHeap};
                        return Call(mV3, r, mBuild->AddResourceCategoryPc, kV3AfterCategory, a);
                    }
                }
                const uint32_t a[] = {mV3.Scratch()};
                return Call(mV3, r, mBuild->BuildPlayerInitBlockPc, kV3AfterBlock, a);
            }
            case kV3AfterCategory: {
                (void)mV3.Returned(r);
                const uint32_t a[] = {mV3.Scratch()};
                return Call(mV3, r, mBuild->BuildPlayerInitBlockPc, kV3AfterBlock, a);
            }
            case kV3AfterBlock: {
                (void)mV3.Returned(r);
                const uint32_t a[] = {mV3P2, mV3.SavedArg(1), mV3.Scratch()};
                return Call(mV3, r, original, kV3AfterP2, a);
            }
            case kV3AfterP2: {
                (void)mV3.Returned(r);
                RestoreSaveFlag(m);
                const uint32_t p1 = mV3.SavedArg(0);
                const uint32_t p1t = TransAddr(m, p1);
                if (p1t != 0U) {
                    sc::Vec3 at = ReadVec(m, p1t);
                    at.x += mConfig.SpawnOffsetX;
                    (void)SetPlayerPos(m, mV3P2, at, true);
                }
                mP1 = p1;
                mScene = mV3Scene;
                mBasis = mV3Basis;
                mP2 = mV3P2;
                mShadow = mV3P2 + kPlayerActorSize;
                mP2State = P2State::Active;
                mBubbleReason = BubbleReason::None;
                mP1Luigi = mV3P1Luigi;
                mP2Luigi = mV3Luigi;
                mSaveFile = mV3Save;
                mNeedsInitialOffset = true;
                mCourseIntroHudSteps = mConfig.CourseIntroHudDelaySteps;
                ++mStats.ShadowCreated;
                ++mStats.Spawned;
                mMirrorOk = true;  // made with kP2AllocSize
                EmitEvent(CoopEvent::Spawned);
                if (!Live()) {
                    // P2 has not joined yet: hide P2 immediately before frame 1 renders
                    // so no unjoined ghost overlaps P1 during the course intro.
                    const uint32_t a[] = {mV3P2};
                    return Call(mV3, r, Virtual(m, mV3P2, kActorMakeDeadSlot), kV3AfterHide, a);
                }
                WriteMirror(m);
                return mV3.Finish(r, false);
            }
            case kV3AfterHide: {
                (void)mV3.Returned(r);
                if (const uint32_t mh = Word(m, mV3P2 + kPlayerModelHolder); mh != 0U) {
                    if (const uint32_t hideFn = Virtual(m, mh, kModelHolderHideSlot); hideFn != 0U) {
                        const uint32_t a[] = {mh};
                        return Call(mV3, r, hideFn, kV3AfterHideModel, a);
                    }
                }
                return CompleteV3Hide(r, m);
            }
            case kV3AfterHideModel: {
                (void)mV3.Returned(r);
                return CompleteV3Hide(r, m);
            }
            default:
                return 0U;
        }
    }

    template <typename Memory>
    uint32_t CompleteV3Hide(uint32_t* r, Memory& m) noexcept {
        mP2State = P2State::Hidden;
        mModelHidden = true;
        mBubbleReason = BubbleReason::Waiting;
        mNeedsInitialOffset = false;
        mHiddenFrames = 0U;
        ++mStats.Hidden;
        WriteMirror(m);
        return mV3.Finish(r, false);
    }

    template <typename Memory>
    void RestoreSaveFlag(Memory& m) noexcept {
        if (mV3FlagWritten) {
            (void)m.Write32(mV3Save + kSaveLuigiFlag, mV3OldFlagWord);
            mV3FlagWritten = false;
        }
    }

    template <typename Memory>
    uint32_t AbortV3(uint32_t* r, Memory& m) noexcept {
        RestoreSaveFlag(m);
        ++mStats.ChainFaults;
        return mV3.Finish(r, false);
    }

    // ------------------------------------------------------------ V4 / V5
    template <typename Memory>
    void Relearn(uint32_t self, Memory& m) noexcept {
        const uint32_t app = App(m);
        const uint32_t current = app == 0U ? 0U : Word(m, app + kAppPlayerActor);
        if (current != 0U && self == current) {
            if (!mEnabled && ++mLookSeen >= kLookFrames) {
                mRelearn = false;
            }
            return;
        }
        if (current == 0U || !IsP2Block(m, self)) {
            return;
        }
        // The state's own copy of the block, when this layout wrote one: the
        // course carries on as it was saved (who is in a bubble and why,
        // lives owed, characters, the camera's smoothing).
        if (PersistBlock mirror; mConfig.GuestMirror && ReadMirror(m, self, &mirror) &&
                                 mirror.P2 == self && mirror.P1 == current && BlockFitsGuest(m, mirror)) {
            AdoptBlock(mirror);
            mMirrorOk = true;
            mRelearn = false;
            ++mStats.Relearnt;
            ++mStats.MirrorRestored;
            return;
        }
        mP1 = current;
        mBasis = Word(m, current + kPlayerCameraBasis);
        mScene = 0U;
        mP2 = self;
        mShadow = self + kPlayerActorSize;
        uint32_t flagWord = 0U;
        const bool dead = Read(m, self + (kActorDeadFlag & ~3U), &flagWord) &&
                          ((flagWord >> (8U * (kActorDeadFlag & 3U))) & 0xFFU) != 0U;
        mP2State = dead ? P2State::Hidden : P2State::Active;
        mBubbleReason = dead ? (Live() ? BubbleReason::Manual : BubbleReason::Waiting) : BubbleReason::None;
        mBubblePosValid = false;
        mHiddenFrames = 0U;
        mDied = false;
        // The characters, as the spawn chose them: Player 1's is the one
        // whose constants the game holds outside Player 2's scope.
        const uint32_t constHolder = Word(m, mBuild->PlayerConstHolderPtr);
        mP1Luigi = constHolder != 0U && Word(m, constHolder + kConstHolderActive) == mBuild->LuigiConst;
        mP2Luigi = mConfig.P2Char == P2Character::AutoPartner
                       ? (mConfig.Player2Luigi && !mP1Luigi)
                       : mConfig.P2Char == P2Character::Luigi;
        mRelearn = false;
        ++mStats.Relearnt;
    }

    template <typename Memory>
    uint32_t OnScope(uint32_t index, uint32_t* r, Memory& m) noexcept {
        if (index == kScopePost) {
            const uint32_t resume = mScope.ExitTop(m);
            if (resume == 0U) {
                ++mStats.ScopeFaults;
            }
            return resume;
        }
        const uint32_t original = index == kV4         ? mBuild->PlayerMovement.Original
                                  : index == kV5Attack ? mBuild->PlayerAttackSensor.Original
                                                       : mBuild->PlayerReceiveMsg.Original;
        const uint32_t self = r[0];
        if (mP2 == 0U && mRelearn && index == kV4 && mScope.Depth() == 0U) {
            Relearn(self, m);
        }
        if (mP2 == 0U || self == 0U) {
            return original;
        }
        if (self == mP1) {
            // Only while the course is in play: once Player 1 holds the goal
            // pole or the course is ending, the game's own handler decides,
            // as it does without co-op. A bubble then would leave Player 1
            // hidden with no way out (pops need the course in play).
            if (index == kV5Receive && !mP1Bubbled && mP2State == P2State::Active && Live() && !mSitsOut &&
                InActiveCoursePlayNerve(m)) {
                const uint32_t msgId = r[1];
                const bool isDamageMsg = msgId == kMsgEnemyAttack ||
                                         msgId == kMsgEnemyAttackNeedle ||
                                         msgId == kMsgPlayerDamage;
                if (isDamageMsg) {
                    const uint32_t recvSensor = r[3];
                    const bool validReceiver = recvSensor != 0U && Word(m, recvSensor + 4U) != 0U &&
                                               !IsTailAttackSensor(m, recvSensor);
                    if (validReceiver && !mWantP1Bubble && !mWantBubble &&
                        IsActorMini(m, mP1) && !IsActorNoDamage(m, mP1)) {
                        // Small P1 took a fatal hit while P2 is active and alive:
                        // enter a 3D World Death Bubble floating toward P2 instead of killing the course!
                        mP1Died = true;
                        ++mStats.DeadSeen;
                        mWantP1Bubble = true;
                        mPendingBubbleReason = BubbleReason::Death;
                        r[0] = 0U;
                        return r[14];
                    }
                }
            }
            if (index == kV4) {
                if (mScope.Depth() > 0U) {
                    (void)mScope.EndFrame(m);
                }
                if (mTickFrame == mFrameNo) {
                    return original;
                }
                return StartTick(r, m, false);
            }
            if (mScope.TopId() == mP2 && mP1World.Pad != 0U) {
                return EnterScope(r, m, mP1, mP1World, original, true);
            }
            return original;
        }
        if (self != mP2 || mShadow == 0U) {
            return original;
        }
        if (index == kV5Receive && mP2State == P2State::Active) {
            const uint32_t msgId = r[1];
            const bool isDamageMsg = msgId == kMsgEnemyAttack ||
                                     msgId == kMsgEnemyAttackNeedle ||
                                     msgId == kMsgPlayerDamage;
            if (isDamageMsg) {
                if (!mConfig.Player2TakesDamage) {
                    r[0] = 0U;
                    return r[14];
                }
                const uint32_t recvSensor = r[3];
                const bool validReceiver = recvSensor != 0U && Word(m, recvSensor + 4U) != 0U &&
                                           !IsTailAttackSensor(m, recvSensor);
                if (validReceiver && !mWantBubble && !mP1Bubbled &&
                    IsPlayer2Mini(m) && !IsActorNoDamage(m, mP2)) {
                    // Small P2 took a fatal hit: absorb before SM3DL enters unrecoverable
                    // PlayerActionDie so P2 cleanly enters a 3D World Death Bubble, charges
                    // one shared life on pop-out, and revives fully playable.
                    mDied = true;
                    ++mStats.DeadSeen;
                    mWantBubble = true;
                    mPendingBubbleReason = BubbleReason::Death;
                    r[0] = 0U;
                    return r[14];
                }
            }
        }
        if (index == kV4 && mTickFrame != mFrameNo && mScope.Depth() == 0U && !mTick.Active()) {
            return StartTick(r, m, true);
        }
        return ScopeP2(r, m, original);
    }

    template <typename Memory>
    bool IsTailAttackSensor(Memory& m, uint32_t sensor) const noexcept {
        const uint32_t namePtr = Word(m, sensor);
        // "TailAttack" starts with ASCII "Tail" (0x6C696154 LE).
        return namePtr != 0U && Word(m, namePtr) == 0x6C696154U;
    }

    template <typename Memory>
    bool IsPlayer2Mini(Memory& m) const noexcept {
        return IsActorMini(m, mP2);
    }

    template <typename Memory>
    void GrantActorInvuln(Memory& m, uint32_t actor, uint32_t steps) noexcept {
        if (actor == 0U || steps == 0U) {
            return;
        }
        const uint32_t holder = Word(m, actor + kPlayerStateHolder);
        const uint32_t nd = holder == 0U ? 0U : Word(m, holder + kStateHolderNoDamage);
        if (nd == 0U) {
            return;
        }
        const uint32_t cur = Word(m, nd + kNoDamageTimerOffset);
        if (cur < steps) {
            (void)m.Write32(nd + kNoDamageTimerOffset, steps);
        }
    }

    template <typename Memory>
    void ClearActorInvuln(Memory& m, uint32_t actor) noexcept {
        if (actor == 0U) {
            return;
        }
        const uint32_t holder = Word(m, actor + kPlayerStateHolder);
        const uint32_t nd = holder == 0U ? 0U : Word(m, holder + kStateHolderNoDamage);
        if (nd != 0U) {
            (void)m.Write32(nd + kNoDamageTimerOffset, 0U);
        }
    }

    template <typename Memory>
    bool IsActorModelHidden(Memory& m, uint32_t actor) const noexcept {
        if (actor == 0U) {
            return false;
        }
        const uint32_t mh = Word(m, actor + kPlayerModelHolder);
        if (mh == 0U) {
            return false;
        }
        uint32_t word = 0U;
        if (!Read(m, mh + (kModelHolderHiddenFlag & ~3U), &word)) {
            return false;
        }
        return ((word >> (8U * (kModelHolderHiddenFlag & 3U))) & 0xFFU) != 0U;
    }

    template <typename Memory>
    bool IsActorNoDamage(Memory& m, uint32_t actor) const noexcept {
        if (actor == 0U) {
            return false;
        }
        const uint32_t holder = Word(m, actor + kPlayerStateHolder);
        if (holder == 0U) {
            return false;
        }
        const uint32_t nd = Word(m, holder + kStateHolderNoDamage);
        if (nd == 0U) {
            return false;
        }
        const uint32_t flags = Word(m, nd + kNoDamageFlagsOffset) & 0x00FFFFFFU;
        const uint32_t timer = Word(m, nd + kNoDamageTimerOffset);
        return flags != 0U || timer != 0U;
    }

    template <typename Memory>
    uint32_t ScopeP2(uint32_t* r, Memory& m, uint32_t original) noexcept {
        const uint32_t arr = PadArray(m);
        const uint32_t app = App(m);
        const uint32_t holder = Word(m, mBuild->PlayerConstHolderPtr);
        if (arr == 0U || app == 0U || holder == 0U) {
            return original;
        }
        if (mScope.Depth() == 0U) {
            mP1World = {Word(m, arr), Word(m, app + kAppPlayerActor), Word(m, holder + kConstHolderActive)};
        }
        const World p2World{mShadow, mP2, mP2Luigi ? mBuild->LuigiConst : mBuild->MarioConst};
        return EnterScope(r, m, mP2, p2World, original, false);
    }

    struct World {
        uint32_t Pad = 0U;
        uint32_t Player = 0U;
        uint32_t Const = 0U;
    };

    template <typename Memory>
    uint32_t EnterScope(uint32_t* r, Memory& m, uint32_t owner, const World& w, uint32_t original,
                        bool forP1) noexcept {
        const uint32_t arr = PadArray(m);
        const uint32_t app = App(m);
        const uint32_t holder = Word(m, mBuild->PlayerConstHolderPtr);
        if (arr == 0U || app == 0U || holder == 0U) {
            return original;
        }
        std::array<sc::WordSwap, 4> swaps{{
            {arr, w.Pad},
            {app + kAppPlayerActor, w.Player},
            {holder + kConstHolderActive, w.Const},
            {},
        }};
        std::size_t swapCount = 3U;
        // Also scope SaveFile::mIsLuigi while P2 runs so Luigi gets authentic Luigi animations
        // (e.g. JumpLuigi scuttle) and voice lines, and Mario gets Mario's when P1 is Luigi.
        if (mSaveFile != 0U && mP1Luigi != mP2Luigi) {
            uint32_t curFlagWord = 0U;
            if (Read(m, mSaveFile + kSaveLuigiFlag, &curFlagWord)) {
                const bool wantLuigi = forP1 ? mP1Luigi : mP2Luigi;
                swaps[3] = {mSaveFile + kSaveLuigiFlag,
                            (curFlagWord & ~0xFFU) | (wantLuigi ? 1U : 0U)};
                swapCount = 4U;
            }
        }
        if (!mScope.Enter(m, owner, std::span<const sc::WordSwap>(swaps.data(), swapCount), r[14])) {
            ++mStats.ScopeFaults;
            return original;
        }
        ++(forP1 ? mStats.P1ScopesEntered : mStats.ScopesEntered);
        r[14] = Pc(kScopePost);
        return original;
    }

    // ------------------------------------------------------------ V6
    template <typename Memory>
    bool CourseAlive(Memory& m) const noexcept {
        return mScene == 0U || Word(m, mScene) == SceneVt();
    }

    template <typename Memory>
    uint32_t CurrentSceneNerve(Memory& m) const noexcept {
        if (mScene == 0U) {
            return mBuild->CourseNervePlay;
        }
        uint32_t keeper = 0U;
        uint32_t lastNerve = 0U;
        if (!Read(m, mScene + kSceneNerveKeeper, &keeper) || keeper == 0U ||
            !Read(m, keeper + kKeeperNerve, &lastNerve)) {
            return mBuild->CourseNervePlay;
        }
        // Match NerveKeeper::getCurrentNerve (0x0032fd54): mNextNerve overrides mLastNerve.
        uint32_t nextNerve = 0U;
        (void)Read(m, keeper + kKeeperNextNerve, &nextNerve);
        return nextNerve != 0U ? nextNerve : lastNerve;
    }

    template <typename Memory>
    bool InPlay(Memory& m) const noexcept {
        return CurrentSceneNerve(m) == mBuild->CourseNervePlay;
    }

    template <typename Memory>
    bool InActiveCoursePlayNerve(Memory& m) const noexcept {
        const uint32_t nerve = CurrentSceneNerve(m);
        const uint32_t play = mBuild->CourseNervePlay;
        return nerve == play || nerve == play + 4U || nerve == play + 8U;
    }

    // Keeps co-op HUD steady across SM3DL's brief in-play hit-stop / figure-change
    // nerves (CourseNervePlay + 4 / + 8) where Nintendo's own HUD stays visible,
    // while still hiding cleanly on Course Intro, Pause, genuine Death/TOO BAD!, and Goal cutscenes.
    template <typename Memory>
    bool InActiveHudPlay(Memory& m) const noexcept {
        if (!mP1Bubbled && IsActorDeadOrMissed(m, mP1)) {
            return false;
        }
        if (mP1Bubbled && IsActorDeadOrMissed(m, mP2)) {
            return false;
        }
        return InActiveCoursePlayNerve(m);
    }

    template <typename Memory>
    bool HudInPlay(Memory& m) const noexcept {
        return mCourseIntroHudSteps == 0U && InActiveHudPlay(m);
    }

    template <typename Memory>
    uint32_t OnV6(uint32_t* r, Memory& m) noexcept {
        const uint32_t original = mBuild->LookAtCalcView.Original;
        const uint32_t cam = r[0];
        const uint32_t lr = r[14];
        if (TakePendingEnd(m) || mP2 == 0U || mP1 == 0U) {
            return original;
        }
        if (lr == mBuild->CameraBasisReturnPc) {
            // Ignore secondary/event cameras WITHOUT clearing mCamPaired, so a secondary
            // camera calcViewMtx never causes a 1-frame snap on the main camera.
            if (mBasis != 0U && cam != mBasis) {
                return original;
            }
            if (!CourseAlive(m)) {
                if (!mTick.Active() && !mV3.Active() && !mV8.Active()) {
                    ++mStats.SceneLost;
                    EndScene(m, false);
                }
                return original;
            }
            sc::CameraPose pose;
            pose.Eye = ReadVec(m, cam + kLookAtPos);
            pose.Target = ReadVec(m, cam + kLookAtAt);
            pose.Up = ReadVec(m, cam + kLookAtUp);
            pose.FovY = mLiveCamFovY > 0.1F ? mLiveCamFovY : mConfig.FovY;
            pose.Aspect = mConfig.Aspect;

            const bool p2Out = mP2State == P2State::Active;
            if (!Live() && !p2Out && !mP1Bubbled && !mCamera.Started()) {
                // Keep live camera vectors fresh for 3D overlay projection even while idle.
                mP1TrackValid = false;
                mLastCamEye = pose.Eye;
                mLastCamTarget = pose.Target;
                mLastCamUp = pose.Up;
                mCamValid = true;
                return original;
            }
            const uint32_t t1 = TransAddr(m, mP1);
            const uint32_t t2 = TransAddr(m, mP2);
            if (t1 == 0U || t2 == 0U) {
                return original;
            }
            const bool inPlay = InPlay(m);
            if (p2Out && !inPlay) {
                ++mStats.CameraOutOfPlay;
            }
            // Equal-player dynamic leadership: when both are active, whoever is actively
            // moving with stick input leads if the other player is idle and falls behind;
            // equal activity breaks ties cleanly so both share exact 50/50 midpoint framing.
            const uint32_t ctrl0 = Controller0(m);
            const float p1Move =
                ctrl0 != 0U ? std::hypot(std::bit_cast<float>(Word(m, ctrl0 + kCtrlStickX)),
                                         std::bit_cast<float>(Word(m, ctrl0 + kCtrlStickY)))
                            : 0.0F;
            const float p2Move =
                mShadow != 0U ? std::hypot(std::bit_cast<float>(Word(m, mShadow + kCtrlStickX)),
                                           std::bit_cast<float>(Word(m, mShadow + kCtrlStickY)))
                              : 0.0F;
            const bool p1Active = !mP1Bubbled;
            const bool p1GameHidden = p1Active && IsActorDeadOrMissed(m, mP1);
            const bool p2Active = p2Out && inPlay;
            const sc::Vec3 p1Pos = ReadVec(m, t1);
            // A jump of Player 1's own (a pipe, a warp box, a door): it leads
            // from here, and a pull back to Player 2 asked for before the trip
            // is dropped. The engine's own placements of Player 1 are not
            // seen here (they clear the tracked position).
            if (!p1Active) {
                mP1TrackValid = false;
            } else {
                if (mP1TrackValid && mConfig.P1WarpStepDistance > 0.0F &&
                    sc::Length(p1Pos - mP1TrackPos) > mConfig.P1WarpStepDistance) {
                    mP1LeadSteps = mConfig.P1WarpLeadSteps;
                    mWantP1Warp = false;
                    ++mStats.P1Jumps;
                }
                mP1TrackPos = p1Pos;
                mP1TrackValid = true;
            }
            const bool p1Leads = p1Active && mP1LeadSteps > 0U;
            if (mP1LeadSteps > 0U) {
                --mP1LeadSteps;
            }
            std::array<sc::CoopTarget, 2> targets{};
            targets[0].Position = p1Pos;
            targets[0].Radius = mConfig.PlayerRadius;
            targets[0].Active = p1Active;
            targets[0].Progress =
                (p1GameHidden || p1Leads || (p1Move > 0.25F && p2Move <= 0.15F)) ? 1.0F : 0.0F;
            targets[1].Position = ReadVec(m, t2);
            targets[1].Radius = mConfig.PlayerRadius;
            targets[1].Active = p2Active;
            targets[1].Progress =
                (!p1GameHidden && !p1Leads && p2Move > 0.25F && p1Move <= 0.15F) ? 1.0F : 0.0F;
            const sc::FramingResult result = mCamera.Update(mConfig.GameStepSeconds, pose, targets);
            mEyeDelta = result.Pose.Eye - pose.Eye;
            mTargetDelta = result.Pose.Target - pose.Target;
            if (!Live() && !p2Out && !mP1Bubbled && sc::Length(mEyeDelta) < kCamSettled &&
                sc::Length(mTargetDelta) < kCamSettled) {
                mCamera.Reset();
                mCamPaired = false;
                mEyeDelta = {};
                mTargetDelta = {};
                mLastCamEye = pose.Eye;
                mLastCamTarget = pose.Target;
                mLastCamUp = pose.Up;
                mCamValid = true;
                ++mStats.CameraSettled;
                return original;
            }
            mCamPaired = true;
            (void)WriteVec(m, cam + kLookAtPos, result.Pose.Eye);
            (void)WriteVec(m, cam + kLookAtAt, result.Pose.Target);
            mLastCamEye = result.Pose.Eye;
            mLastCamTarget = result.Pose.Target;
            mLastCamUp = pose.Up;
            mCamValid = true;
            if (p2Active && result.RescueFor[1] == sc::Rescue::Bubble) {
                mWantBubble = true;
                mPendingBubbleReason = BubbleReason::Rescue;
            } else if (p2Active && result.RescueFor[1] == sc::Rescue::Warp) {
                mWantWarp = true;
            } else if (p1Active && !p1GameHidden && p2Active &&
                       result.RescueFor[0] == sc::Rescue::Bubble) {
                mWantP1Bubble = true;
                mPendingBubbleReason = BubbleReason::Rescue;
            } else if (p1Active && !p1GameHidden && p2Active &&
                       result.RescueFor[0] == sc::Rescue::Warp) {
                mWantP1Warp = true;
            }
            ++mStats.CameraFramed;
        } else if (lr == mBuild->CameraMainReturnPc) {
            sc::Vec3 eye = ReadVec(m, cam + kLookAtPos);
            sc::Vec3 at = ReadVec(m, cam + kLookAtAt);
            const sc::Vec3 up = ReadVec(m, cam + kLookAtUp);
            // Keep mCamPaired active across repeated main-camera calcViewMtx passes so
            // multi-pass frames never drop the co-op delta for a single-frame camera snap.
            if (mCamPaired) {
                eye = eye + mEyeDelta;
                at = at + mTargetDelta;
                (void)WriteVec(m, cam + kLookAtPos, eye);
                (void)WriteVec(m, cam + kLookAtAt, at);
            }
            // Record exact main-camera Eye/Target/Up and live PerspectiveProjection
            // vertical FOV ([CameraDirector+0x0C]+0x9C) for pixel-exact 3D overlay projection.
            mLastCamEye = eye;
            mLastCamTarget = at;
            mLastCamUp = up;
            if (r[4] != 0U) {
                if (const uint32_t proj = Word(m, r[4] + 0x0CU); proj != 0U) {
                    const float fovy = std::bit_cast<float>(Word(m, proj + 0x9CU));
                    if (std::isfinite(fovy) && fovy > 0.15F && fovy < 2.2F) {
                        mLiveCamFovY = fovy;
                    }
                }
            }
            mCamValid = true;
        }
        return original;
    }

    // ------------------------------------------------------------ V7
    uint32_t OnGrab(uint32_t i, uint32_t* r) noexcept {
        if (mP2 != 0U && mScope.TopId() == mP2 && r[1] == kGrabMessageId) {
            ++mStats.GrabsFiltered;
            r[0] = 0U;
            return r[14];
        }
        return mBuild->GrabFilter[i].Original;
    }

    // ------------------------------------------------------------ V8
    template <typename Memory>
    uint32_t OnV8(uint32_t index, uint32_t* r, Memory& m) noexcept {
        const uint32_t original = mBuild->StageSceneDelete.Original;
        if (index == kV8AfterRemoveCategory) {
            (void)mV8.Returned(r);
            (void)mV8.Finish(r, true);
            mP2CategoryAdded = 0U;
            EndScene(m, true);
            return original;
        }
        const uint32_t scene = r[0];
        if (mScene != 0U && scene != mScene) {
            return original;
        }
        if (mTick.Active() || mV3.Active() || mV8.Active()) {
            mEndPending = true;
            ++mStats.SceneEndDeferred;
            return original;
        }
        if (mP2CategoryAdded != 0U && mBuild->RemoveResourceCategoryPc != 0U &&
            mBuild->SafeStringVtable != 0U) {
            const uint32_t catStr = CategoryNameStr(mP2CategoryAdded);
            if (catStr != 0U && mV8.Begin(r, r[14], 16U)) {
                const uint32_t s = mV8.Scratch();
                if (m.Write32(s, mBuild->SafeStringVtable) && m.Write32(s + 4U, catStr)) {
                    const uint32_t a[] = {s};
                    return Call(mV8, r, mBuild->RemoveResourceCategoryPc, kV8AfterRemoveCategory, a);
                }
                (void)mV8.Finish(r, true);
            }
        }
        EndScene(m, true);
        return original;
    }

    template <typename Memory>
    void EndScene(Memory& m, bool byV8) noexcept {
        if (mScope.Depth() > 0U) {
            (void)mScope.EndFrame(m);
        }
        if (byV8 && mP2 != 0U) {
            ++mStats.SceneEnded;
        }
        ResetScene();
    }

    template <typename Memory>
    bool TakePendingEnd(Memory& m) noexcept {
        if (!mEndPending || mTick.Active() || mV3.Active() || mV8.Active()) {
            return false;
        }
        EndScene(m, true);
        return true;
    }

    HookConfig mConfig;
    const CoopBuild* mBuild = nullptr;
    BuildSupport mSupport = BuildSupport::NotChecked;
    bool mInstalled = false;
    bool mEnabled = true;
    bool mP1Luigi = false;
    bool mV3P1Luigi = false;
    bool mP2Luigi = true;
    bool mV3Luigi = true;
    bool mRestorePending = false;
    bool mRelearn = false;
    uint32_t mLookSeen = 0U;
    static constexpr uint32_t kLookFrames = 4U;
    static constexpr float kCamSettled = 0.01F;
    uint32_t mFrameNo = 0U;
    uint32_t mTickFrame = 0xFFFFFFFFU;
    bool mTickForP2 = false;
    bool mPendingHasBlock = false;
    PersistBlock mPendingBlock{};
    Port1Frame mPort1{};
    Port1Source mPortSource = nullptr;
    void* mPortContext = nullptr;
    EventCallback mEventCallback = nullptr;
    void* mEventContext = nullptr;
    HookStats mStats{};

    sc::GuestScope mScope;
    sc::GuestCallChain mTick;
    sc::GuestCallChain mV3;
    sc::GuestCallChain mV8;
    uint8_t mP2CategoryAdded = 0U; // 0 = none, 1 = Luigi, 2 = Mario
    uint32_t mV3Scene = 0U;
    uint32_t mV3Basis = 0U;
    uint32_t mV3P2 = 0U;
    uint32_t mV3Save = 0U;
    uint32_t mV3OldFlagWord = 0U;
    bool mV3FlagWritten = false;

    uint32_t mP1 = 0U;
    uint32_t mScene = 0U;
    bool mEndPending = false;
    uint32_t mBasis = 0U;
    uint32_t mP2 = 0U;
    uint32_t mShadow = 0U;
    uint32_t mSaveFile = 0U;
    bool mSaveFileAsked = false;  // the tick asked the game for it after a load
    uint32_t mHiddenFrames = 0U;
    uint32_t mReviveGraceSteps = 0U;
    uint32_t mBounceCooldownSteps = 0U;
    bool mHavePrevPlayerY = false;
    float mPrevP1Y = 0.0F;
    float mPrevP2Y = 0.0F;
    uint32_t mBounceTop = 0U;
    uint32_t mBounceBottom = 0U;
    bool mBounceBottomGrounded = false;
    bool mBounceFlagActive = false;
    uint32_t mBounceFlagSaved = 0U;
    P2State mP2State = P2State::None;
    BubbleReason mBubbleReason = BubbleReason::None;
    BubbleReason mPendingBubbleReason = BubbleReason::None;
    sc::Vec3 mBubblePos{};
    float mBubbleAnchorP1Y = 0.0F;
    bool mBubblePosValid = false;
    sc::Vec3 mBubbleRenderPos{};
    bool mBubbleRenderPosValid = false;
    bool mModelHidden = false;
    bool mLastPopByTouch = false;
    bool mPrevManualBubbleChord = false;
    bool mPrevP1ManualBubbleChord = false;
    bool mP1Bubbled = false;
    bool mP1Died = false;
    bool mWantP1Bubble = false;
    bool mWantP1Warp = false;
    bool mP1ChargePending = false;
    bool mP1HaveLastPos = false;
    sc::Vec3 mP1LastPos{};
    sc::Vec3 mP1SafePos{};
    bool mP1SafePosValid = false;
    uint32_t mP1ReviveGraceSteps = 0U;
    sc::Vec3 mP1TrackPos{};        // Player 1 at the last camera call
    bool mP1TrackValid = false;
    uint32_t mP1LeadSteps = 0U;    // Player 1 leads after a jump of its own
    uint32_t mBubbleActor = 0U;
    bool mMirrorOk = false;      // Player 2's allocation has room for the guest copy
    bool mMirrorWritten = false; // mMirrorWords is what the guest copy holds
    std::array<uint32_t, kP2MirrorWords> mMirrorWords{};
    bool mWantBubble = false;
    bool mWantWarp = false;
    bool mDied = false;
    bool mHaveLastPos = false;
    bool mChargePending = false;
    bool mSitsOut = false;
    sc::Vec3 mLastPos{};
    World mP1World{};

    sc::SharedCamera mCamera{mConfig.Framing};
    bool mCamPaired = false;
    bool mCamValid = false;
    bool mNeedsInitialOffset = false;
    uint32_t mCourseIntroHudSteps = 0U;
    sc::Vec3 mEyeDelta{};
    sc::Vec3 mTargetDelta{};
    sc::Vec3 mLastCamEye{};
    sc::Vec3 mLastCamTarget{};
    sc::Vec3 mLastCamUp{0.0F, 1.0F, 0.0F};
    float mLiveCamFovY = 0.0F;
    uint32_t mPopBurstSeq = 0U;
    sc::Vec3 mPopBurstPos{};
    uint64_t mHudSeq = 0U;
    CoopHudSnapshot mHudSnapshot{};
};

} // namespace sm3dl::coop
