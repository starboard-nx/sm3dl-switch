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
#include "starboard_coop_input.h"

namespace sm3dl::coop {

namespace sc = starboard::coop;

// Where the bubbled character's feet go below the bubble's centre (Akokoo rc.9
// item 5b). The model is placed at BubblePos - seat offset, so the seat offset
// is the height of the character's visual middle above its feet in the bubble
// pose. Mario's middle is the torso offset (84 big, 56 small). The tester saw
// P2 Super Luigi sit slightly low in the sphere with that same value, so Luigi
// is lifted by `luigiLift` (big) or `luigiMiniLift` (small): a smaller seat
// offset places the model higher. Only the model placement uses this; touch
// pops and revive targets keep the torso offset.
[[nodiscard]] inline float BubbleSeatOffset(float torsoOffset, bool luigi, bool mini, float luigiLift,
                                            float luigiMiniLift) noexcept {
    if (!luigi) {
        return torsoOffset;
    }
    const float lift = mini ? luigiMiniLift : luigiLift;
    // Never move the feet above the bubble's centre, whatever the config says.
    return std::clamp(torsoOffset - lift, 0.0F, torsoOffset * 2.0F);
}

// OnPlayerSeStartSe: scope P2's own startSe only when it is not already running
// inside a P2 scope (P2's own update) and P2 is an active, separate player.
[[nodiscard]] constexpr bool ShouldScopeP2PlayerSe(bool enabled, bool p2Active, uint32_t scopeDepth,
                                                   uint32_t scopeTopId, uint32_t p2) noexcept {
    return enabled && p2Active && p2 != 0U && !(scopeDepth != 0U && scopeTopId == p2);
}

// Co-op triggered moving platform proximity test: true when a player stands on
// (or directly above) a stepping/triggered platform such as SkyLiftStage's
// yellow LiftRailMove (500x500u surface) while excluding players still on a
// separate approach ledge.
[[nodiscard]] inline bool PlayerStandingOnTriggeredPlatform(sc::Vec3 playerPos, sc::Vec3 platPos) noexcept {
    const float dx = playerPos.x - platPos.x;
    const float dz = playerPos.z - platPos.z;
    const float dy = playerPos.y - platPos.y;
    return dx * dx + dz * dz <= 320.0F * 320.0F && dy >= -120.0F && dy <= 280.0F;
}

// Sibling paired triggered platforms (e.g. side-by-side LiftRailMove lifts that
// share one SwitchOnArea trigger, 400-600u apart horizontally at the same Y).
[[nodiscard]] inline bool TriggeredPlatformsAreSiblings(sc::Vec3 a, sc::Vec3 b) noexcept {
    const float dx = a.x - b.x;
    const float dz = a.z - b.z;
    const float dy = a.y - b.y;
    return dx * dx + dz * dz <= 900.0F * 900.0F && std::fabs(dy) <= 250.0F;
}

static_assert(kCoopBuilds[0].LookAtCalcView.Original == kCoopBuilds[0].LookAtCalcViewSub.Original);
static_assert(kCoopBuilds[1].LookAtCalcView.Original == kCoopBuilds[1].LookAtCalcViewSub.Original);
static_assert(kCoopBuilds[2].LookAtCalcView.Original == kCoopBuilds[2].LookAtCalcViewSub.Original);

inline constexpr uint32_t kVtMovement = 0x1CU;      // PlayerActor / LiveActor vtable offsets
inline constexpr uint32_t kVtCalcAnim = 0x20U;      // LiveActor vtable +0x20 calcAnim
inline constexpr uint32_t kVtTreeAChildUpdate = 0x18U; // TreeAChild vtable +0x18 update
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
    p.Margin = 0.08F;
    p.FollowWeight = 1.0F;
    p.MaxExtraDistance = 900.0F;
    p.ZoomOutTime = 0.28F;
    p.ZoomInTime = 1.20F;
    p.TargetTime = 0.40F;
    p.LeashDistance = 2300.0F;
    p.OffscreenGraceSeconds = 1.35F;
    p.PreserveAnchorOffset = true;
    return p;
}();

enum class P2Character : uint8_t {
    AutoPartner = 0, // Mario + Luigi, or Luigi + Mario when P1 is Luigi
    Luigi = 1,
    Mario = 2,
};

// Touch pop test (Akokoo rc.9 item 5 / GBAtemp #10). The bubble pops when the
// airborne partner's lower-body-to-torso vertical span [feet.y, feet.y + torsoOffset]
// passes within `horizontalRadius` of the bubble's centre across the ground plane
// AND within `verticalReach` vertically. Measuring below-centre from the torso
// keeps Death/Rescue bubbles (190u above ground, +/-10u bob) immune to small
// hops underneath, while measuring above-centre from the boots lets jumps and
// drops onto the top half of the 136u sphere pop cleanly on visible contact.
[[nodiscard]] inline bool BubbleTouchesTorso(sc::Vec3 bubbleCenter, sc::Vec3 feet, float torsoOffset,
                                             float horizontalRadius, float verticalReach) noexcept {
    if (!(horizontalRadius > 0.0F) || !(verticalReach >= 0.0F)) {
        return false;
    }
    const float dx = bubbleCenter.x - feet.x;
    const float dz = bubbleCenter.z - feet.z;
    const float torsoY = feet.y + std::max(torsoOffset, 0.0F);
    float dy = 0.0F;
    if (bubbleCenter.y > torsoY) {
        dy = bubbleCenter.y - torsoY;
    } else if (bubbleCenter.y < feet.y) {
        dy = feet.y - bubbleCenter.y;
    }
    return dx * dx + dz * dz <= horizontalRadius * horizontalRadius && dy <= verticalReach;
}

struct HookConfig {
    uint32_t PcBase = 0xFFFF0300U;        // co-op synthetic PC range (128 PCs)
    P2Character P2Char = P2Character::AutoPartner; // extensible for future playable models
    bool Player2Luigi = true;             // legacy test toggle when P2Char == AutoPartner
    bool Player2TakesDamage = true;       // false: P2's damage check always says "no damage"
    float GameStepSeconds = 1.0F / 30.0F; // 1/60 in Enhanced 60 mode
    float SpawnOffsetX = 96.0F;           // where P2 appears relative to P1 at course entry
    float ReviveOffsetX = 0.0F;           // explicit X offset for unit tests (0 = use camera-side ReviveSideOffset)
    float ReviveSideOffset = 0.0F;        // pop directly above grounded partner (zero lateral offset over void gaps)
    float ReviveOffsetY = 24.0F;          // gentle hop-down height above grounded partner on bubble pop-out
    uint32_t ReviveInvulnSteps = 60U;     // 2.0s post-bubble spawn protection (3D World style)
    uint32_t ReviveGraceSteps = 12U;      // 0.4s post-pop grace skipping fall-ahead over shallow floor/water
    float LookAheadSteps = 2.0F;          // legacy unused field kept for config compatibility
    float FallExtraDrop = 24.0F;          // legacy unused field kept for config compatibility
    float FallDropMinSpeed = 18.0F;       // legacy unused field kept for config compatibility
    float PitRespawnDelaySeconds = 2.0F;  // 3D World pit-death hide duration before bubble descends
    float PitBubbleDropHeight = 280.0F;   // extra Y height above hover where pit-respawn bubble descends from
    float ManualBubbleMaxFallSpeed = -10.0F; // block manual L+R bubble while falling faster than this
    float PlayerRadius = 60.0F;           // framing padding around each player
    float ReviveDelaySeconds = 1.0F;      // shortest time in bubble before button pop
    float TouchPopDelaySeconds = 0.85F;   // shortest time before partner jumping into bubble pops it
    float BubbleHoverHeight = 190.0F;     // target Y above partner feet while floating
    float BubbleHoverSideOffset = -142.0F; // lateral offset along camera-right for manual bubble
    float BubbleTouchRadius = 114.0F;     // horizontal reach from the bubble centre to the partner's body
    float BubbleTouchVerticalReach = 60.0F; // vertical reach from the bubble centre to [feet, torso]
    float BubbleJumpMinRise = 72.0F;      // legacy rise threshold when PlayerProperty velocity is absent
    float BubbleGlideFactor = 0.17F;      // brisk 3D World exponential glide factor toward partner per step
    float BubbleMaxGlideSpeed = 135.0F;   // brisk max world units/step during smooth glide
    float BubbleSnapDistance = 2600.0F;   // pull bubble nearer only if partner warps to a distant sub-area
    float MaxVerticalSep = 760.0F;        // vertical leash allowing smooth zoom-out on tiered platforms
    float SubAreaWarpDistance = 1200.0F;  // true sub-area transition warp threshold during P1 pipe/door lead
    uint32_t ReviveButtons = kGameFaceButtonsMask; // A/B/X/Y on P2's pad pop the bubble
    bool EnableManualBubble = true;       // L+R chord enters bubble immediately (unless falling)
    bool EnableTouchPop = true;           // partner jumping into the bubble pops it out
    bool EnablePlayerInteraction = true;  // 3D World head-stomp bounce + solid side-by-side bump
    float PlayerSolidDistance = 78.0F;    // minimum XZ body separation (clears outstretched white gloves)
    float PlayerBounceRadiusXZ = 46.0F;   // tightened horizontal head-stomp landing radius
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
    float P1WarpStepDistance = 600.0F;     // unbound 1-step fallback jump threshold (6x fastest player step)
    float WarpLeaderJumpDistance = 400.0F; // active warp-leader 1-step room-jump threshold (pipes/doors/boxes)
    float WarpBringAlongDistance = 350.0F; // snap partner along when warp leader exits bind farther than this
    float WarpSideOffset = 88.0F;          // safe side offset clear of pipe mouth when snapping active partner
    uint32_t WarpCooldownSteps = 20U;      // ~0.67s post-warp cooldown blocking re-entry & player push-out
    float P1WarpLeadSeconds = 3.5F;        // time-based warp leadership (works identically at 30 Hz and 60 Hz)
    uint32_t P1WarpLeadSteps = 0U;         // 0 = use P1WarpLeadSeconds; non-zero = explicit step override for tests
    // Keep a copy of the engine's block in guest memory, right behind Player 2
    // and its shadow, so a save state carries it and a load continues where
    // the state left off (a bubbled Player 1 stays poppable, a death still
    // costs its life). Off: a load only finds Player 2 again.
    bool GuestMirror = true;
    sc::FramingParams Framing = kGameFraming;
    // Akokoo rc.9 item 5b: Luigi (big / Mini) sits this much higher in the
    // bubble than Mario (BubbleSeatOffset); model placement only.
    // Calibrated across both curled manual-bubble and standing join-bubble
    // Ryujinx captures: 10u (seatOffset=74) keeps Luigi's cap and boots
    // cleanly centered inside the sphere without clipping the top rim.
    float LuigiBubbleSeatLift = 10.0F;
    float LuigiMiniBubbleSeatLift = 6.0F;
    // Akokoo rc.9 item 6: P2's own player sounds start inside the P2 scope.
    bool ScopeP2PlayerSe = true;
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
    bool InPause = false;
    bool InMap = false;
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
    static constexpr uint32_t kVersion = 6U;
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
    uint8_t MapFlags = 0U;
    uint8_t Reserved = 0U;
    sc::Vec3 LastPos{};
    sc::SharedCameraState Camera{};
    uint32_t MapP1 = 0U;
    uint32_t MapP2 = 0U;
    uint32_t MapCategoryAdded = 0U;
};
static_assert(std::is_trivially_copyable_v<PersistBlock>);
static_assert(sizeof(PersistBlock) == 116U, "the block is stored as 116 bytes");
static_assert(sizeof(PersistBlock) % 4U == 0U, "the guest copy is written word by word");

// Player 2's allocation: the actor, its shadow controller, then the guest
// copy of the engine's block (HookConfig::GuestMirror).
inline constexpr uint32_t kP2MirrorOffset = kP2BlockSize;
inline constexpr uint32_t kP2MirrorWords = static_cast<uint32_t>(sizeof(PersistBlock) / 4U);
inline constexpr uint32_t kP2AllocSize = kP2BlockSize + static_cast<uint32_t>(sizeof(PersistBlock));

// Whether this game build is one the engine has verified addresses for.
// All 6 retail regions (Europe, Japan, North America, Korea, Taiwan, China)
// are supported; unknown or modified images fail closed and leave controller 2
// alone.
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
        kTickAfterShadow, kTickAfterPitFallSe, kTickAfterSquishSe, kTickAfterSquishAnim,
        kTickAfterArea, kTickAfterP1Area, kTickAfterDead, kTickAfterHide, kTickAfterHideModel,
        kTickAfterShowModelOnHide, kTickAfterBubbleEnterSe,
        kTickAfterAlive, kTickAfterShowModel, kTickAfterBubblePopSe, kTickAfterBubblePopVoice,
        kTickAfterShowBubbleModel, kTickAfterHideBubbleModel, kTickAfterLives, kTickAfterDec,
        kTickAfterRefreshLives,
        kV6,
        kV8, kV8AfterRemoveCategory,
        kV7First,
        kV7End = kV7First + 10U,
        kDokanReceiveMsg = kV7First + 10U,
        kDokanWorldWarpReceiveMsg = kV7First + 11U,
        kWarpCubeReceiveMsg = kV7First + 12U,
        kWarpDoorReceiveMsg = kV7First + 13U,
        kDokanMove = kV7First + 14U,
        // Added after the first co-op builds: anchored at kV7First + 15U so every
        // existing PC keeps its value (full save states hold them in vtable slots).
        kTickAfterHolder = kV7First + 15U, kTickAfterSaveFile,
        kClimbPole, kClimbRope, kClimbTreeA,
        kV3AfterSeSystem, kV3AfterSoundGroup,
        kTickAfterSeSystem,
        // World Map P2 partner follow (CourseSelectPlayer clone).
        kMapAppear, kMapV3AfterP1Appear, kMapV3AfterAlloc, kMapV3AfterCtor,
        kMapV3AfterHolder, kMapV3AfterSave, kMapV3AfterCategory, kMapV3AfterInit,
        kMapV3AfterHide,
        kMapMove, kMapTickAfterToggleVis, kMapTickAfterSetNerve, kMapTickAfterUpdate,
        kMapDtor, kMapDtorAfterRemoveCategory,
        // Co-op polish pass hooks & call-chain returns (appended to preserve save-state PCs).
        kClimbTreeAChild, kClimbTreeACalcAnim,
        kTelescopeMove, kTelescopeCalcAnim,
        kStateIsJump,
        kVoiceLuigiApply, kVoiceMarioApply,
        kKillerGenMove,
        kV3AfterSoundGroup2, kV3AfterSoundGroup3,
        kTickAfterColliderReset, kTickAfterWipeoutDec,
        // Equal P1 & P2 warp moves + reserve-item requester routing.
        kDokanWorldWarpMove, kWarpCubeMove, kWarpDoorMove,
        kItemStockNrvWait, kItemStockNrvWaitPost,
        // Build 6: native P2 Pause input merge, Rope/Pole/Tree/Telescope/Trampoline/BlockNote/GoalPole,
        // per-player SE haptics, and delayed bounce victim voice (appended to preserve save-state PCs).
        kV2AfterP1Sample,
        kClimbRopeRecv, kClimbPoleRecv, kClimbTreeARecv,
        kTelescopeRecv,
        kTrampolineMove, kTrampolineRecv, kTrampolineControl,
        kBlockNoteMove, kBlockNoteRecv,
        kGoalPoleMove, kGoalPoleRecv,
        kPlayerSeStartSe,
        kTickAfterDelayedSquishSe,
        // Co-op triggered moving platforms (appended to preserve save-state PCs).
        kRailMoveMove,
        kKeyMoveMove,
        kSwingLiftRecv,
        kBoneCoasterRecv,
        kCount,
    };
    static_assert(kCount <= 128U, "co-op PC range holds 128 PCs");
    static constexpr std::size_t kSlotCount = 57U;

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
            if (specs[applied].Slot == 0U) {
                continue;
            }
            if (sc::ApplySlotPatch(memory, specs[applied]) != sc::SlotState::Patched) {
                break;
            }
        }
        if (applied != specs.size()) {
            for (std::size_t i = 0; i < applied; ++i) {
                if (specs[i].Slot != 0U) {
                    (void)sc::RevertSlotPatch(memory, specs[i]);
                }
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
        if (mRestorePending || mP2 != 0U || mP2CategoryAdded != 0U || mMapP2 != 0U ||
            mMapCategoryAdded != 0U ||
            mTick.Active() || mV3.Active() || mV8.Active() ||
            mMapV3.Active() || mMapTick.Active() || mMapDtor.Active()) {
            return false;
        }
        mScope.EndFrame(memory);
        StarboardCtr::SetCoopMotionOwnerPort(0U);
        SyncHapticMask();
        RestoreGlobalPlayerToP1(memory);
        RevertCapacityPatches(memory);
        for (const sc::SlotPatchSpec& spec : Specs()) {
            if (spec.Slot != 0U) {
                (void)sc::RevertSlotPatch(memory, spec);
            }
        }
        mInstalled = false;
        ResetHostState();
        return true;
    }

    void SetEnabled(bool enabled) noexcept {
        mEnabled = enabled;
        mMirrorDirty = true;
        mHudSnapFromV6Frame = 0xFFFFFFFFU;
        if (!enabled) {
            StarboardCtr::SetCoopMotionOwnerPort(0U);
        }
    }
    void SetPort1(const Port1Frame& frame) noexcept { mPort1 = frame; }
    void SetPort1Source(Port1Source source, void* context) noexcept {
        mPortSource = source;
        mPortContext = context;
    }
    void SetEventCallback(EventCallback callback, void* context) noexcept {
        mEventCallback = callback;
        mEventContext = context;
    }
    using HapticMaskCallback = void (*)(uint8_t mask, void* context) noexcept;
    void SetHapticMaskCallback(HapticMaskCallback callback, void* context) noexcept {
        mHapticMaskCallback = callback;
        mHapticMaskContext = context;
        mLastHapticMask = 0U;
        SyncHapticMask();
    }
    [[nodiscard]] uint8_t LastEventPlayerMask() const noexcept { return mLastEventPlayerMask; }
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
                                         (mP1ChargePending ? 16U : 0U) | (mP1HaveLastPos ? 32U : 0U) |
                                         (mPitRespawnPending ? 64U : 0U) |
                                         (mDeathRespawnInvulnPending ? 128U : 0U));
        b.P1LeadSteps = static_cast<uint8_t>(
            std::clamp<long>(std::lround((mWarpLeader == 1U ? mWarpLeaderSec : 0.0F) * 30.0F), 0L, 255L));
        b.MapFlags = static_cast<uint8_t>((mMapP2Visible ? 1U : 0U) |
                                          (mMapSpecialHidden ? 2U : 0U) |
                                          (mMapDirX < 0.0F ? 4U : 0U));
        b.Reserved = 0U;
        b.LastPos = mLastPos;
        b.Camera = mCamera.SaveState();
        b.MapP1 = mMapP1;
        b.MapP2 = mMapP2;
        b.MapCategoryAdded = mMapCategoryAdded;
        return b;
    }

    template <typename Memory>
    void Update(Memory& memory) noexcept {
        if (mRestorePending) {
            ProcessRestore(memory);
        }
        ApplyInstallPolicy(memory);
        if (mMirrorDirty || !mMirrorWritten) {
            WriteMirror(memory);
        }
        const bool v6Fresh =
            mP2 != 0U && mP1 != 0U && mHudSnapFromV6Frame == mFrameNo &&
            mHudSnapEnabled == mEnabled && mHudSnapPort1Present == mPort1.Present &&
            mHudSnapPort1Joined == mPort1.Joined && mHudSnapPort1Connected == mPort1.Connected &&
            mHudSnapP2State == mP2State && mHudSnapP1Bubbled == mP1Bubbled &&
            mHudSnapModelHidden == mModelHidden &&
            mHudSnapBubbleReason == mBubbleReason && mHudSnapPopSeq == mPopBurstSeq;
        if (!v6Fresh) {
            RefreshHudSnapshot(memory);
        }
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
        mRelearn = mP2 == 0U && mMapP2 == 0U;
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
            if ((index == kV3 && IsSceneCreation(r[14])) ||
                (index == kMapAppear && mBuild->CourseSelectAppearReturnPc != 0U &&
                 r[14] == mBuild->CourseSelectAppearReturnPc)) {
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
        if (next == 0U) {
            switch (index) {
                case kV1:
                    next = OnV1(r, memory);
                    break;
                case kV2:
                    next = OnV2(r, memory);
                    break;
                case kV2AfterP1Sample:
                    next = OnV2AfterP1Sample(r, memory);
                    break;
                case kV3:
                case kV3AfterP1:
                case kV3AfterAlloc:
                case kV3AfterShadow:
                case kV3AfterCtor:
                case kV3AfterHolder:
                case kV3AfterSave:
                case kV3AfterCategory:
                case kV3AfterBlock:
                case kV3AfterP2:
                case kV3AfterHide:
                case kV3AfterHideModel:
                case kV3AfterSeSystem:
                case kV3AfterSoundGroup:
                case kV3AfterSoundGroup2:
                case kV3AfterSoundGroup3:
                    next = OnV3(index, r, memory);
                    if (next == 0U && mV3.Active()) {
                        next = AbortV3(r, memory);
                    }
                    break;
                case kV4:
                case kV5Attack:
                case kV5Receive:
                case kScopePost:
                    next = OnScope(index, r, memory);
                    break;
                case kTickAfterShadow:
                case kTickAfterPitFallSe:
                case kTickAfterSquishSe:
                case kTickAfterSquishAnim:
                case kTickAfterArea:
                case kTickAfterP1Area:
                case kTickAfterDead:
                case kTickAfterHide:
                case kTickAfterHideModel:
                case kTickAfterShowModelOnHide:
                case kTickAfterBubbleEnterSe:
                case kTickAfterAlive:
                case kTickAfterShowModel:
                case kTickAfterBubblePopSe:
                case kTickAfterBubblePopVoice:
                case kTickAfterShowBubbleModel:
                case kTickAfterHideBubbleModel:
                case kTickAfterLives:
                case kTickAfterDec:
                case kTickAfterRefreshLives:
                case kTickAfterHolder:
                case kTickAfterSaveFile:
                case kTickAfterSeSystem:
                case kTickAfterColliderReset:
                case kTickAfterWipeoutDec:
                case kTickAfterDelayedSquishSe:
                    next = OnTick(index, r, memory);
                    if (next == 0U && mTick.Active()) {
                        ++mStats.ChainFaults;
                        next = FinishTick(r, memory);
                    }
                    break;
                case kV6:
                    next = OnV6(r, memory);
                    break;
                case kV8:
                case kV8AfterRemoveCategory:
                    next = OnV8(index, r, memory);
                    if (next == 0U && mV8.Active()) {
                        ++mStats.ChainFaults;
                        (void)mV8.Finish(r, true);
                        PruneSceneCategoryIfNeeded(memory);
                        if (mTick.Active() || mV3.Active()) {
                            mEndPending = true;
                            ++mStats.SceneEndDeferred;
                        } else {
                            EndScene(memory, true);
                        }
                        next = mBuild->StageSceneDelete.Original;
                    }
                    break;
                case kMapAppear:
                case kMapV3AfterP1Appear:
                case kMapV3AfterAlloc:
                case kMapV3AfterCtor:
                case kMapV3AfterHolder:
                case kMapV3AfterSave:
                case kMapV3AfterCategory:
                case kMapV3AfterInit:
                case kMapV3AfterHide:
                    next = OnMapAppear(index, r, memory);
                    if (next == 0U && mMapV3.Active()) {
                        next = AbortMapV3(r, memory);
                    }
                    break;
                case kMapMove:
                case kMapTickAfterToggleVis:
                case kMapTickAfterSetNerve:
                case kMapTickAfterUpdate:
                    next = OnMapMove(index, r, memory);
                    if (next == 0U && mMapTick.Active()) {
                        ++mStats.ChainFaults;
                        next = FinishMapTick(r);
                    }
                    break;
                case kMapDtor:
                case kMapDtorAfterRemoveCategory:
                    next = OnMapDtor(index, r, memory);
                    if (next == 0U && mMapDtor.Active()) {
                        ++mStats.ChainFaults;
                        (void)mMapDtor.Finish(r, true);
                        PruneMapCategoryIfNeeded(memory);
                        ResetMap();
                        next = mBuild->CourseSelectDtor.Original;
                    }
                    break;
                case kClimbPole:
                case kClimbRope:
                case kClimbTreeA:
                case kClimbTreeAChild:
                case kClimbTreeACalcAnim:
                    next = OnClimbMove(index, r, memory);
                    break;
                case kClimbRopeRecv:
                case kClimbPoleRecv:
                case kClimbTreeARecv:
                    next = OnClimbReceiveMsg(index, r, memory);
                    break;
                case kTelescopeMove:
                case kTelescopeCalcAnim:
                    next = OnTelescope(index, r, memory);
                    break;
                case kTelescopeRecv:
                    next = OnTelescopeReceiveMsg(r, memory);
                    break;
                case kTrampolineMove:
                case kTrampolineControl:
                    next = OnTrampolineMoveOrControl(index, r, memory);
                    break;
                case kTrampolineRecv:
                    next = OnTrampolineReceiveMsg(r, memory);
                    break;
                case kBlockNoteMove:
                    next = OnBlockNoteMove(r, memory);
                    break;
                case kBlockNoteRecv:
                    next = OnBlockNoteReceiveMsg(r, memory);
                    break;
                case kGoalPoleMove:
                    next = OnGoalPoleMove(r, memory);
                    break;
                case kGoalPoleRecv:
                    next = OnGoalPoleReceiveMsg(r, memory);
                    break;
                case kPlayerSeStartSe:
                    next = OnPlayerSeStartSe(r, memory);
                    break;
                case kRailMoveMove:
                case kKeyMoveMove:
                    next = OnTriggeredPlatformMove(index, r, memory);
                    break;
                case kSwingLiftRecv:
                case kBoneCoasterRecv:
                    next = OnFloorTriggeredPlatformReceiveMsg(index, r, memory);
                    break;
                case kStateIsJump:
                    next = OnStateIsJump(r, memory);
                    break;
                case kVoiceLuigiApply:
                case kVoiceMarioApply:
                    next = OnVoiceApply(index, r, memory);
                    break;
                case kKillerGenMove:
                    next = OnKillerGeneratorMove(r, memory);
                    break;
                case kDokanMove:
                case kDokanWorldWarpMove:
                case kWarpCubeMove:
                case kWarpDoorMove:
                    next = OnWarpMove(index, r, memory);
                    break;
                case kDokanReceiveMsg:
                case kDokanWorldWarpReceiveMsg:
                case kWarpCubeReceiveMsg:
                case kWarpDoorReceiveMsg:
                    next = OnWarpReceiveMsg(index, r, memory);
                    break;
                case kItemStockNrvWait:
                case kItemStockNrvWaitPost:
                    next = OnItemStockWait(index, r, memory);
                    break;
                default:
                    if (index >= kV7First && index < kV7End) {
                        next = OnGrab(index - kV7First, r, memory);
                    }
                    break;
            }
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
    [[nodiscard]] uint32_t MapPlayer1() const noexcept { return mMapP1; }
    [[nodiscard]] uint32_t MapPlayer2() const noexcept { return mMapP2; }
    [[nodiscard]] uint32_t MapCategoryAdded() const noexcept { return mMapCategoryAdded; }
    [[nodiscard]] uint8_t CourseCategoryAdded() const noexcept { return mP2CategoryAdded; }
    [[nodiscard]] bool MapPlayer2Visible() const noexcept { return mMapP2Visible; }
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
    void SyncHapticMask() noexcept {
        uint8_t mask = 1U;
        if (mScope.Depth() > 0U && mP2 != 0U && mScope.TopId() == mP2) {
            mask = 2U;
        } else if (mP2 != 0U && mP1 != 0U && (mP2State == P2State::Active || mP1Bubbled)) {
            mask = (mDspHapticMask != 0U) ? mDspHapticMask : (mP1Bubbled ? 2U : 1U);
        }
        if (mask != mLastHapticMask) {
            mLastHapticMask = mask;
            if (mHapticMaskCallback != nullptr) {
                mHapticMaskCallback(mask, mHapticMaskContext);
            }
        }
    }

    void NotePlayerHapticActivity(uint8_t playerBit) noexcept {
        if (playerBit == 0U || mP2 == 0U) {
            return;
        }
        mStepHapticActivity |= playerBit;
        mDspHapticMask = mStepHapticActivity;
        mDspHapticHoldSteps = 4U;
        SyncHapticMask();
    }

    void EmitEvent(CoopEvent ev, uint8_t playerMask = 1U) noexcept {
        mLastEventPlayerMask = playerMask;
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
            saved.State > static_cast<uint8_t>(P2State::Hidden) ||
            ((saved.Luigi >> 1U) & 3U) > 2U) {
            return false;
        }
        if (saved.P2 != 0U && !IsP2Block(m, saved.P2)) {
            return false;
        }
        if (saved.MapP2 != 0U) {
            uint32_t vt1 = 0U;
            uint32_t vt2 = 0U;
            if (saved.MapP1 == 0U || !IsAlignedPtr(saved.MapP1) || !IsAlignedPtr(saved.MapP2) ||
                !Read(m, saved.MapP1, &vt1) || !Read(m, saved.MapP2, &vt2) ||
                vt1 == 0U || vt1 != vt2) {
                return false;
            }
        } else if (saved.MapP1 != 0U) {
            return false;
        }
        if (saved.MapCategoryAdded != 0U &&
            saved.MapCategoryAdded != mBuild->LuigiCategoryStr &&
            saved.MapCategoryAdded != mBuild->MarioCategoryStr) {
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
        const uint8_t savedCat = static_cast<uint8_t>((saved.Luigi >> 1U) & 3U);
        mP2CategoryAdded = savedCat <= 2U ? savedCat : 0U;
        mP1Luigi = (saved.Luigi & 8U) != 0U;
        mP1Bubbled = mP2 != 0U && (saved.P1Flags & 1U) != 0U;
        mP1Died = (saved.P1Flags & 2U) != 0U;
        mWantP1Bubble = (saved.P1Flags & 4U) != 0U;
        mWantP1Warp = false; // never yank P1 back out of pipes/warps
        mP1ChargePending = (saved.P1Flags & 16U) != 0U;
        mP1HaveLastPos = (saved.P1Flags & 32U) != 0U;
        mPitRespawnPending = (saved.P1Flags & 64U) != 0U;
        mDeathRespawnInvulnPending = (saved.P1Flags & 128U) != 0U;
        mWarpLeaderSec = static_cast<float>(saved.P1LeadSteps) / 30.0F;
        mWarpLeader = mWarpLeaderSec > 0.0F ? 1U : 0U;
        mWarpJumped = mWarpLeaderSec > 0.0F;
        mP1TrackValid = false;
        mP2TrackValid = false;
        mWarpCooldownSteps = 0U;
        mActiveWarpObj = 0U;
        mActiveWarpBinderOff = 0U;
        mActiveWarpTouchTimerOff = 0U;
        mLastPos = saved.LastPos;
        mCamera.LoadState(saved.Camera);
        mMapP1 = saved.MapP2 == 0U ? 0U : saved.MapP1;
        mMapP2 = saved.MapP2;
        mMapCategoryAdded = saved.MapCategoryAdded;
        mMapP2Visible = mMapP2 != 0U && (saved.MapFlags & 1U) != 0U;
        mMapSpecialHidden = mMapP2 != 0U && (saved.MapFlags & 2U) != 0U;
        mMapDirX = (saved.MapFlags & 4U) != 0U ? -1.0F : 1.0F;
        mMapHaveLastP1X = false;
        mBubbleReason = (mP1Bubbled || mP2State == P2State::Hidden)
                            ? ((mPitRespawnPending || mDeathRespawnInvulnPending || mDied || mP1Died)
                                   ? BubbleReason::Death
                                   : (Live() ? BubbleReason::Manual : BubbleReason::Waiting))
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
        mMirrorDirty = false;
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
                if (spec.Slot == 0U) {
                    continue;
                }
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
        std::size_t active = 0;
        std::size_t patched = 0;
        const auto specs = Specs();
        for (const sc::SlotPatchSpec& spec : specs) {
            if (spec.Slot == 0U) {
                continue;
            }
            ++active;
            patched += sc::ReadSlotState(m, spec) == sc::SlotState::Patched ? 1U : 0U;
        }
        if (patched == active) {
            mInstalled = true;
            ApplyCapacityPatches(m);
        } else if (patched != 0U) {
            for (const sc::SlotPatchSpec& spec : specs) {
                if (spec.Slot != 0U) {
                    (void)sc::RevertSlotPatch(m, spec);
                }
            }
        }
    }

    template <typename Memory>
    void ApplyInstallPolicy(Memory& m) noexcept {
        if (mEnabled || mP2 != 0U || mP2CategoryAdded != 0U || mMapP2 != 0U ||
            mMapCategoryAdded != 0U || mRelearn) {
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
        snap.InMap = !snap.InCourse && mMapP2 != 0U && mMapP2Visible;
        snap.Port1Joined = mPort1.Joined;
        snap.Port1Connected = mPort1.Connected;
        snap.P1Luigi = mP1Luigi;
        snap.P2Luigi = (mP2 != 0U || mMapP2 != 0U) ? mP2Luigi : mConfig.Player2Luigi;
        snap.State = mP2State;
        snap.Reason = mBubbleReason;
        snap.SitsOut = mSitsOut;
        snap.HiddenSeconds = static_cast<float>(mHiddenFrames) * mConfig.GameStepSeconds;
        snap.BubbledPlayer =
            mPitRespawnPending
                ? 0U
                : (mP1Bubbled ? 1U
                              : ((mP2State == P2State::Hidden && Live() && !mSitsOut &&
                                  mBubbleReason != BubbleReason::Waiting)
                                     ? 2U
                                     : 0U));
        snap.CanPopBubble = snap.InCourse && !mPitRespawnPending &&
                            ((mP1Bubbled && snap.HiddenSeconds >= mConfig.ReviveDelaySeconds) ||
                             (mP2State == P2State::Hidden && Live() && !mSitsOut &&
                              snap.HiddenSeconds >= mConfig.ReviveDelaySeconds));
        if (snap.InCourse && CourseAlive(m)) {
            const uint32_t nerve = CurrentSceneNerve(m);
            const uint32_t play = mBuild->CourseNervePlay;
            const bool inActivePlayNerve = (nerve == play || nerve == play + 4U || nerve == play + 8U);
            snap.InPlay = (nerve == play);
            snap.InPause = (nerve == play + 0x10U);
            if (mCourseIntroHudSteps == 0U && inActivePlayNerve) {
                const bool leadDead = mP1Bubbled ? IsActorDeadOrMissed(m, mP2)
                                                 : IsActorDeadOrMissed(m, mP1);
                snap.HudInPlay = !leadDead;
            }
            const bool needP2Visuals = (mP2State == P2State::Active || snap.BubbledPlayer == 2U);
            const bool needP1Visuals = (mP2State == P2State::Active || mP1Bubbled);
            if (needP1Visuals) {
                if (const uint32_t t1 = TransAddr(m, mP1); t1 != 0U) {
                    snap.P1Pos = ReadVec(m, t1);
                    snap.P1PosValid = true;
                }
                snap.P1IsSmall = IsActorMini(m, mP1);
            }
            if (needP2Visuals) {
                if (const uint32_t t2 = TransAddr(m, mP2); t2 != 0U) {
                    snap.P2Pos = ReadVec(m, t2);
                    snap.P2PosValid = true;
                }
                snap.P2IsSmall = IsPlayer2Mini(m);
            }
            if (mPitRespawnPending) {
                snap.BubbleHas3DModel = false;
            } else if (mP1Bubbled) {
                snap.BubbleHas3DModel = !mModelHidden && !IsActorModelHidden(m, mP1);
            } else {
                snap.BubbleHas3DModel = (mP2State == P2State::Hidden) && Live() &&
                                        (mBubbleReason != BubbleReason::Waiting) && !mModelHidden &&
                                        !IsActorModelHidden(m, mP2);
            }
            snap.BubblePosValid = !mPitRespawnPending && mBubblePosValid;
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
        mHudSnapEnabled = mEnabled;
        mHudSnapPort1Present = mPort1.Present;
        mHudSnapPort1Joined = mPort1.Joined;
        mHudSnapPort1Connected = mPort1.Connected;
        mHudSnapP2State = mP2State;
        mHudSnapP1Bubbled = mP1Bubbled;
        mHudSnapModelHidden = mModelHidden;
        mHudSnapBubbleReason = mBubbleReason;
        mHudSnapPopSeq = mPopBurstSeq;
    }

    [[nodiscard]] uint32_t EntryOriginal(uint32_t index) const noexcept {
        if (index >= kV7First && index < kV7End) {
            const uint32_t gi = index - kV7First;
            return gi < mBuild->GrabFilter.size() ? mBuild->GrabFilter[gi].Original : 0U;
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
            case kClimbPole: return mBuild->PoleMove.Original;
            case kClimbRope: return mBuild->RopeMove.Original;
            case kClimbTreeA: return mBuild->TreeAMove.Original;
            case kClimbTreeAChild: return mBuild->TreeAChildUpdate.Original;
            case kClimbTreeACalcAnim: return mBuild->TreeACalcAnim.Original;
            case kTelescopeMove: return mBuild->TelescopeMove.Original;
            case kTelescopeCalcAnim: return mBuild->TelescopeCalcAnim.Original;
            case kStateIsJump: return mBuild->StateIsJump.Original;
            case kVoiceLuigiApply: return mBuild->LuigiVoiceApply.Original;
            case kVoiceMarioApply: return mBuild->MarioVoiceApply.Original;
            case kKillerGenMove: return mBuild->KillerGeneratorMove.Original;
            case kDokanMove: return mBuild->DokanMove.Original;
            case kDokanReceiveMsg: return mBuild->DokanReceiveMsg.Original;
            case kDokanWorldWarpMove: return mBuild->DokanWorldWarpMove.Original;
            case kDokanWorldWarpReceiveMsg: return mBuild->DokanWorldWarpReceiveMsg.Original;
            case kWarpCubeMove: return mBuild->WarpCubeMove.Original;
            case kWarpCubeReceiveMsg: return mBuild->WarpCubeReceiveMsg.Original;
            case kWarpDoorMove: return mBuild->WarpDoorMove.Original;
            case kWarpDoorReceiveMsg: return mBuild->WarpDoorReceiveMsg.Original;
            case kItemStockNrvWait: return mBuild->ItemStockNrvWait.Original;
            case kClimbRopeRecv: return mBuild->RopeReceiveMsg.Original;
            case kClimbPoleRecv: return mBuild->PoleReceiveMsg.Original;
            case kClimbTreeARecv: return mBuild->TreeAReceiveMsg.Original;
            case kTelescopeRecv: return mBuild->TelescopeReceiveMsg.Original;
            case kTrampolineMove: return mBuild->TrampolineMove.Original;
            case kTrampolineRecv: return mBuild->TrampolineReceiveMsg.Original;
            case kTrampolineControl: return mBuild->TrampolineControl.Original;
            case kBlockNoteMove: return mBuild->BlockNoteMove.Original;
            case kBlockNoteRecv: return mBuild->BlockNoteReceiveMsg.Original;
            case kGoalPoleMove: return mBuild->GoalPoleMove.Original;
            case kGoalPoleRecv: return mBuild->GoalPoleReceiveMsg.Original;
            case kPlayerSeStartSe: return mBuild->PlayerSeStartSe.Original;
            case kRailMoveMove: return mBuild->RailMoveMove.Original;
            case kKeyMoveMove: return mBuild->KeyMoveMove.Original;
            case kSwingLiftRecv: return mBuild->SwingLiftReceiveMsg.Original;
            case kBoneCoasterRecv: return mBuild->BoneCoasterReceiveMsg.Original;
            case kMapAppear: return mBuild->PlayerModelAppear.Original;
            case kMapMove: return mBuild->CourseSelectMove.Original;
            case kMapDtor: return mBuild->CourseSelectDtor.Original;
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
        static_assert(kSlotCount == 9U + 9U + 3U + 3U + 8U + 8U + 1U + 12U + 4U);
        for (uint32_t i = 0; i < b.GrabFilter.size(); ++i) {
            s[9U + i] = {b.GrabFilter[i].Slot, b.GrabFilter[i].Original, Pc(kV7First + i)};
        }
        s[18U] = {b.PoleMove.Slot, b.PoleMove.Original, Pc(kClimbPole)};
        s[19U] = {b.RopeMove.Slot, b.RopeMove.Original, Pc(kClimbRope)};
        s[20U] = {b.TreeAMove.Slot, b.TreeAMove.Original, Pc(kClimbTreeA)};
        s[21U] = {b.PlayerModelAppear.Slot, b.PlayerModelAppear.Original, Pc(kMapAppear)};
        s[22U] = {b.CourseSelectMove.Slot, b.CourseSelectMove.Original, Pc(kMapMove)};
        s[23U] = {b.CourseSelectDtor.Slot, b.CourseSelectDtor.Original, Pc(kMapDtor)};
        s[24U] = {b.TreeAChildUpdate.Slot, b.TreeAChildUpdate.Original, Pc(kClimbTreeAChild)};
        s[25U] = {b.TreeACalcAnim.Slot, b.TreeACalcAnim.Original, Pc(kClimbTreeACalcAnim)};
        s[26U] = {b.TelescopeMove.Slot, b.TelescopeMove.Original, Pc(kTelescopeMove)};
        s[27U] = {b.TelescopeCalcAnim.Slot, b.TelescopeCalcAnim.Original, Pc(kTelescopeCalcAnim)};
        s[28U] = {b.StateIsJump.Slot, b.StateIsJump.Original, Pc(kStateIsJump)};
        s[29U] = {b.LuigiVoiceApply.Slot, b.LuigiVoiceApply.Original, Pc(kVoiceLuigiApply)};
        s[30U] = {b.MarioVoiceApply.Slot, b.MarioVoiceApply.Original, Pc(kVoiceMarioApply)};
        s[31U] = {b.KillerGeneratorMove.Slot, b.KillerGeneratorMove.Original, Pc(kKillerGenMove)};
        s[32U] = {b.DokanMove.Slot, b.DokanMove.Original, Pc(kDokanMove)};
        s[33U] = {b.DokanReceiveMsg.Slot, b.DokanReceiveMsg.Original, Pc(kDokanReceiveMsg)};
        s[34U] = {b.DokanWorldWarpMove.Slot, b.DokanWorldWarpMove.Original, Pc(kDokanWorldWarpMove)};
        s[35U] = {b.DokanWorldWarpReceiveMsg.Slot, b.DokanWorldWarpReceiveMsg.Original, Pc(kDokanWorldWarpReceiveMsg)};
        s[36U] = {b.WarpCubeMove.Slot, b.WarpCubeMove.Original, Pc(kWarpCubeMove)};
        s[37U] = {b.WarpCubeReceiveMsg.Slot, b.WarpCubeReceiveMsg.Original, Pc(kWarpCubeReceiveMsg)};
        s[38U] = {b.WarpDoorMove.Slot, b.WarpDoorMove.Original, Pc(kWarpDoorMove)};
        s[39U] = {b.WarpDoorReceiveMsg.Slot, b.WarpDoorReceiveMsg.Original, Pc(kWarpDoorReceiveMsg)};
        s[40U] = {b.ItemStockNrvWait.Slot, b.ItemStockNrvWait.Original, Pc(kItemStockNrvWait)};
        s[41U] = {b.RopeReceiveMsg.Slot, b.RopeReceiveMsg.Original, Pc(kClimbRopeRecv)};
        s[42U] = {b.PoleReceiveMsg.Slot, b.PoleReceiveMsg.Original, Pc(kClimbPoleRecv)};
        s[43U] = {b.TreeAReceiveMsg.Slot, b.TreeAReceiveMsg.Original, Pc(kClimbTreeARecv)};
        s[44U] = {b.TelescopeReceiveMsg.Slot, b.TelescopeReceiveMsg.Original, Pc(kTelescopeRecv)};
        s[45U] = {b.TrampolineMove.Slot, b.TrampolineMove.Original, Pc(kTrampolineMove)};
        s[46U] = {b.TrampolineReceiveMsg.Slot, b.TrampolineReceiveMsg.Original, Pc(kTrampolineRecv)};
        s[47U] = {b.TrampolineControl.Slot, b.TrampolineControl.Original, Pc(kTrampolineControl)};
        s[48U] = {b.BlockNoteMove.Slot, b.BlockNoteMove.Original, Pc(kBlockNoteMove)};
        s[49U] = {b.BlockNoteReceiveMsg.Slot, b.BlockNoteReceiveMsg.Original, Pc(kBlockNoteRecv)};
        s[50U] = {b.GoalPoleMove.Slot, b.GoalPoleMove.Original, Pc(kGoalPoleMove)};
        s[51U] = {b.GoalPoleReceiveMsg.Slot, b.GoalPoleReceiveMsg.Original, Pc(kGoalPoleRecv)};
        s[52U] = {b.PlayerSeStartSe.Slot, b.PlayerSeStartSe.Original, Pc(kPlayerSeStartSe)};
        s[53U] = {b.RailMoveMove.Slot, b.RailMoveMove.Original, Pc(kRailMoveMove)};
        s[54U] = {b.KeyMoveMove.Slot, b.KeyMoveMove.Original, Pc(kKeyMoveMove)};
        s[55U] = {b.SwingLiftReceiveMsg.Slot, b.SwingLiftReceiveMsg.Original, Pc(kSwingLiftRecv)};
        s[56U] = {b.BoneCoasterReceiveMsg.Slot, b.BoneCoasterReceiveMsg.Original, Pc(kBoneCoasterRecv)};
        return s;
    }

    void ResetScene() noexcept {
        mRelearn = false;
        mRelearnNonP2 = 0U;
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
        mP2TrackPos = {};
        mP2TrackValid = false;
        mWarpLeader = 0U;
        mWarpLeaderSec = 0.0F;
        mWarpJumped = false;
        mP1WasBound = false;
        mP2WasBound = false;
        mWarpCooldownSteps = 0U;
        mActiveWarpObj = 0U;
        mActiveWarpBinderOff = 0U;
        mActiveWarpTouchTimerOff = 0U;
        mItemStockWaitKeeper = 0U;
        mReserveReqWaitFrames = 0U;
        mP1Emitters = {};
        mP2Emitters = {};
        mActiveTelescope = 0U;
        StarboardCtr::SetCoopMotionOwnerPort(0U);
        mV2PauseSavedLr = 0U;
        mV2PauseCtrl = 0U;
        mNonWarpBindObj = {};
        mTrampolineOwners = {};
        mActiveTrampolineOwnerCount = 0U;
        mTriggeredPlatforms = {};
        mTriggeredPlatformWaitingCount = 0U;
        mFloorTriggeredPlatforms = {};
        mGoalPoleObj = 0U;
        mGoalFirstActor = 0U;
        mGoalFirstPos = {};
        mGoalGraceSteps = 0U;
        mGoalGraceActive = false;
        mGoalCommitPending = false;
        mGoalCommitTimeout = 0U;
        mGoalCommitted = false;
        mGoalBestY = 0.0F;
        mPendingBounceVictimActor = 0U;
        mPendingBounceVictimDelay = 0U;
        mStepHapticActivity = 0U;
        mDspHapticMask = 1U;
        mDspHapticHoldSteps = 0U;
        mPrevP1GroundedValid = false;
        mPrevP1Grounded = true;
        mPrevP2GroundedValid = false;
        mPrevP2Grounded = true;
        mP1Activity = 0.0F;
        mP2Activity = 0.0F;
        mCamScrollDir = {1.0F, 0.0F, 0.0F};
        mPrevCamAnchor = {};
        mHavePrevCamAnchor = false;
        mCamScrollAccum = 0.0F;
        mCamScrollValid = false;
        mP2CrouchJumpHold = 0U;
        mP2CrouchJumpBits = 0U;
        mPrevP2CrouchHeld = false;
        mPrevP2JumpHeld = false;
        mGlobalPlayerSwappedToP2 = false;
        mP1SafeGroundPos = {};
        mP1SafeGroundValid = false;
        mP2SafeGroundPos = {};
        mP2SafeGroundValid = false;
        mReviveTargetPos = {};
        mReviveTargetValid = false;
        mWipeoutWakeP1 = false;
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
        // Keep mP2CategoryAdded intact across ResetScene(): it tracks a live guest
        // ResourceSystem category on SceneHeap and is cleared only when OnV8 removes
        // it (plus FileLoader's archive cache) or on full host reset/savestate load.
        mSaveFile = 0U;
        mSaveFileAsked = false;
        mSeSystem = 0U;
        mSeSystemAsked = false;
        mV3SeSystem = 0U;
        mPitDeathActor = 0U;
        mPitDeathCanRespawn = false;
        mPitRespawnPending = false;
        mDeathRespawnInvulnPending = false;
        mBounceCooldownSteps = 0U;
        mHavePrevPlayerY = false;
        mPrevP1Y = 0.0F;
        mPrevP2Y = 0.0F;
        mBounceTop = 0U;
        mBounceBottom = 0U;
        mBounceBottomGrounded = false;
        mBounceFlagActive = false;
        mBounceSaveFlagSwapped = false;
        mBounceFlagSaved = 0U;
        mP1World = {};
        mMirrorOk = false;
        mMirrorWritten = false;
        mMirrorDirty = true;
        mShadowCleared = false;
        mHudSnapFromV6Frame = 0xFFFFFFFFU;
        mCamera.Reset();
        mTickFrame = mFrameNo - 1U;
    }

    void ResetMap() noexcept {
        mMapP1 = 0U;
        mMapP2 = 0U;
        mMapCategoryAdded = 0U;
        mMapCategoryHeap = 0U;
        mMapP2Visible = false;
        mMapSpecialHidden = false;
        mMapDirX = 1.0F;
        mMapHaveLastP1X = false;
        mMapLastP1X = 0.0F;
        mMapTickPendingNerve = 0U;
        mMapTickToggleShow = false;
    }

    void ResetHostState() noexcept {
        ResetScene();
        mP2CategoryAdded = 0U;
        mP2CategoryHeap = 0U;
        mP2CategoryOnSceneHeap = false;
        ResetMap();
        mScope.Forget();
        SyncHapticMask();
        mTick = {};
        mV3 = {};
        mV8 = {};
        mV3FlagWritten = false;
        mMapV3 = {};
        mMapTick = {};
        mMapDtor = {};
        mMapV3FlagWritten = false;
        mMapV3FigureWritten = false;
        mLastP2CourseFigure = 0xFFU;
    }

    template <typename Memory>
    uint32_t SceneResourceHeap(Memory& m) const noexcept {
        const uint32_t app = App(m);
        const uint32_t hhPtr = app == 0U ? 0U : Word(m, app + kAppHeapHolder);
        const uint32_t hh = hhPtr == 0U ? 0U : Word(m, hhPtr);
        if (hh == 0U) {
            return 0U;
        }
        // Prefer SceneHeap (+0x10, created with size=0 to take all remaining
        // SequenceHeap FCRAM and destroyed on every stage exit/respawn) over
        // SceneHeapResource (+0x0C), which is tightly sized per stage from
        // HeapSizeDefine and OOMs on large stages like W4-4 FlashTeresaStage
        // when P2 loads opposite-character models into it.
        const uint32_t sceneHeap = Word(m, hh + kHeapHolderScene);
        return sceneHeap != 0U ? sceneHeap : Word(m, hh + kHeapHolderSceneResource);
    }

    template <typename Memory>
    uint32_t SceneObjectHeap(Memory& m) const noexcept {
        const uint32_t app = App(m);
        const uint32_t hhPtr = app == 0U ? 0U : Word(m, app + kAppHeapHolder);
        const uint32_t hh = hhPtr == 0U ? 0U : Word(m, hhPtr);
        return hh == 0U ? 0U : Word(m, hh + kHeapHolderScene);
    }

    // Prune ONLY FileLoader::mRequestList entries whose target heap matches deadHeap
    // (e.g. SceneHeap +0x10 on course death/respawn, or CourseSelectHeapResource +0x18
    // on World Map teardown). Leaving SceneHeapResource (+0x0C) entries intact is
    // essential: al::destroySceneHeap(0) keeps SceneHeapResource alive across deaths,
    // and clearing those entries forces stage archives to reload into an already-full
    // SceneHeapResource (OOM on large stages like W4-4 FlashTeresaStage).
    template <typename Memory>
    void PruneFileLoaderHeapEntries(Memory& m, uint32_t deadHeap) noexcept {
        if (deadHeap == 0U) {
            return;
        }
        const uint32_t app = App(m);
        const uint32_t sysKit = app == 0U ? 0U : Word(m, app + kAppHeapHolder);
        const uint32_t loader = sysKit == 0U ? 0U : Word(m, sysKit + kSystemKitFileLoader);
        const uint32_t reqList = loader == 0U ? 0U : Word(m, loader + kFileLoaderRequestList);
        if (reqList == 0U) {
            return;
        }
        const uint32_t cap = Word(m, reqList + kFileReqListCapacity);
        const uint32_t entries = Word(m, reqList + kFileReqListEntries);
        uint32_t count = Word(m, reqList + kFileReqListCount);
        if (entries == 0U || cap == 0U || cap > 2048U || count == 0U || count > cap) {
            return;
        }
        bool prunedAny = false;
        for (uint32_t i = 0U; i < count; ++i) {
            const uint32_t entry = entries + i * kFileReqEntrySize;
            const uint32_t heapA = Word(m, entry + kFileReqEntryHeapA);
            const uint32_t heapB = Word(m, entry + kFileReqEntryHeapB);
            if (heapA != deadHeap && heapB != deadHeap) {
                continue;
            }
            const uint32_t state = Word(m, entry + kFileReqEntryState);
            if (state != 0U && state != kFileReqStateLoaded) {
                continue;
            }
            const uint32_t nameBuf = Word(m, entry + kFileReqEntryNameBuf);
            if (nameBuf != 0U) {
                uint32_t w = 0U;
                const uint32_t aligned = nameBuf & ~3U;
                const uint32_t shift = 8U * (nameBuf & 3U);
                if (Read(m, aligned, &w)) {
                    (void)m.Write32(aligned, w & ~(0xFFU << shift));
                }
            }
            (void)m.Write32(entry + kFileReqEntryState, 0U);
            (void)m.Write32(entry + kFileReqEntryHeapA, 0U);
            (void)m.Write32(entry + kFileReqEntryHeapB, 0U);
            (void)m.Write32(entry + kFileReqEntryArchive, 0U);
            prunedAny = true;
        }
        if (!prunedAny) {
            return;
        }
        while (count > 0U) {
            const uint32_t tail = entries + (count - 1U) * kFileReqEntrySize;
            if (Word(m, tail + kFileReqEntryState) != 0U ||
                Word(m, tail + kFileReqEntryArchive) != 0U) {
                break;
            }
            --count;
        }
        (void)m.Write32(reqList + kFileReqListCount, count);
    }

    template <typename Memory>
    void PruneSceneCategoryIfNeeded(Memory& m) noexcept {
        if (mP2CategoryAdded == 0U && mP2CategoryHeap == 0U) {
            return;
        }
        const uint32_t sceneHeap = SceneObjectHeap(m);
        const uint32_t pruneHeap = mP2CategoryHeap != 0U ? mP2CategoryHeap : sceneHeap;
        // Only prune FileLoader entries targeting SceneHeap (+0x10), which
        // al::destroySceneHeap(0) destroys on death/respawn while keeping
        // SceneHeapResource (+0x0C) intact.
        if (pruneHeap != 0U && (mP2CategoryOnSceneHeap || pruneHeap == sceneHeap)) {
            PruneFileLoaderHeapEntries(m, pruneHeap);
        }
        mP2CategoryAdded = 0U;
        mP2CategoryHeap = 0U;
        mP2CategoryOnSceneHeap = false;
    }

    template <typename Memory>
    void PruneMapCategoryIfNeeded(Memory& m) noexcept {
        if (mMapCategoryAdded == 0U && mMapCategoryHeap == 0U) {
            return;
        }
        const uint32_t pruneHeap =
            mMapCategoryHeap != 0U ? mMapCategoryHeap : CourseSelectResourceHeap(m);
        if (pruneHeap != 0U) {
            PruneFileLoaderHeapEntries(m, pruneHeap);
        }
        mMapCategoryAdded = 0U;
        mMapCategoryHeap = 0U;
    }

    template <typename Memory>
    uint32_t CourseSelectResourceHeap(Memory& m) const noexcept {
        const uint32_t app = App(m);
        const uint32_t hhPtr = app == 0U ? 0U : Word(m, app + kAppHeapHolder);
        const uint32_t hh = hhPtr == 0U ? 0U : Word(m, hhPtr);
        return hh == 0U ? 0U : Word(m, hh + kHeapHolderCourseSelectResource);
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

    template <typename Memory>
    static bool IsStateJump(Memory& m, uint32_t state) noexcept {
        if (state == 0U) {
            return false;
        }
        uint32_t w1 = 0U;
        if (!Read(m, state + (kStateIsJumpFlag1 & ~3U), &w1) ||
            ((w1 >> (8U * (kStateIsJumpFlag1 & 3U))) & 0xFFU) == 0U) {
            return false;
        }
        const uint32_t sub = Word(m, state + kStateIsJumpSub);
        if (sub == 0U) {
            return false;
        }
        uint32_t w2 = 0U;
        return Read(m, sub + (kStateIsJumpFlag2 & ~3U), &w2) &&
               ((w2 >> (8U * (kStateIsJumpFlag2 & 3U))) & 0xFFU) != 0U;
    }

    template <typename Memory>
    bool IsActorGrounded(Memory& m, uint32_t actor) const noexcept {
        if (actor == 0U || IsActorDeadOrMissed(m, actor)) {
            return false;
        }
        if (IsStateJump(m, Word(m, actor + kPlayerStateObject))) {
            return false;
        }
        sc::Vec3 vel{};
        if (ReadPlayerVelocity(m, actor, &vel)) {
            return std::fabs(vel.y) < 1.0F;
        }
        if (const uint32_t t = TransAddr(m, actor); t != 0U) {
            const float y = ReadVec(m, t).y;
            if (actor == mP1 && mP1HaveLastPos) {
                return std::fabs(y - mP1LastPos.y) < 1.0F;
            }
            if (actor == mP2 && mHaveLastPos) {
                return std::fabs(y - mLastPos.y) < 1.0F;
            }
        }
        return true;
    }

    template <typename Memory>
    static bool IsActorBound(Memory& m, uint32_t actor) noexcept {
        return actor != 0U && Word(m, actor + kPlayerBindRecvSensor) != 0U;
    }

    void MarkNonWarpBind(uint32_t actor, uint32_t obj) noexcept {
        if (actor == mP1 && mP1 != 0U) {
            mNonWarpBindObj[0] = obj;
        } else if (actor == mP2 && mP2 != 0U) {
            mNonWarpBindObj[1] = obj;
        }
    }

    void ClearNonWarpBind(uint32_t actor) noexcept {
        if (actor == mP1 && mP1 != 0U) {
            mNonWarpBindObj[0] = 0U;
        } else if (actor == mP2 && mP2 != 0U) {
            mNonWarpBindObj[1] = 0U;
        }
    }

    template <typename Memory>
    bool IsActorInWarpBind(Memory& m, uint32_t actor) noexcept {
        if (!IsActorBound(m, actor)) {
            ClearNonWarpBind(actor);
            return false;
        }
        const std::size_t idx = (actor == mP2) ? 1U : 0U;
        return mNonWarpBindObj[idx] == 0U;
    }

    template <typename Memory>
    uint32_t SenderActorFromMsg(Memory& m, uint32_t senderSensor) const noexcept {
        const uint32_t host = IsAlignedPtr(senderSensor) ? Word(m, senderSensor + kSensorHostActor) : 0U;
        if (host != 0U && (host == mP1 || host == mP2)) {
            return host;
        }
        if (senderSensor != 0U && (senderSensor == mP1 || senderSensor == mP2)) {
            return senderSensor;
        }
        if (mScope.TopId() == mP2 && mP2 != 0U) {
            return mP2;
        }
        if (mScope.TopId() == mP1 && mP1 != 0U) {
            return mP1;
        }
        return 0U;
    }

    template <typename Memory>
    float ActorTorsoOffset(Memory& m, uint32_t actor) const noexcept {
        return IsActorMini(m, actor) ? 56.0F : 84.0F;
    }

    template <typename Memory>
    float ActorBubbleSeatOffset(Memory& m, uint32_t actor) const noexcept {
        const bool luigi = (actor != 0U && actor == mP2) ? mP2Luigi : (actor != 0U && actor == mP1) ? mP1Luigi : false;
        return BubbleSeatOffset(ActorTorsoOffset(m, actor), luigi, IsActorMini(m, actor),
                                mConfig.LuigiBubbleSeatLift, mConfig.LuigiMiniBubbleSeatLift);
    }

    [[nodiscard]] float LeadDuration() const noexcept {
        return mConfig.P1WarpLeadSteps > 0U
                   ? static_cast<float>(mConfig.P1WarpLeadSteps) * mConfig.GameStepSeconds
                   : mConfig.P1WarpLeadSeconds;
    }

    template <typename Memory>
    void RestoreGlobalPlayerToP1(Memory& m) noexcept {
        if (mBuild == nullptr || mP1 == 0U) {
            mGlobalPlayerSwappedToP2 = false;
            return;
        }
        if (mScope.Depth() == 0U) {
            if (const uint32_t app = App(m); app != 0U) {
                if (Word(m, app + kAppPlayerActor) == mP2) {
                    (void)m.Write32(app + kAppPlayerActor, mP1);
                }
            }
        }
        mGlobalPlayerSwappedToP2 = false;
    }

    template <typename Memory>
    void SyncGlobalPlayer(Memory& m) noexcept {
        if (mBuild == nullptr || mP1 == 0U || mScope.Depth() > 0U) {
            return;
        }
        const uint32_t app = App(m);
        if (app == 0U) {
            return;
        }
        const bool p2Alive =
            mP2 != 0U && mP2State == P2State::Active && !IsActorDeadOrMissed(m, mP2);
        const bool warpObjHoldingP2 =
            mActiveWarpObj != 0U && mActiveWarpBinderOff != 0U && p2Alive &&
            Word(m, mP2 + kPlayerBinder) != 0U &&
            Word(m, mActiveWarpObj + mActiveWarpBinderOff) == Word(m, mP2 + kPlayerBinder);
        const bool p2Warping =
            (mWarpLeader == 2U) && p2Alive &&
            (IsActorInWarpBind(m, mP2) || mWantP1Warp || warpObjHoldingP2);
        const bool goalHoldingP2 =
            mGoalPoleObj != 0U && p2Alive && Word(m, mP2 + kPlayerBinder) != 0U &&
            Word(m, mGoalPoleObj + kGoalPoleBinder) == Word(m, mP2 + kPlayerBinder);
        const bool wantP2 = (mP1Bubbled && p2Alive) || p2Warping || goalHoldingP2;
        if (wantP2) {
            if (Word(m, app + kAppPlayerActor) != mP2) {
                (void)m.Write32(app + kAppPlayerActor, mP2);
            }
            mGlobalPlayerSwappedToP2 = true;
        } else {
            if (Word(m, app + kAppPlayerActor) == mP2) {
                (void)m.Write32(app + kAppPlayerActor, mP1);
            }
            mGlobalPlayerSwappedToP2 = false;
        }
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
        if (mActiveTrampolineOwnerCount > 0U) {
            uint8_t aliveOwners = 0U;
            for (auto& e : mTrampolineOwners) {
                if (e.Ttl > 0U) {
                    if (--e.Ttl == 0U) {
                        e.Obj = 0U;
                        e.Owner = 0U;
                    } else {
                        ++aliveOwners;
                    }
                }
            }
            mActiveTrampolineOwnerCount = aliveOwners;
        }
        if (mStepHapticActivity == 0U) {
            if (mDspHapticHoldSteps > 0U) {
                --mDspHapticHoldSteps;
            } else {
                mDspHapticMask = mP1Bubbled ? 2U : 1U;
            }
        }
        mStepHapticActivity = 0U;
        if (mScope.Depth() > 0U) {
            (void)mScope.EndFrame(m);
        }
        SyncHapticMask();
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
        if (mP2 != 0U && Live() && self != 0U && self == Controller0(m) && CourseAlive(m) &&
            CurrentSceneNerve(m) == mBuild->CourseNervePlay + 0x10U && mV2PauseSavedLr == 0U) {
            // While paused, merge P2's full pad (stick + D-pad + buttons) into Controller0
            // right after Controller0::sample so P2 drives P1's exact native Pause pipeline.
            mV2PauseSavedLr = r[14];
            mV2PauseCtrl = self;
            r[14] = Pc(kV2AfterP1Sample);
            return mBuild->CtrlSample.Original;
        }
        if (mShadow == 0U || self != mShadow) {
            return mBuild->CtrlSample.Original;
        }
        Port1Frame in = Live() ? mPort1 : Port1Frame{};
        // 1-step CrouchJumpBuffer for P2 running Long Jumps (ZL/L + A/B pressed together):
        // lets crouch register on step 0 and jump trigger on step 1 without delaying single L taps
        // or interfering with L+R manual bubble or mid-air ground pounds.
        constexpr uint32_t kGameL = 0x2000U;
        constexpr uint32_t kGameR = 0x4000U;
        constexpr uint32_t kGameJump = 0x3U;
        const bool crouchNow = (in.GameBits & kGameL) != 0U;
        const bool jumpNow = (in.GameBits & kGameJump) != 0U;
        const bool rNow = (in.GameBits & kGameR) != 0U;
        if (mP2CrouchJumpHold > 0U) {
            in.GameBits |= mP2CrouchJumpBits;
            mP2CrouchJumpHold = 0U;
            mP2CrouchJumpBits = 0U;
        } else if (mP2 != 0U && mP2State == P2State::Active && InPlay(m) && !rNow &&
                   crouchNow && !mPrevP2CrouchHeld && jumpNow && !mPrevP2JumpHeld &&
                   std::hypot(in.StickX, in.StickY) > 0.25F && IsActorGrounded(m, mP2)) {
            mP2CrouchJumpBits = in.GameBits & kGameJump;
            mP2CrouchJumpHold = 1U;
            in.GameBits &= ~kGameJump;
        }
        mPrevP2CrouchHeld = crouchNow;
        mPrevP2JumpHeld = jumpNow;

        bool ok = m.Write32(self + kCtrlHold, in.GameBits) &&
                  m.Write32(self + kCtrlStickX, std::bit_cast<uint32_t>(in.StickX)) &&
                  m.Write32(self + kCtrlStickY, std::bit_cast<uint32_t>(in.StickY));
        for (uint32_t a = kCtrlClearBegin; ok && a <= kCtrlClearEnd; a += 4U) {
            ok = m.Write32(self + a, 0U);
        }
        mShadowCleared = ok && !Live() && in.GameBits == 0U && in.StickX == 0.0F && in.StickY == 0.0F;
        return r[14];
    }

    template <typename Memory>
    uint32_t OnV2AfterP1Sample(uint32_t* r, Memory& m) noexcept {
        (void)r;
        const uint32_t resume = mV2PauseSavedLr;
        const uint32_t ctrl = mV2PauseCtrl;
        mV2PauseSavedLr = 0U;
        mV2PauseCtrl = 0U;
        if (ctrl != 0U && Live()) {
            const uint32_t p1Hold = Word(m, ctrl + kCtrlHold);
            const float p1Sx = std::bit_cast<float>(Word(m, ctrl + kCtrlStickX));
            const float p1Sy = std::bit_cast<float>(Word(m, ctrl + kCtrlStickY));
            uint32_t p2Bits = mPort1.GameBits;
            if (mPort1.StickY > 0.35F) {
                p2Bits |= 0x100000U; // Circle Pad Up
            } else if (mPort1.StickY < -0.35F) {
                p2Bits |= 0x200000U; // Circle Pad Down
            }
            if (mPort1.StickX < -0.35F) {
                p2Bits |= 0x400000U; // Circle Pad Left
            } else if (mPort1.StickX > 0.35F) {
                p2Bits |= 0x800000U; // Circle Pad Right
            }
            (void)m.Write32(ctrl + kCtrlHold, p1Hold | p2Bits);
            if (std::hypot(p1Sx, p1Sy) < 0.20F && std::hypot(mPort1.StickX, mPort1.StickY) >= 0.20F) {
                (void)m.Write32(ctrl + kCtrlStickX, std::bit_cast<uint32_t>(mPort1.StickX));
                (void)m.Write32(ctrl + kCtrlStickY, std::bit_cast<uint32_t>(mPort1.StickY));
            }
        }
        return resume;
    }

    // ------------------------------------------------------------ tick
    template <typename Memory>
    uint32_t StartTick(uint32_t* r, Memory& m, bool forP2) noexcept {
        const uint32_t original = mBuild->PlayerMovement.Original;
        const bool p2Out = mP2State == P2State::Active;
        if (mShadow == 0U || mTick.Active() || (!mEnabled && !p2Out)) {
            return forP2 ? ScopeP2(r, m, original) : original;
        }
        // Fast-path idle waiting tick when co-op is enabled but P2 has not joined
        // (hidden/waiting, zeroed shadow pad, no pending death/warp/goal/post-load work):
        // avoids a full GuestCallChain roundtrip + CtrlUpdate(mShadow) + ~35 guest RAM reads
        // on every frame of single-player gameplay with coop_enabled=1.
        if (!forP2 && !Live() && mP2 != 0U && mP1 != 0U && mP2State == P2State::Hidden &&
            mModelHidden && mBubbleReason == BubbleReason::Waiting && mShadowCleared &&
            !mP1Bubbled && !mPitRespawnPending && !mDied && !mChargePending && !mWantBubble &&
            !mWantP1Bubble && !mSitsOut && !mGoalGraceActive && !mGoalCommitPending &&
            mActiveWarpObj == 0U && !mGlobalPlayerSwappedToP2 && mPendingBounceVictimActor == 0U &&
            StarboardCtr::CoopReserveItemRequester() != 2U &&
            (mSaveFile != 0U || mSaveFileAsked || mP1Luigi == mP2Luigi) &&
            (mSeSystem != 0U || mSeSystemAsked || mP1Luigi == mP2Luigi)) {
            ++mStats.Ticks;
            mTickFrame = mFrameNo;
            if (mCourseIntroHudSteps > 0U && InPlay(m)) {
                --mCourseIntroHudSteps;
                mHudSnapFromV6Frame = 0xFFFFFFFFU;
            }
            if (mWarpCooldownSteps > 0U) {
                --mWarpCooldownSteps;
            }
            ++mHiddenFrames;
            mPrevManualBubbleChord = false;
            mPrevP1ManualBubbleChord = false;
            // Keep the guest mirror current while crossing ReviveDelaySeconds, then stop
            // dirtying guest RAM on every idle frame until state changes.
            if (mHiddenFrames <= 60U) {
                mMirrorDirty = true;
            }
            return original;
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
        mMirrorDirty = true;
        mHudSnapFromV6Frame = 0xFFFFFFFFU;
        const uint32_t a[] = {mShadow};
        return Call(mTick, r, mBuild->CtrlUpdate.Original, kTickAfterShadow, a);
    }

    template <typename Memory>
    uint32_t CheckPostLoadPointers(uint32_t* r, Memory& m) noexcept {
        if (mSaveFile == 0U && !mSaveFileAsked && mP2 != 0U && mP1Luigi != mP2Luigi &&
            mBuild->GetGameDataHolderPc != 0U && mBuild->GetCurrentSaveFilePc != 0U) {
            mSaveFileAsked = true;
            return Call0(mTick, r, mBuild->GetGameDataHolderPc, kTickAfterHolder);
        }
        if (mSeSystem == 0U && !mSeSystemAsked && mP2 != 0U && mP1Luigi != mP2Luigi &&
            mBuild->GetSeSystemPc != 0U) {
            mSeSystemAsked = true;
            return Call0(mTick, r, mBuild->GetSeSystemPc, kTickAfterSeSystem);
        }
        return P2Checks(r, m);
    }

    template <typename Memory>
    uint32_t OnTick(uint32_t index, uint32_t* r, Memory& m) noexcept {
        switch (index) {
            case kTickAfterShadow:
                (void)mTick.Returned(r);
                // After a load the save file and SeSystem are not known (not part
                // of the block): ask the game once, as the spawn did, so each
                // player keeps its own character's animations and authentic voice.
                return CheckPostLoadPointers(r, m);
            case kTickAfterHolder: {
                const uint32_t holder = mTick.Returned(r);
                if (holder == 0U) {
                    return CheckPostLoadPointers(r, m);
                }
                const uint32_t a[] = {holder};
                return Call(mTick, r, mBuild->GetCurrentSaveFilePc, kTickAfterSaveFile, a);
            }
            case kTickAfterSaveFile:
                mSaveFile = mTick.Returned(r);
                return CheckPostLoadPointers(r, m);
            case kTickAfterSeSystem: {
                const uint32_t sys = mTick.Returned(r);
                mSeSystem = (sys != 0U && (sys & 3U) == 0U) ? sys : 0U;
                return P2Checks(r, m);
            }
            case kTickAfterPitFallSe:
                (void)mTick.Returned(r);
                EndBounceCharFlag(m);
                mPitDeathActor = 0U;
                return HideIfWanted(r, m);
            case kTickAfterSquishSe:
                (void)mTick.Returned(r);
                EndBounceCharFlag(m);
                return BounceStepSquishAnim(r, m);
            case kTickAfterSquishAnim:
                (void)mTick.Returned(r);
                EndBounceCharFlag(m);
                return ContinueP2PitCheck(r, m);
            case kTickAfterDelayedSquishSe:
                (void)mTick.Returned(r);
                EndBounceCharFlag(m);
                return ContinueP2PitCheck(r, m);
            case kTickAfterArea: {
                if (mTick.Returned(r) != 0U) {
                    ++mStats.DeathAreaAhead;
                    ++mStats.DeadSeen;
                    mPitDeathActor = mP2;
                    return BeginPitDeath(r, m);
                }
                if (mHaveLastPos && IsActorGrounded(m, mP2)) {
                    mP2SafeGroundPos = mLastPos;
                    mP2SafeGroundValid = true;
                }
                return CheckP1Pit(r, m);
            }
            case kTickAfterP1Area: {
                if (mTick.Returned(r) != 0U && mP2State == P2State::Active && !mWantBubble &&
                    !mP1Bubbled && Live() && !mSitsOut && !IsActorDeadOrMissed(m, mP2)) {
                    ++mStats.DeathAreaAhead;
                    mPitDeathActor = mP1;
                    return BeginPitDeath(r, m);
                }
                if (mP1HaveLastPos && IsActorGrounded(m, mP1)) {
                    mP1SafeGroundPos = mP1LastPos;
                    mP1SafeGroundValid = true;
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
                // during active play; hide immediately during pit-death respawn wait,
                // or when unjoined, sitting out, or cutscene.
                const bool hudActive = hidingP1 ? InActiveCoursePlayNerve(m) : InActiveHudPlay(m);
                if (mPitRespawnPending || (!hidingP1 && (nextReason == BubbleReason::Waiting || mSitsOut || !hudActive))) {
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
                // Re-apply safe grounded pop position and zero BOTH PoseKeeper + PlayerProperty
                // velocity after makeActorAlive so pit-fall velocity cannot tunnel through beams.
                if (mReviveTargetValid && targetActor != 0U) {
                    (void)SetPlayerPos(m, targetActor, mReviveTargetPos, true);
                    mReviveTargetValid = false;
                }
                if (targetActor != 0U) {
                    // Clear LiveActor no-collide byte (+0x56) and miss dead counter ([state+0x10]+4).
                    uint32_t ncWord = 0U;
                    if (Read(m, targetActor + (kActorNoCollideFlag & ~3U), &ncWord)) {
                        const uint32_t shift = 8U * (kActorNoCollideFlag & 3U);
                        (void)m.Write32(targetActor + (kActorNoCollideFlag & ~3U),
                                        ncWord & ~(0xFFU << shift));
                    }
                    if (const uint32_t st = Word(m, targetActor + kPlayerStateObject); st != 0U) {
                        if (const uint32_t ctr = Word(m, st + 0x10U); ctr != 0U) {
                            (void)m.Write32(ctr + 0x04U, 0U);
                        }
                    }
                    if (mBuild->ColliderResetPc != 0U) {
                        const uint32_t collider = Word(m, targetActor + kActorCollider);
                        if (IsAlignedPtr(collider)) {
                            const uint32_t a[] = {collider};
                            return Call(mTick, r, mBuild->ColliderResetPc, kTickAfterColliderReset, a);
                        }
                    }
                }
                return ContinueTickAfterColliderReset(r, m);
            }
            case kTickAfterColliderReset: {
                (void)mTick.Returned(r);
                return ContinueTickAfterColliderReset(r, m);
            }
            case kTickAfterWipeoutDec: {
                (void)mTick.Returned(r);
                if (mWipeoutWakeP1) {
                    mWipeoutWakeP1 = false;
                    RestoreGlobalPlayerToP1(m);
                    mBubbleActor = mP1;
                    if (const uint32_t aliveFn = Virtual(m, mP1, kActorMakeAliveSlot);
                        aliveFn != 0U) {
                        const uint32_t a[] = {mP1};
                        return Call(mTick, r, aliveFn, kTickAfterAlive, a);
                    }
                    return FinishTick(r, m);
                }
                if (mBuild->RefreshLivesHudPc != 0U && InPlay(m)) {
                    return Call0(mTick, r, mBuild->RefreshLivesHudPc, kTickAfterRefreshLives);
                }
                return FinishTick(r, m);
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
                if (mPitDeathActor != 0U) {
                    if (mPitDeathActor == mP1) {
                        if (lives <= 1) {
                            // No spare life left to respawn P1 (and P2 cannot grab goals/pipes),
                            // so let SM3DL handle P1's native pit death instead of softlocking.
                            mPitDeathActor = 0U;
                            mPitDeathCanRespawn = false;
                            return CheckP2Dead(r, m);
                        }
                        ++mStats.DeadSeen;
                        mPitDeathCanRespawn = true;
                        ++mStats.LivesCharged;
                        return Call0(mTick, r, mBuild->DecLivesPc, kTickAfterDec);
                    }
                    // P2 pit death: deduct 1 life immediately; respawn ONLY if lives > 0 after.
                    mPitDeathCanRespawn = (lives > 1);
                    if (lives > 0) {
                        ++mStats.LivesCharged;
                        return Call0(mTick, r, mBuild->DecLivesPc, kTickAfterDec);
                    }
                    return FinishPitDeathCharge(r, m);
                }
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
                if (mPitDeathActor != 0U) {
                    return FinishPitDeathCharge(r, m);
                }
                return HideIfWanted(r, m);
            case kTickAfterRefreshLives:
                (void)mTick.Returned(r);
                if (mPitDeathActor != 0U) {
                    return FinishPitDeathCharge(r, m);
                }
                return HideIfWanted(r, m);
            default:
                return 0U;
        }
    }

    template <typename Memory>
    uint32_t ContinueTickAfterColliderReset(uint32_t* r, Memory& m) noexcept {
        const uint32_t targetActor = mBubbleActor != 0U ? mBubbleActor : mP2;
        if (const uint32_t mh = Word(m, targetActor + kPlayerModelHolder); mh != 0U) {
            if (const uint32_t showFn = Virtual(m, mh, kModelHolderShowSlot); showFn != 0U) {
                const uint32_t a[] = {mh};
                return Call(mTick, r, showFn, kTickAfterShowModel, a);
            }
        }
        return CompleteTickAlive(r, m);
    }

    template <typename Memory>
    uint32_t BeginPitDeath(uint32_t* r, Memory& m) noexcept {
        if (mBuild->GetLivesPc != 0U) {
            return Call0(mTick, r, mBuild->GetLivesPc, kTickAfterLives);
        }
        mPitDeathCanRespawn = true;
        return FinishPitDeathCharge(r, m);
    }

    template <typename Memory>
    void RequestShrinkToMini(Memory& m, uint32_t actor) noexcept {
        if (actor == 0U) {
            return;
        }
        const uint32_t holder = Word(m, actor + kPlayerStateHolder);
        const uint32_t figDir = holder == 0U ? 0U : Word(m, holder + kStateHolderFigureDirector);
        if (figDir == 0U) {
            return;
        }
        if (Word(m, figDir) == kFigureMini) {
            return;
        }
        uint32_t changeWord = 0U;
        if (!Read(m, figDir + kFigureChangeTypeOffset, &changeWord)) {
            return;
        }
        // Set mNextFigure = kFigureMini and mChangeType = 1 (silent instant change) so
        // PlayerFigureDirector::update + PlayerFigureChanger::update cleanly switch the
        // player and 3D model to Small on the next frame with zero damage-shrink flash.
        (void)m.Write32(figDir + kFigureNextOffset, kFigureMini);
        (void)m.Write32(figDir + kFigureChangeTypeOffset, (changeWord & ~0xFFU) | 1U);
        if (actor == mP2) {
            mLastP2CourseFigure = static_cast<uint8_t>(kFigureMini);
        }
    }

    template <typename Memory>
    uint32_t FinishPitDeathCharge(uint32_t* r, Memory& m) noexcept {
        const uint32_t actor = mPitDeathActor;
        if (actor == 0U) {
            return HideIfWanted(r, m);
        }
        RequestShrinkToMini(m, actor);
        if (actor == mP2) {
            mWantBubble = true;
            mPendingBubbleReason = BubbleReason::Death;
            mDied = false; // life was already deducted immediately on pit death
            mPitRespawnPending = mPitDeathCanRespawn;
            mDeathRespawnInvulnPending = mPitDeathCanRespawn;
            if (!mPitDeathCanRespawn) {
                mSitsOut = true;
                ++mStats.SatOut;
            }
        } else {
            mWantP1Bubble = true;
            mPendingBubbleReason = BubbleReason::Death;
            mP1Died = false; // life was already deducted immediately on pit death
            mPitRespawnPending = mPitDeathCanRespawn;
            mDeathRespawnInvulnPending = mPitDeathCanRespawn;
        }
        if (const uint32_t pc = CallPlayerSe(r, m, actor, "SePvFallDown", kTickAfterPitFallSe);
            pc != 0U) {
            return pc;
        }
        mPitDeathActor = 0U;
        return HideIfWanted(r, m);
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
        // During a 2.0s pit-death hide (or sitting out), show NO mid-fall bubble yet.
        if (mPitRespawnPending || mSitsOut) {
            mBubblePosValid = false;
            mBubbleRenderPosValid = false;
        } else {
            // Anchor the floating bubble at the bubbled player's position (or above partner when waiting).
            const uint32_t partT = TransAddr(m, partnerActor);
            const uint32_t targT = TransAddr(m, targetActor);
            const float seatOff = ActorBubbleSeatOffset(m, targetActor);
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
                mBubblePos.y += seatOff;
                mBubblePosValid = true;
            }
            mBubbleRenderPos = mBubblePos;
            mBubbleRenderPosValid = mBubblePosValid;
            if (!modelHidden && mBubbleReason != BubbleReason::Waiting && mBubbleRenderPosValid) {
                sc::Vec3 modelPos = mBubbleRenderPos;
                modelPos.y -= seatOff;
                SyncActiveModelPos(m, targetActor, modelPos);
            }
        }
        SyncGlobalPlayer(m);
        mHavePrevPlayerY = false;
        mHiddenFrames = 0U;
        ++mStats.Hidden;
        const uint8_t bubbleMask = (targetActor == mP2 && mP2 != 0U) ? 2U : 1U;
        if (mBubbleReason == BubbleReason::Manual) {
            EmitEvent(CoopEvent::ManualBubble, bubbleMask);
            if (targetActor != 0U) {
                if (const uint32_t pc =
                        CallPlayerSe(r, m, targetActor, "SeSyItemGoIntoStock", kTickAfterBubbleEnterSe);
                    pc != 0U) {
                    return pc;
                }
            }
        } else if (mBubbleReason == BubbleReason::Death) {
            EmitEvent(CoopEvent::DeathBubble, bubbleMask);
        } else if (mBubbleReason == BubbleReason::Rescue) {
            EmitEvent(CoopEvent::RescueBubble, bubbleMask);
        }
        return FinishTick(r, m);
    }

    template <typename Memory>
    uint32_t CompleteTickAlive(uint32_t* r, Memory& m) noexcept {
        const uint32_t targetActor = mBubbleActor != 0U ? mBubbleActor : mP2;
        const bool revivingP1 = (targetActor == mP1);
        const bool wasDead = revivingP1 ? mP1Died : mDied;
        // Grant post-pop invulnerability blink ONLY on Death respawn (never on join,
        // manual bubble, or leash/off-screen rescue pops).
        const bool grantInvuln = wasDead || mDeathRespawnInvulnPending ||
                                 mBubbleReason == BubbleReason::Death;
        mPitRespawnPending = false;
        mDeathRespawnInvulnPending = false;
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
        SyncGlobalPlayer(m);
        ++mStats.Revived;
        mHavePrevPlayerY = false;
        if (grantInvuln && mConfig.ReviveInvulnSteps > 0U) {
            GrantActorInvuln(m, targetActor, mConfig.ReviveInvulnSteps);
        }
        const uint8_t popMask =
            mLastPopByTouch ? 3U : ((targetActor == mP2 && mP2 != 0U) ? 2U : 1U);
        EmitEvent(mLastPopByTouch ? CoopEvent::PoppedByTouch : CoopEvent::PoppedByButton, popMask);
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
        if (mWarpCooldownSteps > 0U) {
            --mWarpCooldownSteps;
        }
        if (mP2State == P2State::Active && InPlay(m)) {
            if (const uint32_t holder = Word(m, mP2 + kPlayerStateHolder); holder != 0U) {
                if (const uint32_t figDir = Word(m, holder + kStateHolderFigureDirector); figDir != 0U) {
                    const uint32_t fig = Word(m, figDir);
                    if (fig <= 6U) {
                        mLastP2CourseFigure = static_cast<uint8_t>(fig);
                    }
                }
            }
        }
        // Secondary grounded-edge haptic attribution complementing PlayerSeStartSe.
        if (InPlay(m)) {
            const bool p1G = !mP1Bubbled && IsActorGrounded(m, mP1);
            const bool p2G = mP2State == P2State::Active && IsActorGrounded(m, mP2);
            if (mPrevP1GroundedValid && p1G != mPrevP1Grounded && !mP1Bubbled) {
                NotePlayerHapticActivity(1U);
            }
            if (mPrevP2GroundedValid && p2G != mPrevP2Grounded && mP2State == P2State::Active) {
                NotePlayerHapticActivity(2U);
            }
            mPrevP1Grounded = p1G;
            mPrevP1GroundedValid = true;
            mPrevP2Grounded = p2G;
            mPrevP2GroundedValid = true;
        }
        // 3D World GoalPole dual-player grace window (~2.5s): hold the first grabber
        // safely clinging on the pole so the second player can jump for the top too,
        // then commit cleanly with zero softlock risk.
        if (mGoalGraceActive) {
            const uint32_t partner = (mGoalFirstActor == mP1) ? mP2 : mP1;
            const bool partnerAlive =
                partner != 0U && Live() && !mSitsOut &&
                ((partner == mP1) ? !mP1Bubbled : (mP2State == P2State::Active)) &&
                !IsActorDeadOrMissed(m, partner);
            if (!InActiveCoursePlayNerve(m) || mGoalPoleObj == 0U || mGoalFirstActor == 0U) {
                mGoalGraceActive = false;
                mGoalCommitPending = false;
            } else if (!partnerAlive || mGoalGraceSteps == 0U) {
                mGoalGraceActive = false;
                mGoalCommitPending = true;
                mGoalCommitTimeout = 15U;
                sc::Vec3 commitPos = mGoalFirstPos;
                sc::Vec3 poleBase = mGoalFirstPos;
                if (const uint32_t poleT = TransAddr(m, mGoalPoleObj); poleT != 0U) {
                    const sc::Vec3 polePos = ReadVec(m, poleT);
                    poleBase = polePos;
                    commitPos.x = polePos.x;
                    commitPos.z = polePos.z;
                }
                commitPos.y = mGoalBestY;
                // Akokoo rc.9 Video 1: hand GoalPole commit to P1 whenever P1 is alive so
                // CourseScene::NrvGoal celebrates P1 cleanly while P2 stands beside the base
                // (never stuck clinging to the pole during "STAGE TERMINE !").
                if (mGoalFirstActor == mP2 && mP1 != 0U && !mP1Bubbled && !IsActorDeadOrMissed(m, mP1)) {
                    sc::Vec3 p2Celebrate = poleBase;
                    p2Celebrate.x -= 96.0F;
                    (void)SetPlayerPos(m, mP2, p2Celebrate, true);
                    mGoalFirstActor = mP1;
                }
                (void)SetPlayerPos(m, mGoalFirstActor, commitPos, true);
                WritePlayerVelocity(m, mGoalFirstActor, sc::Vec3{0.0F, -1.0F, 0.0F});
            } else {
                --mGoalGraceSteps;
                (void)SetPlayerPos(m, mGoalFirstActor, mGoalFirstPos, true);
                GrantActorInvuln(m, mGoalFirstActor, 15U);
            }
        } else if (mGoalCommitPending) {
            if (mGoalCommitted || !InActiveCoursePlayNerve(m) || mGoalPoleObj == 0U ||
                mGoalFirstActor == 0U || mGoalCommitTimeout == 0U) {
                mGoalCommitPending = false;
            } else {
                --mGoalCommitTimeout;
                sc::Vec3 commitPos = mGoalFirstPos;
                if (const uint32_t poleT = TransAddr(m, mGoalPoleObj); poleT != 0U) {
                    const sc::Vec3 polePos = ReadVec(m, poleT);
                    commitPos.x = polePos.x;
                    commitPos.z = polePos.z;
                }
                commitPos.y = mGoalBestY;
                (void)SetPlayerPos(m, mGoalFirstActor, commitPos, true);
                WritePlayerVelocity(m, mGoalFirstActor, sc::Vec3{0.0F, -1.0F, 0.0F});
            }
        }
        if (mActiveWarpObj != 0U && !mWantWarp && !mWantP1Warp && !mP1WasBound && !mP2WasBound &&
            mWarpLeader == 0U && !IsActorBound(m, mP1) && !IsActorBound(m, mP2) &&
            (mActiveWarpBinderOff == 0U || Word(m, mActiveWarpObj + mActiveWarpBinderOff) == 0U)) {
            mActiveWarpObj = 0U;
            mActiveWarpBinderOff = 0U;
            mActiveWarpTouchTimerOff = 0U;
        }
        if (StarboardCtr::CoopReserveItemRequester() == 2U) {
            if (++mReserveReqWaitFrames > 8U) {
                StarboardCtr::SetCoopReserveItemRequester(0U);
                mReserveReqWaitFrames = 0U;
            }
        } else {
            mReserveReqWaitFrames = 0U;
        }
        SyncGlobalPlayer(m);
        const uint32_t shadowHold = Word(m, mShadow + kCtrlHold);
        const bool manualChordHeld = (shadowHold & kGameBubbleChordMask) == kGameBubbleChordMask;
        const bool manualChordRising = manualChordHeld && !mPrevManualBubbleChord;
        mPrevManualBubbleChord = manualChordHeld;

        const uint32_t ctrl0 = Controller0(m);
        const uint32_t p1Hold = ctrl0 != 0U ? Word(m, ctrl0 + kCtrlHold) : 0U;
        const bool p1ManualChordHeld = (p1Hold & kGameBubbleChordMask) == kGameBubbleChordMask;
        const bool p1ManualChordRising = p1ManualChordHeld && !mPrevP1ManualBubbleChord;
        mPrevP1ManualBubbleChord = p1ManualChordHeld;

        // Track last known active P1 position and grounded safe-ground positions.
        if (!mP1Bubbled && InPlay(m)) {
            if (const uint32_t p1t = TransAddr(m, mP1); p1t != 0U) {
                const sc::Vec3 p1Cur = ReadVec(m, p1t);
                mP1SafePos = p1Cur;
                mP1SafePosValid = true;
                if (IsActorGrounded(m, mP1) && (!mP1SafeGroundValid || mP2State == P2State::Hidden)) {
                    mP1SafeGroundPos = p1Cur;
                    mP1SafeGroundValid = true;
                }
            }
        }
        if (mP2State == P2State::Active && InPlay(m)) {
            if (const uint32_t p2t = TransAddr(m, mP2); p2t != 0U) {
                const sc::Vec3 p2Cur = ReadVec(m, p2t);
                if (IsActorGrounded(m, mP2) && (!mP2SafeGroundValid || mP1Bubbled)) {
                    mP2SafeGroundPos = p2Cur;
                    mP2SafeGroundValid = true;
                }
            }
        }

        // Symmetric P1 bubble state (while P2 is active and equal):
        // P1 glides toward P2, P2 can jump-pop P1, or P1 can press A/B/X/Y to pop out above P2.
        if (mP1Bubbled) {
            ++mHiddenFrames;
            const float hidden = static_cast<float>(mHiddenFrames) * mConfig.GameStepSeconds;
            const bool inPlay = InPlay(m);
            const bool p2Dead = IsActorDeadOrMissed(m, mP2);
            const bool partnerAlive = Live() && mP2State == P2State::Active && !mSitsOut && !p2Dead;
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
                const bool bothDiedInPit = mPitRespawnPending && p2Dead;
                mPitRespawnPending = false;
                mDeathRespawnInvulnPending = false;
                mLastPopByTouch = false;
                if (!bothDiedInPit) {
                    if (const uint32_t p2t = TransAddr(m, mP2); p2t != 0U && !p2Dead) {
                        (void)PlaceActorNextTo(m, mP1, mP2);
                    } else if (mP1SafeGroundValid || mP1SafePosValid) {
                        const sc::Vec3 safeAt = mP1SafeGroundValid ? mP1SafeGroundPos : mP1SafePos;
                        const uint32_t p1t = TransAddr(m, mP1);
                        const sc::Vec3 oldP1 = p1t != 0U ? ReadVec(m, p1t) : safeAt;
                        mReviveTargetPos = safeAt;
                        mReviveTargetValid = true;
                        (void)SetPlayerPos(m, mP1, safeAt, true);
                        mP1TrackValid = false;
                        if (!mGlobalPlayerSwappedToP2) {
                            mCamera.ShiftAnchor(safeAt - oldP1);
                        }
                    }
                }
                RestoreGlobalPlayerToP1(m);
                ++mPopBurstSeq;
                mBubbleActor = mP1;
                // Double-death wipeout (-2 total): P1 owed a deferred enemy death life
                // and P2 just died too, so charge P1's uncharged death before waking P1.
                if (p2Dead && (mP1Died || mP1ChargePending) && mBuild->DecLivesPc != 0U) {
                    mP1Died = false;
                    mP1ChargePending = false;
                    ++mStats.LivesCharged;
                    mWipeoutWakeP1 = true;
                    return Call0(mTick, r, mBuild->DecLivesPc, kTickAfterWipeoutDec);
                }
                const uint32_t a[] = {mP1};
                return Call(mTick, r, Virtual(m, mP1, kActorMakeAliveSlot), kTickAfterAlive, a);
            }
            SyncGlobalPlayer(m);
            const bool p2Grounded = IsActorGrounded(m, mP2);
            if (mPitRespawnPending) {
                // Pit-death hide wait (~2.0s): stay completely hidden with no bubble until
                // the delay finishes, then spawn a bubble directly above P2's safe grounded spot.
                mBubblePosValid = false;
                mBubbleRenderPosValid = false;
                if (hidden >= mConfig.PitRespawnDelaySeconds && inPlay) {
                    if (const uint32_t p2t = TransAddr(m, mP2); p2t != 0U) {
                        const sc::Vec3 p2 =
                            (!p2Grounded && mP2SafeGroundValid) ? mP2SafeGroundPos : ReadVec(m, p2t);
                        mPitRespawnPending = false;
                        mHiddenFrames = 0U;
                        mBubblePos = p2;
                        mBubblePos.y += mConfig.BubbleHoverHeight + mConfig.PitBubbleDropHeight;
                        mBubblePosValid = true;
                        mBubbleRenderPos = mBubblePos;
                        mBubbleRenderPosValid = true;
                        mBubbleAnchorP1Y = p2.y;
                        sc::Vec3 modelPos = mBubbleRenderPos;
                        modelPos.y -= ActorBubbleSeatOffset(m, mP1);
                        SyncActiveModelPos(m, mP1, modelPos);
                        if (const uint32_t mh = Word(m, mP1 + kPlayerModelHolder); mh != 0U) {
                            if (const uint32_t showFn = Virtual(m, mh, kModelHolderShowSlot); showFn != 0U) {
                                mBubbleActor = mP1;
                                const uint32_t a[] = {mh};
                                return Call(mTick, r, showFn, kTickAfterShowBubbleModel, a);
                            }
                        }
                        mModelHidden = false;
                    }
                    return FinishTick(r, m);
                }
                if (!mModelHidden || !IsActorModelHidden(m, mP1)) {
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
            const uint32_t p2t = TransAddr(m, mP2);
            bool touchPop = false;
            sc::Vec3 p2Now{};
            if (p2t != 0U) {
                p2Now = ReadVec(m, p2t);
                const bool centerOverPartner =
                    mBubbleReason == BubbleReason::Death || mBubbleReason == BubbleReason::Rescue;
                // Hold the hover anchor steady at takeoff ground while the active partner
                // is airborne for ALL bubble reasons (including Manual) so the bubble never
                // flees upward or sideways while the partner jumps to pop it.
                const sc::Vec3 anchor =
                    (!p2Grounded && mP2SafeGroundValid) ? mP2SafeGroundPos : p2Now;
                sc::Vec3 target = anchor;
                if (!centerOverPartner && mConfig.BubbleHoverSideOffset != 0.0F) {
                    sc::Vec3 sideDir{1.0F, 0.0F, 0.0F};
                    if (mCamValid) {
                        const sc::Vec3 back = mLastCamEye - mLastCamTarget;
                        const sc::Vec3 right = sc::Cross(mLastCamUp, back);
                        const float len = sc::Length(right);
                        if (len > 1e-4F) {
                            sideDir = right * (1.0F / len);
                        }
                    }
                    target = target + sideDir * mConfig.BubbleHoverSideOffset;
                }
                target.y += mConfig.BubbleHoverHeight;
                if (!mBubblePosValid) {
                    mBubblePos = target;
                    mBubblePosValid = true;
                    mBubbleAnchorP1Y = p2Now.y;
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
                    if (p2Now.y < mBubbleAnchorP1Y) {
                        mBubbleAnchorP1Y = p2Now.y;
                    }
                }
            }
            if (mBubblePosValid) {
                const float bobWorld = std::sin(hidden * 3.4F) * 10.0F;
                mBubbleRenderPos = mBubblePos;
                mBubbleRenderPos.y += bobWorld;
                mBubbleRenderPosValid = true;
            }
            if (p2t != 0U && mBubbleRenderPosValid && mConfig.EnableTouchPop && inPlay &&
                hidden >= mConfig.TouchPopDelaySeconds) {
                sc::Vec3 p2Vel{};
                const bool p2VelValid = ReadPlayerVelocity(m, mP2, &p2Vel);
                const bool p2Jumping =
                    IsStateJump(m, Word(m, mP2 + kPlayerStateObject)) ||
                    (!p2Grounded && p2VelValid && (p2Vel.y > 1.0F || p2Vel.y < -2.5F)) ||
                    (!p2VelValid && (p2Now.y - mBubbleAnchorP1Y) >= mConfig.BubbleJumpMinRise);
                if (p2Jumping &&
                    BubbleTouchesTorso(mBubbleRenderPos, p2Now, ActorTorsoOffset(m, mP2),
                                       mConfig.BubbleTouchRadius, mConfig.BubbleTouchVerticalReach)) {
                    touchPop = true;
                }
            }
            const uint32_t p1Pressed =
                ctrl0 != 0U ? (Word(m, ctrl0 + kCtrlTrigger) & mConfig.ReviveButtons) : 0U;
            const bool canSafeButtonPop = p2Grounded || mP2SafeGroundValid;
            const bool buttonPop =
                hidden >= mConfig.ReviveDelaySeconds && p1Pressed != 0U && canSafeButtonPop;
            if (!inPlay || (!buttonPop && !touchPop)) {
                const bool showBubbleModel = InActiveCoursePlayNerve(m) && mBubbleRenderPosValid;
                if (showBubbleModel) {
                    sc::Vec3 modelPos = mBubbleRenderPos;
                    modelPos.y -= ActorBubbleSeatOffset(m, mP1);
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
            RestoreGlobalPlayerToP1(m);
            ++mPopBurstSeq;
            mBubbleActor = mP1;
            const uint32_t a[] = {mP1};
            return Call(mTick, r, Virtual(m, mP1, kActorMakeAliveSlot), kTickAfterAlive, a);
        }

        if (mP2State == P2State::Hidden) {
            ++mHiddenFrames;
            const float hidden = static_cast<float>(mHiddenFrames) * mConfig.GameStepSeconds;
            const bool inPlay = InPlay(m);
            // Double-death wipeout (-2 total): if P2 died from an enemy hit (deferred charge)
            // and P1 also dies before P2 pops out, deduct P2's uncharged life once cleanly.
            if ((mDied || mChargePending) && IsActorDeadOrMissed(m, mP1) && mBuild->DecLivesPc != 0U) {
                mDied = false;
                mChargePending = false;
                ++mStats.LivesCharged;
                mWipeoutWakeP1 = false;
                return Call0(mTick, r, mBuild->DecLivesPc, kTickAfterWipeoutDec);
            }
            const bool p1Grounded = IsActorGrounded(m, mP1);
            if (mPitRespawnPending) {
                // Pit-death hide wait (~2.0s): stay completely hidden with no bubble until
                // the delay finishes, then spawn a bubble directly above P1's safe grounded spot
                // ONLY if P1 is still alive and in play.
                mBubblePosValid = false;
                mBubbleRenderPosValid = false;
                if (hidden >= mConfig.PitRespawnDelaySeconds && Live() && !mSitsOut && inPlay &&
                    !IsActorDeadOrMissed(m, mP1)) {
                    if (const uint32_t p1t = TransAddr(m, mP1); p1t != 0U) {
                        const sc::Vec3 p1 =
                            (!p1Grounded && mP1SafeGroundValid) ? mP1SafeGroundPos : ReadVec(m, p1t);
                        mPitRespawnPending = false;
                        mHiddenFrames = 0U;
                        mBubblePos = p1;
                        mBubblePos.y += mConfig.BubbleHoverHeight + mConfig.PitBubbleDropHeight;
                        mBubblePosValid = true;
                        mBubbleRenderPos = mBubblePos;
                        mBubbleRenderPosValid = true;
                        mBubbleAnchorP1Y = p1.y;
                        sc::Vec3 modelPos = mBubbleRenderPos;
                        modelPos.y -= ActorBubbleSeatOffset(m, mP2);
                        SyncActiveModelPos(m, mP2, modelPos);
                        if (const uint32_t mh = Word(m, mP2 + kPlayerModelHolder); mh != 0U) {
                            if (const uint32_t showFn = Virtual(m, mh, kModelHolderShowSlot); showFn != 0U) {
                                mBubbleActor = mP2;
                                const uint32_t a[] = {mh};
                                return Call(mTick, r, showFn, kTickAfterShowBubbleModel, a);
                            }
                        }
                        mModelHidden = false;
                    }
                    return FinishTick(r, m);
                }
                if (!mModelHidden || !IsActorModelHidden(m, mP2)) {
                    if (const uint32_t mh = Word(m, mP2 + kPlayerModelHolder); mh != 0U) {
                        if (const uint32_t hideFn = Virtual(m, mh, kModelHolderHideSlot); hideFn != 0U) {
                            mBubbleActor = mP2;
                            const uint32_t a[] = {mh};
                            return Call(mTick, r, hideFn, kTickAfterHideBubbleModel, a);
                        }
                    }
                    mModelHidden = true;
                }
                return FinishTick(r, m);
            }
            // Smoothly glide the floating 3D World bubble toward P1!
            const uint32_t p1t = TransAddr(m, mP1);
            bool touchPop = false;
            sc::Vec3 p1Now{};
            if (p1t != 0U) {
                p1Now = ReadVec(m, p1t);
                const bool centerOverPartner =
                    mBubbleReason == BubbleReason::Death || mBubbleReason == BubbleReason::Rescue;
                // Hold the hover anchor steady at takeoff ground while the active partner
                // is airborne for ALL bubble reasons (including Manual) so the bubble never
                // flees upward or sideways while the partner jumps to pop it.
                const sc::Vec3 anchor =
                    (!p1Grounded && mP1SafeGroundValid) ? mP1SafeGroundPos : p1Now;
                sc::Vec3 target = anchor;
                if (!centerOverPartner && mConfig.BubbleHoverSideOffset != 0.0F) {
                    sc::Vec3 sideDir{1.0F, 0.0F, 0.0F};
                    if (mCamValid) {
                        const sc::Vec3 back = mLastCamEye - mLastCamTarget;
                        const sc::Vec3 right = sc::Cross(mLastCamUp, back);
                        const float len = sc::Length(right);
                        if (len > 1e-4F) {
                            sideDir = right * (1.0F / len);
                        }
                    }
                    target = target + sideDir * mConfig.BubbleHoverSideOffset;
                }
                target.y += mConfig.BubbleHoverHeight;
                if (!mBubblePosValid) {
                    mBubblePos = target;
                    mBubblePosValid = true;
                    mBubbleAnchorP1Y = p1Now.y;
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
                    if (p1Now.y < mBubbleAnchorP1Y) {
                        mBubbleAnchorP1Y = p1Now.y;
                    }
                }
            }
            if (mBubblePosValid) {
                const float bobWorld = std::sin(hidden * 3.4F) * 10.0F;
                mBubbleRenderPos = mBubblePos;
                mBubbleRenderPos.y += bobWorld;
                mBubbleRenderPosValid = true;
            }
            if (p1t != 0U && mBubbleRenderPosValid && mConfig.EnableTouchPop && Live() && !mSitsOut &&
                inPlay && hidden >= mConfig.TouchPopDelaySeconds) {
                sc::Vec3 p1Vel{};
                const bool p1VelValid = ReadPlayerVelocity(m, mP1, &p1Vel);
                const bool p1Jumping =
                    IsStateJump(m, Word(m, mP1 + kPlayerStateObject)) ||
                    (!p1Grounded && p1VelValid && (p1Vel.y > 1.0F || p1Vel.y < -2.5F)) ||
                    (!p1VelValid && (p1Now.y - mBubbleAnchorP1Y) >= mConfig.BubbleJumpMinRise);
                if (p1Jumping &&
                    BubbleTouchesTorso(mBubbleRenderPos, p1Now, ActorTorsoOffset(m, mP1),
                                       mConfig.BubbleTouchRadius, mConfig.BubbleTouchVerticalReach)) {
                    touchPop = true;
                }
            }
            const uint32_t pressed = Word(m, mShadow + kCtrlTrigger) & mConfig.ReviveButtons;
            const bool canSafeButtonPop = p1Grounded || mP1SafeGroundValid;
            const bool buttonPop =
                hidden >= mConfig.ReviveDelaySeconds && pressed != 0U && canSafeButtonPop;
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
                    modelPos.y -= ActorBubbleSeatOffset(m, mP2);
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
        // Player 2 stays out to pop it. Block manual L+R bubble while falling fast
        // (vel.y < -10.0F) so players cannot cheese pits with a mid-fall bubble.
        if (mConfig.EnableManualBubble && manualChordRising && InPlay(m) && !mWantP1Bubble &&
            !IsActorFallingTooFastForBubble(m, mP2)) {
            mWantBubble = true;
            mPendingBubbleReason = BubbleReason::Manual;
            ++mStats.ManualBubbles;
            return HideIfWanted(r, m);
        }
        if (mConfig.EnableManualBubble && p1ManualChordRising && InPlay(m) &&
            !IsActorDeadOrMissed(m, mP1) && !IsActorDeadOrMissed(m, mP2) &&
            !IsActorFallingTooFastForBubble(m, mP1)) {
            mWantP1Bubble = true;
            mPendingBubbleReason = BubbleReason::Manual;
            ++mStats.ManualBubbles;
            return HideIfWanted(r, m);
        }
        if (mWantWarp && !InActiveCoursePlayNerve(m)) {
            mWantWarp = false;
        }
        if (mWantP1Warp && !InActiveCoursePlayNerve(m)) {
            mWantP1Warp = false;
        }
        if (mWantWarp && !mWantBubble && InPlay(m)) {
            mWantWarp = false;
            if (PlaceActorNextTo(m, mP2, mP1, true)) {
                ++mPopBurstSeq;
                ++mStats.Warped;
                mReviveGraceSteps = mConfig.ReviveGraceSteps;
                FinishWarpBringAlong(m);
            }
            mHaveLastPos = false;
            mHavePrevPlayerY = false;
            return FinishTick(r, m);
        }
        if (mWantP1Warp && !mWantP1Bubble && !mWantBubble && InPlay(m)) {
            mWantP1Warp = false;
            if (PlaceActorNextTo(m, mP1, mP2, true)) {
                ++mPopBurstSeq;
                ++mStats.Warped;
                mP1ReviveGraceSteps = mConfig.ReviveGraceSteps;
                FinishWarpBringAlong(m);
            }
            mP1HaveLastPos = false;
            mHavePrevPlayerY = false;
            return FinishTick(r, m);
        }
        const bool boundOrCooldown =
            IsActorBound(m, mP1) || IsActorBound(m, mP2) || mWarpCooldownSteps > 0U ||
            mGoalGraceActive || mGoalCommitPending;
        if (boundOrCooldown) {
            mHavePrevPlayerY = false;
        } else if (mConfig.EnablePlayerInteraction && InPlay(m) && !mWantBubble && !mWantWarp &&
                   !mWantP1Bubble && !mWantP1Warp &&
                   !IsActorDeadOrMissed(m, mP1) && !IsActorDeadOrMissed(m, mP2)) {
            if (const uint32_t bouncePc = HandlePlayerInteraction(r, m); bouncePc != 0U) {
                return bouncePc;
            }
        }
        if (mPendingBounceVictimActor != 0U) {
            if (mPendingBounceVictimDelay > 0U) {
                --mPendingBounceVictimDelay;
            }
            if (mPendingBounceVictimDelay == 0U) {
                const uint32_t victim = mPendingBounceVictimActor;
                mPendingBounceVictimActor = 0U;
                if ((victim == mP1 || victim == mP2) && !IsActorDeadOrMissed(m, victim) && InPlay(m)) {
                    if (const uint32_t pc =
                            CallPlayerSe(r, m, victim, "SePvDamageS", kTickAfterDelayedSquishSe);
                        pc != 0U) {
                        return pc;
                    }
                }
            }
        }
        return ContinueP2PitCheck(r, m);
    }

    template <typename Memory>
    bool IsActorFallingTooFastForBubble(Memory& m, uint32_t actor) const noexcept {
        sc::Vec3 vel{};
        if (ReadPlayerVelocity(m, actor, &vel)) {
            return vel.y < mConfig.ManualBubbleMaxFallSpeed;
        }
        const uint32_t t = TransAddr(m, actor);
        if (t == 0U) {
            return false;
        }
        const sc::Vec3 pos = ReadVec(m, t);
        if (actor == mP2 && mHaveLastPos) {
            return (pos.y - mLastPos.y) < mConfig.ManualBubbleMaxFallSpeed;
        }
        if (actor == mP1 && mP1HaveLastPos) {
            return (pos.y - mP1LastPos.y) < mConfig.ManualBubbleMaxFallSpeed;
        }
        return false;
    }

    template <typename Memory>
    uint32_t ContinueP2PitCheck(uint32_t* r, Memory& m) noexcept {
        const uint32_t p2t = TransAddr(m, mP2);
        if (p2t == 0U) {
            return FinishTick(r, m);
        }
        const sc::Vec3 pos = ReadVec(m, p2t);
        mLastPos = pos;
        mHaveLastPos = true;
        if (!InActiveCoursePlayNerve(m)) {
            return CheckP1Pit(r, m);
        }
        if (mReviveGraceSteps > 0U) {
            --mReviveGraceSteps;
            return CheckP1Pit(r, m);
        }
        // Authentic 3D World pit death: test actual position inside DeathArea (no free look-ahead).
        if (!WriteVec(m, mTick.Scratch(), pos)) {
            return HideIfWanted(r, m);
        }
        const uint32_t a[] = {mTick.Scratch()};
        return Call(mTick, r, mBuild->DeathAreaTestPc, kTickAfterArea, a);
    }

    template <typename Memory>
    uint32_t CheckP1Pit(uint32_t* r, Memory& m) noexcept {
        const uint32_t p1t = TransAddr(m, mP1);
        if (p1t == 0U || mP1Bubbled || mP2State != P2State::Active || mWantBubble || !Live() ||
            mSitsOut || !InPlay(m) || IsActorDeadOrMissed(m, mP2)) {
            return CheckP2Dead(r, m);
        }
        const sc::Vec3 pos = ReadVec(m, p1t);
        mP1LastPos = pos;
        mP1HaveLastPos = true;
        if (mP1ReviveGraceSteps > 0U) {
            --mP1ReviveGraceSteps;
            return CheckP2Dead(r, m);
        }
        // Test actual P1 position inside DeathArea (no free look-ahead above pits).
        if (!WriteVec(m, mTick.Scratch(), pos)) {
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

    static constexpr bool IsAlignedPtr(uint32_t addr) noexcept {
        return addr != 0U && (addr & 3U) == 0U;
    }

    template <typename Memory>
    bool ResolveVoiceSlots(Memory& m, uint32_t* fnAddr, uint32_t* tbl1Addr,
                           uint32_t* tbl2Addr) const noexcept {
        if (!IsAlignedPtr(mSeSystem) || mBuild == nullptr || mBuild->MarioVoiceFn == 0U ||
            mBuild->LuigiVoiceFn == 0U || mBuild->MarioVoiceTbl == 0U || mBuild->LuigiVoiceTbl == 0U) {
            return false;
        }
        uint32_t sub4 = 0U;
        uint32_t sub40 = 0U;
        uint32_t sub20 = 0U;
        if (!Read(m, mSeSystem + kSeSystemSub4, &sub4) || !IsAlignedPtr(sub4) ||
            !Read(m, mSeSystem + kSeSystemSub40, &sub40) || !IsAlignedPtr(sub40) ||
            !Read(m, mSeSystem + kSeSystemSub20, &sub20) || !IsAlignedPtr(sub20)) {
            return false;
        }
        const uint32_t fAddr = sub4 + kSeSub4VoiceFn;
        const uint32_t t1Addr = sub40 + kSeSub40VoiceTbl;
        const uint32_t t2Addr = sub20 + kSeSub20VoiceTbl;
        uint32_t curFn = 0U;
        uint32_t curTbl1 = 0U;
        uint32_t curTbl2 = 0U;
        if (!Read(m, fAddr, &curFn) || !Read(m, t1Addr, &curTbl1) || !Read(m, t2Addr, &curTbl2)) {
            return false;
        }
        const bool fnOk = curFn == mBuild->MarioVoiceFn || curFn == mBuild->LuigiVoiceFn;
        const bool tbl1Ok = curTbl1 == mBuild->MarioVoiceTbl || curTbl1 == mBuild->LuigiVoiceTbl;
        const bool tbl2Ok = curTbl2 == mBuild->MarioVoiceTbl || curTbl2 == mBuild->LuigiVoiceTbl;
        if (!fnOk || !tbl1Ok || !tbl2Ok) {
            return false;
        }
        *fnAddr = fAddr;
        *tbl1Addr = t1Addr;
        *tbl2Addr = t2Addr;
        return true;
    }

    template <typename Memory>
    void BeginBounceCharFlag(Memory& m, uint32_t actor) noexcept {
        if (mP1Luigi == mP2Luigi || mBounceFlagActive) {
            return;
        }
        const bool wantLuigi = (actor == mP2) ? mP2Luigi : mP1Luigi;
        mBounceSaveFlagSwapped = false;
        if (mSaveFile != 0U && wantLuigi != mP1Luigi) {
            uint32_t cur = 0U;
            if (Read(m, mSaveFile + kSaveLuigiFlag, &cur)) {
                mBounceFlagSaved = cur;
                if (m.Write32(mSaveFile + kSaveLuigiFlag, (cur & ~0xFFU) | (wantLuigi ? 1U : 0U))) {
                    mBounceSaveFlagSwapped = true;
                }
            }
        }
        mBounceFlagActive = mBounceSaveFlagSwapped;
    }

    template <typename Memory>
    void EndBounceCharFlag(Memory& m) noexcept {
        if (!mBounceFlagActive) {
            return;
        }
        if (mBounceSaveFlagSwapped && mSaveFile != 0U) {
            (void)m.Write32(mSaveFile + kSaveLuigiFlag, mBounceFlagSaved);
            mBounceSaveFlagSwapped = false;
        }
        mBounceFlagActive = false;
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
            if (const uint32_t pc = CallPlayerSe(r, m, mBounceBottom, "SePvDamageS", kTickAfterSquishSe);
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
    uint32_t ReadActorFigure(Memory& m, uint32_t actor) const noexcept {
        if (actor == 0U) {
            return 0xFFFFFFFFU;
        }
        if (const uint32_t holder = Word(m, actor + kPlayerStateHolder); holder != 0U) {
            if (const uint32_t figDir = Word(m, holder + kStateHolderFigureDirector); figDir != 0U) {
                const uint32_t fig = Word(m, figDir);
                if (fig <= 6U) {
                    return fig;
                }
            }
        }
        if (const uint32_t mh = Word(m, actor + kPlayerModelHolder); mh != 0U) {
            const uint32_t idx = Word(m, mh + kModelHolderActiveIndex);
            if (idx <= 6U) {
                return idx;
            }
        }
        return 0xFFFFFFFFU;
    }

    template <typename Memory>
    bool BuildSaveFigureSwap(Memory& m, uint32_t actor, sc::WordSwap* outSwap) const noexcept {
        if (mSaveFile == 0U || outSwap == nullptr) {
            return false;
        }
        const uint32_t fig = ReadActorFigure(m, actor);
        if (fig > 6U) {
            return false;
        }
        const uint32_t figAddr = mSaveFile + (kSaveFigure & ~3U);
        const uint32_t figShift = 8U * (kSaveFigure & 3U);
        uint32_t curWord = 0U;
        if (!Read(m, figAddr, &curWord)) {
            return false;
        }
        if (((curWord >> figShift) & 0xFFU) == fig) {
            return false;
        }
        outSwap->Addr = figAddr;
        outSwap->Value = (curWord & ~(0xFFU << figShift)) | (fig << figShift);
        return true;
    }

    template <typename Memory>
    uint32_t ScopeLeafPlayerAudio(uint32_t* r, Memory& m, uint32_t actor,
                                  uint32_t targetPc) noexcept {
        if (actor == 0U) {
            return targetPc;
        }
        std::array<sc::WordSwap, 2> swaps{};
        std::size_t swapCount = 0U;
        if (const uint32_t app = App(m); app != 0U && Word(m, app + kAppPlayerActor) != actor) {
            swaps[swapCount++] = {app + kAppPlayerActor, actor};
        }
        sc::WordSwap figSwap{};
        if (BuildSaveFigureSwap(m, actor, &figSwap)) {
            swaps[swapCount++] = figSwap;
        }
        if (swapCount == 0U) {
            return targetPc;
        }
        if (mScope.Enter(m, actor, std::span<const sc::WordSwap>(swaps.data(), swapCount), r[14])) {
            SyncHapticMask();
            ++(actor == mP1 ? mStats.P1ScopesEntered : mStats.ScopesEntered);
            r[14] = Pc(kScopePost);
        } else {
            ++mStats.ScopeFaults;
        }
        return targetPc;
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
        // and gives the bottom brother an authentic SePvDamageS voice line + harmless SquatLand squish.
        if (mBounceCooldownSteps == 0U && mReviveGraceSteps == 0U && dxz <= mConfig.PlayerBounceRadiusXZ) {
            auto tryHeadBounce = [&](uint32_t top, uint32_t bottom, sc::Vec3 topPos, sc::Vec3 botPos,
                                     float topVy, float botVy, float topPrevY,
                                     bool botVelValid, sc::Vec3 botVel) noexcept -> bool {
                const float botH = IsActorMini(m, bottom) ? 64.0F : 92.0F;
                const float dy = topPos.y - botPos.y;
                if (dy < botH * 0.45F || dy > botH - 2.0F) {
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
                const float minClearY = botPos.y + botH * 0.72F;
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
                EmitEvent(CoopEvent::PlayerBounce, 3U);
                mBounceTop = top;
                mBounceBottom = bottom;
                mBounceBottomGrounded = botGrounded;
                return true;
            };
            if (tryHeadBounce(mP1, mP2, p1, p2, vy1, vy2, prevP1Y, v2Valid, v2) ||
                tryHeadBounce(mP2, mP1, p2, p1, vy2, vy1, prevP2Y, v1Valid, v1)) {
                // Delay victim's SePvDamageS by 4 steps (~133ms) so the bouncer's TrampleJump
                // voice does not immediately cut off the jumped-on brother's voice on SM3DL's
                // single SePv channel; play the visual SquatLand squish immediately.
                mPendingBounceVictimActor = mBounceBottom;
                mPendingBounceVictimDelay = 4U;
                return BounceStepSquishAnim(r, m);
            }
        }

        // 2. Side-by-side solid bump / push-out: give a gentle positional-only shove
        //    to a standing partner (ZERO horizontal velocity added so they never ice-skate/slide)
        //    while resisting the moving player cleanly like Super Mario 3D World.
        const float minH = std::min(IsActorMini(m, mP1) ? 64.0F : 92.0F,
                                    IsActorMini(m, mP2) ? 64.0F : 92.0F);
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
            constexpr float kStationarySpeed = 1.5F;
            const float spd1 = v1Valid ? std::hypot(v1.x, v1.z) : 0.0F;
            const float spd2 = v2Valid ? std::hypot(v2.x, v2.z) : 0.0F;
            const bool p1Still = v1Valid && spd1 < kStationarySpeed;
            const bool p2Still = v2Valid && spd2 < kStationarySpeed;
            const float shove = std::min((pen - 4.0F) * 0.28F, 2.4F);
            const float resistPush = std::min((pen - 4.0F) * 0.45F, mConfig.PlayerMaxPushPerStep);
            if (p1Still && !p2Still) {
                p1.x -= nx * shove;
                p1.z -= nz * shove;
                p2.x += nx * resistPush;
                p2.z += nz * resistPush;
                (void)SetPlayerPos(m, mP1, p1, false);
                (void)SetPlayerPos(m, mP2, p2, false);
                if (v1Valid && v2Valid) {
                    const float closing = (v1.x - v2.x) * nx + (v1.z - v2.z) * nz;
                    if (closing > 2.5F) {
                        const float imp = std::min(closing * 0.70F, 6.0F);
                        v2.x += nx * imp;
                        v2.z += nz * imp;
                        WritePlayerVelocity(m, mP2, v2);
                    }
                }
            } else if (!p1Still && p2Still) {
                p2.x += nx * shove;
                p2.z += nz * shove;
                p1.x -= nx * resistPush;
                p1.z -= nz * resistPush;
                (void)SetPlayerPos(m, mP1, p1, false);
                (void)SetPlayerPos(m, mP2, p2, false);
                if (v1Valid && v2Valid) {
                    const float closing = (v1.x - v2.x) * nx + (v1.z - v2.z) * nz;
                    if (closing > 2.5F) {
                        const float imp = std::min(closing * 0.70F, 6.0F);
                        v1.x -= nx * imp;
                        v1.z -= nz * imp;
                        WritePlayerVelocity(m, mP1, v1);
                    }
                }
            } else {
                const float halfPush =
                    std::min((pen - 4.0F) * 0.35F, std::min(mConfig.PlayerMaxPushPerStep, 6.0F));
                p1.x -= nx * halfPush;
                p1.z -= nz * halfPush;
                p2.x += nx * halfPush;
                p2.z += nz * halfPush;
                (void)SetPlayerPos(m, mP1, p1, false);
                (void)SetPlayerPos(m, mP2, p2, false);
                if (v1Valid && v2Valid) {
                    const float closing = (v1.x - v2.x) * nx + (v1.z - v2.z) * nz;
                    if (closing > 2.5F) {
                        const float imp = std::min(closing * 0.45F, 4.5F);
                        v1.x -= nx * imp;
                        v1.z -= nz * imp;
                        v2.x += nx * imp;
                        v2.z += nz * imp;
                        WritePlayerVelocity(m, mP1, v1);
                        WritePlayerVelocity(m, mP2, v2);
                    }
                }
            }
            ++mStats.PlayerBumps;
        }
        return 0U;
    }

    template <typename Memory>
    bool SetPlayerPos(Memory& m, uint32_t actor, sc::Vec3 pos, bool zeroVelocity) noexcept {
        bool ok = false;
        if (const uint32_t pose = Word(m, actor + kActorPoseKeeper); pose != 0U) {
            ok = WriteVec(m, pose + kPoseTrans, pos);
            if (zeroVelocity) {
                (void)WriteVec(m, pose + kPoseVelocity, sc::Vec3{0.0F, 0.0F, 0.0F});
            }
        }
        // SM3DL PlayerActor::movement copies PlayerProperty->mTrans
        // (**((actor)+0x74) + 0x00) back into mPoseKeeper->mTrans every frame,
        // and PoseKeeper->mVelocity (+0x28) drives collider sweep steps, so BOTH
        // must be updated and zeroed when spawning, popping, or warping a player.
        if (const uint32_t holder = Word(m, actor + kPlayerStateHolder); holder != 0U) {
            if (const uint32_t prop = Word(m, holder); prop != 0U) {
                if (WriteVec(m, prop, pos)) {
                    ok = true;
                }
                if (zeroVelocity) {
                    (void)WriteVec(m, prop + kPropVelocity, sc::Vec3{0.0F, 0.0F, 0.0F});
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
    bool PlaceActorNextTo(Memory& m, uint32_t movingActor, uint32_t anchorActor,
                          bool useWarpSideOffset = false) noexcept {
        const uint32_t anchorT = TransAddr(m, anchorActor);
        if (anchorT == 0U || movingActor == 0U) {
            return false;
        }
        const sc::Vec3 anchorLivePos = ReadVec(m, anchorT);
        sc::Vec3 oldMoving{};
        bool haveOldMoving = false;
        if (movingActor == mP1) {
            if (const uint32_t movingT = TransAddr(m, movingActor); movingT != 0U) {
                oldMoving = ReadVec(m, movingT);
                haveOldMoving = true;
            }
        }
        const bool anchorGrounded = IsActorGrounded(m, anchorActor);
        const bool haveSafeGround =
            (anchorActor == mP1) ? mP1SafeGroundValid : mP2SafeGroundValid;
        const sc::Vec3 safeGround =
            (anchorActor == mP1) ? mP1SafeGroundPos : mP2SafeGroundPos;
        sc::Vec3 at = (!useWarpSideOffset && !anchorGrounded && haveSafeGround) ? safeGround : anchorLivePos;
        if (mConfig.ReviveOffsetX != 0.0F) {
            at.x += mConfig.ReviveOffsetX;
        } else if (useWarpSideOffset && mConfig.WarpSideOffset > 0.0F) {
            float sx = 1.0F;
            float sz = 0.0F;
            if (mCamValid) {
                const sc::Vec3 right = sc::Cross(mLastCamUp, mLastCamEye - mLastCamTarget);
                const float rl = std::hypot(right.x, right.z);
                if (rl > 1e-3F) {
                    sx = right.x / rl;
                    sz = right.z / rl;
                }
            }
            at.x += sx * mConfig.WarpSideOffset;
            at.z += sz * mConfig.WarpSideOffset;
        } else if (mConfig.ReviveSideOffset > 0.0F) {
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
        const float centerOff = ActorTorsoOffset(m, movingActor);
        mPopBurstPos = at;
        mPopBurstPos.y += centerOff;
        mReviveTargetPos = at;
        mReviveTargetValid = true;
        const bool ok = SetPlayerPos(m, movingActor, at, true);
        if (movingActor == mP1) {
            mP1TrackValid = false;  // the engine's move, not a trip of Player 1's own
        } else if (movingActor == mP2) {
            mP2TrackValid = false;  // the engine's move, not a trip of Player 2's own
        }
        if (ok && movingActor == mP1) {
            if (mGlobalPlayerSwappedToP2) {
                mCamera.ShiftAnchor(at - anchorLivePos);
            } else if (haveOldMoving) {
                mCamera.ShiftAnchor(at - oldMoving);
            }
        }
        return ok;
    }

    template <typename Memory>
    void FinishWarpBringAlong(Memory& m) noexcept {
        if (mActiveWarpObj != 0U && mActiveWarpTouchTimerOff != 0U) {
            (void)m.Write32(mActiveWarpObj + mActiveWarpTouchTimerOff, 0U);
        }
        mWarpCooldownSteps = mConfig.WarpCooldownSteps;
        const bool stillBound =
            IsActorBound(m, mP1) || IsActorBound(m, mP2) ||
            (mActiveWarpObj != 0U && mActiveWarpBinderOff != 0U &&
             Word(m, mActiveWarpObj + mActiveWarpBinderOff) != 0U);
        if (!stillBound) {
            mActiveWarpObj = 0U;
            mActiveWarpBinderOff = 0U;
            mActiveWarpTouchTimerOff = 0U;
        }
        SyncGlobalPlayer(m);
    }

    template <typename Memory>
    void RelocateBubbledPartner(Memory& m, uint32_t bubbledActor, sc::Vec3 leaderPos) noexcept {
        if (mActiveWarpObj != 0U && mActiveWarpTouchTimerOff != 0U) {
            (void)m.Write32(mActiveWarpObj + mActiveWarpTouchTimerOff, 0U);
        }
        mWarpCooldownSteps = mConfig.WarpCooldownSteps;
        if (mPitRespawnPending || (bubbledActor == mP2 && mSitsOut)) {
            return;
        }
        const float torsoOff = ActorTorsoOffset(m, bubbledActor);
        mBubblePos = leaderPos;
        mBubblePos.y += torsoOff;
        mBubblePosValid = true;
        mBubbleRenderPos = mBubblePos;
        mBubbleRenderPosValid = true;
        mBubbleAnchorP1Y = leaderPos.y;
        if (!mModelHidden) {
            SyncActiveModelPos(m, bubbledActor, leaderPos);
        }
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
        mPitDeathActor = 0U;
        mPitDeathCanRespawn = false;
        mWipeoutWakeP1 = false;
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
                    SyncHapticMask();
                }
                if (!mTick.Active()) {
                    PruneSceneCategoryIfNeeded(m);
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
                const uint32_t holder = mV3.Returned(r);
                if (holder == 0U) {
                    return 0U;
                }
                const uint32_t a[] = {holder};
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
                // character, register its category on SceneHeap (+0x10, with SceneHeapResource
                // fallback) so every Luigi/Mario model and silhouette loads legally on all
                // courses (including large stages like W4-4 FlashTeresaStage and Mystery Box),
                // then remove the category and clear FileLoader's archive cache in V8 before
                // SceneHeap is destroyed on death/respawn or stage exit.
                const uint32_t sceneObjHeap = SceneObjectHeap(m);
                const uint32_t sceneHeap = SceneResourceHeap(m);
                const uint8_t catTag = mV3Luigi ? 1U : 2U;
                const uint32_t catStr = CategoryNameStr(catTag);
                if (mP2CategoryAdded == 0U && mV3Luigi != p1IsLuigi &&
                    mBuild->AddResourceCategoryPc != 0U &&
                    mBuild->RemoveResourceCategoryPc != 0U &&
                    mBuild->SafeStringVtable != 0U && catStr != 0U && sceneHeap != 0U) {
                    const uint32_t s = mV3.Scratch();
                    if (m.Write32(s, mBuild->SafeStringVtable) && m.Write32(s + 4U, catStr)) {
                        mP2CategoryAdded = catTag;
                        mP2CategoryHeap = sceneHeap;
                        mP2CategoryOnSceneHeap = (sceneObjHeap != 0U && sceneHeap == sceneObjHeap);
                        const uint32_t a[] = {s, 24U, sceneHeap};
                        return Call(mV3, r, mBuild->AddResourceCategoryPc, kV3AfterCategory, a);
                    }
                }
                return StartV3VoicePreload(r);
            }
            case kV3AfterCategory: {
                (void)mV3.Returned(r);
                return StartV3VoicePreload(r);
            }
            case kV3AfterSeSystem: {
                const uint32_t sys = mV3.Returned(r);
                mV3SeSystem = IsAlignedPtr(sys) ? sys : 0U;
                if (mV3SeSystem != 0U && mBuild->LoadSoundGroupPc != 0U) {
                    const uint32_t a[] = {mV3Luigi ? kSoundGroupLuigi : kSoundGroupMario};
                    return Call(mV3, r, mBuild->LoadSoundGroupPc, kV3AfterSoundGroup, a);
                }
                const uint32_t a[] = {mV3.Scratch()};
                return Call(mV3, r, mBuild->BuildPlayerInitBlockPc, kV3AfterBlock, a);
            }
            case kV3AfterSoundGroup: {
                (void)mV3.Returned(r);
                if (mBuild->LoadSoundGroupPc != 0U) {
                    const uint32_t a[] = {mV3Luigi ? kSoundGroupLuigi2 : kSoundGroupMario2};
                    return Call(mV3, r, mBuild->LoadSoundGroupPc, kV3AfterSoundGroup2, a);
                }
                const uint32_t a[] = {mV3.Scratch()};
                return Call(mV3, r, mBuild->BuildPlayerInitBlockPc, kV3AfterBlock, a);
            }
            case kV3AfterSoundGroup2: {
                (void)mV3.Returned(r);
                if (mBuild->LoadSoundGroupPc != 0U) {
                    const uint32_t a[] = {mV3Luigi ? kSoundGroupLuigi3 : kSoundGroupMario3};
                    return Call(mV3, r, mBuild->LoadSoundGroupPc, kV3AfterSoundGroup3, a);
                }
                const uint32_t a[] = {mV3.Scratch()};
                return Call(mV3, r, mBuild->BuildPlayerInitBlockPc, kV3AfterBlock, a);
            }
            case kV3AfterSoundGroup3: {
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
                mSeSystem = mV3SeSystem;
                mNeedsInitialOffset = true;
                mCourseIntroHudSteps = mConfig.CourseIntroHudDelaySteps;
                ++mStats.ShadowCreated;
                ++mStats.Spawned;
                mMirrorOk = true;  // made with kP2AllocSize
                EmitEvent(CoopEvent::Spawned, 2U);
                if (!Live()) {
                    // P2 has not joined yet: hide P2 immediately before frame 1 renders
                    // so no unjoined ghost overlaps P1 during the course intro.
                    if (const uint32_t deadFn = Virtual(m, mV3P2, kActorMakeDeadSlot);
                        deadFn != 0U) {
                        const uint32_t a[] = {mV3P2};
                        return Call(mV3, r, deadFn, kV3AfterHide, a);
                    }
                    return CompleteV3Hide(r, m);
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

    uint32_t StartV3VoicePreload(uint32_t* r) noexcept {
        mV3SeSystem = 0U;
        if (mV3Luigi != mV3P1Luigi && mBuild->GetSeSystemPc != 0U) {
            return Call0(mV3, r, mBuild->GetSeSystemPc, kV3AfterSeSystem);
        }
        const uint32_t a[] = {mV3.Scratch()};
        return Call(mV3, r, mBuild->BuildPlayerInitBlockPc, kV3AfterBlock, a);
    }

    template <typename Memory>
    uint32_t CompleteV3Hide(uint32_t* r, Memory& m) noexcept {
        mP2State = P2State::Hidden;
        mModelHidden = true;
        mShadowCleared = true;
        mBubbleReason = BubbleReason::Waiting;
        mNeedsInitialOffset = false;
        mHiddenFrames = 0U;
        ++mStats.Hidden;
        mMirrorDirty = true;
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
        if (IsP2Block(m, self)) {
            // Check P2 mirror BEFORE current == self, because when P1 is bubbled
            // [App + kAppPlayerActor] holds mP2 so stage triggers see active P2.
            if (PersistBlock mirror;
                mConfig.GuestMirror && ReadMirror(m, self, &mirror) && mirror.P2 == self &&
                ((current != 0U && mirror.P1 == current) ||
                 (current == self && (mirror.P1Flags & 1U) != 0U && mirror.P1 != 0U)) &&
                BlockFitsGuest(m, mirror)) {
                AdoptBlock(mirror);
                mGlobalPlayerSwappedToP2 = (current == self);
                mMirrorOk = true;
                mRelearn = false;
                ++mStats.Relearnt;
                ++mStats.MirrorRestored;
                return;
            }
            const uint32_t p1Cand = (current != 0U && current != self) ? current : mRelearnNonP2;
            if (p1Cand == 0U) {
                return;
            }
            mP1 = p1Cand;
        } else {
            if (Word(m, self) == PlayerVt()) {
                mRelearnNonP2 = self;
            }
            if (current != 0U && self == current) {
                if (!mEnabled && ++mLookSeen >= kLookFrames) {
                    mRelearn = false;
                }
            }
            return;
        }
        mBasis = Word(m, mP1 + kPlayerCameraBasis);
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
            SyncHapticMask();
            if (mScope.Depth() == 0U) {
                SyncGlobalPlayer(m);
            }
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
                    SyncHapticMask();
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
    uint32_t ScopeP2(uint32_t* r, Memory& m, uint32_t original, bool swapSaveCharacter = true,
                     bool swapSaveFigure = false) noexcept {
        const uint32_t arr = PadArray(m);
        const uint32_t app = App(m);
        const uint32_t holder = Word(m, mBuild->PlayerConstHolderPtr);
        if (arr == 0U || app == 0U || holder == 0U) {
            return original;
        }
        if (mScope.Depth() == 0U) {
            mP1World = {Word(m, arr), mP1 != 0U ? mP1 : Word(m, app + kAppPlayerActor),
                        Word(m, holder + kConstHolderActive)};
        }
        const World p2World{mShadow, mP2, mP2Luigi ? mBuild->LuigiConst : mBuild->MarioConst};
        return EnterScope(r, m, mP2, p2World, original, false, swapSaveCharacter, swapSaveFigure);
    }

    struct World {
        uint32_t Pad = 0U;
        uint32_t Player = 0U;
        uint32_t Const = 0U;
    };

    template <typename Memory>
    uint32_t OnClimbMove(uint32_t index, uint32_t* r, Memory& m) noexcept {
        const uint32_t original =
            index == kClimbPole         ? mBuild->PoleMove.Original
            : index == kClimbRope       ? mBuild->RopeMove.Original
            : index == kClimbTreeA      ? mBuild->TreeAMove.Original
            : index == kClimbTreeAChild ? mBuild->TreeAChildUpdate.Original
                                        : mBuild->TreeACalcAnim.Original;
        const uint32_t self = r[0];
        if (mP2 == 0U || mShadow == 0U || mP2State != P2State::Active || self == 0U ||
            mScope.TopId() == mP2) {
            return original;
        }
        const uint32_t p2Binder = Word(m, mP2 + kPlayerBinder);
        if (p2Binder == 0U) {
            return original;
        }
        uint32_t objBinder = 0U;
        if (index == kClimbPole) {
            objBinder = Word(m, self + kPoleBinder);
        } else if (index == kClimbRope) {
            objBinder = Word(m, self + kRopeBinder);
        } else if (index == kClimbTreeAChild) {
            objBinder = Word(m, self + kTreeAChildBinder);
        } else {
            const uint32_t sub = Word(m, self + kTreeAChild);
            objBinder = sub != 0U ? Word(m, sub + kTreeAChildBinder) : 0U;
        }
        if (objBinder != 0U) {
            if (objBinder == p2Binder) {
                MarkNonWarpBind(mP2, self);
                return ScopeP2(r, m, original);
            }
            if (mP1 != 0U && objBinder == Word(m, mP1 + kPlayerBinder)) {
                MarkNonWarpBind(mP1, self);
            }
        }
        return original;
    }

    template <typename Memory>
    uint32_t OnClimbReceiveMsg(uint32_t index, uint32_t* r, Memory& m) noexcept {
        const uint32_t original =
            index == kClimbRopeRecv  ? mBuild->RopeReceiveMsg.Original
            : index == kClimbPoleRecv ? mBuild->PoleReceiveMsg.Original
                                      : mBuild->TreeAReceiveMsg.Original;
        const uint32_t self = r[0];
        const uint32_t msgId = r[1];
        if (mP1 == 0U || mP2 == 0U || self == 0U) {
            return original;
        }
        const uint32_t sender = SenderActorFromMsg(m, r[2]);
        if (sender == 0U) {
            return original;
        }
        uint32_t curBinder = 0U;
        if (index == kClimbRopeRecv) {
            curBinder = Word(m, self + kRopeBinder);
        } else if (index == kClimbPoleRecv) {
            curBinder = Word(m, self + kPoleBinder);
        } else {
            const uint32_t sub = Word(m, self + kTreeAChild);
            curBinder = sub != 0U ? Word(m, sub + kTreeAChildBinder) : 0U;
        }
        const uint32_t senderBinder = Word(m, sender + kPlayerBinder);
        if (msgId == kGrabAskMessageId || msgId == kGrabMessageId) {
            if (curBinder != 0U && curBinder != senderBinder) {
                r[0] = 0U;
                return r[14];
            }
            if (msgId == kGrabMessageId) {
                MarkNonWarpBind(sender, self);
            }
        }
        if (sender == mP2 && mShadow != 0U && mP2State == P2State::Active && mScope.TopId() != mP2) {
            return ScopeP2(r, m, original);
        }
        if (sender == mP1 && mScope.TopId() == mP2 && mP1World.Pad != 0U) {
            return EnterScope(r, m, mP1, mP1World, original, true);
        }
        return original;
    }

    template <typename Memory>
    uint32_t OnTelescope(uint32_t index, uint32_t* r, Memory& m) noexcept {
        const uint32_t original = index == kTelescopeMove ? mBuild->TelescopeMove.Original
                                                          : mBuild->TelescopeCalcAnim.Original;
        const uint32_t self = r[0];
        if (mP2 == 0U || mShadow == 0U || self == 0U) {
            return original;
        }
        const uint32_t binder = Word(m, self + kTelescopeBinder);
        if (binder != 0U) {
            const uint32_t p2Binder = Word(m, mP2 + kPlayerBinder);
            mActiveTelescope = self;
            if (p2Binder != 0U && binder == p2Binder) {
                MarkNonWarpBind(mP2, self);
                StarboardCtr::SetCoopMotionOwnerPort(1U);
                if (mP2State == P2State::Active && mScope.TopId() != mP2) {
                    return ScopeP2(r, m, original);
                }
            } else {
                MarkNonWarpBind(mP1, self);
                StarboardCtr::SetCoopMotionOwnerPort(0U);
            }
        } else if (mActiveTelescope == self) {
            mActiveTelescope = 0U;
            StarboardCtr::SetCoopMotionOwnerPort(0U);
        }
        return original;
    }

    template <typename Memory>
    uint32_t OnTelescopeReceiveMsg(uint32_t* r, Memory& m) noexcept {
        const uint32_t original = mBuild->TelescopeReceiveMsg.Original;
        const uint32_t self = r[0];
        const uint32_t msgId = r[1];
        if (mP1 == 0U || mP2 == 0U || self == 0U) {
            return original;
        }
        const uint32_t sender = SenderActorFromMsg(m, r[2]);
        if (sender == 0U) {
            return original;
        }
        const uint32_t curBinder = Word(m, self + kTelescopeBinder);
        const uint32_t senderBinder = Word(m, sender + kPlayerBinder);
        if (msgId == kGrabAskMessageId || msgId == kGrabMessageId) {
            if (curBinder != 0U && curBinder != senderBinder) {
                r[0] = 0U;
                return r[14];
            }
            if (msgId == kGrabMessageId) {
                MarkNonWarpBind(sender, self);
                mActiveTelescope = self;
                StarboardCtr::SetCoopMotionOwnerPort(sender == mP2 ? 1U : 0U);
            }
        }
        if (sender == mP2 && mShadow != 0U && mP2State == P2State::Active && mScope.TopId() != mP2) {
            return ScopeP2(r, m, original);
        }
        if (sender == mP1 && mScope.TopId() == mP2 && mP1World.Pad != 0U) {
            return EnterScope(r, m, mP1, mP1World, original, true);
        }
        return original;
    }

    [[nodiscard]] uint32_t FindTrampolineOwner(uint32_t obj) const noexcept {
        for (const auto& e : mTrampolineOwners) {
            if (e.Obj == obj && e.Ttl > 0U) {
                return e.Owner;
            }
        }
        return 0U;
    }

    void SetTrampolineOwner(uint32_t obj, uint32_t owner, uint8_t ttl) noexcept {
        if (obj == 0U || owner == 0U) {
            return;
        }
        std::size_t freeSlot = mTrampolineOwners.size();
        for (std::size_t i = 0U; i < mTrampolineOwners.size(); ++i) {
            if (mTrampolineOwners[i].Obj == obj) {
                if (mTrampolineOwners[i].Ttl == 0U && ttl > 0U) {
                    ++mActiveTrampolineOwnerCount;
                }
                mTrampolineOwners[i].Owner = owner;
                mTrampolineOwners[i].Ttl = ttl;
                return;
            }
            if (freeSlot == mTrampolineOwners.size() && mTrampolineOwners[i].Ttl == 0U) {
                freeSlot = i;
            }
        }
        const std::size_t slot = freeSlot < mTrampolineOwners.size() ? freeSlot : 0U;
        if (mTrampolineOwners[slot].Ttl == 0U && ttl > 0U) {
            ++mActiveTrampolineOwnerCount;
        }
        mTrampolineOwners[slot] = {obj, owner, ttl};
    }

    template <typename Memory>
    [[nodiscard]] bool IsActorDeadFlag(Memory& m, uint32_t actor) const noexcept {
        if (actor == 0U) {
            return true;
        }
        uint32_t flagWord = 0U;
        if (!Read(m, actor + (kActorDeadFlag & ~3U), &flagWord)) {
            return false;
        }
        return ((flagWord >> (8U * (kActorDeadFlag & 3U))) & 0xFFU) != 0U;
    }

    template <typename Memory>
    [[nodiscard]] bool BothPlayersAliveAndUnbubbled(Memory& m) const noexcept {
        if (!mEnabled || mP1 == 0U || mP2 == 0U || mP2State != P2State::Active) {
            return false;
        }
        if (mP1Bubbled || mWantP1Bubble || mP1Died || mWantBubble || mDied) {
            return false;
        }
        return !IsActorDeadFlag(m, mP1) && !IsActorDeadFlag(m, mP2);
    }

    template <typename Memory>
    uint32_t OnTriggeredPlatformMove(uint32_t index, uint32_t* r, Memory& m) noexcept {
        const uint32_t original =
            index == kRailMoveMove ? mBuild->RailMoveMove.Original : mBuild->KeyMoveMove.Original;
        const uint32_t standByNerve =
            index == kRailMoveMove ? mBuild->RailMoveNrvStandBy : mBuild->KeyMoveNrvStandBy;
        const uint32_t self = r[0];
        if (self == 0U || standByNerve == 0U ||
            (mTriggeredPlatformWaitingCount == 0U && !BothPlayersAliveAndUnbubbled(m))) {
            return original;
        }
        const uint32_t keeper = Word(m, self + kActorNerveKeeper);
        if (keeper == 0U) {
            return original;
        }
        const uint32_t curNerve = Word(m, keeper + kKeeperNerve);
        const uint32_t nextNerve = Word(m, keeper + kKeeperNextNerve);
        const uint32_t transAddr = TransAddr(m, self);
        if (transAddr == 0U) {
            return original;
        }
        const sc::Vec3 platPos = ReadVec(m, transAddr);

        // Find existing tracked entry for this platform.
        TriggeredPlatformEntry* entry = nullptr;
        for (auto& e : mTriggeredPlatforms) {
            if (e.Actor == self) {
                entry = &e;
                break;
            }
        }

        const bool inStandBy = (curNerve == standByNerve);
        const bool leavingStandBy =
            (nextNerve != 0U && nextNerve != standByNerve) || (!inStandBy);

        if (inStandBy && !leavingStandBy) {
            if (entry == nullptr) {
                for (auto& e : mTriggeredPlatforms) {
                    if (e.Actor == 0U) {
                        e = {self, standByNerve, platPos, 0U, false};
                        break;
                    }
                }
                return original;
            }
            if (!entry->WaitingForBoth) {
                entry->InitialPos = platPos;
                return original;
            }
            // Held waiting for both players: release once both board or one leaves/bubbles.
            if (!BothPlayersAliveAndUnbubbled(m)) {
                const uint32_t targetNerve = entry->TriggeredNerve;
                if (targetNerve != 0U) {
                    (void)m.Write32(keeper + kKeeperNextNerve, targetNerve);
                }
                entry->WaitingForBoth = false;
                if (mTriggeredPlatformWaitingCount > 0U) {
                    --mTriggeredPlatformWaitingCount;
                }
                entry->Actor = 0U;
                return original;
            }
            const uint32_t p1Trans = TransAddr(m, mP1);
            const uint32_t p2Trans = TransAddr(m, mP2);
            if (p1Trans == 0U || p2Trans == 0U) {
                return original;
            }
            const sc::Vec3 p1Pos = ReadVec(m, p1Trans);
            const sc::Vec3 p2Pos = ReadVec(m, p2Trans);
            bool p1On = PlayerStandingOnTriggeredPlatform(p1Pos, entry->InitialPos);
            bool p2On = PlayerStandingOnTriggeredPlatform(p2Pos, entry->InitialPos);
            for (const auto& sib : mTriggeredPlatforms) {
                if (sib.Actor == 0U || sib.Actor == self ||
                    !TriggeredPlatformsAreSiblings(entry->InitialPos, sib.InitialPos)) {
                    continue;
                }
                p1On = p1On || PlayerStandingOnTriggeredPlatform(p1Pos, sib.InitialPos);
                p2On = p2On || PlayerStandingOnTriggeredPlatform(p2Pos, sib.InitialPos);
            }
            if (p1On && p2On) {
                const sc::Vec3 groupPos = entry->InitialPos;
                for (auto& sib : mTriggeredPlatforms) {
                    if (sib.Actor == 0U || !sib.WaitingForBoth ||
                        !TriggeredPlatformsAreSiblings(groupPos, sib.InitialPos)) {
                        continue;
                    }
                    const uint32_t sibKeeper = Word(m, sib.Actor + kActorNerveKeeper);
                    if (sibKeeper != 0U && sib.TriggeredNerve != 0U) {
                        (void)m.Write32(sibKeeper + kKeeperNextNerve, sib.TriggeredNerve);
                    }
                    sib.WaitingForBoth = false;
                    if (mTriggeredPlatformWaitingCount > 0U) {
                        --mTriggeredPlatformWaitingCount;
                    }
                    sib.Actor = 0U;
                }
            }
            return original;
        }

        // Platform is departing StandBy (or already moving).
        if (entry == nullptr) {
            return original;
        }
        if (!BothPlayersAliveAndUnbubbled(m)) {
            if (entry->WaitingForBoth && mTriggeredPlatformWaitingCount > 0U) {
                --mTriggeredPlatformWaitingCount;
            }
            entry->WaitingForBoth = false;
            entry->Actor = 0U;
            return original;
        }
        const uint32_t p1Trans = TransAddr(m, mP1);
        const uint32_t p2Trans = TransAddr(m, mP2);
        if (p1Trans == 0U || p2Trans == 0U) {
            if (entry->WaitingForBoth && mTriggeredPlatformWaitingCount > 0U) {
                --mTriggeredPlatformWaitingCount;
            }
            entry->WaitingForBoth = false;
            entry->Actor = 0U;
            return original;
        }
        const sc::Vec3 p1Pos = ReadVec(m, p1Trans);
        const sc::Vec3 p2Pos = ReadVec(m, p2Trans);
        bool p1On = PlayerStandingOnTriggeredPlatform(p1Pos, entry->InitialPos);
        bool p2On = PlayerStandingOnTriggeredPlatform(p2Pos, entry->InitialPos);
        for (const auto& sib : mTriggeredPlatforms) {
            if (sib.Actor == 0U || sib.Actor == self ||
                !TriggeredPlatformsAreSiblings(entry->InitialPos, sib.InitialPos)) {
                continue;
            }
            p1On = p1On || PlayerStandingOnTriggeredPlatform(p1Pos, sib.InitialPos);
            p2On = p2On || PlayerStandingOnTriggeredPlatform(p2Pos, sib.InitialPos);
        }
        if ((!p1On && !p2On && !entry->WaitingForBoth) || (p1On && p2On)) {
            // Distant trigger (neither player on platform) or both players already aboard.
            if (entry->WaitingForBoth && mTriggeredPlatformWaitingCount > 0U) {
                --mTriggeredPlatformWaitingCount;
            }
            entry->WaitingForBoth = false;
            entry->Actor = 0U;
            return original;
        }
        // Exactly one player stepped on: hold in StandBy until both are aboard or one bubbles.
        const uint32_t triggeredNerve =
            (nextNerve != 0U && nextNerve != standByNerve) ? nextNerve : curNerve;
        if (!entry->WaitingForBoth) {
            entry->WaitingForBoth = true;
            ++mTriggeredPlatformWaitingCount;
        }
        if (entry->TriggeredNerve == 0U && triggeredNerve != standByNerve) {
            entry->TriggeredNerve = triggeredNerve;
        }
        (void)m.Write32(keeper + kKeeperNerve, standByNerve);
        (void)m.Write32(keeper + kKeeperNextNerve, 0U);
        return original;
    }

    template <typename Memory>
    uint32_t OnFloorTriggeredPlatformReceiveMsg(uint32_t index, uint32_t* r, Memory& m) noexcept {
        const uint32_t original =
            index == kSwingLiftRecv ? mBuild->SwingLiftReceiveMsg.Original
                                    : mBuild->BoneCoasterReceiveMsg.Original;
        const uint32_t self = r[0];
        const uint32_t msgId = r[1];
        if (self == 0U || msgId != kMsgPlayerFloorTouch || !BothPlayersAliveAndUnbubbled(m)) {
            return original;
        }
        const uint32_t sender = SenderActorFromMsg(m, r[2]);
        if (sender != mP1 && sender != mP2) {
            return original;
        }
        FloorTriggeredPlatformEntry* entry = nullptr;
        FloorTriggeredPlatformEntry* empty = nullptr;
        for (auto& e : mFloorTriggeredPlatforms) {
            if (e.Actor == self) {
                entry = &e;
                break;
            }
            if (e.Actor == 0U && empty == nullptr) {
                empty = &e;
            }
        }
        if (entry == nullptr) {
            entry = empty != nullptr ? empty : &mFloorTriggeredPlatforms[0];
            *entry = {self, 0U, 0U};
        }
        const uint64_t nowTick = mStats.Ticks + 1U;
        if (sender == mP1) {
            entry->P1TouchTick = nowTick;
        } else {
            entry->P2TouchTick = nowTick;
        }
        const bool p1Recent = entry->P1TouchTick != 0U && (nowTick - entry->P1TouchTick) <= 2U;
        const bool p2Recent = entry->P2TouchTick != 0U && (nowTick - entry->P2TouchTick) <= 2U;
        if (p1Recent && p2Recent) {
            return original;
        }
        // Geometric fallback in case the second player is standing right on the platform.
        const uint32_t platTrans = TransAddr(m, self);
        const uint32_t otherTrans = TransAddr(m, sender == mP1 ? mP2 : mP1);
        if (platTrans != 0U && otherTrans != 0U &&
            PlayerStandingOnTriggeredPlatform(ReadVec(m, otherTrans), ReadVec(m, platTrans))) {
            return original;
        }
        r[0] = 0U;
        return r[14];
    }

    template <typename Memory>
    uint32_t OnTrampolineReceiveMsg(uint32_t* r, Memory& m) noexcept {
        const uint32_t original = mBuild->TrampolineReceiveMsg.Original;
        const uint32_t self = r[0];
        const uint32_t msgId = r[1];
        if (mP1 == 0U || mP2 == 0U || self == 0U) {
            return original;
        }
        const uint32_t sender = SenderActorFromMsg(m, r[2]);
        if (sender == 0U) {
            return original;
        }
        const uint32_t curBinder = Word(m, self + kTrampolineBinder);
        const uint32_t senderBinder = Word(m, sender + kPlayerBinder);
        if (msgId == kGrabAskMessageId || msgId == kGrabMessageId || msgId == kMsgPlayerFloorTouch) {
            // Single-binder mutex: never overwrite an active trampoline rider (prevents permanent
            // bind softlock where the overwritten player keeps mBindRecvSensor != 0 forever).
            if (curBinder != 0U && curBinder != senderBinder) {
                r[0] = 0U;
                return r[14];
            }
            if (msgId == kMsgPlayerFloorTouch) {
                const uint32_t existing = FindTrampolineOwner(self);
                if (existing != 0U && existing != sender) {
                    r[0] = 0U;
                    return r[14];
                }
                SetTrampolineOwner(self, sender, 6U);
            } else if (msgId == kGrabMessageId) {
                MarkNonWarpBind(sender, self);
                SetTrampolineOwner(self, sender, 12U);
            }
        }
        if (sender == mP2 && mShadow != 0U && mP2State == P2State::Active && mScope.TopId() != mP2) {
            return ScopeP2(r, m, original);
        }
        if (sender == mP1 && mScope.TopId() == mP2 && mP1World.Pad != 0U) {
            return EnterScope(r, m, mP1, mP1World, original, true);
        }
        return original;
    }

    template <typename Memory>
    uint32_t OnTrampolineMoveOrControl(uint32_t index, uint32_t* r, Memory& m) noexcept {
        const uint32_t original = index == kTrampolineMove ? mBuild->TrampolineMove.Original
                                                           : mBuild->TrampolineControl.Original;
        const uint32_t self = r[0];
        if (mP1 == 0U || mP2 == 0U || mShadow == 0U || self == 0U) {
            return original;
        }
        const uint32_t curBinder = Word(m, self + kTrampolineBinder);
        if (curBinder != 0U) {
            const uint32_t p2Binder = Word(m, mP2 + kPlayerBinder);
            if (p2Binder != 0U && curBinder == p2Binder && mP2State == P2State::Active) {
                MarkNonWarpBind(mP2, self);
                SetTrampolineOwner(self, mP2, 6U);
                if (mScope.TopId() != mP2) {
                    return ScopeP2(r, m, original);
                }
            } else if (curBinder == Word(m, mP1 + kPlayerBinder)) {
                MarkNonWarpBind(mP1, self);
                SetTrampolineOwner(self, mP1, 6U);
            }
            return original;
        }
        if (mActiveTrampolineOwnerCount > 0U && mP2State == P2State::Active &&
            mScope.TopId() != mP2 && Word(m, self + kTrampolineTouchTimer) != 0U &&
            FindTrampolineOwner(self) == mP2) {
            return ScopeP2(r, m, original);
        }
        return original;
    }

    template <typename Memory>
    uint32_t OnBlockNoteReceiveMsg(uint32_t* r, Memory& m) noexcept {
        const uint32_t original = mBuild->BlockNoteReceiveMsg.Original;
        const uint32_t self = r[0];
        const uint32_t msgId = r[1];
        if (mP1 == 0U || mP2 == 0U || self == 0U) {
            return original;
        }
        const uint32_t sender = SenderActorFromMsg(m, r[2]);
        if (sender == 0U) {
            return original;
        }
        const uint32_t child = Word(m, self + kBlockNoteChild);
        const uint32_t curBinder = child != 0U ? Word(m, child + kBlockNoteChildBinder) : 0U;
        const uint32_t senderBinder = Word(m, sender + kPlayerBinder);
        if (msgId == kGrabAskMessageId || msgId == kGrabMessageId) {
            if (curBinder != 0U && curBinder != senderBinder) {
                r[0] = 0U;
                return r[14];
            }
            if (msgId == kGrabMessageId) {
                MarkNonWarpBind(sender, self);
            }
        }
        if (sender == mP2 && mShadow != 0U && mP2State == P2State::Active && mScope.TopId() != mP2) {
            return ScopeP2(r, m, original);
        }
        if (sender == mP1 && mScope.TopId() == mP2 && mP1World.Pad != 0U) {
            return EnterScope(r, m, mP1, mP1World, original, true);
        }
        return original;
    }

    template <typename Memory>
    uint32_t OnBlockNoteMove(uint32_t* r, Memory& m) noexcept {
        const uint32_t original = mBuild->BlockNoteMove.Original;
        const uint32_t self = r[0];
        if (mP1 == 0U || mP2 == 0U || mShadow == 0U || self == 0U) {
            return original;
        }
        const uint32_t child = Word(m, self + kBlockNoteChild);
        const uint32_t curBinder = child != 0U ? Word(m, child + kBlockNoteChildBinder) : 0U;
        if (curBinder == 0U) {
            return original;
        }
        const uint32_t p2Binder = Word(m, mP2 + kPlayerBinder);
        if (p2Binder != 0U && curBinder == p2Binder && mP2State == P2State::Active) {
            MarkNonWarpBind(mP2, self);
            if (mScope.TopId() != mP2) {
                return ScopeP2(r, m, original);
            }
        } else if (curBinder == Word(m, mP1 + kPlayerBinder)) {
            MarkNonWarpBind(mP1, self);
        }
        return original;
    }

    template <typename Memory>
    uint32_t OnGoalPoleReceiveMsg(uint32_t* r, Memory& m) noexcept {
        const uint32_t original = mBuild->GoalPoleReceiveMsg.Original;
        const uint32_t self = r[0];
        const uint32_t msgId = r[1];
        if (mP1 == 0U || mP2 == 0U || self == 0U) {
            return original;
        }
        const uint32_t sender = SenderActorFromMsg(m, r[2]);
        if (sender == 0U) {
            return original;
        }
        const uint32_t curBinder = Word(m, self + kGoalPoleBinder);
        const uint32_t senderBinder = Word(m, sender + kPlayerBinder);
        if (msgId == kGrabAskMessageId || msgId == kGrabMessageId) {
            if (curBinder != 0U && curBinder != senderBinder) {
                r[0] = 0U;
                return r[14];
            }
            if (mGoalGraceActive) {
                if (sender == mGoalFirstActor) {
                    r[0] = 0U;
                    return r[14];
                }
                // Second player reached the pole during the grace window!
                // Akokoo rc.9 Video 1: if P2 arrives while P1 is already on the pole,
                // keep the highest Y (so P2's top-of-pole 1-UP counts!), place P2 beside
                // the pole base un-bound, and commit P1 at that winning height so P2
                // never stays stuck clinging to the pole during Course Clear.
                if (sender == mP2 && mGoalFirstActor == mP1 && !mP1Bubbled &&
                    !IsActorDeadOrMissed(m, mP1)) {
                    const uint32_t sT = TransAddr(m, sender);
                    const sc::Vec3 sPos = sT != 0U ? ReadVec(m, sT) : mGoalFirstPos;
                    mGoalBestY = std::max(mGoalBestY, sPos.y);
                    sc::Vec3 commitPos = mGoalFirstPos;
                    if (const uint32_t poleT = TransAddr(m, self); poleT != 0U) {
                        const sc::Vec3 polePos = ReadVec(m, poleT);
                        commitPos.x = polePos.x;
                        commitPos.z = polePos.z;
                        sc::Vec3 p2Base = polePos;
                        p2Base.x -= 96.0F;
                        (void)SetPlayerPos(m, mP2, p2Base, true);
                    }
                    commitPos.y = mGoalBestY;
                    (void)SetPlayerPos(m, mP1, commitPos, true);
                    WritePlayerVelocity(m, mP1, sc::Vec3{0.0F, -1.0F, 0.0F});
                    mGoalGraceActive = false;
                    mGoalCommitPending = true;
                    mGoalCommitTimeout = 15U;
                    mGoalPoleObj = self;
                    r[0] = 0U;
                    return r[14];
                }
                if (msgId == kGrabMessageId) {
                    const uint32_t sT = TransAddr(m, sender);
                    sc::Vec3 sPos = sT != 0U ? ReadVec(m, sT) : mGoalFirstPos;
                    const float bestY = std::max(mGoalBestY, sPos.y);
                    sPos.y = bestY;
                    (void)SetPlayerPos(m, sender, sPos, false);
                    // Release first grabber cleanly beside the pole base so they celebrate together.
                    if (const uint32_t poleT = TransAddr(m, self); poleT != 0U && mGoalFirstActor != 0U) {
                        sc::Vec3 base = ReadVec(m, poleT);
                        base.x -= 96.0F;
                        (void)SetPlayerPos(m, mGoalFirstActor, base, true);
                    }
                    mGoalGraceActive = false;
                    mGoalCommitPending = false;
                    mGoalCommitted = true;
                    mGoalPoleObj = self;
                    MarkNonWarpBind(sender, self);
                }
            } else if (!mGoalCommitPending && !mGoalCommitted && msgId == kGrabMessageId &&
                       InActiveCoursePlayNerve(m)) {
                // First player reached GoalPole: if the partner is active, alive, and within
                // 1400u, open a 2.5s (75-step) 3D World grace window so both can hit the top!
                const uint32_t partner = (sender == mP1) ? mP2 : mP1;
                const bool partnerAlive =
                    Live() && !mSitsOut &&
                    ((partner == mP1) ? !mP1Bubbled : (mP2State == P2State::Active)) &&
                    !IsActorDeadOrMissed(m, partner);
                const uint32_t sT = TransAddr(m, sender);
                const uint32_t pT = TransAddr(m, partner);
                if (partnerAlive && sT != 0U && pT != 0U &&
                    sc::Length(ReadVec(m, sT) - ReadVec(m, pT)) <= 1400.0F) {
                    mGoalPoleObj = self;
                    mGoalFirstActor = sender;
                    mGoalFirstPos = ReadVec(m, sT);
                    mGoalBestY = mGoalFirstPos.y;
                    mGoalGraceSteps = 75U;
                    mGoalGraceActive = true;
                    mGoalCommitPending = false;
                    EmitEvent(CoopEvent::PlayerBounce, (sender == mP2) ? 2U : 1U);
                    r[0] = 0U;
                    return r[14];
                }
                if (sender == mP2 && mP1 != 0U && !mP1Bubbled && !IsActorDeadOrMissed(m, mP1)) {
                    const sc::Vec3 sPos = sT != 0U ? ReadVec(m, sT) : sc::Vec3{};
                    mGoalPoleObj = self;
                    mGoalFirstActor = mP1;
                    mGoalFirstPos = sPos;
                    mGoalBestY = sPos.y;
                    mGoalCommitPending = true;
                    mGoalCommitTimeout = 15U;
                    sc::Vec3 commitPos = sPos;
                    if (const uint32_t poleT = TransAddr(m, self); poleT != 0U) {
                        const sc::Vec3 polePos = ReadVec(m, poleT);
                        commitPos.x = polePos.x;
                        commitPos.z = polePos.z;
                        sc::Vec3 p2Base = polePos;
                        p2Base.x -= 96.0F;
                        (void)SetPlayerPos(m, mP2, p2Base, true);
                    }
                    commitPos.y = mGoalBestY;
                    (void)SetPlayerPos(m, mP1, commitPos, true);
                    WritePlayerVelocity(m, mP1, sc::Vec3{0.0F, -1.0F, 0.0F});
                    r[0] = 0U;
                    return r[14];
                }
                mGoalPoleObj = self;
                mGoalCommitted = true;
                MarkNonWarpBind(sender, self);
            } else if (msgId == kGrabMessageId) {
                if (mGoalCommitPending && sender != mGoalFirstActor) {
                    r[0] = 0U;
                    return r[14];
                }
                mGoalCommitPending = false;
                mGoalCommitted = true;
                mGoalPoleObj = self;
                MarkNonWarpBind(sender, self);
            }
        }
        if (sender == mP2 && mShadow != 0U && mP2State == P2State::Active && mScope.TopId() != mP2) {
            // Never swap SaveFile::mIsLuigi inside GoalPole so top-left HUD stays P1's character.
            return ScopeP2(r, m, original, /*swapSaveCharacter=*/false);
        }
        if (sender == mP1 && mScope.TopId() == mP2 && mP1World.Pad != 0U) {
            return EnterScope(r, m, mP1, mP1World, original, true);
        }
        return original;
    }

    template <typename Memory>
    uint32_t OnGoalPoleMove(uint32_t* r, Memory& m) noexcept {
        const uint32_t original = mBuild->GoalPoleMove.Original;
        const uint32_t self = r[0];
        if (mP1 == 0U || mP2 == 0U || mShadow == 0U || self == 0U) {
            return original;
        }
        const uint32_t binder = Word(m, self + kGoalPoleBinder);
        if (binder == 0U) {
            return original;
        }
        mGoalPoleObj = self;
        mGoalCommitted = true;
        const uint32_t p2Binder = Word(m, mP2 + kPlayerBinder);
        if (p2Binder != 0U && binder == p2Binder && mP2State == P2State::Active) {
            MarkNonWarpBind(mP2, self);
            SyncGlobalPlayer(m);
            if (mScope.TopId() != mP2) {
                return ScopeP2(r, m, original, /*swapSaveCharacter=*/false);
            }
        } else if (binder == Word(m, mP1 + kPlayerBinder)) {
            MarkNonWarpBind(mP1, self);
        }
        return original;
    }

    template <typename Memory>
    uint32_t OnPlayerSeStartSe(uint32_t* r, Memory& m) noexcept {
        const uint32_t original = mBuild->PlayerSeStartSe.Original;
        const uint32_t seKeeper = r[0];
        if (mP1 == 0U || mP2 == 0U || seKeeper == 0U ||
            (mP2State == P2State::Hidden && mModelHidden && !mP1Bubbled &&
             mBubbleReason == BubbleReason::Waiting && mScope.Depth() == 0U)) {
            return original;
        }
        if (seKeeper == Word(m, mP2 + kPlayerSeKeeper)) {
            NotePlayerHapticActivity(2U);
            // Akokoo rc.9 item 6 / GBAtemp #7: P1 as Small Mario pitched up P2 Super Luigi's voice.
            // Scope BOTH [App + kAppPlayerActor] AND [SaveFile + kSaveFigure] to P2 for the
            // duration of this leaf audio call (including nested inside P2's own update, where
            // EnterScope intentionally leaves SaveFile::mFigure untouched).
            if (ShouldScopeP2PlayerSe(mConfig.ScopeP2PlayerSe, mP2State == P2State::Active,
                                      mScope.Depth(), mScope.TopId(), mP2)) {
                return ScopeP2(r, m, original, /*swapSaveCharacter=*/true, /*swapSaveFigure=*/true);
            }
            if (mConfig.ScopeP2PlayerSe && mP2State == P2State::Active) {
                return ScopeLeafPlayerAudio(r, m, mP2, original);
            }
        } else if (seKeeper == Word(m, mP1 + kPlayerSeKeeper)) {
            NotePlayerHapticActivity(1U);
            if (mConfig.ScopeP2PlayerSe) {
                if (mScope.TopId() == mP2 && mP1World.Pad != 0U) {
                    return EnterScope(r, m, mP1, mP1World, original, /*forP1=*/true,
                                      /*swapSaveCharacter=*/true, /*swapSaveFigure=*/true);
                }
                return ScopeLeafPlayerAudio(r, m, mP1, original);
            }
        }
        return original;
    }

    template <typename Memory>
    uint32_t OnStateIsJump(uint32_t* r, Memory& m) noexcept {
        const uint32_t original = mBuild->StateIsJump.Original;
        if (mScope.Depth() != 0U || mP1 == 0U || mP2 == 0U || mP2State != P2State::Active) {
            return original;
        }
        const uint32_t p1State = Word(m, mP1 + kPlayerStateObject);
        if (p1State == 0U || r[0] != p1State) {
            return original;
        }
        const uint32_t p2State = Word(m, mP2 + kPlayerStateObject);
        const bool jumping = (!mP1Bubbled && IsStateJump(m, p1State)) || IsStateJump(m, p2State);
        r[0] = jumping ? 1U : 0U;
        return r[14];
    }

    struct ActorEmitterCache {
        static constexpr std::size_t kMaxEmitters = 16U;
        uint32_t Actor = 0U;
        uint32_t ModelHolder = 0U;
        uint32_t ActiveModelIdx = 0xFFFFFFFFU;
        uint32_t Count = 0U;
        std::array<uint32_t, kMaxEmitters> Emitters{};
        bool Valid = false;
    };

    static void AddCachedEmitter(ActorEmitterCache& cache, uint32_t emitter) noexcept {
        if (emitter == 0U || cache.Count >= ActorEmitterCache::kMaxEmitters) {
            return;
        }
        for (uint32_t i = 0U; i < cache.Count; ++i) {
            if (cache.Emitters[i] == emitter) {
                return;
            }
        }
        cache.Emitters[cache.Count++] = emitter;
    }

    template <typename Memory>
    static void CollectSeKeeperEmitters(Memory& m, uint32_t seKeeper,
                                        ActorEmitterCache& cache) noexcept {
        if (!IsAlignedPtr(seKeeper)) {
            return;
        }
        const uint32_t eh = Word(m, seKeeper + kSeKeeperEmitterHolder);
        if (!IsAlignedPtr(eh)) {
            return;
        }
        const uint32_t cnt = Word(m, eh);
        const uint32_t arr = Word(m, eh + 0x08U);
        if (cnt == 0U || cnt > 32U || !IsAlignedPtr(arr)) {
            return;
        }
        for (uint32_t i = 0U; i < cnt; ++i) {
            const uint32_t entry = Word(m, arr + i * 4U);
            AddCachedEmitter(cache, entry);
            if (IsAlignedPtr(entry)) {
                AddCachedEmitter(cache, Word(m, entry));
            }
        }
    }

    template <typename Memory>
    static void RefreshActorEmitters(Memory& m, uint32_t actor,
                                     ActorEmitterCache& cache) noexcept {
        if (!IsAlignedPtr(actor)) {
            cache = {};
            return;
        }
        const uint32_t mh = Word(m, actor + kPlayerModelHolder);
        const uint32_t activeIdx =
            IsAlignedPtr(mh) ? Word(m, mh + kModelHolderActiveIndex) : 0xFFFFFFFFU;
        if (cache.Valid && cache.Actor == actor && cache.ModelHolder == mh &&
            cache.ActiveModelIdx == activeIdx) {
            return;
        }
        cache = {};
        cache.Actor = actor;
        cache.ModelHolder = mh;
        cache.ActiveModelIdx = activeIdx;
        CollectSeKeeperEmitters(m, Word(m, actor + kActorSeKeeper), cache);
        if (IsAlignedPtr(mh)) {
            // PlayerModelHolder holds 7 PlayerModel* pointers at +0x10..+0x28 (+0x2C is mActiveIndex).
            for (uint32_t i = 0U; i < 7U; ++i) {
                const uint32_t model = Word(m, mh + kModelHolderArray + i * 4U);
                if (IsAlignedPtr(model)) {
                    CollectSeKeeperEmitters(m, Word(m, model + kActorSeKeeper), cache);
                }
            }
        }
        cache.Valid = cache.Count > 0U;
    }

    [[nodiscard]] static bool CacheHasEmitter(const ActorEmitterCache& cache,
                                              uint32_t emitter) noexcept {
        for (uint32_t i = 0U; i < cache.Count; ++i) {
            if (cache.Emitters[i] == emitter) {
                return true;
            }
        }
        return false;
    }

    template <typename Memory>
    uint32_t OnVoiceApply(uint32_t index, uint32_t* r, Memory& m) noexcept {
        const uint32_t original = index == kVoiceLuigiApply ? mBuild->LuigiVoiceApply.Original
                                                            : mBuild->MarioVoiceApply.Original;
        if (mP1 == 0U || mP2 == 0U || mP1Luigi == mP2Luigi || mBuild->SeRequestVt == 0U ||
            (mP2State == P2State::Hidden && mModelHidden && !mP1Bubbled &&
             mBubbleReason == BubbleReason::Waiting && mScope.Depth() == 0U) ||
            !IsAlignedPtr(r[1]) || r[1] < kSeRequestPlayParamOff) {
            return original;
        }
        if (Word(m, r[1] - kSeRequestPlayParamOff) != mBuild->SeRequestVt) {
            return original;
        }
        const uint32_t emitter = Word(m, r[1] + (kSeRequestEmitterOff - kSeRequestPlayParamOff));
        if (emitter == 0U) {
            return original;
        }
        bool wantLuigi = false;
        bool matched = false;
        if (mP2Emitters.Valid && mP2Emitters.Actor == mP2 && CacheHasEmitter(mP2Emitters, emitter)) {
            wantLuigi = mP2Luigi;
            matched = true;
        } else if (mP1Emitters.Valid && mP1Emitters.Actor == mP1 && CacheHasEmitter(mP1Emitters, emitter)) {
            wantLuigi = mP1Luigi;
            matched = true;
        } else {
            RefreshActorEmitters(m, mP2, mP2Emitters);
            RefreshActorEmitters(m, mP1, mP1Emitters);
            if (CacheHasEmitter(mP2Emitters, emitter)) {
                wantLuigi = mP2Luigi;
                matched = true;
            } else if (CacheHasEmitter(mP1Emitters, emitter)) {
                wantLuigi = mP1Luigi;
                matched = true;
            }
        }
        if (!matched) {
            return original;
        }
        if (wantLuigi) {
            r[0] = mBuild->LuigiVoiceTbl;
            return mBuild->LuigiVoiceApply.Original;
        }
        // Defensively clear [SeRequest + 0x28] (= [r[1] + 0x14]) so reused request slots
        // never retain a stale Luigi wave-remap pointer on Mario's voice path.
        (void)m.Write32(r[1] + 0x14U, 0U);
        return r[14];
    }

    [[nodiscard]] static constexpr uint32_t WarpBinderOffset(uint32_t index) noexcept {
        if (index == kDokanWorldWarpMove || index == kDokanWorldWarpReceiveMsg) {
            return kDokanWorldWarpBinder;
        }
        if (index == kWarpCubeMove || index == kWarpCubeReceiveMsg) {
            return kWarpCubeBinder;
        }
        if (index == kWarpDoorMove || index == kWarpDoorReceiveMsg) {
            return kWarpDoorBinder;
        }
        return kDokanBinder;
    }

    [[nodiscard]] static constexpr uint32_t WarpTouchTimerOffset(uint32_t index) noexcept {
        if (index == kDokanMove || index == kDokanReceiveMsg) {
            return kDokanTouchTimer;
        }
        if (index == kDokanWorldWarpMove || index == kDokanWorldWarpReceiveMsg) {
            return kDokanWorldWarpTouchTimer;
        }
        if (index == kWarpDoorMove || index == kWarpDoorReceiveMsg) {
            return kWarpDoorTouchTimer;
        }
        return 0U;
    }

    template <typename Memory>
    uint32_t OnWarpReceiveMsg(uint32_t index, uint32_t* r, Memory& m) noexcept {
        const uint32_t original =
            index == kDokanReceiveMsg           ? mBuild->DokanReceiveMsg.Original
            : index == kDokanWorldWarpReceiveMsg ? mBuild->DokanWorldWarpReceiveMsg.Original
            : index == kWarpCubeReceiveMsg      ? mBuild->WarpCubeReceiveMsg.Original
                                                : mBuild->WarpDoorReceiveMsg.Original;
        const uint32_t self = r[0];
        const uint32_t msgId = r[1];
        if (mP1 == 0U || mP2 == 0U || self == 0U) {
            return original;
        }
        const bool isWarpMsg = msgId == kMsgPlayerFloorTouch || msgId == kMsgPlayerWallTouch ||
                               msgId == kMsgPlayerDokanAsk || msgId == kGrabAskMessageId ||
                               msgId == kGrabMessageId;
        if (!isWarpMsg) {
            return original;
        }
        const uint32_t hostActor = IsAlignedPtr(r[2]) ? Word(m, r[2] + kSensorHostActor) : 0U;
        const bool fromP2 = (hostActor == mP2) || (r[2] == mP2) ||
                            (hostActor == 0U && r[2] != mP1 && mScope.TopId() == mP2);
        if ((fromP2 && mP2State != P2State::Active) || (!fromP2 && mP1Bubbled)) {
            r[0] = 0U;
            return r[14];
        }
        const uint32_t binderOff = WarpBinderOffset(index);
        const uint32_t otherPlayer = fromP2 ? mP1 : mP2;
        const uint8_t senderTag = fromP2 ? 2U : 1U;
        const bool otherWarpObjActive =
            mWarpLeader != 0U && mWarpLeader != senderTag && mActiveWarpObj != 0U &&
            mActiveWarpBinderOff != 0U && Word(m, mActiveWarpObj + mActiveWarpBinderOff) != 0U;
        if (Word(m, self + binderOff) != 0U || IsActorBound(m, otherPlayer) ||
            otherWarpObjActive || mWarpCooldownSteps > 0U) {
            r[0] = 0U;
            return r[14];
        }
        if (msgId == kGrabMessageId) {
            ClearNonWarpBind(fromP2 ? mP2 : mP1);
            mActiveWarpObj = self;
            mActiveWarpBinderOff = binderOff;
            mActiveWarpTouchTimerOff = WarpTouchTimerOffset(index);
            mWarpLeader = senderTag;
            mWarpLeaderSec = LeadDuration();
            mWarpJumped = false;
            if (fromP2) {
                mWantBubble = false;
                mWantWarp = false;
            } else {
                mWantP1Bubble = false;
                mWantP1Warp = false;
            }
        }
        if (fromP2 && mShadow != 0U && mScope.TopId() != mP2) {
            return ScopeP2(r, m, original);
        }
        if (!fromP2 && mScope.TopId() == mP2 && mP1World.Pad != 0U) {
            return EnterScope(r, m, mP1, mP1World, original, true);
        }
        return original;
    }

    template <typename Memory>
    uint32_t OnWarpMove(uint32_t index, uint32_t* r, Memory& m) noexcept {
        const uint32_t original =
            index == kDokanMove            ? mBuild->DokanMove.Original
            : index == kDokanWorldWarpMove ? mBuild->DokanWorldWarpMove.Original
            : index == kWarpCubeMove       ? mBuild->WarpCubeMove.Original
                                           : mBuild->WarpDoorMove.Original;
        const uint32_t self = r[0];
        if (mP1 == 0U || mP2 == 0U || mShadow == 0U || self == 0U) {
            return original;
        }
        const uint32_t binderOff = WarpBinderOffset(index);
        const uint32_t objBinder = Word(m, self + binderOff);
        if (objBinder == 0U) {
            return original;
        }
        const uint32_t p2Binder = Word(m, mP2 + kPlayerBinder);
        if (mP2State == P2State::Active && p2Binder != 0U && objBinder == p2Binder) {
            ClearNonWarpBind(mP2);
            mActiveWarpObj = self;
            mActiveWarpBinderOff = binderOff;
            mActiveWarpTouchTimerOff = WarpTouchTimerOffset(index);
            mWarpLeader = 2U;
            mWarpLeaderSec = LeadDuration();
            SyncGlobalPlayer(m);
            if (mScope.TopId() != mP2) {
                return ScopeP2(r, m, original);
            }
            return original;
        }
        const uint32_t p1Binder = Word(m, mP1 + kPlayerBinder);
        if (!mP1Bubbled && p1Binder != 0U && objBinder == p1Binder) {
            ClearNonWarpBind(mP1);
            mActiveWarpObj = self;
            mActiveWarpBinderOff = binderOff;
            mActiveWarpTouchTimerOff = WarpTouchTimerOffset(index);
            mWarpLeader = 1U;
            mWarpLeaderSec = LeadDuration();
        }
        return original;
    }

    template <typename Memory>
    uint32_t OnItemStockWait(uint32_t index, uint32_t* r, Memory& m) noexcept {
        if (index == kItemStockNrvWaitPost) {
            const uint32_t resume = mScope.ExitTop(m);
            SyncHapticMask();
            const bool consumed =
                mItemStockWaitKeeper == 0U ||
                Word(m, mItemStockWaitKeeper + kKeeperNextNerve) != 0U;
            mItemStockWaitKeeper = 0U;
            if (consumed || ++mReserveReqWaitFrames >= 4U) {
                StarboardCtr::SetCoopReserveItemRequester(0U);
                mReserveReqWaitFrames = 0U;
            }
            if (resume == 0U) {
                ++mStats.ScopeFaults;
            }
            return resume;
        }
        const uint32_t original = mBuild->ItemStockNrvWait.Original;
        if (StarboardCtr::CoopReserveItemRequester() != 2U || mP2 == 0U ||
            mP2State != P2State::Active || IsActorDeadOrMissed(m, mP2)) {
            return original;
        }
        const uint32_t app = App(m);
        if (app == 0U) {
            return original;
        }
        const std::array<sc::WordSwap, 1> swap{{{app + kAppPlayerActor, mP2}}};
        if (mScope.Enter(m, mP2, swap, r[14])) {
            mItemStockWaitKeeper = r[1];
            SyncHapticMask();
            ++mStats.ScopesEntered;
            r[14] = Pc(kItemStockNrvWaitPost);
        } else {
            ++mStats.ScopeFaults;
        }
        return original;
    }

    template <typename Memory>
    uint32_t OnKillerGeneratorMove(uint32_t* r, Memory& m) noexcept {
        const uint32_t original = mBuild->KillerGeneratorMove.Original;
        const uint32_t self = r[0];
        if (mP1 == 0U || mP2 == 0U || mP2State != P2State::Active || mP1Bubbled ||
            mScope.Depth() != 0U || self == 0U) {
            return original;
        }
        const uint32_t selfT = TransAddr(m, self);
        const uint32_t p1T = TransAddr(m, mP1);
        const uint32_t p2T = TransAddr(m, mP2);
        const uint32_t app = App(m);
        if (selfT == 0U || p1T == 0U || p2T == 0U || app == 0U) {
            return original;
        }
        const sc::Vec3 pos = ReadVec(m, selfT);
        const sc::Vec3 d1 = ReadVec(m, p1T) - pos;
        const sc::Vec3 d2 = ReadVec(m, p2T) - pos;
        const float d1Sq = d1.x * d1.x + d1.y * d1.y + d1.z * d1.z;
        const float d2Sq = d2.x * d2.x + d2.y * d2.y + d2.z * d2.z;
        if (d2Sq < d1Sq) {
            const std::array<sc::WordSwap, 1> swap{{{app + kAppPlayerActor, mP2}}};
            if (mScope.Enter(m, mP2, swap, r[14])) {
                SyncHapticMask();
                ++mStats.ScopesEntered;
                r[14] = Pc(kScopePost);
            } else {
                ++mStats.ScopeFaults;
            }
        }
        return original;
    }

    template <typename Memory>
    uint32_t EnterScope(uint32_t* r, Memory& m, uint32_t owner, const World& w, uint32_t original,
                        bool forP1, bool swapSaveCharacter = true,
                        bool swapSaveFigure = false) noexcept {
        const uint32_t arr = PadArray(m);
        const uint32_t app = App(m);
        const uint32_t holder = Word(m, mBuild->PlayerConstHolderPtr);
        if (arr == 0U || app == 0U || holder == 0U) {
            return original;
        }
        std::array<sc::WordSwap, 8> swaps{{
            {arr, w.Pad},
            {app + kAppPlayerActor, w.Player},
            {holder + kConstHolderActive, w.Const},
            {},
            {},
            {},
            {},
            {},
        }};
        std::size_t swapCount = 3U;
        // Also scope SaveFile::mIsLuigi and SeSystem's Mario/Luigi voice dispatch pointers
        // so both brothers simultaneously use their own authentic animations and voices.
        if (mP1Luigi != mP2Luigi) {
            const bool wantLuigi = forP1 ? mP1Luigi : mP2Luigi;
            if (swapSaveCharacter && mSaveFile != 0U) {
                uint32_t curFlagWord = 0U;
                if (Read(m, mSaveFile + kSaveLuigiFlag, &curFlagWord)) {
                    swaps[swapCount++] = {mSaveFile + kSaveLuigiFlag,
                                          (curFlagWord & ~0xFFU) | (wantLuigi ? 1U : 0U)};
                }
            }
            uint32_t fnAddr = 0U;
            uint32_t tbl1Addr = 0U;
            uint32_t tbl2Addr = 0U;
            if (ResolveVoiceSlots(m, &fnAddr, &tbl1Addr, &tbl2Addr)) {
                const uint32_t wantFn = wantLuigi ? mBuild->LuigiVoiceFn : mBuild->MarioVoiceFn;
                const uint32_t wantTbl = wantLuigi ? mBuild->LuigiVoiceTbl : mBuild->MarioVoiceTbl;
                swaps[swapCount++] = {fnAddr, wantFn};
                swaps[swapCount++] = {tbl1Addr, wantTbl};
                swaps[swapCount++] = {tbl2Addr, wantTbl};
            }
        }
        if (swapSaveFigure && swapCount < swaps.size()) {
            sc::WordSwap figSwap{};
            if (BuildSaveFigureSwap(m, owner, &figSwap)) {
                swaps[swapCount++] = figSwap;
            }
        }
        if (!mScope.Enter(m, owner, std::span<const sc::WordSwap>(swaps.data(), swapCount), r[14])) {
            ++mStats.ScopeFaults;
            return original;
        }
        SyncHapticMask();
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
            // Bypass SharedCamera completely while EITHER player is looking through binoculars
            // so first-person Telescope camera never glitches or snaps.
            if (mActiveTelescope != 0U) {
                if (Word(m, mActiveTelescope + kTelescopeBinder) != 0U) {
                    mCamPaired = false;
                    mEyeDelta = {};
                    mTargetDelta = {};
                    mCamera.Reset();
                    return original;
                }
                mActiveTelescope = 0U;
                StarboardCtr::SetCoopMotionOwnerPort(0U);
            }
            sc::CameraPose pose;
            pose.Eye = ReadVec(m, cam + kLookAtPos);
            pose.Target = ReadVec(m, cam + kLookAtAt);
            pose.Up = ReadVec(m, cam + kLookAtUp);
            pose.FovY = mLiveCamFovY > 0.1F ? mLiveCamFovY : mConfig.FovY;
            pose.Aspect = mConfig.Aspect;

            const bool p2Out = mP2State == P2State::Active;
            if (!Live() && !p2Out && !mP1Bubbled && !mCamera.Started()) {
                // Main camera pass (CameraMainReturnPc) exclusively populates mLastCam* / mCamValid.
                mP1TrackValid = false;
                return original;
            }
            const uint32_t t1 = TransAddr(m, mP1);
            const uint32_t t2 = TransAddr(m, mP2);
            if (t1 == 0U || t2 == 0U) {
                return original;
            }
            const bool inPlay = InActiveCoursePlayNerve(m);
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
                Live() ? std::hypot(mPort1.StickX, mPort1.StickY) : 0.0F;
            const bool p1Active = !mP1Bubbled;
            const bool p1GameHidden = p1Active && IsActorDeadOrMissed(m, mP1);
            const bool p2InPlay = p2Out && inPlay;
            const bool p1Bound = p1Active && IsActorInWarpBind(m, mP1);
            const bool p2Bound = p2InPlay && IsActorInWarpBind(m, mP2);
            const sc::Vec3 p1Pos = ReadVec(m, t1);
            const sc::Vec3 p2Pos = ReadVec(m, t2);
            // Track smoothed player movement activity (driven by stick input so synthetic
            // teleports never falsely invert leadership) and real camera scroll direction so the
            // trailing/further-behind brother is always the one bubbled (never the player going ahead).
            if (p1Active && p2InPlay) {
                mP1Activity = mP1Activity * 0.85F + p1Move * 0.15F;
                mP2Activity = mP2Activity * 0.85F + p2Move * 0.15F;
                if (mHavePrevCamAnchor) {
                    sc::Vec3 dCam = pose.Target - mPrevCamAnchor;
                    dCam.y = 0.0F;
                    const float dLen = std::hypot(dCam.x, dCam.z);
                    if (dLen > 1.5F && dLen < 200.0F) {
                        const float inv = 1.0F / dLen;
                        mCamScrollDir.x = mCamScrollDir.x * 0.88F + (dCam.x * inv) * 0.12F;
                        mCamScrollDir.z = mCamScrollDir.z * 0.88F + (dCam.z * inv) * 0.12F;
                        const float nLen = std::hypot(mCamScrollDir.x, mCamScrollDir.z);
                        if (nLen > 1e-3F) {
                            mCamScrollDir.x /= nLen;
                            mCamScrollDir.z /= nLen;
                        }
                        mCamScrollAccum += dLen;
                        if (mCamScrollAccum >= 80.0F) {
                            mCamScrollValid = true;
                        }
                    }
                }
                mPrevCamAnchor = pose.Target;
                mHavePrevCamAnchor = true;
            }
            const float leadDuration = LeadDuration();
            const float jumpThresh = mConfig.P1WarpStepDistance;
            const float leaderJumpThresh =
                (jumpThresh > 0.0F && mConfig.WarpLeaderJumpDistance > 0.0F)
                    ? std::min(mConfig.WarpLeaderJumpDistance, jumpThresh)
                    : (mConfig.WarpLeaderJumpDistance > 0.0F ? mConfig.WarpLeaderJumpDistance : jumpThresh);
            const float bringDist =
                std::min(mConfig.WarpBringAlongDistance, mConfig.Framing.LeashDistance);

            // Unified equal P1 & P2 warp-leader state machine:
            // Tracks active bind via [actor + 0x8C] (mBindRecvSensor) and 1-step room jumps (> 400u).
            const bool p1JustExitedBind = mP1WasBound && !p1Bound;
            const bool p2JustExitedBind = mP2WasBound && !p2Bound;
            const bool p1TrackedWarp =
                p1Active && (mWarpLeader == 1U || p1Bound || p1JustExitedBind);
            const bool p2TrackedWarp =
                p2InPlay && (mWarpLeader == 2U || p2Bound || p2JustExitedBind);
            bool p1JumpedNow = false;
            bool p2JumpedNow = false;
            if (!p1Active) {
                mP1TrackValid = false;
                mP1WasBound = false;
            } else {
                if (p1Bound && !p2Bound) {
                    mWarpLeader = 1U;
                    mWarpLeaderSec = leadDuration;
                    mWantP1Bubble = false;
                    mWantP1Warp = false;
                    mP1WasBound = true;
                }
                const float p1JumpLimit = p1TrackedWarp ? leaderJumpThresh : jumpThresh;
                if (mP1TrackValid && p1JumpLimit > 0.0F && mWarpLeader != 2U &&
                    sc::Length(p1Pos - mP1TrackPos) > p1JumpLimit) {
                    mWarpLeader = 1U;
                    mWarpLeaderSec = leadDuration;
                    mWarpJumped = true;
                    p1JumpedNow = true;
                    mWantP1Bubble = false;
                    mWantP1Warp = false;
                    mP1SafeGroundValid = false;
                    mP2SafeGroundValid = false;
                    mCamera.Reset();
                    ++mStats.P1Jumps;
                }
                mP1TrackPos = p1Pos;
                mP1TrackValid = true;
            }
            if (!p2InPlay) {
                mP2TrackValid = false;
                mP2WasBound = false;
            } else {
                if (p2Bound && !p1Bound) {
                    mWarpLeader = 2U;
                    mWarpLeaderSec = leadDuration;
                    mWantBubble = false;
                    mWantWarp = false;
                    mP2WasBound = true;
                }
                if (mP2TrackValid && p2TrackedWarp && leaderJumpThresh > 0.0F && !p1JumpedNow &&
                    sc::Length(p2Pos - mP2TrackPos) > leaderJumpThresh) {
                    mWarpLeader = 2U;
                    mWarpLeaderSec = leadDuration;
                    mWarpJumped = true;
                    p2JumpedNow = true;
                    mWantBubble = false;
                    mWantWarp = false;
                    mP1SafeGroundValid = false;
                    mP2SafeGroundValid = false;
                    mCamera.Reset();
                }
                mP2TrackPos = p2Pos;
                mP2TrackValid = true;
            }
            if (!p1Bound) {
                mP1WasBound = false;
            }
            if (!p2Bound) {
                mP2WasBound = false;
            }
            const bool leaderBound =
                (mWarpLeader == 1U && p1Bound) || (mWarpLeader == 2U && p2Bound);
            if (!leaderBound && mWarpLeader != 0U) {
                if (mWarpLeaderSec > 0.0F) {
                    mWarpLeaderSec = std::max(0.0F, mWarpLeaderSec - mConfig.GameStepSeconds);
                }
                if (mWarpLeaderSec <= 1e-4F) {
                    mWarpLeaderSec = 0.0F;
                    mWarpLeader = 0U;
                    mWarpJumped = false;
                }
            }

            // SM3DW bubbled partner bring-along: keep partner bubbled and relocate the bubble
            // immediately into the destination room on tracked warp-leader jump or bind exit.
            if (p1TrackedWarp && mWarpLeader == 1U && mP2State == P2State::Hidden &&
                (p1JumpedNow ||
                 (p1JustExitedBind &&
                  (!mBubblePosValid || sc::Length(p1Pos - mBubblePos) > bringDist)))) {
                RelocateBubbledPartner(m, mP2, p1Pos);
            } else if (p2TrackedWarp && mWarpLeader == 2U && mP1Bubbled &&
                       (p2JumpedNow ||
                        (p2JustExitedBind &&
                         (!mBubblePosValid || sc::Length(p2Pos - mBubblePos) > bringDist)))) {
                RelocateBubbledPartner(m, mP1, p2Pos);
            }

            const bool p1Leads = p1Active && mWarpLeader == 1U && (p1Bound || mWarpLeaderSec > 1e-4F);
            const bool p2Leads = p2InPlay && mWarpLeader == 2U && (p2Bound || mWarpLeaderSec > 1e-4F);
            const float p1p2Dist = sc::Length(p2Pos - p1Pos);
            const float vertSep = std::fabs(p1Pos.y - p2Pos.y);
            const float leadIgnoreDist =
                jumpThresh > 0.0F
                    ? std::min(jumpThresh, mConfig.Framing.LeashDistance)
                    : mConfig.Framing.LeashDistance;
            const bool p2IgnoredDuringLead = p1Leads && p1p2Dist > leadIgnoreDist;
            const bool p1IgnoredDuringLead = p2Leads && p1p2Dist > leadIgnoreDist;
            bool p2Active = p2InPlay && !p2IgnoredDuringLead;
            bool p1FrameActive = p1Active && !p1IgnoredDuringLead;
            const bool vertLeashTripped =
                p1FrameActive && !p1GameHidden && p2Active && mConfig.MaxVerticalSep > 0.0F &&
                vertSep > mConfig.MaxVerticalSep;
            if (vertLeashTripped) {
                // Exclude the lower player from this frame's camera framing so the camera never
                // drags downward for a falling brother who is immediately entering a rescue bubble.
                if (p1Leads || (!p2Leads && p2Pos.y <= p1Pos.y)) {
                    p2Active = false;
                } else {
                    p1FrameActive = false;
                }
            }
            // Continuous 3D World leadership progress: whichever brother is actively advancing
            // or further ahead along the course scroll leads; the trailing brother bubbles forward!
            float p1Prog = 0.0F;
            float p2Prog = 0.0F;
            if (p1GameHidden || p1Leads) {
                p1Prog = 10000.0F;
            } else if (p2Leads) {
                p2Prog = 10000.0F;
            } else {
                if (p1Move > 0.25F && p2Move <= 0.15F) {
                    p1Prog += 400.0F;
                } else if (p2Move > 0.25F && p1Move <= 0.15F) {
                    p2Prog += 400.0F;
                }
                const float actDiff = mP1Activity - mP2Activity;
                if (actDiff > 0.08F) {
                    p1Prog += actDiff * 350.0F;
                } else if (actDiff < -0.08F) {
                    p2Prog += (-actDiff) * 350.0F;
                }
                if (mCamScrollValid) {
                    const sc::Vec3 diff = p2Pos - p1Pos;
                    const float along = diff.x * mCamScrollDir.x + diff.z * mCamScrollDir.z;
                    if (along > 40.0F) {
                        p2Prog += along * 0.55F;
                    } else if (along < -40.0F) {
                        p1Prog += (-along) * 0.55F;
                    }
                }
                if (p2Pos.y - p1Pos.y > 120.0F) {
                    p2Prog += (p2Pos.y - p1Pos.y) * 0.60F;
                } else if (p1Pos.y - p2Pos.y > 120.0F) {
                    p1Prog += (p1Pos.y - p2Pos.y) * 0.60F;
                }
            }
            // Anchor targets[0] to whichever player SM3DL's native CameraDirector tracks
            // ([App + kAppPlayerActor]), keeping PreserveAnchorOffset exact for both P1 and P2.
            const bool anchoredOnP2 = mGlobalPlayerSwappedToP2;
            std::array<sc::CoopTarget, 2> targets{};
            if (anchoredOnP2) {
                targets[0].Position = p2Pos;
                targets[0].Radius = mConfig.PlayerRadius;
                targets[0].Active = p2Active;
                targets[0].Progress = p2Prog;
                targets[1].Position = p1Pos;
                targets[1].Radius = mConfig.PlayerRadius;
                targets[1].Active = p1FrameActive;
                targets[1].Progress = p1Prog;
            } else {
                targets[0].Position = p1Pos;
                targets[0].Radius = mConfig.PlayerRadius;
                targets[0].Active = p1FrameActive;
                targets[0].Progress = p1Prog;
                targets[1].Position = p2Pos;
                targets[1].Radius = mConfig.PlayerRadius;
                targets[1].Active = p2Active;
                targets[1].Progress = p2Prog;
            }
            const sc::FramingResult result = mCamera.Update(mConfig.GameStepSeconds, pose, targets);
            mEyeDelta = result.Pose.Eye - pose.Eye;
            mTargetDelta = result.Pose.Target - pose.Target;
            if (!Live() && !p2Out && !mP1Bubbled && sc::Length(mEyeDelta) < kCamSettled &&
                sc::Length(mTargetDelta) < kCamSettled) {
                mCamera.Reset();
                mCamPaired = false;
                mEyeDelta = {};
                mTargetDelta = {};
                ++mStats.CameraSettled;
                return original;
            }
            mCamPaired = true;
            mMirrorDirty = true;
            (void)WriteVec(m, cam + kLookAtPos, result.Pose.Eye);
            (void)WriteVec(m, cam + kLookAtAt, result.Pose.Target);
            // SM3DW equal P1/P2 bring-along on warp jump (> 400u) or bind exit (> 350u),
            // and 3D World Rescue Bubble for normal leash/vertical separation.
            const float subAreaWarpDist =
                mConfig.SubAreaWarpDistance > 0.0F
                    ? std::min(mConfig.SubAreaWarpDistance, mConfig.Framing.LeashDistance)
                    : mConfig.Framing.LeashDistance;
            const sc::Rescue rescueP1 = anchoredOnP2 ? result.RescueFor[1] : result.RescueFor[0];
            const sc::Rescue rescueP2 = anchoredOnP2 ? result.RescueFor[0] : result.RescueFor[1];
            if (p2InPlay && p1Leads &&
                ((p1JumpedNow && p1p2Dist > bringDist) ||
                 (!p1Bound && p1JustExitedBind && p1p2Dist > bringDist) ||
                 (!p1Bound && mWarpJumped && p1p2Dist > subAreaWarpDist))) {
                mWantWarp = true;
            } else if (p1Active && !p1GameHidden && inPlay && p2Leads &&
                       ((p2JumpedNow && p1p2Dist > bringDist) ||
                        (!p2Bound && p2JustExitedBind && p1p2Dist > bringDist) ||
                        (!p2Bound && mWarpJumped && p1p2Dist > subAreaWarpDist))) {
                mWantP1Warp = true;
            } else if (vertLeashTripped) {
                if (p1Leads || (!p2Leads && p2Pos.y <= p1Pos.y)) {
                    mWantBubble = true;
                    mPendingBubbleReason = BubbleReason::Rescue;
                } else {
                    mWantP1Bubble = true;
                    mPendingBubbleReason = BubbleReason::Rescue;
                }
            } else if (p2InPlay && !p2Leads &&
                       ((p2Active && (rescueP2 == sc::Rescue::Bubble || rescueP2 == sc::Rescue::Warp)) ||
                        (!p1Bound && p1Leads && p1p2Dist > mConfig.Framing.LeashDistance))) {
                mWantBubble = true;
                mPendingBubbleReason = BubbleReason::Rescue;
            } else if (p1Active && !p1GameHidden && !p1Leads &&
                       ((p1FrameActive && p2Active &&
                         (rescueP1 == sc::Rescue::Bubble || rescueP1 == sc::Rescue::Warp)) ||
                        (!p2Bound && p2Leads && p1p2Dist > mConfig.Framing.LeashDistance))) {
                mWantP1Bubble = true;
                mPendingBubbleReason = BubbleReason::Rescue;
            }
            SyncGlobalPlayer(m);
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
            // Publish Step N's live camera & bubble snapshot right when the main camera commits,
            // BEFORE PresentVisualFrame fires OnVisualFrameCommitted, eliminating 1-step 30 Hz lag!
            if (CourseAlive(m)) {
                RefreshHudSnapshot(m);
                mHudSnapFromV6Frame = mFrameNo;
            }
        }
        return original;
    }

    // ------------------------------------------------------------ V7
    template <typename Memory>
    uint32_t OnGrab(uint32_t i, uint32_t* r, Memory& m) noexcept {
        if (i >= mBuild->GrabFilter.size()) {
            return 0U;
        }
        const uint32_t msgId = r[1];
        const bool isFilteredMsg =
            msgId == kGrabAskMessageId || msgId == kGrabMessageId ||
            msgId == kMsgPlayerDokanAsk || msgId == kMsgPlayerFloorTouch ||
            msgId == kMsgPlayerWallTouch;
        if (!isFilteredMsg || mP2 == 0U) {
            return mBuild->GrabFilter[i].Original;
        }
        const bool fromP2 =
            mScope.TopId() == mP2 ||
            (IsAlignedPtr(r[2]) && Word(m, r[2] + kSensorHostActor) == mP2);
        if (fromP2) {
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
            PruneSceneCategoryIfNeeded(m);
            if (mTick.Active() || mV3.Active()) {
                mEndPending = true;
                ++mStats.SceneEndDeferred;
            } else {
                EndScene(m, true);
            }
            return original;
        }
        const uint32_t scene = r[0];
        if (mScene != 0U && scene != mScene) {
            return original;
        }
        if (mV8.Active()) {
            mEndPending = true;
            ++mStats.SceneEndDeferred;
            return original;
        }
        if (mP2CategoryAdded != 0U) {
            if (mBuild->RemoveResourceCategoryPc != 0U && mBuild->SafeStringVtable != 0U) {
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
            // If RemoveResourceCategory could not be dispatched on this dying scene,
            // still prune any SceneHeap FileLoader entries and clear the tag before
            // SceneHeap is destroyed.
            PruneSceneCategoryIfNeeded(m);
        }
        if (mTick.Active() || mV3.Active()) {
            mEndPending = true;
            ++mStats.SceneEndDeferred;
            return original;
        }
        EndScene(m, true);
        return original;
    }

    template <typename Memory>
    void EndScene(Memory& m, bool byV8) noexcept {
        if (mScope.Depth() > 0U) {
            (void)mScope.EndFrame(m);
            SyncHapticMask();
        }
        RestoreGlobalPlayerToP1(m);
        if (byV8) {
            PruneSceneCategoryIfNeeded(m);
            if (mP2 != 0U) {
                ++mStats.SceneEnded;
            }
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

    // ------------------------------------------------------------ World Map P2 Follow
    template <typename Memory>
    uint32_t ReadMapPlayerNerve(Memory& m, uint32_t player) const noexcept {
        const uint32_t nk = player == 0U ? 0U : Word(m, player + 4U);
        if (nk == 0U) {
            return 0U;
        }
        const uint32_t next = Word(m, nk + kKeeperNextNerve);
        return next != 0U ? next : Word(m, nk + kKeeperNerve);
    }

    template <typename Memory>
    bool GuestCStringStartsWith(Memory& m, uint32_t strAddr, const char* prefix) const noexcept {
        if (strAddr == 0U || prefix == nullptr) {
            return false;
        }
        uint32_t cachedBase = 0xFFFFFFFFU;
        uint32_t cachedWord = 0U;
        for (std::size_t i = 0U; prefix[i] != '\0' && i < 64U; ++i) {
            const uint32_t byteAddr = strAddr + static_cast<uint32_t>(i);
            const uint32_t wordAddr = byteAddr & ~3U;
            if (wordAddr != cachedBase) {
                if (!Read(m, wordAddr, &cachedWord)) {
                    return false;
                }
                cachedBase = wordAddr;
            }
            const char c = static_cast<char>((cachedWord >> (8U * (byteAddr & 3U))) & 0xFFU);
            if (c != prefix[i]) {
                return false;
            }
        }
        return true;
    }

    template <typename Memory>
    void RestoreMapSaveFlag(Memory& m) noexcept {
        if (mMapV3FlagWritten) {
            (void)m.Write32(mMapV3Save + kSaveLuigiFlag, mMapV3OldFlagWord);
            mMapV3FlagWritten = false;
        }
        if (mMapV3FigureWritten) {
            (void)m.Write32(mMapV3Save + (kSaveFigure & ~3U), mMapV3OldFigureWord);
            mMapV3FigureWritten = false;
        }
    }

    template <typename Memory>
    uint32_t AbortMapV3(uint32_t* r, Memory& m) noexcept {
        RestoreMapSaveFlag(m);
        ++mStats.ChainFaults;
        return mMapV3.Finish(r, false);
    }

    // Hook A: PlayerModel::appear (vtable +0x0C) from CourseSelectPlayer::init.
    template <typename Memory>
    uint32_t OnMapAppear(uint32_t index, uint32_t* r, Memory& m) noexcept {
        const uint32_t original = mBuild->PlayerModelAppear.Original;
        if (index == kMapAppear) {
            if (!mEnabled || mBuild->CourseSelectAppearReturnPc == 0U ||
                r[14] != mBuild->CourseSelectAppearReturnPc || mMapV3.Active() ||
                mBuild->CourseSelectPlayerCtorPc == 0U || mBuild->CourseSelectPlayerInitPc == 0U ||
                mMapP2 != 0U || r[0] == 0U || r[4] == 0U || r[6] == 0U) {
                return original;
            }
            mMapV3P1 = r[4];
            mMapV3InitInfo = r[6];
            mMapV3NodeIdx = Word(m, mMapV3P1 + kMapCurNode);
            mMapV3P2 = 0U;
            mMapV3Save = 0U;
            mMapV3OldFlagWord = 0U;
            mMapV3FlagWritten = false;
            mMapV3CategoryAdded = 0U;
            if (!mMapV3.Begin(r, r[14], 16U)) {
                ++mStats.ChainFaults;
                return original;
            }
            const uint32_t a[] = {r[0]};
            return Call(mMapV3, r, original, kMapV3AfterP1Appear, a);
        }
        switch (index) {
            case kMapV3AfterP1Appear: {
                (void)mMapV3.Returned(r);
                const uint32_t a[] = {kCourseSelectPlayerSize};
                return Call(mMapV3, r, mBuild->OperatorNewHeapPc, kMapV3AfterAlloc, a);
            }
            case kMapV3AfterAlloc: {
                mMapV3P2 = mMapV3.Returned(r);
                if (mMapV3P2 == 0U) {
                    return mMapV3.Finish(r, false);
                }
                const uint32_t a[] = {mMapV3P2, mBuild->MarioCategoryStr, mMapV3NodeIdx, 800U};
                return Call(mMapV3, r, mBuild->CourseSelectPlayerCtorPc, kMapV3AfterCtor, a);
            }
            case kMapV3AfterCtor: {
                (void)mMapV3.Returned(r);
                return Call0(mMapV3, r, mBuild->GetGameDataHolderPc, kMapV3AfterHolder);
            }
            case kMapV3AfterHolder: {
                const uint32_t holder = mMapV3.Returned(r);
                if (holder == 0U) {
                    return 0U;
                }
                const uint32_t a[] = {holder};
                return Call(mMapV3, r, mBuild->GetCurrentSaveFilePc, kMapV3AfterSave, a);
            }
            case kMapV3AfterSave: {
                mMapV3Save = mMapV3.Returned(r);
                if (mMapV3Save == 0U || !Read(m, mMapV3Save + kSaveLuigiFlag, &mMapV3OldFlagWord)) {
                    return 0U;
                }
                const bool p1IsLuigi = (mMapV3OldFlagWord & 0xFFU) != 0U;
                const bool p2Luigi = !p1IsLuigi;
                mMapV3P1Luigi = p1IsLuigi;
                mMapV3P2Luigi = p2Luigi;
                const uint32_t flag = p2Luigi ? 1U : 0U;
                if (!m.Write32(mMapV3Save + kSaveLuigiFlag, (mMapV3OldFlagWord & ~0xFFU) | flag)) {
                    return 0U;
                }
                mMapV3FlagWritten = true;
                mMapV3FigureWritten = false;
                if (mLastP2CourseFigure <= 6U) {
                    const uint32_t figAddr = mMapV3Save + (kSaveFigure & ~3U);
                    const uint32_t figShift = 8U * (kSaveFigure & 3U);
                    if (Read(m, figAddr, &mMapV3OldFigureWord)) {
                        const uint32_t nextWord =
                            (mMapV3OldFigureWord & ~(0xFFU << figShift)) |
                            (static_cast<uint32_t>(mLastP2CourseFigure) << figShift);
                        if (m.Write32(figAddr, nextWord)) {
                            mMapV3FigureWritten = true;
                        }
                    }
                }
                const uint32_t partnerCat = p2Luigi ? mBuild->LuigiCategoryStr : mBuild->MarioCategoryStr;
                const uint32_t csHeap = CourseSelectResourceHeap(m);
                if (csHeap != 0U && partnerCat != 0U && mBuild->AddResourceCategoryPc != 0U &&
                    mBuild->RemoveResourceCategoryPc != 0U &&
                    mBuild->SafeStringVtable != 0U) {
                    const uint32_t s = mMapV3.Scratch();
                    if (m.Write32(s, mBuild->SafeStringVtable) && m.Write32(s + 4U, partnerCat)) {
                        mMapV3CategoryAdded = partnerCat;
                        mMapCategoryAdded = partnerCat;
                        mMapCategoryHeap = csHeap;
                        const uint32_t a[] = {s, 24U, csHeap};
                        return Call(mMapV3, r, mBuild->AddResourceCategoryPc, kMapV3AfterCategory, a);
                    }
                }
                const uint32_t a[] = {mMapV3P2, mMapV3InitInfo};
                return Call(mMapV3, r, mBuild->CourseSelectPlayerInitPc, kMapV3AfterInit, a);
            }
            case kMapV3AfterCategory: {
                (void)mMapV3.Returned(r);
                const uint32_t a[] = {mMapV3P2, mMapV3InitInfo};
                return Call(mMapV3, r, mBuild->CourseSelectPlayerInitPc, kMapV3AfterInit, a);
            }
            case kMapV3AfterInit: {
                (void)mMapV3.Returned(r);
                RestoreMapSaveFlag(m);
                sc::Vec3 p1InitPos{
                    static_cast<float>(static_cast<int32_t>(mMapV3NodeIdx)) * 800.0F,
                    0.0F,
                    0.0F,
                };
                if (const uint32_t p1Model = Word(m, mMapV3P1 + kMapPlayerModel); p1Model != 0U) {
                    if (const uint32_t p1t = TransAddr(m, p1Model); p1t != 0U) {
                        p1InitPos = ReadVec(m, p1t);
                    }
                }
                const sc::Vec3 initPos{p1InitPos.x - 86.0F, p1InitPos.y, p1InitPos.z};
                const uint32_t p2Model = Word(m, mMapV3P2 + kMapPlayerModel);
                if (p2Model != 0U) {
                    if (const uint32_t mt = TransAddr(m, p2Model); mt != 0U) {
                        (void)WriteVec(m, mt, initPos);
                    }
                }
                (void)WriteVec(m, mMapV3P2 + kMapTargetPos, initPos);
                mMapP1 = mMapV3P1;
                mMapP2 = mMapV3P2;
                mMapCategoryAdded = mMapV3CategoryAdded;
                mP1Luigi = mMapV3P1Luigi;
                mP2Luigi = mMapV3P2Luigi;
                mMapDirX = 1.0F;
                mMapHaveLastP1X = false;
                mMapSpecialHidden = false;
                const bool visible = Live();
                mMapP2Visible = visible;
                if (!visible && p2Model != 0U) {
                    if (const uint32_t deadFn = Virtual(m, p2Model, kLiveActorMakeDeadOff); deadFn != 0U) {
                        const uint32_t a[] = {p2Model};
                        return Call(mMapV3, r, deadFn, kMapV3AfterHide, a);
                    }
                }
                return mMapV3.Finish(r, false);
            }
            case kMapV3AfterHide: {
                (void)mMapV3.Returned(r);
                return mMapV3.Finish(r, false);
            }
            default:
                return 0U;
        }
    }

    uint32_t FinishMapTick(uint32_t* r) noexcept {
        mMapTickPendingNerve = 0U;
        (void)mMapTick.Finish(r, true);
        return mBuild->CourseSelectMove.Original;
    }

    uint32_t ContinueMapTickAfterVis(uint32_t* r) noexcept {
        if (mMapTickPendingNerve != 0U && mBuild->SetNervePc != 0U) {
            const uint32_t nrv = mMapTickPendingNerve;
            mMapTickPendingNerve = 0U;
            const uint32_t a[] = {mMapP2, nrv};
            return Call(mMapTick, r, mBuild->SetNervePc, kMapTickAfterSetNerve, a);
        }
        const uint32_t a[] = {mMapP2};
        return Call(mMapTick, r, mBuild->CourseSelectPlayerUpdatePc, kMapTickAfterUpdate, a);
    }

    // Hook B: CourseSelectScene::movement (vtable +0x18).
    template <typename Memory>
    uint32_t OnMapMove(uint32_t index, uint32_t* r, Memory& m) noexcept {
        const uint32_t original = mBuild->CourseSelectMove.Original;
        if (index == kMapMove) {
            const uint32_t scene = r[0];
            if (mMapP2 == 0U || mMapP1 == 0U || scene == 0U ||
                (Word(m, scene + kCourseSelectSceneLiveOffset) & 0xFFU) == 0U ||
                mMapV3.Active() || mMapTick.Active() || mMapDtor.Active() ||
                mBuild->CourseSelectPlayerUpdatePc == 0U) {
                return original;
            }
            const uint32_t p1Model = Word(m, mMapP1 + kMapPlayerModel);
            const uint32_t p2Model = Word(m, mMapP2 + kMapPlayerModel);
            if (p1Model == 0U || p2Model == 0U) {
                return original;
            }
            const uint32_t p1TransAddr = TransAddr(m, p1Model);
            const uint32_t p2TransAddr = TransAddr(m, p2Model);
            sc::Vec3 p1Pos{};
            bool worldJump = false;
            if (p1TransAddr != 0U) {
                p1Pos = ReadVec(m, p1TransAddr);
                if (mMapHaveLastP1X) {
                    const float dx = p1Pos.x - mMapLastP1X;
                    if (std::fabs(dx) > 200.0F) {
                        mMapDirX = 1.0F;
                        worldJump = true;
                    } else if (dx > 2.0F) {
                        mMapDirX = 1.0F;
                    } else if (dx < -2.0F) {
                        mMapDirX = -1.0F;
                    }
                }
                mMapLastP1X = p1Pos.x;
                mMapHaveLastP1X = true;
            }
            const uint32_t nrvWait = mBuild->CourseSelectNrvWait;
            const uint32_t nrvMove = nrvWait != 0U ? nrvWait + 0x04U : 0U;
            const uint32_t nrvActionLoop = nrvWait != 0U ? nrvWait + 0x0CU : 0U;
            const uint32_t nrvActionOnce = nrvWait != 0U ? nrvWait + 0x10U : 0U;
            const uint32_t nrvHide = nrvWait != 0U ? nrvWait + 0x20U : 0U;
            const uint32_t p1Nerve = ReadMapPlayerNerve(m, mMapP1);
            const bool p1InAction =
                nrvWait != 0U && (p1Nerve == nrvActionLoop || p1Nerve == nrvActionOnce);
            const uint32_t p1SpecAction = p1InAction ? Word(m, mMapP1 + kMapSpecAction) : 0U;
            uint32_t p1DeadWord = 0U;
            const bool p1ModelDead =
                Read(m, p1Model + (kActorDeadFlag & ~3U), &p1DeadWord) &&
                ((p1DeadWord >> (8U * (kActorDeadFlag & 3U))) & 0xFFU) != 0U;
            const bool p1HideDemo =
                p1ModelDead ||
                (nrvHide != 0U && p1Nerve == nrvHide) ||
                (p1InAction && p1SpecAction != 0U &&
                 (GuestCStringStartsWith(m, p1SpecAction, "DemoDokan") ||
                  GuestCStringStartsWith(m, p1SpecAction, "DemoMysteryBox") ||
                  GuestCStringStartsWith(m, p1SpecAction, "DemoChangePlayer")));
            const bool p1CheerDemo =
                p1InAction && p1SpecAction != 0U &&
                (GuestCStringStartsWith(m, p1SpecAction, "DemoStageStart") ||
                 GuestCStringStartsWith(m, p1SpecAction, "DemoStageEnd") ||
                 GuestCStringStartsWith(m, p1SpecAction, "Surprise"));
            mMapSpecialHidden = p1HideDemo;
            const bool wantVisible = Live() && !p1HideDemo;

            if (!wantVisible && !mMapP2Visible) {
                return original;
            }
            if (!mMapTick.Begin(r, r[14], 16U)) {
                ++mStats.ChainFaults;
                return original;
            }
            if (!wantVisible && mMapP2Visible) {
                mMapTickToggleShow = false;
                mMapTickPendingNerve = 0U;
                if (const uint32_t deadFn = Virtual(m, p2Model, kLiveActorMakeDeadOff); deadFn != 0U) {
                    const uint32_t a[] = {p2Model};
                    return Call(mMapTick, r, deadFn, kMapTickAfterToggleVis, a);
                }
                mMapP2Visible = false;
                return FinishMapTick(r);
            }

            // Visible (or transitioning to visible): update target, mirrors, distance, nerve.
            uint32_t desiredNerve = 0U;
            if (p1TransAddr != 0U) {
                const bool p1Running = (nrvMove != 0U && p1Nerve == nrvMove);
                const float followOffset = p1Running ? 62.0F : 86.0F;
                const sc::Vec3 target{p1Pos.x - mMapDirX * followOffset, p1Pos.y, p1Pos.z};
                (void)WriteVec(m, mMapP2 + kMapTargetPos, target);
                const uint32_t p1Fast = Word(m, mMapP1 + kMapFastMove) & 0xFFU;
                const uint32_t p2FastWord = Word(m, mMapP2 + kMapFastMove);
                (void)m.Write32(mMapP2 + kMapFastMove, (p2FastWord & ~0xFFU) | p1Fast);
                (void)m.Write32(mMapP2 + kMapWaitAction, Word(m, mMapP1 + kMapWaitAction));

                float dist = 0.0F;
                if (p2TransAddr != 0U) {
                    if (!mMapP2Visible || worldJump) {
                        (void)WriteVec(m, p2TransAddr, target);
                    } else {
                        const sc::Vec3 p2Pos = ReadVec(m, p2TransAddr);
                        dist = sc::Length(target - p2Pos);
                        if (dist > 1200.0F) {
                            (void)WriteVec(m, p2TransAddr, target);
                            dist = 0.0F;
                        }
                    }
                }
                const uint32_t p2Nerve = ReadMapPlayerNerve(m, mMapP2);
                if (p1CheerDemo && mBuild->SetNervePc != 0U) {
                    if (p2Nerve != p1Nerve || Word(m, mMapP2 + kMapSpecAction) != p1SpecAction) {
                        (void)m.Write32(mMapP2 + kMapSpecAction, p1SpecAction);
                        desiredNerve = p1Nerve;
                    }
                } else if (nrvWait != 0U && mBuild->SetNervePc != 0U) {
                    if (dist > 18.0F && (p2Nerve == nrvWait || p2Nerve == nrvActionLoop)) {
                        (void)m.Write32(mMapP2 + kMapMoveStep, 0U);
                        desiredNerve = nrvMove;
                    } else if (dist <= 18.0F && p2Nerve == nrvActionLoop) {
                        desiredNerve = nrvWait;
                    }
                }
            }
            mMapTickPendingNerve = desiredNerve;
            if (!mMapP2Visible) {
                mMapTickToggleShow = true;
                if (const uint32_t aliveFn = Virtual(m, p2Model, kLiveActorMakeAliveOff); aliveFn != 0U) {
                    const uint32_t a[] = {p2Model};
                    return Call(mMapTick, r, aliveFn, kMapTickAfterToggleVis, a);
                }
                mMapP2Visible = true;
            }
            return ContinueMapTickAfterVis(r);
        }
        switch (index) {
            case kMapTickAfterToggleVis: {
                (void)mMapTick.Returned(r);
                mMapP2Visible = mMapTickToggleShow;
                if (!mMapP2Visible) {
                    return FinishMapTick(r);
                }
                return ContinueMapTickAfterVis(r);
            }
            case kMapTickAfterSetNerve: {
                (void)mMapTick.Returned(r);
                const uint32_t a[] = {mMapP2};
                return Call(mMapTick, r, mBuild->CourseSelectPlayerUpdatePc, kMapTickAfterUpdate, a);
            }
            case kMapTickAfterUpdate: {
                (void)mMapTick.Returned(r);
                return FinishMapTick(r);
            }
            default:
                return 0U;
        }
    }

    // Hook C: CourseSelectScene::~CourseSelectScene (vtable +0x08).
    template <typename Memory>
    uint32_t OnMapDtor(uint32_t index, uint32_t* r, Memory& m) noexcept {
        const uint32_t original = mBuild->CourseSelectDtor.Original;
        if (index == kMapDtorAfterRemoveCategory) {
            (void)mMapDtor.Returned(r);
            (void)mMapDtor.Finish(r, true);
            PruneMapCategoryIfNeeded(m);
            ResetMap();
            return original;
        }
        if (mMapDtor.Active()) {
            return original;
        }
        if (mMapCategoryAdded != 0U) {
            if (mBuild->RemoveResourceCategoryPc != 0U && mBuild->SafeStringVtable != 0U) {
                if (mMapDtor.Begin(r, r[14], 16U)) {
                    const uint32_t s = mMapDtor.Scratch();
                    if (m.Write32(s, mBuild->SafeStringVtable) && m.Write32(s + 4U, mMapCategoryAdded)) {
                        const uint32_t a[] = {s};
                        return Call(mMapDtor, r, mBuild->RemoveResourceCategoryPc,
                                    kMapDtorAfterRemoveCategory, a);
                    }
                    (void)mMapDtor.Finish(r, true);
                }
            }
            PruneMapCategoryIfNeeded(m);
        }
        ResetMap();
        return original;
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
    uint32_t mRelearnNonP2 = 0U;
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
    HapticMaskCallback mHapticMaskCallback = nullptr;
    void* mHapticMaskContext = nullptr;
    uint8_t mLastHapticMask = 1U;
    uint8_t mLastEventPlayerMask = 1U;
    HookStats mStats{};

    sc::GuestScope mScope;
    sc::GuestCallChain mTick;
    sc::GuestCallChain mV3;
    sc::GuestCallChain mV8;
    sc::GuestCallChain mMapV3;
    sc::GuestCallChain mMapTick;
    sc::GuestCallChain mMapDtor;
    uint32_t mMapV3P1 = 0U;
    uint32_t mMapV3InitInfo = 0U;
    uint32_t mMapV3NodeIdx = 0U;
    uint32_t mMapV3P2 = 0U;
    uint32_t mMapV3Save = 0U;
    uint32_t mMapV3OldFlagWord = 0U;
    uint32_t mMapV3OldFigureWord = 0U;
    uint32_t mMapV3CategoryAdded = 0U;
    bool mMapV3FlagWritten = false;
    bool mMapV3FigureWritten = false;
    uint8_t mLastP2CourseFigure = 0xFFU;
    bool mMapV3P1Luigi = false;
    bool mMapV3P2Luigi = true;
    uint32_t mMapP1 = 0U;
    uint32_t mMapP2 = 0U;
    uint32_t mMapCategoryAdded = 0U;
    uint32_t mMapCategoryHeap = 0U;
    uint32_t mP2CategoryHeap = 0U;
    bool mP2CategoryOnSceneHeap = false;
    bool mMapP2Visible = false;
    bool mMapSpecialHidden = false;
    float mMapDirX = 1.0F;
    bool mMapHaveLastP1X = false;
    float mMapLastP1X = 0.0F;
    uint32_t mMapTickPendingNerve = 0U;
    bool mMapTickToggleShow = false;
    uint8_t mP2CategoryAdded = 0U; // 0 = none, 1 = Luigi, 2 = Mario
    uint32_t mV3Scene = 0U;
    uint32_t mV3Basis = 0U;
    uint32_t mV3P2 = 0U;
    uint32_t mV3Save = 0U;
    uint32_t mV3SeSystem = 0U;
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
    uint32_t mSeSystem = 0U;
    bool mSeSystemAsked = false;  // the tick asked the game for SeSystem after a load
    uint32_t mPitDeathActor = 0U;
    bool mPitDeathCanRespawn = false;
    bool mPitRespawnPending = false;
    bool mDeathRespawnInvulnPending = false;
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
    bool mBounceSaveFlagSwapped = false;
    uint32_t mBounceFlagSaved = 0U;
    ActorEmitterCache mP1Emitters{};
    ActorEmitterCache mP2Emitters{};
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
    sc::Vec3 mP2TrackPos{};        // Player 2 at the last camera call
    bool mP2TrackValid = false;
    uint8_t mWarpLeader = 0U;      // 0 = none, 1 = P1, 2 = P2
    float mWarpLeaderSec = 0.0F;   // active warp leader grace duration
    bool mWarpJumped = false;
    bool mP1WasBound = false;
    bool mP2WasBound = false;
    uint32_t mWarpCooldownSteps = 0U;
    uint32_t mActiveWarpObj = 0U;
    uint32_t mActiveWarpBinderOff = 0U;
    uint32_t mActiveWarpTouchTimerOff = 0U;
    uint32_t mItemStockWaitKeeper = 0U;
    uint32_t mReserveReqWaitFrames = 0U;
    uint32_t mActiveTelescope = 0U;
    uint32_t mV2PauseSavedLr = 0U;
    uint32_t mV2PauseCtrl = 0U;
    std::array<uint32_t, 2> mNonWarpBindObj{};
    struct TrampolineOwnerEntry {
        uint32_t Obj = 0U;
        uint32_t Owner = 0U;
        uint8_t Ttl = 0U;
    };
    std::array<TrampolineOwnerEntry, 8> mTrampolineOwners{};
    uint8_t mActiveTrampolineOwnerCount = 0U;
    struct TriggeredPlatformEntry {
        uint32_t Actor = 0U;
        uint32_t StandByNerve = 0U;
        sc::Vec3 InitialPos{};
        uint32_t TriggeredNerve = 0U;
        bool WaitingForBoth = false;
    };
    std::array<TriggeredPlatformEntry, 16> mTriggeredPlatforms{};
    uint8_t mTriggeredPlatformWaitingCount = 0U;
    struct FloorTriggeredPlatformEntry {
        uint32_t Actor = 0U;
        uint64_t P1TouchTick = 0U;
        uint64_t P2TouchTick = 0U;
    };
    std::array<FloorTriggeredPlatformEntry, 8> mFloorTriggeredPlatforms{};
    uint32_t mGoalPoleObj = 0U;
    uint32_t mGoalFirstActor = 0U;
    sc::Vec3 mGoalFirstPos{};
    uint32_t mGoalGraceSteps = 0U;
    bool mGoalGraceActive = false;
    bool mGoalCommitPending = false;
    uint32_t mGoalCommitTimeout = 0U;
    bool mGoalCommitted = false;
    float mGoalBestY = 0.0F;
    uint32_t mPendingBounceVictimActor = 0U;
    uint32_t mPendingBounceVictimDelay = 0U;
    uint8_t mStepHapticActivity = 0U;
    uint8_t mDspHapticMask = 1U;
    uint8_t mDspHapticHoldSteps = 0U;
    bool mPrevP1GroundedValid = false;
    bool mPrevP1Grounded = true;
    bool mPrevP2GroundedValid = false;
    bool mPrevP2Grounded = true;
    float mP1Activity = 0.0F;
    float mP2Activity = 0.0F;
    sc::Vec3 mCamScrollDir{1.0F, 0.0F, 0.0F};
    sc::Vec3 mPrevCamAnchor{};
    bool mHavePrevCamAnchor = false;
    float mCamScrollAccum = 0.0F;
    bool mCamScrollValid = false;
    uint8_t mP2CrouchJumpHold = 0U;
    uint32_t mP2CrouchJumpBits = 0U;
    bool mPrevP2CrouchHeld = false;
    bool mPrevP2JumpHeld = false;
    bool mGlobalPlayerSwappedToP2 = false;
    sc::Vec3 mP1SafeGroundPos{};
    bool mP1SafeGroundValid = false;
    sc::Vec3 mP2SafeGroundPos{};
    bool mP2SafeGroundValid = false;
    sc::Vec3 mReviveTargetPos{};
    bool mReviveTargetValid = false;
    bool mWipeoutWakeP1 = false;
    uint32_t mBubbleActor = 0U;
    bool mMirrorOk = false;      // Player 2's allocation has room for the guest copy
    bool mMirrorWritten = false; // mMirrorWords is what the guest copy holds
    bool mMirrorDirty = true;    // mirror write needed on next Update()
    bool mShadowCleared = false; // mShadow holds all-zero idle input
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
    uint32_t mHudSnapFromV6Frame = 0xFFFFFFFFU;
    bool mHudSnapEnabled = false;
    bool mHudSnapPort1Present = false;
    bool mHudSnapPort1Joined = false;
    bool mHudSnapPort1Connected = false;
    P2State mHudSnapP2State = P2State::None;
    bool mHudSnapP1Bubbled = false;
    bool mHudSnapModelHidden = false;
    BubbleReason mHudSnapBubbleReason = BubbleReason::None;
    uint32_t mHudSnapPopSeq = 0U;
    CoopHudSnapshot mHudSnapshot{};
};

} // namespace sm3dl::coop
