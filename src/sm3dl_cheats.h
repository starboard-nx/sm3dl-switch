#pragma once

// Optional, opt-in Super Mario 3D Land gameplay cheats (off by default).
//
// Activated via TitleHooks::Cheats when the player enables one or more rows
// under the Settings -> Cheats tab.
// When every cheat is off (and no cheat hooks are currently patched),
// Update() returns immediately without reading or writing guest RAM, keeping
// default gameplay and determinism bit-identical.
//
// Memory layout and symbol addresses verified from ARM32 disassembly of all
// 6 retail regions / 11 retail ROM revisions:
//   - Europe v0/Rev1/Rev2 (CTR-P-AREP) & Japan v0/Rev1/Rev2 (CTR-P-AREJ)
//   - North America v0/Rev1 (CTR-P-AREE, exact -8 code delta, identical rodata/data)
//   - Korea v0 (CTR-P-AREK), Taiwan v0 (CTR-P-AREW), China v0 (CTR-N-JREC)
//   app        = *(uint32_t*)0x003E23C4
//   gameSys    = *(*(*(*(app + 0x14) + 0x1C) + 0x90) + 0x1B0)
//   holder     = *(gameSys + 0x20)   // GameDataHolder
//   fileArray  = *(holder + 0x04)
//   slot       = *(holder + 0x08)    // active save slot 0..2
//   file       = fileArray + slot * 0x60
//   sceneState = *(gameSys + 0x24)   // GameDataSceneState
//   worldList  = *(gameSys + 0x28)   // WorldList
//
// Verified fields:
//   file       + 0x08 : uint8_t     reserve item ID
//   file       + 0x3E : int16_t     lives (0..1110)
//   sceneState + 0x08 : int32_t     course reserve item ID
//   sceneState + 0x0F : uint8_t[3]  Star Medal already-collected flags (index 0..2)
//   sceneState + 0x18 : int32_t     remaining course timer ticks (22 ticks/s, max 0x55DA)
//   sceneState + 0x20 : const char* mStageName (0 outside courses)
//   sceneState + 0x24 : int32_t     0-based flat course index
//
// Runtime vtable hooks (all signature-verified and restored when turned off):
//   1. CounterTimeLimit::vtable[3] (LayoutActor::movement):
//      Toggles bit 0 (FLAG_VISIBLE) on mRootPane (+0xB7) while "Freeze + hide"
//      is selected, hiding the course timer HUD cleanly and restoring it
//      immediately when switched back to "Freeze" or "off".
//   2. PartsModel::vtable[6] (makeActorDead) inside ItemStockLayout::ctor:
//      Pre-declares the stage's SuperStar pool in ItemGenerator (SceneObj 10),
//      initialises two dead BlockPropeller actors, and builds genuine 3D
//      SuperStar and BlockPropeller HUD PartsModel icons registered in the
//      ItemStock executor category.
//   3. ItemStockLayout::vtable[3] (LayoutActor::movement):
//      Keeps the reserve slot continuously refilled after each drop (once
//      ItemStockLayout returns to NrvNoItem) and swaps the displayed 3D icon
//      live mid-course, including the genuine 3D Super Star and Propeller Box
//      models inside the native reserve circle.
//   4. KinokoSuper::ItemActor vtable[1] (appearFromStock), guarded by the
//      exact return address inside ItemStock::useStockItem:
//      Redirects reserve drops for Super Star (6) and Propeller Box (7) to
//      appearSuperStar() (with a PlayerSuperStar fallback if toggled mid-course)
//      or spawns and equips one of the stage's BlockPropeller actors onto Mario.
//   5. PlayerNoDamage::vtable[7] (isNoDamage):
//      Returns 1 for enemy/spike/knockback callers while Invincible is active,
//      tail-branching to the original isNoDamage() for PlayerBlink so Mario
//      does not blink continuously (pits, lava, and poison bypass natively).
//   6. StageResult NrvAppear/NrvCountDown/NrvEnd::vtable[0] (execute):
//      StageResult owns separate LayoutActor("CounterCoin") (+0x10) and
//      LayoutActor("CounterTimeLimit") (+0x14) instances for the yellow Course
//      Clear curtain tally. While "Freeze + hide" is active, keeps only the
//      result CounterTimeLimit (+0x14) hidden (leaving CounterCoin visible on
//      the yellow curtain) and advances NrvCountDown straight to
//      NrvCountDownEndWait so no frozen timer-to-coin bonus countdown runs.
//   7. CoinCollect::kill vtable slot (read-only repeat Star Medal event):
//      Armed once alongside StageInit (zero per-frame overhead when cheats are
//      off). When invoked from CoinCollect::receiveMsg for a medal already
//      collected in GameDataSceneState (+0x0F + mCoinId), publishes a monotonic
//      (seq << 2) | coinId event for the host HUD pulse and tail-branches to
//      the original kill().
//
// Unknown builds fail signature verification and are left untouched.

#include "starboard_build_signature.h"
#include "starboard_title_hooks.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <string_view>

namespace Sm3dlSwitch {

struct Sm3dlCheatConfig {
    bool InfiniteLives = false;
    bool FreezeTimer = false;
    bool HideTimer = false;
    // 0 = off; 1..5 = native reserve item IDs; 6 = Super Star; 7 = Propeller Box;
    // 8 = P-Wing (native reserve item ID 6, PatapataWing).
    uint8_t ReserveItem = 0U;
    // Optional Display setting (off by default): keeps the course coin counter
    // visible during gameplay instead of fading out between coin pickups.
    bool AlwaysShowCoins = false;
    // Optional Controls setting: bypasses 3D Land's built-in 8-way directional
    // stick snapping by promoting PlayerInput's pre-snap 360-degree world move
    // vector (+0x1C) into the active move vector (+0x10) right after input update.
    bool AnalogMovement = false;
    bool Invincible = false;

    [[nodiscard]] constexpr bool AnyEnabled() const noexcept {
        return InfiniteLives || FreezeTimer || HideTimer || ReserveItem != 0U ||
               AlwaysShowCoins || AnalogMovement || Invincible;
    }
};

class Sm3dlCheats {
  public:
    static constexpr uint32_t kAppGlobalPtr = 0x003E23C4U;
    static constexpr uint32_t kFileStride = 0x60U;
    static constexpr uint32_t kMaxSaveSlots = 3U;
    static constexpr int16_t kMinInfiniteLives = 99;
    static constexpr int16_t kMaxLives = 1110;
    static constexpr int32_t kMaxTimerTicks = 0x55DA;

    static constexpr uint8_t kReserveMushroom = 1U;
    static constexpr uint8_t kNativePatapataWing = 6U;
    static constexpr uint8_t kReserveSuperStar = 6U;
    static constexpr uint8_t kReservePropellerBox = 7U;
    static constexpr uint8_t kReservePatapataWing = 8U;
    static constexpr uint8_t kMaxReserveItem = kReservePatapataWing;

    [[nodiscard]] static constexpr uint8_t NativeReserveSlot(uint8_t reserveItem) noexcept {
        if (reserveItem == kReservePatapataWing) return kNativePatapataWing;
        if (reserveItem == kReserveSuperStar || reserveItem == kReservePropellerBox) {
            return kReserveMushroom;
        }
        return reserveItem;
    }

    // Guest heap bounds (linear heap + application heap).
    static constexpr uint32_t kHeapMin = 0x08000000U;
    static constexpr uint32_t kHeapMax = 0x1C000000U;

    // Synthetic hook PCs outside valid 3DS code/RAM ranges (distinct from
    // CtrWidescreenFrustum's 0xFFFF0100..0xFFFF0108 range).
    static constexpr uint32_t kStageInitPrePc = 0xFFFF0200U;
    static constexpr uint32_t kStageInitAfterDeadPc = 0xFFFF0204U;
    static constexpr uint32_t kStageInitAfterGetGenPc = 0xFFFF0208U;
    static constexpr uint32_t kStageInitAfterGetStockPc = 0xFFFF020CU;
    static constexpr uint32_t kStageInitAfterDeclStarPc = 0xFFFF0210U;
    static constexpr uint32_t kStageInitAfterNewPropPc = 0xFFFF0214U;
    static constexpr uint32_t kStageInitAfterCtorPropPc = 0xFFFF0218U;
    static constexpr uint32_t kStageInitAfterInitPropPc = 0xFFFF021CU;

    static constexpr uint32_t kReserveDropPrePc = 0xFFFF0220U;
    static constexpr uint32_t kReserveDropPostPc = 0xFFFF0224U;
    static constexpr uint32_t kReserveDropAfterSetTransPc = 0xFFFF0228U;
    static constexpr uint32_t kReserveDropAfterGetPlayerPc = 0xFFFF022CU;
    static constexpr uint32_t kReserveDropAfterPropAppearPc = 0xFFFF0230U;
    static constexpr uint32_t kReserveDropAfterPropVelPtrPc = 0xFFFF0234U;

    static constexpr uint32_t kStageInitAfterFindKinokoResPc = 0xFFFF0238U;
    static constexpr uint32_t kStageInitAfterGetItemStockBymlPc = 0xFFFF023CU;
    static constexpr uint32_t kStageInitAfterBymlIterPc = 0xFFFF0240U;
    static constexpr uint32_t kStageInitAfterNewIconPc = 0xFFFF0244U;
    static constexpr uint32_t kStageInitAfterCtorIconPc = 0xFFFF0248U;
    static constexpr uint32_t kStageInitAfterPoseIconPc = 0xFFFF024CU;
    static constexpr uint32_t kStageInitAfterModelIconPc = 0xFFFF0250U;
    static constexpr uint32_t kStageInitAfterAnimIconPc = 0xFFFF0254U;
    static constexpr uint32_t kStageInitAfterExecIconPc = 0xFFFF0258U;
    static constexpr uint32_t kStageInitAfterDeadIconPc = 0xFFFF025CU;

    static constexpr uint32_t kTimerLayoutMovementPc = 0xFFFF0260U;
    static constexpr uint32_t kItemStockMovementPrePc = 0xFFFF0264U;
    static constexpr uint32_t kItemStockAfterSetItemPc = 0xFFFF0268U;
    static constexpr uint32_t kItemStockAfterBladesPc = 0xFFFF026CU;
    static constexpr uint32_t kCoinCounterKeepAlivePc = 0xFFFF0270U;
    static constexpr uint32_t kReserveDropAfterGetStarGenPc = 0xFFFF0274U;
    static constexpr uint32_t kReserveDropAfterTryGetStarPc = 0xFFFF0278U;
    static constexpr uint32_t kReserveDropAfterPropOnCollidePc = 0xFFFF027CU;
    static constexpr uint32_t kReserveDropAfterPropInvColPc = 0xFFFF0280U;
    static constexpr uint32_t kPropellerAttackSensorPc = 0xFFFF0284U;
    static constexpr uint32_t kPropellerReceiveMsgPc = 0xFFFF0288U;
    static constexpr uint32_t kHookPlayerNoDamageIsNoDamagePc = 0xFFFF028CU;
    static constexpr uint32_t kStageResultAppearPc = 0xFFFF0290U;
    static constexpr uint32_t kStageResultCountDownPc = 0xFFFF0294U;
    static constexpr uint32_t kStageResultEndPc = 0xFFFF0298U;
    static constexpr uint32_t kCoinCollectKillPc = 0xFFFF029CU;
    static constexpr uint32_t kHookAnalogPlayerControlPc = 0xFFFF02A0U;
    static constexpr uint32_t kHookAnalogPostInputPc = 0xFFFF02A4U;
    static constexpr uint32_t kHookViewCtrlAreaIsInVolumePc = 0xFFFF02A8U;
    static constexpr uint32_t kHookViewCtrlAreaIsInVolumePostPc = 0xFFFF02ACU;

    // Global sticky ViewCtrlArea hysteresis (applied inside ClippingDirector::execute
    // -> ViewCtrlArea::update -> AreaObj::isInVolume across all stages).
    // 31 of 151 SM3DL stages (e.g. ProperaBlockStage, SkyPatanStage, KoopaThirdStage,
    // UpUpLandStage, DownHillStage) place distant vista actors (14,000..25,700 units)
    // under ViewCtrlArea boxes so ClippingActorInfo::judgeClipping passes an infinite
    // far-clip flag (s2 = -1.0f). Stepping past a box lip or Propeller-jumping
    // vertically out of a ViewCtrlArea drops those actors back to CtrWidescreenFrustum's
    // 13,000-unit (or 6,500-unit heavy) far plane and pops them out in a single frame.
    // Holding previously entered ViewCtrlAreas active within a local grace envelope
    // around Mario's last inside position eliminates pop-out on every stage while
    // leaving mFrustum->mFar untouched and never activating unvisited rooms.
    static constexpr uint32_t kViewCtrlFrameMagic = 0x53425643U; // "SBVC"
    static constexpr uint32_t kViewCtrlFrameBytes = 16U;
    static constexpr uint32_t kVfSavedLr = 0x00U;
    static constexpr uint32_t kVfAreaPtr = 0x04U;
    static constexpr uint32_t kVfPlayerPosPtr = 0x08U;
    static constexpr uint32_t kVfMagic = 0x0CU;
    static constexpr size_t kMaxStickyViewCtrlAreas = 32U;
    static constexpr float kViewCtrlStickyHorizRadius = 1500.0F;
    static constexpr float kViewCtrlStickyHorizRadiusSq =
        kViewCtrlStickyHorizRadius * kViewCtrlStickyHorizRadius;
    static constexpr float kViewCtrlStickyUpMargin = 4500.0F;
    static constexpr float kViewCtrlStickyDownMargin = 600.0F;

    static constexpr uint32_t kStagePollIntervalTicks = 15U;
    static constexpr uint32_t kStageNameRingSlots = 8U;
    static constexpr uint32_t kMaxWorlds = 32U;
    static constexpr uint32_t kMaxStagesPerWorld = 32U;

    static constexpr uint32_t kStageFrameMagic = 0x53425349U; // "SBSI"
    static constexpr uint32_t kStageFrameBytes = 320U;
    static constexpr uint32_t kDropFrameMagic = 0x53425244U;  // "SBRD"
    static constexpr uint32_t kDropFrameBytes = 48U;
    static constexpr uint32_t kStockFrameMagic = 0x53424953U; // "SBIS"
    static constexpr uint32_t kStockFrameBytes = 24U;
    static constexpr uint32_t kBlockPropellerSize = 124U;
    static constexpr uint32_t kPartsModelSize = 96U;
    static constexpr size_t kBlockPropellerPoolCount = 2U;
    static constexpr uint32_t kCustomIconCount = 3U;

    // Guest stack frame offsets for kStageInitPrePc (320 bytes, 8-byte aligned).
    static constexpr uint32_t kSfArgBlendNum = 0x00U;      // [sp+0] for initActorModelKeeper
    static constexpr uint32_t kSfArgSuffix = 0x04U;        // [sp+4] for initActorModelKeeper
    static constexpr uint32_t kSfSavedLr = 0x08U;
    static constexpr uint32_t kSfParentInitInfo = 0x0CU;
    static constexpr uint32_t kSfItemGen = 0x10U;
    static constexpr uint32_t kSfItemStock = 0x14U;
    static constexpr uint32_t kSfCurActor = 0x18U;
    static constexpr uint32_t kSfLoopIdx = 0x1CU;
    static constexpr uint32_t kSfSavedR4 = 0x20U;
    static constexpr uint32_t kSfSavedR5 = 0x24U;
    static constexpr uint32_t kSfMagic = 0x28U;
    static constexpr uint32_t kSfEmptyByml = 0x2CU;        // 8 bytes
    static constexpr uint32_t kSfLocalInitInfo = 0x34U;    // 24 bytes
    static constexpr uint32_t kSfStockBymlIter = 0x4CU;    // 8 bytes
    static constexpr uint32_t kSfSafeStr = 0x54U;          // 8 bytes {vtable, cstr}
    static constexpr uint32_t kSfStrObjKinoko = 0x60U;     // "ObjectData/KinokoSuper"
    static constexpr uint32_t kSfStrInitStock = 0x78U;     // "InitActor_ItemStock"
    static constexpr uint32_t kSfStrObjStar = 0x8CU;       // "ObjectData/SuperStar"
    static constexpr uint32_t kSfStrObjProp = 0xA4U;       // "ObjectData/BlockPropeller"
    static constexpr uint32_t kSfStrExecCat = 0xC0U;       // Shift-JIS executor category
    static constexpr uint32_t kSfStrWaitItem = 0xD8U;      // "WaitItem"
    static constexpr uint32_t kSfStrObjPropBlades = 0xE4U; // "ObjectData/BlockPropellerPropeller"
    static constexpr uint32_t kSfStrStock = 0x108U;        // "Stock"

    struct BuildInfo {
        std::array<std::array<uint32_t, 2>, 8> Words{};
        uint32_t AppGlobalPtr = kAppGlobalPtr;
        uint32_t PartsMakeActorDeadSlot = 0U;
        uint32_t PartsMakeActorAlivePc = 0U;
        uint32_t PartsMakeActorDeadPc = 0U;
        uint32_t ItemStockLayoutPartsDeadRetPc = 0U;
        uint32_t KinokoAppearFromStockSlot = 0U;
        uint32_t KinokoAppearFromStockPc = 0U;
        uint32_t UseStockItemAfterMushroomPc = 0U;
        uint32_t GetSceneObjPc = 0U;
        uint32_t DeclareSuperStarPc = 0U;
        uint32_t TryGetSuperStarPc = 0U;
        uint32_t SuperStarAppearForwardPc = 0U;
        uint32_t OperatorNewPc = 0U;
        uint32_t BlockPropellerCtorPc = 0U;
        uint32_t InitActorPc = 0U;
        uint32_t SetTransPc = 0U;
        uint32_t InvalidateCollisionPartsPc = 0U;
        uint32_t OnCollidePc = 0U;
        uint32_t GetVelocityPtrPc = 0U;
        uint32_t BlockPropellerAppearPc = 0U;
        uint32_t BlockPropellerNrvAppear = 0U;
        uint32_t BlockPropellerNrvWait = 0U;
        uint32_t BlockPropellerVtable = 0U;
        uint32_t BlockPropellerAttackSensorSlot = 0U;
        uint32_t BlockPropellerAttackSensorPc = 0U;
        uint32_t BlockPropellerReceiveMsgSlot = 0U;
        uint32_t BlockPropellerReceiveMsgPc = 0U;
        uint32_t WaitCollisionStr = 0U;
        uint32_t GetPlayerActorPc = 0U;
        uint32_t PlayerSuperStarStartPc = 0U;
        uint32_t SafeStringVtable = 0U;
        uint32_t ItemStockNameStr = 0U;
        uint32_t BlockPropellerStr = 0U;
        uint32_t SuperStarStr = 0U;
        uint32_t KinokoSuperStr = 0U;
        uint32_t CounterTimeLimitMovementSlot = 0U;
        uint32_t CounterTimeLimitVtable = 0U;
        uint32_t ItemStockLayoutMovementSlot = 0U;
        uint32_t LayoutActorMovementPc = 0U;
        uint32_t ItemStockLayoutSetItemPc = 0U;
        uint32_t ItemStockNrvNoItem = 0U;
        uint32_t ItemStockNrvInitStock = 0U;
        uint32_t ItemStockNrvWait = 0U;
        uint32_t ItemStockNrvDisablePatapataWing = 0U;
        uint32_t FindOrCreateResourcePc = 0U;
        uint32_t TryGetBymlFromArcNamePc = 0U;
        uint32_t ByamlIterCtorPc = 0U;
        uint32_t PartsModelCtorPc = 0U;
        uint32_t InitActorPoseTrsvPc = 0U;
        uint32_t InitActorModelKeeperPc = 0U;
        uint32_t TryStartSklAnimIfExistPc = 0U;
        uint32_t RegisterExecutorPc = 0U;
        // CoinCounterController nerve vtable[0] (execute) slots + CounterCoin::appear().
        uint32_t CoinCounterNrvAppearSlot = 0U;
        uint32_t CoinCounterNrvAppearPc = 0U;
        uint32_t CoinCounterNrvWaitSlot = 0U;
        uint32_t CoinCounterNrvWaitPc = 0U;
        uint32_t CoinCounterNrvHideSlot = 0U;
        uint32_t CoinCounterNrvHidePc = 0U;
        uint32_t CoinCounterCtrlVtable = 0U;
        uint32_t CoinCounterNrvWait = 0U;
        uint32_t CoinCounterNrvHide = 0U;
        uint32_t CounterCoinNrvWaitHide = 0U;
        uint32_t CounterCoinAppearPc = 0U;
        // PlayerNoDamage::vtable[7] (isNoDamage) + PlayerBlink caller return PC.
        uint32_t PlayerNoDamageIsNoDamageSlot = 0U;
        uint32_t PlayerNoDamageIsNoDamageOrigPc = 0U;
        uint32_t PlayerBlinkIsNoDamageRetPc = 0U;
        // CounterTimeLimit NrvStop + StageResult (Course Clear curtain) nerve slots.
        uint32_t CounterTimeLimitNrvStop = 0U;
        uint32_t StageResultVtable = 0U;
        uint32_t StageResultNrvAppearSlot = 0U;
        uint32_t StageResultNrvAppearPc = 0U;
        uint32_t StageResultNrvCountDownSlot = 0U;
        uint32_t StageResultNrvCountDownPc = 0U;
        uint32_t StageResultNrvCountDownEndWait = 0U;
        uint32_t StageResultNrvEndSlot = 0U;
        uint32_t StageResultNrvEndPc = 0U;
        // CoinCollect::kill vtable slot + CoinCollect::receiveMsg caller return PC.
        uint32_t CoinCollectKillSlot = 0U;
        uint32_t CoinCollectKillOrigPc = 0U;
        uint32_t CoinCollectReceiveMsgKillRetPc = 0U;
        // PlayerActor::control vtable slot + PlayerActor+0x98 vtable[7] (first
        // virtual call after PlayerInput::update inside PlayerActor::control).
        uint32_t PlayerControlSlot = 0U;
        uint32_t PlayerControlOrigPc = 0U;
        uint32_t AnalogPostInputSlot = 0U;
        uint32_t AnalogPostInputOrigPc = 0U;
        // AreaObj::vtable[3] (isInVolume) + exact return PCs from ViewCtrlArea::update
        // and ClippingDirector::execute for long-vista course far-clip expansion.
        uint32_t AreaObjIsInVolumeSlot = 0U;
        uint32_t AreaObjIsInVolumeOrigPc = 0U;
        uint32_t ViewCtrlAreaUpdateRetPc = 0U;
        uint32_t ClippingDirectorAfterViewCtrlPc = 0U;
    };

    static constexpr std::array<BuildInfo, 3> kKnownBuilds{{
        // Europe v0 (CTR-P-AREP) and Japan v0 (CTR-P-AREJ).
        {
            {{
                {0x0028E694U, 0x003E23C4U}, // getApplication global pointer
                {0x002913D8U, 0xE59001B0U}, // ldr r0, [r0, #0x1B0] (GameSystem)
                {0x002913DCU, 0xE5900020U}, // ldr r0, [r0, #0x20]  (GameDataHolder)
                {0x0025BB70U, 0xE5900024U}, // ldr r0, [r0, #0x24]  (GameDataSceneState)
                {0x0025BB50U, 0xE1C000D4U}, // ldrd r0, [r0, #4]    (fileArray, slot)
                {0x0025B858U, 0xE5900018U}, // ldr r0, [r0, #0x18]  (remaining course timer)
                {0x0025B5E4U, 0xE3A02063U}, // mov r2, #99          (coin clamp)
                {0x00138C54U, 0xE1D013FEU}, // ldrsh r1, [r0, #0x3E] (lives)
            }},
            0x003E23C4U, // getApplication global pointer
            0x003D7994U, // PartsModel::vtable[6] (makeActorDead)
            0x0027EA40U, // LiveActor::makeActorAlive (PartsModel::vtable[4])
            0x0027D250U, // LiveActor::makeActorDead
            0x00158B0CU, // return PC inside ItemStockLayout::ctor loop
            0x003C62C0U, // KinokoSuper::ItemActor vtable[1] (appearFromStock)
            0x00376C0CU, // KinokoSuper::appearFromStock thunk
            0x0018ACA0U, // return PC inside ItemStock::useStockItem after appearMushroom
            0x002775C0U, // al::getSceneObj
            0x0011C008U, // ItemGenerator::declareSuperStar
            0x00226344U, // ItemGenerator::tryGetSuperStar
            0x00377B50U, // SuperStar::ItemActor::vtable[2] (appearPopUpForward)
            0x002932B0U, // operator new(size_t)
            0x001534F0U, // BlockPropeller::BlockPropeller(const sead::SafeString&)
            0x0027EE64U, // al::initActor(LiveActor*, const ActorInitInfo&)
            0x0027F394U, // al::setTrans(LiveActor*, const Vector3f&)
            0x00272918U, // al::invalidateCollisionParts(LiveActor*, const char*)
            0x0027AF08U, // al::onCollide(LiveActor*)
            0x00272DC0U, // al::getVelocityPtr(LiveActor*)
            0x00152AD4U, // BlockPropeller::appear
            0x003F2B08U, // BlockPropeller NrvAppear singleton
            0x003F2B0CU, // BlockPropeller NrvWait singleton
            0x003C9364U, // BlockPropeller primary vtable
            0x003C9394U, // BlockPropeller::vtable[12] (attackSensor)
            0x00152984U, // BlockPropeller::attackSensor (bx lr)
            0x003C9398U, // BlockPropeller::vtable[13] (receiveMsg)
            0x0015282CU, // BlockPropeller::receiveMsg
            0x003BEF54U, // "Wait" collision part name
            0x00189160U, // getPlayerActor
            0x0019F84CU, // PlayerSuperStar::start
            0x003D9C3CU, // sead::SafeStringBase<char> vtable
            0x0018A9ACU, // ItemStock Shift-JIS owner name
            0x00152A7CU, // "BlockPropeller"
            0x003E03B4U, // "SuperStar"
            0x003DB5B2U, // "KinokoSuper"
            0x003CCB1CU, // CounterTimeLimit::vtable[3] (LayoutActor::movement)
            0x003CCB10U, // CounterTimeLimit primary vtable
            0x003C9D54U, // ItemStockLayout::vtable[3] (LayoutActor::movement)
            0x001BE04CU, // LayoutActor::movement
            0x00158984U, // ItemStockLayout::setItem
            0x003F10C8U, // ItemStockLayout NrvNoItem
            0x003F10D0U, // ItemStockLayout NrvInitStock
            0x003F10D4U, // ItemStockLayout NrvWait
            0x003F10E4U, // ItemStockLayout NrvDisablePatapataWing
            0x00243260U, // al::findOrCreateResource
            0x00290640U, // al::tryGetBymlFromArcName
            0x002905F0U, // al::ByamlIter::ByamlIter(const uint8_t*)
            0x0027FE9CU, // PartsModel::PartsModel(const char*)
            0x00270AB0U, // al::initActorPoseTRSV
            0x001E7F7CU, // al::initActorModelKeeper
            0x0024FD4CU, // al::tryStartSklAnimIfExist
            0x002627A4U, // al::registerExecutor
            0x003B7A68U, // CoinCounterController NrvAppear::vtable[0] (execute)
            0x00369C9CU, // CoinCounterController::exeAppear thunk (120-frame coin pickup hold)
            0x003B7A78U, // CoinCounterController NrvWait::vtable[0] (execute)
            0x00369C3CU, // CoinCounterController::exeWait thunk (idle show)
            0x003B7A88U, // CoinCounterController NrvHide::vtable[0] (execute)
            0x00369BB0U, // CoinCounterController::exeHide thunk
            0x003CE660U, // CoinCounterController primary vtable
            0x003F17C4U, // CoinCounterController NrvWait singleton
            0x003F17C8U, // CoinCounterController NrvHide singleton
            0x003F17BCU, // CounterCoin NrvWaitHide singleton
            0x0012B924U, // CounterCoin::appear
            0x003D095CU, // PlayerNoDamage::vtable[7] (isNoDamage)
            0x0032E3B0U, // PlayerNoDamage::isNoDamage
            0x00181F34U, // PlayerBlink return PC after isNoDamage()
            0x003F115CU, // CounterTimeLimit NrvStop singleton
            0x003CE674U, // StageResult primary vtable
            0x003B22CCU, // StageResult NrvAppear::vtable[0] (execute)
            0x0018CA9CU, // StageResult::exeAppear
            0x003B22DCU, // StageResult NrvCountDown::vtable[0] (execute)
            0x00369DE8U, // StageResult::exeCountDown
            0x003F1120U, // StageResult NrvCountDownEndWait singleton
            0x003B22FCU, // StageResult NrvEnd::vtable[0] (execute)
            0x00369D18U, // StageResult::exeEnd
            0x003C5B18U, // CoinCollect::kill vtable slot
            0x0027EBF0U, // CoinCollect::kill
            0x0012AB18U, // CoinCollect::receiveMsg return PC after kill()
            0x003C6874U, // PlayerActor::control vtable slot
            0x00132704U, // PlayerActor::control
            0x003CF160U, // PlayerActor+0x98 vtable[7] (post-PlayerInput::update)
            0x0032CE0CU, // PlayerActor+0x98 vtable[7] original
            0x003D7944U, // AreaObj::vtable[3] (isInVolume)
            0x00337030U, // AreaObj::isInVolume
            0x001C2B54U, // ViewCtrlArea::update return PC after isInAreaPos
            0x001DC310U, // ClippingDirector::execute return PC after ViewCtrlArea::update
        },
        // North America v0.3.0 (CTR-P-AREE): code 8 bytes lower, identical globals/vtables.
        {
            {{
                {0x0028E68CU, 0x003E23C4U},
                {0x002913D0U, 0xE59001B0U},
                {0x002913D4U, 0xE5900020U},
                {0x0025BB68U, 0xE5900024U},
                {0x0025BB48U, 0xE1C000D4U},
                {0x0025B850U, 0xE5900018U},
                {0x0025B5DCU, 0xE3A02063U},
                {0x00138C4CU, 0xE1D013FEU},
            }},
            0x003E23C4U,
            0x003D7994U,
            0x0027EA38U,
            0x0027D248U,
            0x00158B04U,
            0x003C62C0U,
            0x00376C04U,
            0x0018AC98U,
            0x002775B8U,
            0x0011C000U,
            0x0022633CU,
            0x00377B48U,
            0x002932A8U,
            0x001534E8U,
            0x0027EE5CU,
            0x0027F38CU,
            0x00272910U,
            0x0027AF00U,
            0x00272DB8U,
            0x00152ACCU,
            0x003F2B08U,
            0x003F2B0CU,
            0x003C9364U,
            0x003C9394U,
            0x0015297CU,
            0x003C9398U,
            0x00152824U,
            0x003BEF54U,
            0x00189158U,
            0x0019F844U,
            0x003D9C3CU,
            0x0018A9A4U,
            0x00152A74U,
            0x003E03B4U,
            0x003DB5B2U,
            0x003CCB1CU,
            0x003CCB10U,
            0x003C9D54U,
            0x001BE044U,
            0x0015897CU,
            0x003F10C8U,
            0x003F10D0U,
            0x003F10D4U,
            0x003F10E4U,
            0x00243258U,
            0x00290638U,
            0x002905E8U,
            0x0027FE94U,
            0x00270AA8U,
            0x001E7F74U,
            0x0024FD44U,
            0x0026279CU,
            0x003B7A68U,
            0x00369C94U,
            0x003B7A78U,
            0x00369C34U,
            0x003B7A88U,
            0x00369BA8U,
            0x003CE660U,
            0x003F17C4U,
            0x003F17C8U,
            0x003F17BCU,
            0x0012B91CU,
            0x003D095CU,
            0x0032E3A8U,
            0x00181F2CU,
            0x003F115CU,
            0x003CE674U,
            0x003B22CCU,
            0x0018CA94U,
            0x003B22DCU,
            0x00369DE0U,
            0x003F1120U,
            0x003B22FCU,
            0x00369D10U,
            0x003C5B18U,
            0x0027EBE8U,
            0x0012AB10U,
            0x003C6874U,
            0x001326FCU,
            0x003CF160U,
            0x0032CE04U,
            0x003D7944U, // AreaObj::vtable[3] (isInVolume)
            0x00337028U, // AreaObj::isInVolume (USA -8 delta)
            0x001C2B4CU, // ViewCtrlArea::update return PC after isInAreaPos
            0x001DC308U, // ClippingDirector::execute return PC after ViewCtrlArea::update
        },
        // Korea v0 (CTR-P-AREK), Taiwan v0 (CTR-P-AREW), and China v0 (CTR-N-JREC).
        {
            {{
                {0x0028D6C8U, 0x003E8D30U},
                {0x00290718U, 0xE59001B0U},
                {0x0029071CU, 0xE5900020U},
                {0x0025AFD8U, 0xE5900024U},
                {0x0025AFB8U, 0xE1C000D4U},
                {0x0025ACC0U, 0xE5900018U},
                {0x0025AA4CU, 0xE3A02063U},
                {0x001391CCU, 0xE1D013FEU},
            }},
            0x003E8D30U,
            0x003D6BD0U,
            0x0027DE54U,
            0x0027C888U,
            0x001590ECU,
            0x003C54F0U,
            0x00375280U,
            0x0018B4B4U,
            0x00276BECU,
            0x0011C2F4U,
            0x00225B60U,
            0x003761C4U,
            0x002926F8U,
            0x00153AD8U,
            0x0027E278U,
            0x0027E7A8U,
            0x00271EC0U,
            0x0027A540U,
            0x00272368U,
            0x001530BCU,
            0x003F980CU,
            0x003F9810U,
            0x003C8594U,
            0x003C85C4U,
            0x00152F6CU,
            0x003C85C8U,
            0x00152E14U,
            0x003BE184U,
            0x00189974U,
            0x001A0064U,
            0x003D8EDCU,
            0x0018B1C0U,
            0x00153064U,
            0x003DF84CU,
            0x003DA8ACU,
            0x003CBD54U,
            0x003CBD48U,
            0x003C8F84U,
            0x001BE778U,
            0x00158F64U,
            0x003F7D44U,
            0x003F7D4CU,
            0x003F7D50U,
            0x003F7D60U,
            0x002421D0U,
            0x0028F8D8U,
            0x0028F888U,
            0x0027F2B0U,
            0x00270084U,
            0x001E8848U,
            0x0024F308U,
            0x00261D4CU,
            0x003B6960U,
            0x00368210U,
            0x003B6970U,
            0x003681B0U,
            0x003B6980U,
            0x00368124U,
            0x003CD898U,
            0x003F84ACU,
            0x003F84B0U,
            0x003F84A4U,
            0x0012BEA8U,
            0x003CFB94U,
            0x0032CB84U,
            0x00182684U,
            0x003F7DD8U,
            0x003CD8ACU,
            0x003B14A0U,
            0x0018D278U,
            0x003B14B0U,
            0x0036835CU,
            0x003F7D9CU,
            0x003B14D0U,
            0x0036828CU,
            0x003C4D48U,
            0x0027E004U,
            0x0012B0A4U,
            0x003C5AA4U,
            0x00132C7CU,
            0x003CE398U,
            0x0032B5E0U,
            0x003D6B80U, // AreaObj::vtable[3] (isInVolume)
            0x00335764U, // AreaObj::isInVolume
            0x001C32D4U, // ViewCtrlArea::update return PC after isInAreaPos
            0x001DCAECU, // ClippingDirector::execute return PC after ViewCtrlArea::update
        },
    }};

    static_assert(StarboardCtr::ValidateBuildSignatureTable(kKnownBuilds, 1U, false),
                  "kKnownBuilds signatures must be valid and pairwise distinct");
    static_assert([]() constexpr {
        for (const BuildInfo& b : kKnownBuilds) {
            if (b.AppGlobalPtr == 0U || b.PartsMakeActorDeadSlot == 0U ||
                b.KinokoAppearFromStockSlot == 0U || b.CounterTimeLimitMovementSlot == 0U ||
                b.ItemStockLayoutMovementSlot == 0U || b.CoinCounterNrvAppearSlot == 0U ||
                b.PlayerNoDamageIsNoDamageSlot == 0U || b.StageResultNrvAppearSlot == 0U ||
                b.CoinCollectKillSlot == 0U || b.PlayerControlSlot == 0U ||
                b.AnalogPostInputSlot == 0U || b.AreaObjIsInVolumeSlot == 0U ||
                b.AreaObjIsInVolumeOrigPc == 0U || b.ViewCtrlAreaUpdateRetPc == 0U ||
                b.ClippingDirectorAfterViewCtrlPc == 0U) {
                return false;
            }
        }
        return kKnownBuilds[1].AreaObjIsInVolumeSlot == kKnownBuilds[0].AreaObjIsInVolumeSlot &&
               kKnownBuilds[1].AreaObjIsInVolumeOrigPc == kKnownBuilds[0].AreaObjIsInVolumeOrigPc - 8U &&
               kKnownBuilds[1].ViewCtrlAreaUpdateRetPc == kKnownBuilds[0].ViewCtrlAreaUpdateRetPc - 8U &&
               kKnownBuilds[1].ClippingDirectorAfterViewCtrlPc ==
                   kKnownBuilds[0].ClippingDirectorAfterViewCtrlPc - 8U &&
               kKnownBuilds[2].AreaObjIsInVolumeSlot != kKnownBuilds[0].AreaObjIsInVolumeSlot;
    }(), "every SM3DL build must define complete verified cheat and ViewCtrlArea addresses");

    struct StageInfo {
        bool InCourse = false;
        bool HasWorldStage = false;
        int32_t CourseIndex = -1;
        int32_t WorldIndex = -1; // 0..7 = W1..W8, 8..15 = S1..S8
        int32_t StageIndex = -1; // 0-based index within world (W1 idx=0 is TitleStage, idx=1 is FirstStage)
        std::array<char, 64> StageName{};
        std::array<char, 16> Label{}; // World label: W1..W8, S1..S8, or "?"
    };

    struct Stats {
        bool SignatureChecked = false;
        bool SignatureMatches = false;
        bool StageInitHookPatched = false;
        bool CoinCollectKillHookPatched = false;
        bool ReserveDropHookPatched = false;
        bool TimerLayoutHookPatched = false;
        bool StageResultHookPatched = false;
        bool ItemStockLayoutHookPatched = false;
        bool CoinCounterHookPatched = false;
        bool PropellerEquipHookPatched = false;
        bool InvincibleHookPatched = false;
        bool AnalogMovementHookPatched = false;
        bool ViewCtrlAreaHookPatched = false;
        uint64_t LivesWrites = 0;
        uint64_t TimerWrites = 0;
        uint64_t TimerHideToggles = 0;
        uint64_t ReserveItemWrites = 0;
        uint64_t ReserveHudSyncs = 0;
        uint64_t PatchWrites = 0;
        uint64_t StageCustomInits = 0;
        uint64_t StageCustomIconInits = 0;
        uint64_t CustomSuperStarDrops = 0;
        uint64_t CustomSuperStarFallbacks = 0;
        uint64_t CustomPropellerDrops = 0;
        uint64_t StageTransitions = 0;
        uint64_t VistaViewCtrlStickyHolds = 0;
    };

    [[nodiscard]] const Stats& GetStats() const noexcept { return mStats; }
    [[nodiscard]] const StageInfo& GetLastStageInfo() const noexcept { return mLastStageInfo; }
    [[nodiscard]] bool HasPendingStagePoll() const noexcept {
        return mStagePollPending && mStats.SignatureMatches;
    }
    [[nodiscard]] bool IsGameplayHapticsSuppressed() const noexcept {
        return mSuppressGameplayHaptics.load(std::memory_order_relaxed);
    }
    [[nodiscard]] static constexpr bool IsNonGameplayStageName(std::string_view stageName) noexcept {
        return stageName.empty() || stageName == "TitleStage" || stageName.starts_with("Demo");
    }
    [[nodiscard]] uint64_t RepeatStarMedalEvent() const noexcept {
        return mRepeatStarMedalEvent.load(std::memory_order_relaxed);
    }
    [[nodiscard]] const char* CurrentStageName() const noexcept {
        const uint32_t idx = mPublishedStageNameSlot.load(std::memory_order_acquire);
        return mStageNameSlots[idx].data();
    }
    [[nodiscard]] bool HasInFlightPropeller() const noexcept {
        for (const bool flying : mStagePropellerInFlight) {
            if (flying) return true;
        }
        return false;
    }

    [[nodiscard]] bool HasPatchedHooks() const noexcept {
        return mStats.StageInitHookPatched || mStats.CoinCollectKillHookPatched ||
               mStats.ViewCtrlAreaHookPatched || HasActiveGameplayHooks();
    }

    [[nodiscard]] bool HasActiveGameplayHooks() const noexcept {
        return mStats.ReserveDropHookPatched ||
               mStats.TimerLayoutHookPatched || mStats.StageResultHookPatched ||
               mStats.ItemStockLayoutHookPatched ||
               mStats.CoinCounterHookPatched || mStats.PropellerEquipHookPatched ||
               mStats.InvincibleHookPatched || mStats.AnalogMovementHookPatched ||
               mTimerHiddenActive || mStageResultHiddenActive ||
               mTimerRestorePending || mStageResultRestorePending ||
               mStagePropellerBladesAlive ||
               mLatchedCustomReserveItem != 0U || HasInFlightPropeller();
    }

    void ResetTimerLatch() noexcept { mLatchedTimerTicks = 0; }
    void NoteIdleTick() noexcept {
        mLatchedTimerTicks = 0;
        if (!mStats.SignatureMatches) {
            return;
        }
        ++mIdleStagePollTicks;
        if (mIdleStagePollTicks >= kStagePollIntervalTicks) {
            mIdleStagePollTicks = 0U;
            mStagePollPending = true;
        }
    }
    void NoteStateRestored() noexcept {
        const bool wasLive = mStats.SignatureChecked;
        mStats.SignatureChecked = false;
        mStats.SignatureMatches = false;
        mStats.StageInitHookPatched = false;
        mStats.CoinCollectKillHookPatched = false;
        mStats.ReserveDropHookPatched = false;
        mStats.TimerLayoutHookPatched = false;
        mStats.StageResultHookPatched = false;
        mStats.ItemStockLayoutHookPatched = false;
        mStats.CoinCounterHookPatched = false;
        mStats.PropellerEquipHookPatched = false;
        mStats.InvincibleHookPatched = false;
        mStats.AnalogMovementHookPatched = false;
        mStats.ViewCtrlAreaHookPatched = false;
        mBuild = nullptr;
        mLatchedTimerTicks = 0;
        mActiveReserveItem = 0U;
        mLatchedCustomReserveItem = 0U;
        mActiveHideTimer = false;
        mActiveInvincible = false;
        mActiveAnalogMovement = false;
        mPendingAnalogPlayer = 0U;
        mTimerHiddenActive = false;
        mStageResultHiddenActive = false;
        mTimerRestorePending = wasLive;
        mStageResultRestorePending = wasLive;
        mStageTimerLayout = 0U;
        mStageResultActor = 0U;
        mStageItemStock = 0U;
        mSeenInCourse = false;
        mStageSuperStarReady = false;
        mStageSuperStarIconParts = 0U;
        mStagePropellerIconParts = 0U;
        mStagePropellerBladesIconParts = 0U;
        mStagePropellerBladesAlive = false;
        mStageBlockPropellers = {};
        mStagePropellerInFlight = {};
        mStagePropellerFlightTicks = {};
        mStagePropellerVelPtr = {};
        mInStageInitHook = false;
        mInItemStockSync = false;
        mIdleStagePollTicks = 0U;
        mStagePollPending = false;
        mLastHookWantMask = 0xFFFFFFFFU;
        mLastStageInCourse = false;
        mLastStageCourseIndex = -1;
        mLastStageName = {};
        mLastStageInfo = {};
        ClearStickyViewCtrlAreas();
        PublishStageName(mLastStageName);
        mSuppressGameplayHaptics.store(false, std::memory_order_relaxed);
        // Intentionally preserve mRepeatStarMedalSeq and mRepeatStarMedalEvent across
        // savestate restores so the HUD never re-triggers a stale Star Medal pulse.
    }

    [[nodiscard]] bool HandlesPc(uint32_t pc) const noexcept {
        return pc >= kStageInitPrePc && pc <= kHookViewCtrlAreaIsInVolumePostPc && (pc & 3U) == 0U;
    }

    template <typename Memory>
    bool ReadStageInfo(Memory& memory, StageInfo& out) const noexcept {
        out = {};
        uint32_t gameSys = 0U;
        if (!ResolveGameSystem(memory, gameSys)) {
            return false;
        }
        uint32_t sceneState = 0U;
        if (!ReadU32(memory, gameSys + 0x24U, sceneState) || !IsValidHeapPtr(sceneState)) {
            return false;
        }
        return ReadStageInfoAt(memory, gameSys, sceneState, out);
    }

    template <typename Memory>
    bool ObserveStageTransition(Memory& memory) noexcept {
        uint32_t gameSys = 0U;
        if (!ResolveGameSystem(memory, gameSys)) {
            return false;
        }
        uint32_t sceneState = 0U;
        if (!ReadU32(memory, gameSys + 0x24U, sceneState) || !IsValidHeapPtr(sceneState)) {
            return false;
        }
        return ObserveStageTransitionAt(memory, gameSys, sceneState);
    }

    template <typename Memory>
    void Update(Memory& memory, const Sm3dlCheatConfig& config) noexcept {
        if (!config.FreezeTimer) {
            mLatchedTimerTicks = 0;
        }
        const uint8_t clampedReserve =
            config.ReserveItem <= kMaxReserveItem ? config.ReserveItem : uint8_t{0U};
        mActiveReserveItem = clampedReserve;
        mActiveHideTimer = config.HideTimer;
        mActiveInvincible = config.Invincible;
        mActiveAnalogMovement = config.AnalogMovement;

        // Arm the lightweight StageInit hook once so mid-course Super Star /
        // Propeller Box toggles work instantly without reloading a course, then
        // stay zero-overhead per frame while all cheats remain off.
        if (!EnsureSignatureChecked(memory) || mBuild == nullptr) {
            mStagePollPending = false;
            mIdleStagePollTicks = 0U;
            return;
        }
        const bool stagePollDue = mStagePollPending;
        if (stagePollDue) {
            mStagePollPending = false;
            mIdleStagePollTicks = 0U;
        }
        if (!config.AnyEnabled() && !HasActiveGameplayHooks() && !mTimerRestorePending &&
            mStats.StageInitHookPatched &&
            (mBuild->AreaObjIsInVolumeSlot == 0U || mStats.ViewCtrlAreaHookPatched)) {
            if (stagePollDue) {
                (void)ObserveStageTransition(memory);
            }
            return;
        }

        // Restore hidden course timer and StageResult timer layout immediately when HideTimer is turned off.
        if (!config.HideTimer && mTimerHiddenActive) {
            if (IsValidHeapPtr(mStageTimerLayout)) {
                uint32_t vt = 0U;
                if (ReadU32(memory, mStageTimerLayout, vt) && vt == mBuild->CounterTimeLimitVtable) {
                    (void)SetLayoutActorVisible(memory, mStageTimerLayout, true);
                }
            }
            mTimerHiddenActive = false;
        }
        if (mStageResultHiddenActive &&
            (!config.HideTimer || AreStageResultLayoutsDead(memory, mStageResultActor))) {
            if (IsValidHeapPtr(mStageResultActor)) {
                (void)SetStageResultLayoutsVisible(memory, mStageResultActor, true);
            }
            mStageResultHiddenActive = false;
        }
        if (config.HideTimer) {
            mTimerRestorePending = false;
        }

        // Sync vtable hooks for custom reserve items, persistent HUD sync, timer hiding,
        // always-visible coins, and invincibility.
        SyncRuntimeHooks(memory, clampedReserve, config.HideTimer, config.AlwaysShowCoins,
                         config.Invincible, config.AnalogMovement);

        if (!config.AnyEnabled() && mLatchedCustomReserveItem == 0U &&
            !mTimerRestorePending && !mSeenInCourse && !HasActiveGameplayHooks()) {
            // Observe once on boot (and on due polls) so gameplay haptics suppression
            // reflects non-course scenes (Title Screen, File Select, World Map) right away.
            uint32_t bootGameSys = 0U;
            uint32_t bootSceneState = 0U;
            if (ResolveGameSystem(memory, bootGameSys) &&
                ReadU32(memory, bootGameSys + 0x24U, bootSceneState) &&
                IsValidHeapPtr(bootSceneState)) {
                (void)ObserveStageTransitionAt(memory, bootGameSys, bootSceneState);
            } else {
                mSuppressGameplayHaptics.store(true, std::memory_order_relaxed);
            }
            return;
        }

        uint32_t gameSys = 0U;
        if (!ResolveGameSystem(memory, gameSys)) {
            mLatchedTimerTicks = 0;
            mSuppressGameplayHaptics.store(true, std::memory_order_relaxed);
            return;
        }

        uint32_t holder = 0U;
        uint32_t sceneState = 0U;
        const bool hasHolder = ReadU32(memory, gameSys + 0x20U, holder) && IsValidHeapPtr(holder);
        const bool hasScene = ReadU32(memory, gameSys + 0x24U, sceneState) && IsValidHeapPtr(sceneState);

        uint32_t activeFile = 0U;
        if (hasHolder) {
            uint32_t fileArray = 0U;
            uint32_t slot = 0U;
            if (ReadU32(memory, holder + 0x04U, fileArray) &&
                ReadU32(memory, holder + 0x08U, slot) &&
                IsValidHeapPtr(fileArray) && slot < kMaxSaveSlots) {
                const uint32_t candidate = fileArray + slot * kFileStride;
                if (memory.IsMapped(candidate, kFileStride)) {
                    activeFile = candidate;
                }
            }
        }

        int32_t inCourse = 0;
        if (hasScene && memory.IsMapped(sceneState, 0x28U)) {
            ReadS32(memory, sceneState + 0x20U, inCourse);
            (void)ObserveStageTransitionAt(memory, gameSys, sceneState);
        }
        if (hasScene && inCourse != 0) {
            mSeenInCourse = true;
        } else if (hasScene && inCourse == 0) {
            if (mTimerRestorePending || mStageResultRestorePending) {
                mTimerRestorePending = false;
                mStageResultRestorePending = false;
                SyncRuntimeHooks(memory, clampedReserve, config.HideTimer, config.AlwaysShowCoins,
                                 config.Invincible, config.AnalogMovement);
            }
            if (mSeenInCourse) {
            // Only clear stage-scoped actors when actually exiting a course
            // (1 -> 0); during stage load / intro cards inCourse is still 0
            // after StageInit has already built the custom reserve icons.
            mSeenInCourse = false;
            mStageTimerLayout = 0U;
            mTimerHiddenActive = false;
            mTimerRestorePending = false;
            const bool hadStageResultHidden = mStageResultHiddenActive || mStageResultRestorePending;
            if (mStageResultHiddenActive && IsValidHeapPtr(mStageResultActor)) {
                (void)SetStageResultLayoutsVisible(memory, mStageResultActor, true);
            }
            mStageResultActor = 0U;
            mStageResultHiddenActive = false;
            mStageResultRestorePending = false;
            const bool hadLatch =
                (mLatchedCustomReserveItem != 0U || mStagePropellerBladesAlive ||
                 HasInFlightPropeller() || mStats.PropellerEquipHookPatched ||
                 hadStageResultHidden);
            mLatchedCustomReserveItem = 0U;
            mStageItemStock = 0U;
            mStageSuperStarReady = false;
            mStageSuperStarIconParts = 0U;
            mStagePropellerIconParts = 0U;
            mStagePropellerBladesIconParts = 0U;
            mStagePropellerBladesAlive = false;
            mStageBlockPropellers = {};
            mStagePropellerInFlight = {};
            mStagePropellerFlightTicks = {};
            mStagePropellerVelPtr = {};
            ClearStickyViewCtrlAreas();
            if (hadLatch) {
                SyncRuntimeHooks(memory, clampedReserve, config.HideTimer, config.AlwaysShowCoins,
                                 config.Invincible, config.AnalogMovement);
            }
            }
        }
        if (!config.AnyEnabled()) {
            return;
        }

        if (config.InfiniteLives && activeFile != 0U) {
            int16_t lives = 0;
            if (ReadS16(memory, activeFile + 0x3EU, lives) &&
                lives >= 0 && lives <= kMaxLives && lives < kMinInfiniteLives) {
                if (WriteS16(memory, activeFile + 0x3EU, kMinInfiniteLives)) {
                    ++mStats.LivesWrites;
                }
            }
        }

        if (config.FreezeTimer) {
            if (hasScene && inCourse != 0) {
                const bool timerStopped = IsTimerLayoutStopped(memory);
                int32_t ticks = 0;
                if (ReadS32(memory, sceneState + 0x18U, ticks) &&
                    ticks > 0 && ticks <= kMaxTimerTicks) {
                    if (ticks > mLatchedTimerTicks) {
                        mLatchedTimerTicks = ticks;
                    } else if (!timerStopped && ticks < mLatchedTimerTicks) {
                        if (WriteS32(memory, sceneState + 0x18U, mLatchedTimerTicks)) {
                            ++mStats.TimerWrites;
                        }
                    }
                } else {
                    mLatchedTimerTicks = 0;
                }
            } else {
                mLatchedTimerTicks = 0;
            }
        }

        if (clampedReserve != 0U) {
            // Custom reserve items (6 = Super Star, 7 = Propeller Box) ride on native
            // slot 1 (Mushroom) so ItemStock handles permissions, sound effects, and
            // drop coordinates natively while our ItemStockLayout hook renders the
            // genuine 3D Super Star / Propeller Box icon and refills after every drop.
            // P-Wing (8) maps directly to native reserve item ID 6 (PatapataWing).
            const uint8_t nativeSlot = NativeReserveSlot(clampedReserve);
            const int32_t itemWord = static_cast<int32_t>(nativeSlot);
            if (activeFile != 0U) {
                uint8_t curFileItem = 0U;
                if (ReadU8(memory, activeFile + 0x08U, curFileItem) && curFileItem != nativeSlot) {
                    if (WriteU8(memory, activeFile + 0x08U, nativeSlot)) {
                        ++mStats.ReserveItemWrites;
                    }
                }
            }
            if (hasScene && inCourse != 0) {
                int32_t curSceneItem = 0;
                if (ReadS32(memory, sceneState + 0x08U, curSceneItem) && curSceneItem != itemWord) {
                    if (WriteS32(memory, sceneState + 0x08U, itemWord)) {
                        ++mStats.ReserveItemWrites;
                    }
                }
            }
        }
    }

    // Executes synthetic trampoline PCs on the guest thread.
    template <typename GuestState, typename Memory>
    bool ExecuteHook(uint32_t pc, GuestState& state, Memory& memory, uint32_t* nextPc) noexcept {
        if (!HandlesPc(pc)) {
            return false;
        }
        if (mBuild == nullptr && !mStats.SignatureChecked) {
            EnsureSignatureChecked(memory);
        }
        if (mBuild == nullptr) {
            return false;
        }
        const auto branchTo = [&](uint32_t target) noexcept {
            state.r[15] = target;
            if (nextPc != nullptr) *nextPc = target;
            return true;
        };

        // --- AreaObj::isInVolume (global sticky ViewCtrlArea hysteresis) ---
        // Inside ClippingDirector::execute -> ViewCtrlArea::update -> isInAreaPos,
        // wrap AreaObj::isInVolume with a 16-byte post-hook frame so any ViewCtrlArea
        // Mario genuinely entered stays active while he steps past a box boundary or
        // Propeller-jumps above it (horiz <= 1,500, dy in [-600, +4,500]). Unvisited
        // areas stay off and mFrustum->mFar stays at CtrWidescreenFrustum's calibrated
        // value, preventing distant vista pop-out globally with zero draw-count bloat.
        if (pc == kHookViewCtrlAreaIsInVolumePc) {
            const uint32_t sp = state.r[13];
            if (state.r[14] == mBuild->ViewCtrlAreaUpdateRetPc &&
                sp >= 0x00100000U + kViewCtrlFrameBytes && (sp & 3U) == 0U &&
                IsValidHeapPtr(state.r[0]) && IsValidHeapPtr(state.r[1])) {
                uint32_t callerLr = 0U;
                const uint32_t frameSp = sp - kViewCtrlFrameBytes;
                if (ReadU32(memory, sp + 0x14U, callerLr) &&
                    callerLr == mBuild->ClippingDirectorAfterViewCtrlPc &&
                    memory.IsMapped(frameSp, kViewCtrlFrameBytes) &&
                    memory.Write32(frameSp + kVfSavedLr, state.r[14]) &&
                    memory.Write32(frameSp + kVfAreaPtr, state.r[0]) &&
                    memory.Write32(frameSp + kVfPlayerPosPtr, state.r[1]) &&
                    memory.Write32(frameSp + kVfMagic, kViewCtrlFrameMagic)) {
                    state.r[13] = frameSp;
                    state.r[14] = kHookViewCtrlAreaIsInVolumePostPc;
                }
            }
            return branchTo(mBuild->AreaObjIsInVolumeOrigPc);
        }

        if (pc == kHookViewCtrlAreaIsInVolumePostPc) {
            const uint32_t frameSp = state.r[13];
            uint32_t savedLr = 0U;
            uint32_t area = 0U;
            uint32_t playerPosPtr = 0U;
            uint32_t magic = 0U;
            if (!ReadU32(memory, frameSp + kVfSavedLr, savedLr) ||
                !ReadU32(memory, frameSp + kVfAreaPtr, area) ||
                !ReadU32(memory, frameSp + kVfPlayerPosPtr, playerPosPtr) ||
                !ReadU32(memory, frameSp + kVfMagic, magic) ||
                magic != kViewCtrlFrameMagic) {
                return false;
            }
            state.r[13] = frameSp + kViewCtrlFrameBytes;
            uint32_t pxBits = 0U;
            uint32_t pyBits = 0U;
            uint32_t pzBits = 0U;
            if (IsValidHeapPtr(area) && IsValidHeapPtr(playerPosPtr) &&
                ReadU32(memory, playerPosPtr + 0x00U, pxBits) &&
                ReadU32(memory, playerPosPtr + 0x04U, pyBits) &&
                ReadU32(memory, playerPosPtr + 0x08U, pzBits)) {
                const float px = std::bit_cast<float>(pxBits);
                const float py = std::bit_cast<float>(pyBits);
                const float pz = std::bit_cast<float>(pzBits);
                if (std::isfinite(px) && std::isfinite(py) && std::isfinite(pz)) {
                    if (state.r[0] != 0U) {
                        RecordStickyViewCtrlArea(area, px, py, pz);
                    } else if (TryHoldStickyViewCtrlArea(area, px, py, pz)) {
                        state.r[0] = 1U;
                        ++mStats.VistaViewCtrlStickyHolds;
                    }
                }
            }
            return branchTo(savedLr);
        }

        // --- CoinCollect::kill (repeat Star Medal HUD pulse notification) ---
        // Pure read-only inspection on Star Medal pickup (<= 3 times per course):
        // when called from CoinCollect::receiveMsg and GameDataSceneState already
        // marks this medal index (0..2) as collected, atomically publish a
        // monotonic (seq << 2) | coinId event and tail-branch to the original
        // kill() without mutating guest registers, stack, or memory.
        if (pc == kCoinCollectKillPc) {
            const uint32_t coinCollect = state.r[0];
            if (state.r[14] == mBuild->CoinCollectReceiveMsgKillRetPc &&
                IsValidHeapPtr(coinCollect)) {
                uint32_t coinId = 0U;
                uint32_t gameSys = 0U;
                uint32_t sceneState = 0U;
                uint8_t alreadyGot = 0U;
                if (ReadU32(memory, coinCollect + 0x84U, coinId) && coinId < 3U &&
                    ResolveGameSystem(memory, gameSys) &&
                    ReadU32(memory, gameSys + 0x24U, sceneState) &&
                    IsValidHeapPtr(sceneState) &&
                    ReadU8(memory, sceneState + 0x0FU + coinId, alreadyGot) &&
                    alreadyGot != 0U) {
                    const uint64_t seq =
                        mRepeatStarMedalSeq.fetch_add(1U, std::memory_order_relaxed) + 1U;
                    mRepeatStarMedalEvent.store(
                        (seq << 2U) | (static_cast<uint64_t>(coinId) & 3ULL),
                        std::memory_order_relaxed);
                }
            }
            return branchTo(mBuild->CoinCollectKillOrigPc);
        }

        // --- PlayerActor::control + post-PlayerInput::update (360 analog movement) ---
        // PlayerInput::update computes both the unsnapped 360-degree camera-relative
        // world move vector (+0x1C..+0x24) and the 8-way snapped vector (+0x10..+0x18).
        // Recording the active PlayerActor in control() and promoting +0x1C -> +0x10
        // at the first virtual call immediately after PlayerInput::update gives exact
        // StickSnapOffArea behaviour everywhere for both P1 and P2 in co-op.
        if (pc == kHookAnalogPlayerControlPc) {
            mPendingAnalogPlayer = mActiveAnalogMovement ? state.r[0] : 0U;
            return branchTo(mBuild->PlayerControlOrigPc);
        }
        if (pc == kHookAnalogPostInputPc) {
            const uint32_t player = mPendingAnalogPlayer;
            if (mActiveAnalogMovement && IsValidHeapPtr(player)) {
                uint32_t ownerObj = 0U;
                if (ReadU32(memory, player + 0x98U, ownerObj) && ownerObj == state.r[0]) {
                    mPendingAnalogPlayer = 0U;
                    uint32_t playerInput = 0U;
                    if (ReadU32(memory, player + 0x78U, playerInput) &&
                        IsValidHeapPtr(playerInput)) {
                        uint32_t rx = 0U, ry = 0U, rz = 0U;
                        if (ReadU32(memory, playerInput + 0x1CU, rx) &&
                            ReadU32(memory, playerInput + 0x20U, ry) &&
                            ReadU32(memory, playerInput + 0x24U, rz)) {
                            (void)WriteHostU32(memory, playerInput + 0x10U, rx);
                            (void)WriteHostU32(memory, playerInput + 0x14U, ry);
                            (void)WriteHostU32(memory, playerInput + 0x18U, rz);
                            float fx = 0.0F, fy = 0.0F, fz = 0.0F;
                            std::memcpy(&fx, &rx, sizeof(fx));
                            std::memcpy(&fy, &ry, sizeof(fy));
                            std::memcpy(&fz, &rz, sizeof(fz));
                            const float lenSq = fx * fx + fy * fy + fz * fz;
                            const uint8_t isMove = (lenSq > 0.01F) ? uint8_t{1U} : uint8_t{0U};
                            (void)WriteU8(memory, playerInput + 0x0CU, isMove);
                        }
                    }
                }
            }
            return branchTo(mBuild->AnalogPostInputOrigPc);
        }

        // --- PlayerNoDamage::vtable[7] (isNoDamage) ---
        // Return 1 (invincible) for damage, knockback, carried-item drop, and
        // enemy-attack callers while Invincible is active, except for
        // PlayerBlink so Mario does not blink continuously. Pits, lava, and
        // poison bypass isNoDamage() natively and remain lethal.
        if (pc == kHookPlayerNoDamageIsNoDamagePc) {
            if (!mActiveInvincible || state.r[14] == mBuild->PlayerBlinkIsNoDamageRetPc) {
                return branchTo(mBuild->PlayerNoDamageIsNoDamageOrigPc);
            }
            state.r[0] = 1U;
            return branchTo(state.r[14]);
        }

        // --- BlockPropeller::vtable[12] (attackSensor) & vtable[13] (receiveMsg) ---
        // Native BlockPropeller only equips on msg 3 (HitUpperPunch from underneath).
        // For our thrown custom-reserve BlockPropellers (never native placed stage
        // boxes), let Mario walk directly into the landed box like any other reserve
        // item by forwarding player HitSensor contact as HitUpperPunch into the
        // genuine BlockPropeller::receiveMsg implementation.
        if (pc == kPropellerAttackSensorPc || pc == kPropellerReceiveMsgPc) {
            const uint32_t prop = state.r[0];
            size_t slotIdx = kBlockPropellerPoolCount;
            for (size_t i = 0U; i < kBlockPropellerPoolCount; ++i) {
                if (mStageBlockPropellers[i] == prop && IsValidHeapPtr(prop)) {
                    slotIdx = i;
                    break;
                }
            }
            if (slotIdx < kBlockPropellerPoolCount) {
                const bool readyToEquip =
                    (!mStagePropellerInFlight[slotIdx] || mStagePropellerFlightTicks[slotIdx] >= 4U);
                const uint32_t otherSensor = state.r[2];
                uint32_t flagsWord = 0U, carrier = 0U, nk = 0U, curNerve = 0U, sensorType = 0U;
                const bool playerTouch =
                    readyToEquip && IsValidHeapPtr(otherSensor) &&
                    ReadU32(memory, otherSensor + 0x04U, sensorType) &&
                    (sensorType == 1U || sensorType == 15U) &&
                    ReadU32(memory, prop + 0x54U, flagsWord) && (flagsWord & 0xFFU) == 0U &&
                    ReadU32(memory, prop + 0x60U, carrier) && carrier == 0U &&
                    ReadU32(memory, prop + 0x2CU, nk) && IsValidHeapPtr(nk) &&
                    ReadU32(memory, nk + 0x04U, curNerve) &&
                    curNerve == mBuild->BlockPropellerNrvWait;
                if (pc == kPropellerAttackSensorPc) {
                    if (playerTouch) {
                        const uint32_t mySensor = state.r[1];
                        state.r[1] = 3U; // HitUpperPunch
                        state.r[2] = otherSensor;
                        state.r[3] = mySensor;
                        return branchTo(mBuild->BlockPropellerReceiveMsgPc);
                    }
                    return branchTo(mBuild->BlockPropellerAttackSensorPc);
                }
                if (playerTouch && state.r[1] != 31U) {
                    state.r[1] = 3U; // HitUpperPunch
                }
                return branchTo(mBuild->BlockPropellerReceiveMsgPc);
            }
            return branchTo(pc == kPropellerAttackSensorPc ? mBuild->BlockPropellerAttackSensorPc
                                                           : mBuild->BlockPropellerReceiveMsgPc);
        }

        // --- CoinCounterController NrvAppear/NrvWait/NrvHide::execute ---
        // Nerve::execute(this, al::NerveKeeper* r1): [r1+0] is the parent
        // CoinCounterController*. While "Always show coins" is enabled, wake
        // CounterCoin whenever it is hidden and suppress movement auto-hide,
        // leaving NrvForceHide intact so Telescope, cutscenes, and the
        // goalpost still hide Coins, and leaving NrvForceShow untouched so
        // disabling the option mid-course restores auto-hide immediately.
        if (pc == kCoinCounterKeepAlivePc) {
            const uint32_t nk = state.r[1];
            uint32_t controller = 0U, vt = 0U, curNerve = 0U;
            if (IsValidHeapPtr(nk) &&
                ReadU32(memory, nk + 0x00U, controller) && IsValidHeapPtr(controller) &&
                ReadU32(memory, controller, vt) && vt == mBuild->CoinCounterCtrlVtable &&
                ReadU32(memory, nk + 0x04U, curNerve)) {
                uint32_t counterCoin = 0U;
                bool coinHidden = (curNerve == mBuild->CoinCounterNrvHide);
                if (ReadU32(memory, controller + 0x08U, counterCoin) &&
                    IsValidHeapPtr(counterCoin)) {
                    uint32_t coinNk = 0U, coinCur = 0U, coinNext = 0U;
                    if (!coinHidden &&
                        ReadU32(memory, counterCoin + 0x14U, coinNk) && IsValidHeapPtr(coinNk) &&
                        ReadU32(memory, coinNk + 0x04U, coinCur) &&
                        ReadU32(memory, coinNk + 0x08U, coinNext) &&
                        coinCur == mBuild->CounterCoinNrvWaitHide && coinNext == 0U) {
                        coinHidden = true;
                    }
                    if (coinHidden) {
                        if (curNerve != mBuild->CoinCounterNrvWait) {
                            (void)WriteHostU32(memory, nk + 0x08U, mBuild->CoinCounterNrvWait);
                        }
                        state.r[0] = counterCoin;
                        return branchTo(mBuild->CounterCoinAppearPc);
                    }
                }
                return branchTo(state.r[14]);
            }
            return branchTo(mBuild->CoinCounterNrvWaitPc);
        }

        // --- CounterTimeLimit::vtable[3] (hide/show course timer) ---
        if (pc == kTimerLayoutMovementPc) {
            const uint32_t layoutActor = state.r[0];
            if (IsValidHeapPtr(layoutActor)) {
                mStageTimerLayout = layoutActor;
                if (SetLayoutActorVisible(memory, layoutActor, !mActiveHideTimer)) {
                    mTimerHiddenActive = mActiveHideTimer;
                    if (!mActiveHideTimer) {
                        mTimerRestorePending = false;
                        // Outside Course Clear (CounterTimeLimit not in NrvStop),
                        // StageResult is inactive and already visible.
                        if (!IsTimerLayoutStopped(memory)) {
                            mStageResultRestorePending = false;
                        }
                    }
                }
            }
            return branchTo(mBuild->LayoutActorMovementPc);
        }

        // --- StageResult NrvAppear / NrvCountDown / NrvEnd (Course Clear curtain) ---
        // StageResult creates its own LayoutActor("CounterCoin") (+0x10) and
        // LayoutActor("CounterTimeLimit") (+0x14) with base LayoutActor vtable
        // (distinct from gameplay CounterTimeLimit). While "Freeze + hide" is on,
        // hide only the result CounterTimeLimit (+0x14) across Appear/End so
        // CounterCoin glides onto the yellow curtain cleanly, and advance
        // NrvCountDown straight to NrvCountDownEndWait so the hidden frozen timer
        // never pops in at top-right or plays a spurious bonus countdown.
        if (pc == kStageResultAppearPc || pc == kStageResultCountDownPc || pc == kStageResultEndPc) {
            const uint32_t nk = state.r[1];
            uint32_t stageResult = 0U;
            uint32_t vt = 0U;
            const bool validResult =
                IsValidHeapPtr(nk) &&
                ReadU32(memory, nk + 0x00U, stageResult) && IsValidHeapPtr(stageResult) &&
                ReadU32(memory, stageResult, vt) && vt == mBuild->StageResultVtable;
            if (validResult) {
                mStageResultActor = stageResult;
                if (SetStageResultLayoutsVisible(memory, stageResult, !mActiveHideTimer)) {
                    mStageResultHiddenActive = mActiveHideTimer;
                    if (!mActiveHideTimer) {
                        mStageResultRestorePending = false;
                        // During Course Clear the stage timer is finished for
                        // this course, so no further timer restore is needed.
                        mTimerRestorePending = false;
                    }
                }
                if (pc == kStageResultCountDownPc && mActiveHideTimer) {
                    (void)WriteHostU32(memory, nk + 0x08U, mBuild->StageResultNrvCountDownEndWait);
                    return branchTo(state.r[14]);
                }
            }
            const uint32_t origPc =
                (pc == kStageResultAppearPc)
                    ? mBuild->StageResultNrvAppearPc
                    : ((pc == kStageResultCountDownPc) ? mBuild->StageResultNrvCountDownPc
                                                       : mBuild->StageResultNrvEndPc);
            return branchTo(origPc);
        }

        // --- ItemStockLayout::vtable[3] (persistent refill & live 3D icon sync) ---
        if (pc == kItemStockMovementPrePc) {
            const uint32_t layout = state.r[0];
            const uint32_t sp = state.r[13];
            UpdateInFlightPropellers(memory);

            if ((mActiveReserveItem == 0U && mLatchedCustomReserveItem == 0U &&
                 !mStagePropellerBladesAlive) ||
                mInItemStockSync || !IsValidHeapPtr(layout) ||
                sp < 0x00100000U || (sp & 3U) != 0U) {
                return branchTo(mBuild->LayoutActorMovementPc);
            }
            uint32_t nk = 0U, curNerve = 0U, nextNerve = 0U, partsArr = 0U, curActive = 0U;
            if (!ReadU32(memory, layout + 0x14U, nk) || !IsValidHeapPtr(nk) ||
                !ReadU32(memory, nk + 0x04U, curNerve) ||
                !ReadU32(memory, nk + 0x08U, nextNerve) ||
                nextNerve != 0U ||
                !ReadU32(memory, layout + 0x34U, partsArr) || !IsValidHeapPtr(partsArr) ||
                !ReadU32(memory, layout + 0x38U, curActive)) {
                return branchTo(mBuild->LayoutActorMovementPc);
            }
            const bool showingReserveItem =
                (curNerve == mBuild->ItemStockNrvWait ||
                 curNerve == mBuild->ItemStockNrvInitStock ||
                 curNerve == mBuild->ItemStockNrvDisablePatapataWing);
            if (curNerve == mBuild->ItemStockNrvNoItem) {
                if (mActiveReserveItem == 0U) {
                    mLatchedCustomReserveItem = 0U;
                }
            } else if (showingReserveItem) {
                if (IsValidHeapPtr(mStageSuperStarIconParts) &&
                    curActive == mStageSuperStarIconParts) {
                    mLatchedCustomReserveItem = kReserveSuperStar;
                } else if (IsValidHeapPtr(mStagePropellerIconParts) &&
                           curActive == mStagePropellerIconParts) {
                    mLatchedCustomReserveItem = kReservePropellerBox;
                } else {
                    mLatchedCustomReserveItem = 0U;
                }
            }
            bool propBoxAlive = false;
            if (IsValidHeapPtr(mStagePropellerIconParts)) {
                uint32_t boxFlags = 0U;
                propBoxAlive = ReadU32(memory, mStagePropellerIconParts + 0x54U, boxFlags) &&
                               (boxFlags & 0xFFU) == 0U;
            }
            const bool wantBladesAlive =
                (IsValidHeapPtr(mStagePropellerIconParts) &&
                 curActive == mStagePropellerIconParts &&
                 propBoxAlive && showingReserveItem);
            if (IsValidHeapPtr(mStagePropellerBladesIconParts) &&
                wantBladesAlive != mStagePropellerBladesAlive) {
                const uint32_t frameSp = sp - kStockFrameBytes;
                if (memory.Write32(frameSp + 0x00U, state.r[14]) &&
                    memory.Write32(frameSp + 0x04U, layout) &&
                    memory.Write32(frameSp + 0x08U, wantBladesAlive ? 1U : 0U) &&
                    memory.Write32(frameSp + 0x14U, kStockFrameMagic)) {
                    mInItemStockSync = true;
                    state.r[0] = mStagePropellerBladesIconParts;
                    state.r[13] = frameSp;
                    state.r[14] = kItemStockAfterBladesPc;
                    return branchTo(wantBladesAlive ? mBuild->PartsMakeActorAlivePc
                                                    : mBuild->PartsMakeActorDeadPc);
                }
            }
            if (mActiveReserveItem == 0U) {
                return branchTo(mBuild->LayoutActorMovementPc);
            }
            const uint8_t nativeSlot = NativeReserveSlot(mActiveReserveItem);
            uint32_t desiredParts = 0U;
            bool useCustomSlot0 = false;
            if (mActiveReserveItem == kReserveSuperStar && IsValidHeapPtr(mStageSuperStarIconParts)) {
                desiredParts = mStageSuperStarIconParts;
                useCustomSlot0 = true;
            } else if (mActiveReserveItem == kReservePropellerBox &&
                       IsValidHeapPtr(mStagePropellerIconParts)) {
                desiredParts = mStagePropellerIconParts;
                useCustomSlot0 = true;
            } else {
                (void)ReadU32(memory, partsArr + static_cast<uint32_t>(nativeSlot - 1U) * 4U,
                              desiredParts);
            }

            const bool isEmpty = (curNerve == mBuild->ItemStockNrvNoItem);
            const bool wrongIcon =
                (showingReserveItem && IsValidHeapPtr(desiredParts) && curActive != desiredParts);
            if (!isEmpty && !wrongIcon) {
                return branchTo(mBuild->LayoutActorMovementPc);
            }

            uint32_t origSlot0 = 0U;
            if (useCustomSlot0 && !ReadU32(memory, partsArr, origSlot0)) {
                useCustomSlot0 = false;
            }
            const uint32_t frameSp = sp - kStockFrameBytes;
            if (!memory.Write32(frameSp + 0x00U, state.r[14]) ||
                !memory.Write32(frameSp + 0x04U, layout) ||
                !memory.Write32(frameSp + 0x08U, partsArr) ||
                !memory.Write32(frameSp + 0x0CU, origSlot0) ||
                !memory.Write32(frameSp + 0x10U, useCustomSlot0 ? 1U : 0U) ||
                !memory.Write32(frameSp + 0x14U, kStockFrameMagic)) {
                return branchTo(mBuild->LayoutActorMovementPc);
            }
            if (useCustomSlot0 && !memory.Write32(partsArr, desiredParts)) {
                return branchTo(mBuild->LayoutActorMovementPc);
            }
            mLatchedCustomReserveItem = useCustomSlot0 ? mActiveReserveItem : uint8_t{0U};

            mInItemStockSync = true;
            ++mStats.ReserveHudSyncs;
            state.r[0] = layout;
            state.r[1] = static_cast<uint32_t>(nativeSlot);
            state.r[13] = frameSp;
            state.r[14] = kItemStockAfterSetItemPc;
            return branchTo(mBuild->ItemStockLayoutSetItemPc);
        }

        if (pc == kItemStockAfterSetItemPc) {
            const uint32_t frameSp = state.r[13];
            uint32_t savedLr = 0U, layout = 0U, partsArr = 0U, origSlot0 = 0U, swapped = 0U, magic = 0U;
            if (!memory.Read32(frameSp + 0x00U, &savedLr) ||
                !memory.Read32(frameSp + 0x04U, &layout) ||
                !memory.Read32(frameSp + 0x08U, &partsArr) ||
                !memory.Read32(frameSp + 0x0CU, &origSlot0) ||
                !memory.Read32(frameSp + 0x10U, &swapped) ||
                !memory.Read32(frameSp + 0x14U, &magic) ||
                magic != kStockFrameMagic) {
                mInItemStockSync = false;
                return false;
            }
            if (swapped != 0U && IsValidHeapPtr(partsArr)) {
                (void)memory.Write32(partsArr, origSlot0);
            }
            mInItemStockSync = false;
            state.r[0] = layout;
            state.r[14] = savedLr;
            state.r[13] = frameSp + kStockFrameBytes;
            return branchTo(mBuild->LayoutActorMovementPc);
        }

        if (pc == kItemStockAfterBladesPc) {
            const uint32_t frameSp = state.r[13];
            uint32_t savedLr = 0U, layout = 0U, bladesAlive = 0U, magic = 0U;
            if (!memory.Read32(frameSp + 0x00U, &savedLr) ||
                !memory.Read32(frameSp + 0x04U, &layout) ||
                !memory.Read32(frameSp + 0x08U, &bladesAlive) ||
                !memory.Read32(frameSp + 0x14U, &magic) ||
                magic != kStockFrameMagic) {
                mInItemStockSync = false;
                return false;
            }
            mStagePropellerBladesAlive = (bladesAlive != 0U);
            mInItemStockSync = false;
            state.r[0] = layout;
            state.r[14] = savedLr;
            state.r[13] = frameSp + kStockFrameBytes;
            return branchTo(mBuild->LayoutActorMovementPc);
        }

        // --- Stage Init Trampoline (PartsModel::vtable[6] -> makeActorDead) ---
        if (pc == kStageInitPrePc) {
            const uint32_t sp = state.r[13];
            const uint32_t actorInitInfo = state.r[8];
            if (mInStageInitHook ||
                state.r[14] != mBuild->ItemStockLayoutPartsDeadRetPc ||
                state.r[4] != 0U ||
                sp < 0x00100000U || (sp & 3U) != 0U ||
                actorInitInfo < 0x00100000U || (actorInitInfo & 3U) != 0U) {
                return branchTo(mBuild->PartsMakeActorDeadPc);
            }

            const uint32_t frameSp = sp - kStageFrameBytes;
            if (!memory.Write32(frameSp + kSfArgBlendNum, 1U) ||
                !memory.Write32(frameSp + kSfArgSuffix, 0U) ||
                !memory.Write32(frameSp + kSfSavedLr, state.r[14]) ||
                !memory.Write32(frameSp + kSfParentInitInfo, actorInitInfo) ||
                !memory.Write32(frameSp + kSfItemGen, 0U) ||
                !memory.Write32(frameSp + kSfItemStock, 0U) ||
                !memory.Write32(frameSp + kSfCurActor, 0U) ||
                !memory.Write32(frameSp + kSfLoopIdx, 0U) ||
                !memory.Write32(frameSp + kSfSavedR4, state.r[4]) ||
                !memory.Write32(frameSp + kSfSavedR5, state.r[5]) ||
                !memory.Write32(frameSp + kSfMagic, kStageFrameMagic) ||
                !memory.Write32(frameSp + kSfEmptyByml, 0U) ||
                !memory.Write32(frameSp + kSfEmptyByml + 4U, 0U) ||
                !memory.Write32(frameSp + kSfSafeStr, mBuild->SafeStringVtable) ||
                !memory.Write32(frameSp + kSfSafeStr + 4U, mBuild->BlockPropellerStr)) {
                return branchTo(mBuild->PartsMakeActorDeadPc);
            }

            mInStageInitHook = true;
            mSeenInCourse = false;
            state.r[13] = frameSp;
            state.r[14] = kStageInitAfterDeadPc;
            return branchTo(mBuild->PartsMakeActorDeadPc);
        }

        const auto finishStageInit = [&]() noexcept -> bool {
            const uint32_t frameSp = state.r[13];
            uint32_t savedLr = 0U, savedR4 = 0U, savedR5 = 0U, magic = 0U;
            if (!memory.Read32(frameSp + kSfSavedLr, &savedLr) ||
                !memory.Read32(frameSp + kSfSavedR4, &savedR4) ||
                !memory.Read32(frameSp + kSfSavedR5, &savedR5) ||
                !memory.Read32(frameSp + kSfMagic, &magic) ||
                magic != kStageFrameMagic) {
                mInStageInitHook = false;
                return false;
            }
            mInStageInitHook = false;
            state.r[4] = savedR4;
            state.r[5] = savedR5;
            state.r[13] = frameSp + kStageFrameBytes;
            return branchTo(savedLr);
        };

        if (pc == kStageInitAfterDeadPc) {
            mStageItemStock = 0U;
            mStageSuperStarReady = false;
            mStageSuperStarIconParts = 0U;
            mStagePropellerIconParts = 0U;
            mStagePropellerBladesIconParts = 0U;
            mStagePropellerBladesAlive = false;
            mLatchedCustomReserveItem = 0U;
            mStageBlockPropellers = {};
            mStagePropellerInFlight = {};
            mStagePropellerFlightTicks = {};
            mStagePropellerVelPtr = {};
            ClearStickyViewCtrlAreas();
            state.r[0] = 10U; // SceneObj 10 = ItemGenerator
            state.r[14] = kStageInitAfterGetGenPc;
            return branchTo(mBuild->GetSceneObjPc);
        }

        if (pc == kStageInitAfterGetGenPc) {
            const uint32_t frameSp = state.r[13];
            const uint32_t itemGen = state.r[0];
            if (!IsValidHeapPtr(itemGen) || !memory.Write32(frameSp + kSfItemGen, itemGen)) {
                return finishStageInit();
            }
            state.r[0] = 18U; // SceneObj 18 = ItemStock (+8 offset)
            state.r[14] = kStageInitAfterGetStockPc;
            return branchTo(mBuild->GetSceneObjPc);
        }

        if (pc == kStageInitAfterGetStockPc) {
            const uint32_t frameSp = state.r[13];
            const uint32_t rawStock = state.r[0];
            uint32_t itemGen = 0U, actorInitInfo = 0U;
            if (rawStock <= 8U || !IsValidHeapPtr(rawStock - 8U) ||
                !memory.Read32(frameSp + kSfItemGen, &itemGen) ||
                !memory.Read32(frameSp + kSfParentInitInfo, &actorInitInfo)) {
                return finishStageInit();
            }
            const uint32_t itemStock = rawStock - 8U;
            (void)memory.Write32(frameSp + kSfItemStock, itemStock);
            mStageItemStock = itemStock;

            // Declare SuperStar pool in ItemGenerator owned by ItemStock.
            state.r[0] = itemGen;
            state.r[1] = itemStock;
            state.r[2] = mBuild->ItemStockNameStr;
            state.r[3] = actorInitInfo;
            state.r[14] = kStageInitAfterDeclStarPc;
            return branchTo(mBuild->DeclareSuperStarPc);
        }

        if (pc == kStageInitAfterDeclStarPc) {
            mStageSuperStarReady = true;
            state.r[0] = kBlockPropellerSize;
            state.r[14] = kStageInitAfterNewPropPc;
            return branchTo(mBuild->OperatorNewPc);
        }

        if (pc == kStageInitAfterNewPropPc) {
            const uint32_t frameSp = state.r[13];
            const uint32_t propPtr = state.r[0];
            if (!IsValidHeapPtr(propPtr) || !memory.Write32(frameSp + kSfCurActor, propPtr)) {
                ++mStats.StageCustomInits;
                return finishStageInit();
            }
            state.r[0] = propPtr;
            state.r[1] = frameSp + kSfSafeStr; // sead::SafeString{"BlockPropeller"}
            state.r[14] = kStageInitAfterCtorPropPc;
            return branchTo(mBuild->BlockPropellerCtorPc);
        }

        if (pc == kStageInitAfterCtorPropPc) {
            const uint32_t frameSp = state.r[13];
            uint32_t propPtr = 0U, actorInitInfo = 0U;
            if (!memory.Read32(frameSp + kSfCurActor, &propPtr) ||
                !memory.Read32(frameSp + kSfParentInitInfo, &actorInitInfo)) {
                return finishStageInit();
            }
            state.r[0] = propPtr;
            state.r[1] = actorInitInfo;
            state.r[14] = kStageInitAfterInitPropPc;
            return branchTo(mBuild->InitActorPc);
        }

        if (pc == kStageInitAfterInitPropPc) {
            const uint32_t frameSp = state.r[13];
            uint32_t propPtr = 0U, propIdx = 0U;
            if (memory.Read32(frameSp + kSfCurActor, &propPtr) &&
                memory.Read32(frameSp + kSfLoopIdx, &propIdx) &&
                propIdx < kBlockPropellerPoolCount) {
                mStageBlockPropellers[propIdx] = propPtr;
                ++propIdx;
                (void)memory.Write32(frameSp + kSfLoopIdx, propIdx);
                if (propIdx < kBlockPropellerPoolCount) {
                    state.r[0] = kBlockPropellerSize;
                    state.r[14] = kStageInitAfterNewPropPc;
                    return branchTo(mBuild->OperatorNewPc);
                }
            }

            // Now build genuine 3D HUD PartsModel icons for SuperStar & BlockPropeller
            // using KinokoSuper's InitActor_ItemStock.byml template.
            uint32_t parentInit = 0U;
            uint32_t p1 = 0U, p2 = 0U, p4 = 0U, p5 = 0U;
            static constexpr std::array<uint8_t, 23> kObjKinoko{
                'O','b','j','e','c','t','D','a','t','a','/',
                'K','i','n','o','k','o','S','u','p','e','r','\0'};
            static constexpr std::array<uint8_t, 20> kInitStock{
                'I','n','i','t','A','c','t','o','r','_',
                'I','t','e','m','S','t','o','c','k','\0'};
            static constexpr std::array<uint8_t, 21> kObjStar{
                'O','b','j','e','c','t','D','a','t','a','/',
                'S','u','p','e','r','S','t','a','r','\0'};
            static constexpr std::array<uint8_t, 26> kObjProp{
                'O','b','j','e','c','t','D','a','t','a','/',
                'B','l','o','c','k','P','r','o','p','e','l','l','e','r','\0'};
            // Shift-JIS ItemStock HUD model executor category.
            static constexpr std::array<uint8_t, 23> kExecCat{
                0x83U, 0x41U, 0x83U, 0x43U, 0x83U, 0x65U, 0x83U, 0x80U,
                0x83U, 0x58U, 0x83U, 0x67U, 0x83U, 0x62U, 0x83U, 0x4EU,
                0x83U, 0x82U, 0x83U, 0x66U, 0x83U, 0x8BU, 0x00U};
            static constexpr std::array<uint8_t, 9> kWaitItem{
                'W','a','i','t','I','t','e','m','\0'};
            static constexpr std::array<uint8_t, 35> kObjPropBlades{
                'O','b','j','e','c','t','D','a','t','a','/',
                'B','l','o','c','k','P','r','o','p','e','l','l','e','r',
                'P','r','o','p','e','l','l','e','r','\0'};
            static constexpr std::array<uint8_t, 6> kStockAnim{
                'S','t','o','c','k','\0'};
            if (!memory.Read32(frameSp + kSfParentInitInfo, &parentInit) ||
                !memory.Read32(parentInit + 0x04U, &p1) ||
                !memory.Read32(parentInit + 0x08U, &p2) ||
                !memory.Read32(parentInit + 0x10U, &p4) ||
                !memory.Read32(parentInit + 0x14U, &p5) ||
                !memory.Write32(frameSp + kSfLocalInitInfo + 0x00U, frameSp + kSfEmptyByml) ||
                !memory.Write32(frameSp + kSfLocalInitInfo + 0x04U, p1) ||
                !memory.Write32(frameSp + kSfLocalInitInfo + 0x08U, p2) ||
                !memory.Write32(frameSp + kSfLocalInitInfo + 0x0CU, 0U) ||
                !memory.Write32(frameSp + kSfLocalInitInfo + 0x10U, p4) ||
                !memory.Write32(frameSp + kSfLocalInitInfo + 0x14U, p5) ||
                !memory.WriteHostBytes(frameSp + kSfStrObjKinoko, kObjKinoko) ||
                !memory.WriteHostBytes(frameSp + kSfStrInitStock, kInitStock) ||
                !memory.WriteHostBytes(frameSp + kSfStrObjStar, kObjStar) ||
                !memory.WriteHostBytes(frameSp + kSfStrObjProp, kObjProp) ||
                !memory.WriteHostBytes(frameSp + kSfStrExecCat, kExecCat) ||
                !memory.WriteHostBytes(frameSp + kSfStrWaitItem, kWaitItem) ||
                !memory.WriteHostBytes(frameSp + kSfStrObjPropBlades, kObjPropBlades) ||
                !memory.WriteHostBytes(frameSp + kSfStrStock, kStockAnim) ||
                !memory.Write32(frameSp + kSfSafeStr, mBuild->SafeStringVtable) ||
                !memory.Write32(frameSp + kSfSafeStr + 4U, frameSp + kSfStrObjKinoko)) {
                ++mStats.StageCustomInits;
                return finishStageInit();
            }
            state.r[0] = frameSp + kSfSafeStr;
            state.r[14] = kStageInitAfterFindKinokoResPc;
            return branchTo(mBuild->FindOrCreateResourcePc);
        }

        if (pc == kStageInitAfterFindKinokoResPc) {
            const uint32_t frameSp = state.r[13];
            const uint32_t kinokoRes = state.r[0];
            if (!IsValidHeapPtr(kinokoRes) ||
                !memory.Write32(frameSp + kSfSafeStr, mBuild->SafeStringVtable) ||
                !memory.Write32(frameSp + kSfSafeStr + 4U, frameSp + kSfStrInitStock)) {
                ++mStats.StageCustomInits;
                return finishStageInit();
            }
            state.r[0] = kinokoRes;
            state.r[1] = frameSp + kSfSafeStr;
            state.r[14] = kStageInitAfterGetItemStockBymlPc;
            return branchTo(mBuild->TryGetBymlFromArcNamePc);
        }

        if (pc == kStageInitAfterGetItemStockBymlPc) {
            const uint32_t frameSp = state.r[13];
            const uint32_t bymlData = state.r[0];
            if (!IsValidHeapPtr(bymlData)) {
                ++mStats.StageCustomInits;
                return finishStageInit();
            }
            state.r[0] = frameSp + kSfStockBymlIter;
            state.r[1] = bymlData;
            state.r[14] = kStageInitAfterBymlIterPc;
            return branchTo(mBuild->ByamlIterCtorPc);
        }

        if (pc == kStageInitAfterBymlIterPc) {
            const uint32_t frameSp = state.r[13];
            (void)memory.Write32(frameSp + kSfLoopIdx, 0U);
            state.r[0] = kPartsModelSize;
            state.r[14] = kStageInitAfterNewIconPc;
            return branchTo(mBuild->OperatorNewPc);
        }

        if (pc == kStageInitAfterNewIconPc) {
            const uint32_t frameSp = state.r[13];
            const uint32_t partsPtr = state.r[0];
            uint32_t iconIdx = 0U;
            if (!IsValidHeapPtr(partsPtr) ||
                !memory.Read32(frameSp + kSfLoopIdx, &iconIdx) ||
                !memory.Write32(frameSp + kSfCurActor, partsPtr)) {
                ++mStats.StageCustomInits;
                return finishStageInit();
            }
            state.r[0] = partsPtr;
            state.r[1] = (iconIdx == 0U) ? mBuild->SuperStarStr : mBuild->BlockPropellerStr;
            state.r[14] = kStageInitAfterCtorIconPc;
            return branchTo(mBuild->PartsModelCtorPc);
        }

        if (pc == kStageInitAfterCtorIconPc) {
            const uint32_t frameSp = state.r[13];
            uint32_t partsPtr = 0U;
            if (!memory.Read32(frameSp + kSfCurActor, &partsPtr)) {
                ++mStats.StageCustomInits;
                return finishStageInit();
            }
            state.r[0] = partsPtr;
            state.r[1] = frameSp + kSfLocalInitInfo;
            state.r[14] = kStageInitAfterPoseIconPc;
            return branchTo(mBuild->InitActorPoseTrsvPc);
        }

        if (pc == kStageInitAfterPoseIconPc) {
            const uint32_t frameSp = state.r[13];
            uint32_t partsPtr = 0U, iconIdx = 0U;
            if (!memory.Read32(frameSp + kSfCurActor, &partsPtr) ||
                !memory.Read32(frameSp + kSfLoopIdx, &iconIdx) ||
                !memory.Write32(frameSp + kSfArgBlendNum, 1U) ||
                !memory.Write32(frameSp + kSfArgSuffix, 0U)) {
                ++mStats.StageCustomInits;
                return finishStageInit();
            }
            state.r[0] = partsPtr;
            state.r[1] = frameSp + kSfLocalInitInfo;
            state.r[2] = frameSp + kSfStockBymlIter;
            const uint32_t objStrOff =
                (iconIdx == 0U) ? kSfStrObjStar
                                : ((iconIdx == 1U) ? kSfStrObjProp : kSfStrObjPropBlades);
            state.r[3] = frameSp + objStrOff;
            state.r[14] = kStageInitAfterModelIconPc;
            return branchTo(mBuild->InitActorModelKeeperPc);
        }

        if (pc == kStageInitAfterModelIconPc) {
            const uint32_t frameSp = state.r[13];
            uint32_t partsPtr = 0U, iconIdx = 0U;
            if (!memory.Read32(frameSp + kSfCurActor, &partsPtr) ||
                !memory.Read32(frameSp + kSfLoopIdx, &iconIdx)) {
                ++mStats.StageCustomInits;
                return finishStageInit();
            }
            if (iconIdx == 0U) {
                // SuperStar's built-in "Stock" skeletal animation includes a constant
                // +39.0 deg Y bone rotation; counter-rotate actor pose by -39.0 deg and
                // pre-start "Stock" so Super Star faces dead-straight forward on every frame.
                uint32_t posePtr = 0U;
                if (ReadU32(memory, partsPtr + 0x14U, posePtr) && IsValidHeapPtr(posePtr)) {
                    (void)memory.Write32(posePtr + 0x14U, std::bit_cast<uint32_t>(-39.0F));
                }
                state.r[0] = partsPtr;
                state.r[1] = frameSp + kSfStrStock;
                state.r[2] = 0U;
                state.r[14] = kStageInitAfterAnimIconPc;
                return branchTo(mBuild->TryStartSklAnimIfExistPc);
            }
            if (iconIdx == 1U || iconIdx == 2U) {
                // Frame BlockPropeller (box) and BlockPropellerPropeller (spinning
                // blades mounted at local Propeller bone y=90.96) front-facing and
                // matched in size to the other 3D reserve icons.
                uint32_t posePtr = 0U;
                if (ReadU32(memory, partsPtr + 0x14U, posePtr) && IsValidHeapPtr(posePtr)) {
                    const float tx = 0.0F;
                    const float ty = (iconIdx == 1U) ? 14.0F : 95.85F;
                    const float tz = (iconIdx == 1U) ? 0.0F : 17.40F;
                    (void)memory.Write32(posePtr + 0x04U, std::bit_cast<uint32_t>(tx));
                    (void)memory.Write32(posePtr + 0x08U, std::bit_cast<uint32_t>(ty));
                    (void)memory.Write32(posePtr + 0x0CU, std::bit_cast<uint32_t>(tz));
                    (void)memory.Write32(posePtr + 0x10U, std::bit_cast<uint32_t>(12.0F)); // rot.x
                    (void)memory.Write32(posePtr + 0x14U, std::bit_cast<uint32_t>(0.0F));  // rot.y
                    (void)memory.Write32(posePtr + 0x1CU, std::bit_cast<uint32_t>(0.92F)); // scale.x
                    (void)memory.Write32(posePtr + 0x20U, std::bit_cast<uint32_t>(0.92F)); // scale.y
                    (void)memory.Write32(posePtr + 0x24U, std::bit_cast<uint32_t>(0.92F)); // scale.z
                }
                if (iconIdx == 2U) {
                    state.r[0] = partsPtr;
                    state.r[1] = frameSp + kSfStrWaitItem;
                    state.r[2] = 0U;
                    state.r[14] = kStageInitAfterAnimIconPc;
                    return branchTo(mBuild->TryStartSklAnimIfExistPc);
                }
            }
            state.r[0] = partsPtr;
            state.r[1] = frameSp + kSfLocalInitInfo;
            state.r[2] = frameSp + kSfStrExecCat;
            state.r[14] = kStageInitAfterExecIconPc;
            return branchTo(mBuild->RegisterExecutorPc);
        }

        if (pc == kStageInitAfterAnimIconPc) {
            const uint32_t frameSp = state.r[13];
            uint32_t partsPtr = 0U;
            if (!memory.Read32(frameSp + kSfCurActor, &partsPtr)) {
                ++mStats.StageCustomInits;
                return finishStageInit();
            }
            state.r[0] = partsPtr;
            state.r[1] = frameSp + kSfLocalInitInfo;
            state.r[2] = frameSp + kSfStrExecCat;
            state.r[14] = kStageInitAfterExecIconPc;
            return branchTo(mBuild->RegisterExecutorPc);
        }

        if (pc == kStageInitAfterExecIconPc) {
            const uint32_t frameSp = state.r[13];
            uint32_t partsPtr = 0U;
            if (!memory.Read32(frameSp + kSfCurActor, &partsPtr)) {
                ++mStats.StageCustomInits;
                return finishStageInit();
            }
            state.r[0] = partsPtr;
            state.r[14] = kStageInitAfterDeadIconPc;
            return branchTo(mBuild->PartsMakeActorDeadPc);
        }

        if (pc == kStageInitAfterDeadIconPc) {
            const uint32_t frameSp = state.r[13];
            uint32_t partsPtr = 0U, iconIdx = 0U;
            if (memory.Read32(frameSp + kSfCurActor, &partsPtr) &&
                memory.Read32(frameSp + kSfLoopIdx, &iconIdx) &&
                iconIdx < kCustomIconCount) {
                uint32_t modelKeeper = 0U;
                if (IsValidHeapPtr(partsPtr) &&
                    ReadU32(memory, partsPtr + 0x28U, modelKeeper) &&
                    IsValidHeapPtr(modelKeeper)) {
                    if (iconIdx == 0U) {
                        mStageSuperStarIconParts = partsPtr;
                    } else if (iconIdx == 1U) {
                        mStagePropellerIconParts = partsPtr;
                    } else {
                        mStagePropellerBladesIconParts = partsPtr;
                    }
                    ++mStats.StageCustomIconInits;
                }
                ++iconIdx;
                (void)memory.Write32(frameSp + kSfLoopIdx, iconIdx);
                if (iconIdx < kCustomIconCount) {
                    state.r[0] = kPartsModelSize;
                    state.r[14] = kStageInitAfterNewIconPc;
                    return branchTo(mBuild->OperatorNewPc);
                }
            }
            ++mStats.StageCustomInits;
            return finishStageInit();
        }

        // --- Reserve Drop Trampoline (KinokoSuper::ItemActor vtable[1]) ---
        if (pc == kReserveDropPrePc) {
            const uint32_t sp = state.r[13];
            const bool fromUseStockItem = (state.r[14] == mBuild->UseStockItemAfterMushroomPc);
            const uint8_t effectiveReserve =
                (mActiveReserveItem != 0U) ? mActiveReserveItem : mLatchedCustomReserveItem;
            const bool wantStar = (effectiveReserve == kReserveSuperStar);
            const bool wantProp = (effectiveReserve == kReservePropellerBox);
            if (!fromUseStockItem || (!wantStar && !wantProp) ||
                sp < 0x00100000U || (sp & 3U) != 0U) {
                return branchTo(mBuild->KinokoAppearFromStockPc);
            }

            const uint32_t frameSp = sp - kDropFrameBytes;
            if (!memory.Write32(frameSp + 0x00U, state.r[14]) ||
                !memory.Write32(frameSp + 0x04U, 0U) ||
                !memory.Write32(frameSp + 0x18U, kDropFrameMagic) ||
                !memory.Write32(frameSp + 0x1CU, 0U)) {
                return branchTo(mBuild->KinokoAppearFromStockPc);
            }

            if (wantStar) {
                if (mActiveReserveItem == 0U) {
                    mLatchedCustomReserveItem = 0U;
                }
                const uint32_t itemStock = state.r[5];
                if (mStageSuperStarReady && IsValidHeapPtr(itemStock) && itemStock == mStageItemStock) {
                    // Launch a genuine 3D Super Star forward in an arc via
                    // SuperStar's native forward pop-up nerve (vtable[2]).
                    (void)memory.Write32(frameSp + 0x04U, itemStock);
                    (void)memory.Write32(frameSp + 0x08U, state.r[1]); // pos*
                    (void)memory.Write32(frameSp + 0x0CU, state.r[2]); // quat*
                    state.r[0] = 10U; // SceneObj 10 = ItemGenerator
                    state.r[13] = frameSp;
                    state.r[14] = kReserveDropAfterGetStarGenPc;
                    return branchTo(mBuild->GetSceneObjPc);
                }
                // Fallback if stage pool was unavailable: grant genuine
                // PlayerSuperStar invincibility directly.
                state.r[13] = frameSp;
                state.r[14] = kReserveDropAfterGetPlayerPc;
                return branchTo(mBuild->GetPlayerActorPc);
            }

            // wantProp: select a dead or idle BlockPropeller from our 2-actor pool.
            size_t propSlot = kBlockPropellerPoolCount;
            const uint32_t prop = SelectReadyBlockPropeller(memory, &propSlot);
            if (prop == 0U) {
                if (mActiveReserveItem == 0U) {
                    mLatchedCustomReserveItem = 0U;
                }
                return branchTo(mBuild->KinokoAppearFromStockPc);
            }
            if (mActiveReserveItem == 0U) {
                mLatchedCustomReserveItem = 0U;
            }

            // Extract Mario's facing horizontal unit vector from ItemStock's
            // quaternion (+Z axis in sead::Quatf [x, y, z, w]).
            float fx = 0.0F;
            float fz = 1.0F;
            const uint32_t quatAddr = state.r[2];
            uint32_t qxBits = 0U, qyBits = 0U, qzBits = 0U, qwBits = 0U;
            if (quatAddr >= 0x00100000U && (quatAddr & 3U) == 0U &&
                memory.Read32(quatAddr + 0U, &qxBits) &&
                memory.Read32(quatAddr + 4U, &qyBits) &&
                memory.Read32(quatAddr + 8U, &qzBits) &&
                memory.Read32(quatAddr + 12U, &qwBits)) {
                const float qx = std::bit_cast<float>(qxBits);
                const float qy = std::bit_cast<float>(qyBits);
                const float qz = std::bit_cast<float>(qzBits);
                const float qw = std::bit_cast<float>(qwBits);
                const float rawFx = 2.0F * (qx * qz + qw * qy);
                const float rawFz = 1.0F - 2.0F * (qx * qx + qy * qy);
                const float len = std::sqrt(rawFx * rawFx + rawFz * rawFz);
                if (len > 1.0e-4F) {
                    fx = rawFx / len;
                    fz = rawFz / len;
                }
            }

            // Spawn cleanly ahead of and above Mario's hitbox (ItemStock's pos
            // is at Mario's chest, ~50 units above feet, and BlockPropeller is
            // ~100 units wide) so it arcs forward onto the ground instead of
            // equipping onto Mario's head on frame 0.
            uint32_t pxBits = 0U, pyBits = 0U, pzBits = 0U;
            const uint32_t posAddr = state.r[1];
            uint32_t targetPosAddr = posAddr;
            if (posAddr >= 0x00100000U && (posAddr & 3U) == 0U &&
                memory.Read32(posAddr + 0U, &pxBits) &&
                memory.Read32(posAddr + 4U, &pyBits) &&
                memory.Read32(posAddr + 8U, &pzBits)) {
                const float sx = std::bit_cast<float>(pxBits) + fx * 90.0F;
                const float sy = std::bit_cast<float>(pyBits) + 70.0F;
                const float sz = std::bit_cast<float>(pzBits) + fz * 90.0F;
                if (memory.Write32(frameSp + 0x08U, std::bit_cast<uint32_t>(sx)) &&
                    memory.Write32(frameSp + 0x0CU, std::bit_cast<uint32_t>(sy)) &&
                    memory.Write32(frameSp + 0x10U, std::bit_cast<uint32_t>(sz))) {
                    targetPosAddr = frameSp + 0x08U;
                }
            }

            constexpr float kThrowHorizSpeed = 7.5F;
            constexpr float kThrowUpSpeed = 10.5F;
            (void)memory.Write32(frameSp + 0x04U, prop);
            (void)memory.Write32(frameSp + 0x14U, static_cast<uint32_t>(propSlot));
            (void)memory.Write32(frameSp + 0x1CU, std::bit_cast<uint32_t>(fx * kThrowHorizSpeed));
            (void)memory.Write32(frameSp + 0x20U, std::bit_cast<uint32_t>(kThrowUpSpeed));
            (void)memory.Write32(frameSp + 0x24U, std::bit_cast<uint32_t>(fz * kThrowHorizSpeed));
            state.r[0] = prop;
            state.r[1] = targetPosAddr;
            state.r[13] = frameSp;
            state.r[14] = kReserveDropAfterSetTransPc;
            return branchTo(mBuild->SetTransPc);
        }

        if (pc == kReserveDropAfterGetStarGenPc) {
            const uint32_t frameSp = state.r[13];
            uint32_t savedLr = 0U, itemStock = 0U, magic = 0U;
            if (!memory.Read32(frameSp + 0x00U, &savedLr) ||
                !memory.Read32(frameSp + 0x04U, &itemStock) ||
                !memory.Read32(frameSp + 0x18U, &magic) ||
                magic != kDropFrameMagic) {
                return false;
            }
            const uint32_t itemGen = state.r[0];
            if (!IsValidHeapPtr(itemGen) || !IsValidHeapPtr(itemStock)) {
                state.r[13] = frameSp + kDropFrameBytes;
                return branchTo(savedLr);
            }
            state.r[0] = itemGen;
            state.r[1] = itemStock;
            state.r[14] = kReserveDropAfterTryGetStarPc;
            return branchTo(mBuild->TryGetSuperStarPc);
        }

        if (pc == kReserveDropAfterTryGetStarPc) {
            const uint32_t frameSp = state.r[13];
            uint32_t savedLr = 0U, posAddr = 0U, quatAddr = 0U, magic = 0U;
            if (!memory.Read32(frameSp + 0x00U, &savedLr) ||
                !memory.Read32(frameSp + 0x08U, &posAddr) ||
                !memory.Read32(frameSp + 0x0CU, &quatAddr) ||
                !memory.Read32(frameSp + 0x18U, &magic) ||
                magic != kDropFrameMagic) {
                return false;
            }
            const uint32_t star = state.r[0];
            if (!IsValidHeapPtr(star)) {
                // Super Star pool momentarily exhausted; return cleanly.
                state.r[13] = frameSp + kDropFrameBytes;
                return branchTo(savedLr);
            }
            state.r[0] = star + 0x60U; // SuperStar::ItemActor*
            state.r[1] = posAddr;
            state.r[2] = quatAddr;
            state.r[14] = kReserveDropPostPc;
            ++mStats.CustomSuperStarDrops;
            return branchTo(mBuild->SuperStarAppearForwardPc);
        }

        if (pc == kReserveDropAfterSetTransPc) {
            const uint32_t frameSp = state.r[13];
            uint32_t prop = 0U, magic = 0U;
            if (!memory.Read32(frameSp + 0x04U, &prop) ||
                !memory.Read32(frameSp + 0x18U, &magic) ||
                magic != kDropFrameMagic || !IsValidHeapPtr(prop)) {
                return false;
            }
            state.r[0] = prop;
            state.r[14] = kReserveDropAfterPropAppearPc;
            ++mStats.CustomPropellerDrops;
            return branchTo(mBuild->BlockPropellerAppearPc);
        }

        if (pc == kReserveDropAfterPropAppearPc) {
            const uint32_t frameSp = state.r[13];
            uint32_t prop = 0U, magic = 0U;
            if (!memory.Read32(frameSp + 0x04U, &prop) ||
                !memory.Read32(frameSp + 0x18U, &magic) ||
                magic != kDropFrameMagic || !IsValidHeapPtr(prop)) {
                return false;
            }
            // Skip NrvAppear (which plays the upside-down pop-out animation and
            // has no gravity) and enter upright NrvWait immediately, then
            // invalidate the solid "Wait" cube collision so Mario can walk right
            // into the landed box to equip it like any other reserve item.
            uint32_t nk = 0U;
            if (ReadU32(memory, prop + 0x2CU, nk) && IsValidHeapPtr(nk)) {
                (void)WriteHostU32(memory, nk + 0x08U, mBuild->BlockPropellerNrvWait);
                (void)WriteHostU32(memory, nk + 0x0CU, 0U);
            }
            state.r[0] = prop;
            state.r[1] = mBuild->WaitCollisionStr;
            state.r[14] = kReserveDropAfterPropInvColPc;
            return branchTo(mBuild->InvalidateCollisionPartsPc);
        }

        if (pc == kReserveDropAfterPropInvColPc) {
            const uint32_t frameSp = state.r[13];
            uint32_t prop = 0U, magic = 0U;
            if (!memory.Read32(frameSp + 0x04U, &prop) ||
                !memory.Read32(frameSp + 0x18U, &magic) ||
                magic != kDropFrameMagic || !IsValidHeapPtr(prop)) {
                return false;
            }
            state.r[0] = prop;
            state.r[14] = kReserveDropAfterPropOnCollidePc;
            return branchTo(mBuild->OnCollidePc);
        }

        if (pc == kReserveDropAfterPropOnCollidePc) {
            const uint32_t frameSp = state.r[13];
            uint32_t prop = 0U, magic = 0U;
            if (!memory.Read32(frameSp + 0x04U, &prop) ||
                !memory.Read32(frameSp + 0x18U, &magic) ||
                magic != kDropFrameMagic || !IsValidHeapPtr(prop)) {
                return false;
            }
            state.r[0] = prop;
            state.r[14] = kReserveDropAfterPropVelPtrPc;
            return branchTo(mBuild->GetVelocityPtrPc);
        }

        if (pc == kReserveDropAfterPropVelPtrPc) {
            const uint32_t frameSp = state.r[13];
            uint32_t savedLr = 0U, slotIdx = 0U, magic = 0U;
            uint32_t vxBits = 0U, vyBits = 0U, vzBits = 0U;
            if (!memory.Read32(frameSp + 0x00U, &savedLr) ||
                !memory.Read32(frameSp + 0x14U, &slotIdx) ||
                !memory.Read32(frameSp + 0x18U, &magic) ||
                !memory.Read32(frameSp + 0x1CU, &vxBits) ||
                !memory.Read32(frameSp + 0x20U, &vyBits) ||
                !memory.Read32(frameSp + 0x24U, &vzBits) ||
                magic != kDropFrameMagic) {
                return false;
            }
            const uint32_t velPtr = state.r[0];
            if (IsValidHeapPtr(velPtr)) {
                (void)memory.Write32(velPtr + 0x00U, vxBits);
                (void)memory.Write32(velPtr + 0x04U, vyBits);
                (void)memory.Write32(velPtr + 0x08U, vzBits);
            }
            if (slotIdx < kBlockPropellerPoolCount) {
                mStagePropellerInFlight[slotIdx] = IsValidHeapPtr(velPtr);
                mStagePropellerFlightTicks[slotIdx] = 0U;
                mStagePropellerVelPtr[slotIdx] = IsValidHeapPtr(velPtr) ? velPtr : 0U;
            }
            state.r[13] = frameSp + kDropFrameBytes;
            return branchTo(savedLr);
        }

        if (pc == kReserveDropAfterGetPlayerPc) {
            const uint32_t frameSp = state.r[13];
            uint32_t savedLr = 0U, magic = 0U;
            if (!memory.Read32(frameSp + 0x00U, &savedLr) ||
                !memory.Read32(frameSp + 0x18U, &magic) ||
                magic != kDropFrameMagic) {
                return false;
            }
            const uint32_t player = state.r[0];
            uint32_t pCore = 0U, starCtrl = 0U;
            if (IsValidHeapPtr(player) &&
                memory.Read32(player + 0x74U, &pCore) && IsValidHeapPtr(pCore) &&
                memory.Read32(pCore + 0x54U, &starCtrl) && IsValidHeapPtr(starCtrl)) {
                state.r[0] = starCtrl;
                state.r[14] = kReserveDropPostPc;
                ++mStats.CustomSuperStarFallbacks;
                return branchTo(mBuild->PlayerSuperStarStartPc);
            }
            state.r[13] = frameSp + kDropFrameBytes;
            return branchTo(savedLr);
        }

        if (pc == kReserveDropPostPc) {
            const uint32_t frameSp = state.r[13];
            uint32_t savedLr = 0U, magic = 0U;
            if (!memory.Read32(frameSp + 0x00U, &savedLr) ||
                !memory.Read32(frameSp + 0x18U, &magic) ||
                magic != kDropFrameMagic) {
                return false;
            }
            state.r[13] = frameSp + kDropFrameBytes;
            return branchTo(savedLr);
        }

        return false;
    }

  private:
    static constexpr bool IsValidHeapPtr(uint32_t addr) noexcept {
        return (addr & 3U) == 0U && addr >= kHeapMin && addr < kHeapMax;
    }

    static constexpr bool IsValidStringPtr(uint32_t addr) noexcept {
        return (addr >= 0x00100000U && addr < 0x01000000U) ||
               (addr >= kHeapMin && addr < kHeapMax);
    }

    template <typename Memory>
    static const BuildInfo* FindMatchingBuild(Memory& memory) noexcept {
        return StarboardCtr::ProbeBuildSignatures(
                   [&memory](uint32_t addr, uint32_t& out) noexcept {
                       return ReadU32(memory, addr, out);
                   },
                   kKnownBuilds)
            .Build;
    }

    template <typename Memory>
    bool ResolveGameSystem(Memory& memory, uint32_t& outGameSys) const noexcept {
        uint32_t appGlobalPtr = kAppGlobalPtr;
        if (mBuild != nullptr) {
            appGlobalPtr = mBuild->AppGlobalPtr;
        } else if (const BuildInfo* detected = FindMatchingBuild(memory); detected != nullptr) {
            appGlobalPtr = detected->AppGlobalPtr;
        }
        uint32_t app = 0U;
        uint32_t a1 = 0U;
        uint32_t a2 = 0U;
        uint32_t a3 = 0U;
        uint32_t gameSys = 0U;
        if (!ReadU32(memory, appGlobalPtr, app) || !IsValidHeapPtr(app) ||
            !ReadU32(memory, app + 0x14U, a1) || !IsValidHeapPtr(a1) ||
            !ReadU32(memory, a1 + 0x1CU, a2) || !IsValidHeapPtr(a2) ||
            !ReadU32(memory, a2 + 0x90U, a3) || !IsValidHeapPtr(a3) ||
            !ReadU32(memory, a3 + 0x1B0U, gameSys) || !IsValidHeapPtr(gameSys)) {
            return false;
        }
        outGameSys = gameSys;
        return true;
    }

    template <typename Memory, size_t N>
    static void ReadGuestCString(Memory& memory, uint32_t addr,
                                 std::array<char, N>& out) noexcept {
        out = {};
        if (!IsValidStringPtr(addr)) {
            return;
        }
        size_t i = 0U;
        // Read leading unaligned bytes (if any), then 4-byte aligned words via ReadU32
        // so per-frame stage polling does 4x fewer guest memory lookups.
        while (i + 1U < N && ((addr + static_cast<uint32_t>(i)) & 3U) != 0U) {
            uint8_t byte = 0U;
            if (!ReadU8(memory, addr + static_cast<uint32_t>(i), byte)) {
                out = {};
                return;
            }
            if (byte == 0U) {
                out[i] = '\0';
                return;
            }
            if (byte < 0x20U || byte > 0x7EU) {
                out = {};
                return;
            }
            out[i] = static_cast<char>(byte);
            ++i;
        }
        while (i + 4U < N) {
            const uint32_t wordAddr = addr + static_cast<uint32_t>(i);
            uint32_t word = 0U;
            if (!ReadU32(memory, wordAddr, word)) {
                break; // fall back to byte reads near end of mapped region
            }
            for (uint32_t lane = 0U; lane < 4U; ++lane) {
                const uint8_t byte = static_cast<uint8_t>((word >> (lane * 8U)) & 0xFFU);
                if (byte == 0U) {
                    out[i + lane] = '\0';
                    return;
                }
                if (byte < 0x20U || byte > 0x7EU) {
                    out = {};
                    return;
                }
                out[i + lane] = static_cast<char>(byte);
            }
            i += 4U;
        }
        for (; i + 1U < N; ++i) {
            uint8_t byte = 0U;
            if (!ReadU8(memory, addr + static_cast<uint32_t>(i), byte)) {
                out = {};
                return;
            }
            if (byte == 0U) {
                out[i] = '\0';
                return;
            }
            if (byte < 0x20U || byte > 0x7EU) {
                out = {};
                return;
            }
            out[i] = static_cast<char>(byte);
        }
        out[N - 1U] = '\0';
    }

    template <typename Memory>
    static bool ResolveWorldStage(Memory& memory, uint32_t gameSys, int32_t courseIndex,
                                  int32_t& outWorldIndex, int32_t& outStageIndex) noexcept {
        outWorldIndex = -1;
        outStageIndex = -1;
        if (courseIndex < 0) {
            return false;
        }
        uint32_t worldList = 0U;
        uint32_t worldArrayHdr = 0U;
        uint32_t worldPtrs = 0U;
        uint32_t worldCount = 0U;
        if (!ReadU32(memory, gameSys + 0x28U, worldList) || !IsValidHeapPtr(worldList) ||
            !ReadU32(memory, worldList + 0x00U, worldArrayHdr) ||
            !IsValidHeapPtr(worldArrayHdr) ||
            !ReadU32(memory, worldArrayHdr + 0x00U, worldPtrs) ||
            !IsValidHeapPtr(worldPtrs) ||
            !ReadU32(memory, worldArrayHdr + 0x04U, worldCount) ||
            worldCount == 0U || worldCount > kMaxWorlds) {
            return false;
        }
        uint32_t remaining = static_cast<uint32_t>(courseIndex);
        for (uint32_t w = 0U; w < worldCount; ++w) {
            uint32_t worldEntry = 0U;
            uint32_t stageCount = 0U;
            if (!ReadU32(memory, worldPtrs + w * 4U, worldEntry) ||
                !IsValidHeapPtr(worldEntry) ||
                !ReadU32(memory, worldEntry + 0x04U, stageCount) ||
                stageCount > kMaxStagesPerWorld) {
                return false;
            }
            if (remaining < stageCount) {
                outWorldIndex = static_cast<int32_t>(w);
                outStageIndex = static_cast<int32_t>(remaining);
                return true;
            }
            remaining -= stageCount;
        }
        return false;
    }

    template <size_t N>
    static void FormatWorldLabel(int32_t worldIdx, std::array<char, N>& out) noexcept {
        out = {};
        if (worldIdx < 0) {
            out[0] = '?';
            return;
        }
        if (worldIdx < 8) {
            std::snprintf(out.data(), out.size(), "W%d", worldIdx + 1);
        } else if (worldIdx < 16) {
            std::snprintf(out.data(), out.size(), "S%d", worldIdx - 7);
        } else {
            std::snprintf(out.data(), out.size(), "W%d", worldIdx + 1);
        }
    }

    template <typename Memory>
    static bool ReadStageInfoAt(Memory& memory, uint32_t gameSys, uint32_t sceneState,
                                StageInfo& out) noexcept {
        out = {};
        if (!memory.IsMapped(sceneState, 0x28U)) {
            return false;
        }
        uint32_t stageNamePtr = 0U;
        if (!ReadU32(memory, sceneState + 0x20U, stageNamePtr)) {
            return false;
        }
        if (stageNamePtr == 0U) {
            out.InCourse = false;
            return true;
        }
        out.InCourse = true;
        int32_t courseIndex = -1;
        if (ReadS32(memory, sceneState + 0x24U, courseIndex)) {
            out.CourseIndex = courseIndex;
        }
        ReadGuestCString(memory, stageNamePtr, out.StageName);
        if (ResolveWorldStage(memory, gameSys, out.CourseIndex, out.WorldIndex, out.StageIndex)) {
            out.HasWorldStage = true;
            FormatWorldLabel(out.WorldIndex, out.Label);
        } else {
            out.Label[0] = '?';
            out.Label[1] = '\0';
        }
        return true;
    }

    template <typename Memory>
    bool ObserveStageTransitionAt(Memory& memory, uint32_t gameSys, uint32_t sceneState) noexcept {
        if (!memory.IsMapped(sceneState, 0x28U)) {
            return false;
        }
        uint32_t stageNamePtr = 0U;
        if (!ReadU32(memory, sceneState + 0x20U, stageNamePtr)) {
            return false;
        }
        if (stageNamePtr == 0U) {
            mSuppressGameplayHaptics.store(true, std::memory_order_relaxed);
            if (!mLastStageInCourse) {
                return false;
            }
            mLastStageInCourse = false;
            mLastStageCourseIndex = -1;
            mLastStageName = {};
            mLastStageInfo = {};
            ClearStickyViewCtrlAreas();
            PublishStageName(mLastStageName);
            ++mStats.StageTransitions;
            std::fprintf(stderr, "SM3DL_STAGE: exit\n");
            return true;
        }
        int32_t courseIndex = -1;
        (void)ReadS32(memory, sceneState + 0x24U, courseIndex);
        std::array<char, 64> stageName{};
        ReadGuestCString(memory, stageNamePtr, stageName);
        const bool isPlayableCourse = !IsNonGameplayStageName(std::string_view(stageName.data()));
        mSuppressGameplayHaptics.store(!isPlayableCourse, std::memory_order_relaxed);
        if (mLastStageInCourse && courseIndex == mLastStageCourseIndex &&
            std::strncmp(stageName.data(), mLastStageName.data(), stageName.size()) == 0) {
            return false;
        }
        StageInfo info{};
        info.InCourse = true;
        info.CourseIndex = courseIndex;
        info.StageName = stageName;
        if (ResolveWorldStage(memory, gameSys, courseIndex, info.WorldIndex, info.StageIndex)) {
            info.HasWorldStage = true;
            FormatWorldLabel(info.WorldIndex, info.Label);
        } else {
            info.Label[0] = '?';
            info.Label[1] = '\0';
        }
        mLastStageInCourse = true;
        mLastStageCourseIndex = courseIndex;
        mLastStageName = stageName;
        mLastStageInfo = info;
        ClearStickyViewCtrlAreas();
        PublishStageName(stageName);
        ++mStats.StageTransitions;
        const char* worldStr = info.Label[0] != '\0' ? info.Label.data() : "?";
        const char* stageStr = info.StageName[0] != '\0' ? info.StageName.data() : "?";
        std::fprintf(stderr, "SM3DL_STAGE: enter stage=%s (world=%s idx=%d course=%d)\n",
                     stageStr, worldStr, info.StageIndex, info.CourseIndex);
        return true;
    }

    template <typename Memory>
    bool SetLayoutActorVisible(Memory& memory, uint32_t layoutActor, bool visible) noexcept {
        uint32_t keeper = 0U, layout = 0U, rootPane = 0U;
        if (!ReadU32(memory, layoutActor + 0x18U, keeper) || !IsValidHeapPtr(keeper) ||
            !ReadU32(memory, keeper + 0x0CU, layout) || !IsValidHeapPtr(layout) ||
            !ReadU32(memory, layout + 0x10U, rootPane) || !IsValidHeapPtr(rootPane)) {
            return false;
        }
        uint8_t flags = 0U;
        if (!ReadU8(memory, rootPane + 0xB7U, flags)) {
            return false;
        }
        const uint8_t desired = visible ? static_cast<uint8_t>(flags | 0x01U)
                                        : static_cast<uint8_t>(flags & ~0x01U);
        if (desired != flags) {
            if (!WriteU8(memory, rootPane + 0xB7U, desired)) {
                return false;
            }
            ++mStats.TimerHideToggles;
        }
        return true;
    }

    template <typename Memory>
    bool IsTimerLayoutStopped(Memory& memory) const noexcept {
        if (mBuild == nullptr || !IsValidHeapPtr(mStageTimerLayout)) {
            return false;
        }
        uint32_t vt = 0U, nk = 0U, curNerve = 0U;
        return ReadU32(memory, mStageTimerLayout, vt) && vt == mBuild->CounterTimeLimitVtable &&
               ReadU32(memory, mStageTimerLayout + 0x14U, nk) && IsValidHeapPtr(nk) &&
               ReadU32(memory, nk + 0x04U, curNerve) &&
               curNerve == mBuild->CounterTimeLimitNrvStop;
    }

    template <typename Memory>
    bool AreStageResultLayoutsDead(Memory& memory, uint32_t stageResult) const noexcept {
        if (mBuild == nullptr || !IsValidHeapPtr(stageResult)) {
            return false;
        }
        uint32_t vt = 0U;
        if (!ReadU32(memory, stageResult, vt) || vt != mBuild->StageResultVtable) {
            return false;
        }
        uint32_t timeLayout = 0U;
        uint8_t timeAlive = 0U;
        if (!ReadU32(memory, stageResult + 0x14U, timeLayout) || !IsValidHeapPtr(timeLayout) ||
            !ReadU8(memory, timeLayout + 0x2CU, timeAlive)) {
            return false;
        }
        return timeAlive == 0U;
    }

    template <typename Memory>
    bool SetStageResultLayoutsVisible(Memory& memory, uint32_t stageResult,
                                      bool visible) noexcept {
        if (mBuild == nullptr || !IsValidHeapPtr(stageResult)) {
            return false;
        }
        uint32_t vt = 0U;
        if (!ReadU32(memory, stageResult, vt) || vt != mBuild->StageResultVtable) {
            return false;
        }
        uint32_t timeLayout = 0U;
        if (!ReadU32(memory, stageResult + 0x14U, timeLayout) || !IsValidHeapPtr(timeLayout)) {
            return false;
        }
        return SetLayoutActorVisible(memory, timeLayout, visible);
    }

    template <typename Memory>
    void UpdateInFlightPropellers(Memory& memory) noexcept {
        for (size_t i = 0U; i < kBlockPropellerPoolCount; ++i) {
            if (!mStagePropellerInFlight[i]) continue;
            const uint32_t prop = mStageBlockPropellers[i];
            const uint32_t velPtr = mStagePropellerVelPtr[i];
            uint32_t vt = 0U, flagsWord = 0U, carrier = 0U, nk = 0U, curNerve = 0U, nextNerve = 0U;
            const bool waiting =
                IsValidHeapPtr(prop) && IsValidHeapPtr(velPtr) &&
                ReadU32(memory, prop, vt) && vt == mBuild->BlockPropellerVtable &&
                ReadU32(memory, prop + 0x54U, flagsWord) && (flagsWord & 0xFFU) == 0U &&
                ReadU32(memory, prop + 0x60U, carrier) && carrier == 0U &&
                ReadU32(memory, prop + 0x2CU, nk) && IsValidHeapPtr(nk) &&
                ReadU32(memory, nk + 0x04U, curNerve) &&
                ReadU32(memory, nk + 0x08U, nextNerve) &&
                (curNerve == mBuild->BlockPropellerNrvWait ||
                 nextNerve == mBuild->BlockPropellerNrvWait);
            if (!waiting) {
                if (IsValidHeapPtr(velPtr)) {
                    (void)memory.Write32(velPtr + 0x00U, 0U);
                    (void)memory.Write32(velPtr + 0x04U, 0U);
                    (void)memory.Write32(velPtr + 0x08U, 0U);
                }
                mStagePropellerInFlight[i] = false;
                mStagePropellerVelPtr[i] = 0U;
                continue;
            }
            uint32_t vxBits = 0U, vyBits = 0U, vzBits = 0U;
            if (!ReadU32(memory, velPtr + 0x00U, vxBits) ||
                !ReadU32(memory, velPtr + 0x04U, vyBits) ||
                !ReadU32(memory, velPtr + 0x08U, vzBits)) {
                mStagePropellerInFlight[i] = false;
                mStagePropellerVelPtr[i] = 0U;
                continue;
            }
            float vx = std::bit_cast<float>(vxBits);
            float vy = std::bit_cast<float>(vyBits);
            float vz = std::bit_cast<float>(vzBits);

            uint32_t collider = 0U;
            const bool hasCollider =
                ReadU32(memory, prop + 0x20U, collider) && IsValidHeapPtr(collider);
            bool collidedGround = false;
            bool collidedWall = false;
            bool collidedCeil = false;
            if (hasCollider) {
                uint32_t gBits = 0U, wBits = 0U, cBits = 0U;
                collidedGround = ReadU32(memory, collider + 0xC0U, gBits) &&
                                 std::bit_cast<float>(gBits) >= 0.0F;
                collidedWall = ReadU32(memory, collider + 0x14CU, wBits) &&
                               std::bit_cast<float>(wBits) >= 0.0F;
                collidedCeil = ReadU32(memory, collider + 0x1D8U, cBits) &&
                               std::bit_cast<float>(cBits) >= 0.0F;
            }

            constexpr float kGravityPerTick = 1.5F;
            constexpr float kTerminalFallSpeed = -35.0F;
            vy = std::max(vy - kGravityPerTick, kTerminalFallSpeed);
            if (collidedCeil && vy > 0.0F) {
                vy = 0.0F;
            }
            if (collidedWall) {
                vx = 0.0F;
                vz = 0.0F;
            }
            ++mStagePropellerFlightTicks[i];
            const bool timedOut = mStagePropellerFlightTicks[i] >= 180U;
            const bool landed =
                (hasCollider
                     ? (mStagePropellerFlightTicks[i] >= 2U && collidedGround && vy <= 0.0F)
                     : (mStagePropellerFlightTicks[i] >= 16U)) ||
                timedOut;
            if (landed) {
                (void)memory.Write32(velPtr + 0x00U, 0U);
                (void)memory.Write32(velPtr + 0x04U, 0U);
                (void)memory.Write32(velPtr + 0x08U, 0U);
                (void)WriteU8(memory, prop + 0x5AU, 1U); // al::offCollide (native resting state)
                if (timedOut && hasCollider && !collidedGround) {
                    // Thrown into a pit: mark the box dead so it returns cleanly
                    // to the pool and does not keep Propeller vtable hooks armed.
                    (void)WriteHostU32(memory, prop + 0x54U, flagsWord | 1U);
                }
                mStagePropellerInFlight[i] = false;
                mStagePropellerVelPtr[i] = 0U;
                continue;
            }
            (void)memory.Write32(velPtr + 0x00U, std::bit_cast<uint32_t>(vx));
            (void)memory.Write32(velPtr + 0x04U, std::bit_cast<uint32_t>(vy));
            (void)memory.Write32(velPtr + 0x08U, std::bit_cast<uint32_t>(vz));
        }
    }

    template <typename Memory>
    uint32_t SelectReadyBlockPropeller(Memory& memory, size_t* outSlot = nullptr) const noexcept {
        uint32_t fallbackAlive = 0U;
        size_t fallbackSlot = kBlockPropellerPoolCount;
        for (size_t i = 0U; i < kBlockPropellerPoolCount; ++i) {
            const uint32_t prop = mStageBlockPropellers[i];
            if (!IsValidHeapPtr(prop)) continue;
            uint32_t vt = 0U;
            if (!memory.Read32(prop, &vt) || vt != mBuild->BlockPropellerVtable) continue;
            uint32_t flagsWord = 0U;
            if (memory.Read32(prop + 0x54U, &flagsWord) && (flagsWord & 0xFFU) != 0U) {
                if (outSlot != nullptr) *outSlot = i;
                return prop; // Dead and ready to appear cleanly.
            }
            // Prefer an idle (uncarried) live box over one currently on Mario's head.
            uint32_t carrier = 0U;
            if (memory.Read32(prop + 0x60U, &carrier) && carrier == 0U && fallbackAlive == 0U) {
                fallbackAlive = prop;
                fallbackSlot = i;
            }
        }
        if (outSlot != nullptr) *outSlot = fallbackSlot;
        return fallbackAlive;
    }

    template <typename Memory>
    void SyncRuntimeHooks(Memory& memory, uint8_t reserveItem, bool hideTimer,
                          bool alwaysShowCoins, bool invincible, bool analogMovement) noexcept {
        // Keep the StageInit hook armed so entering a course with Reserve item
        // off still pre-builds the dead Super Star / BlockPropeller actors and
        // 3D HUD icons inside StageScene::init (where SceneHeap and executors
        // are open), allowing instant mid-course switching via L3+R3.
        const bool wantStageHook = true;
        const bool wantDropHook =
            (reserveItem == kReserveSuperStar || reserveItem == kReservePropellerBox ||
             mLatchedCustomReserveItem == kReserveSuperStar ||
             mLatchedCustomReserveItem == kReservePropellerBox);
        const bool wantTimerHook = hideTimer || mTimerRestorePending;
        const bool wantStageResultHook =
            hideTimer || mStageResultRestorePending || mStageResultHiddenActive;
        const bool wantItemStockHook =
            (reserveItem != 0U || mLatchedCustomReserveItem != 0U ||
             mStagePropellerBladesAlive || HasInFlightPropeller());
        bool hasWaitingProp = false;
        for (uint32_t prop : mStageBlockPropellers) {
            uint32_t vt = 0U, flagsWord = 0U, carrier = 0U;
            if (IsValidHeapPtr(prop) &&
                ReadU32(memory, prop, vt) && vt == mBuild->BlockPropellerVtable &&
                ReadU32(memory, prop + 0x54U, flagsWord) && (flagsWord & 0xFFU) == 0U &&
                ReadU32(memory, prop + 0x60U, carrier) && carrier == 0U) {
                hasWaitingProp = true;
                break;
            }
        }
        const bool wantPropEquipHook =
            (reserveItem == kReservePropellerBox || mLatchedCustomReserveItem == kReservePropellerBox ||
             HasInFlightPropeller() || hasWaitingProp);

        // Dirty-gate: once every desired vtable slot matches its current patched state
        // (and no option/stage latch changed), skip all 17 guest RAM vtable reads per frame.
        const uint32_t wantMask =
            (wantStageHook ? (1U << 0U) : 0U) |
            (wantDropHook ? (1U << 1U) : 0U) |
            (wantTimerHook ? (1U << 2U) : 0U) |
            (wantStageResultHook ? (1U << 3U) : 0U) |
            (wantItemStockHook ? (1U << 4U) : 0U) |
            (wantPropEquipHook ? (1U << 5U) : 0U) |
            (alwaysShowCoins ? (1U << 6U) : 0U) |
            (invincible ? (1U << 7U) : 0U) |
            (analogMovement ? (1U << 8U) : 0U);
        const bool allSatisfied =
            mLastHookWantMask == wantMask &&
            mStats.StageInitHookPatched == wantStageHook &&
            mStats.CoinCollectKillHookPatched == wantStageHook &&
            (mBuild->AreaObjIsInVolumeSlot == 0U || mStats.ViewCtrlAreaHookPatched == wantStageHook) &&
            mStats.ReserveDropHookPatched == wantDropHook &&
            mStats.TimerLayoutHookPatched == wantTimerHook &&
            mStats.StageResultHookPatched == wantStageResultHook &&
            mStats.ItemStockLayoutHookPatched == wantItemStockHook &&
            mStats.PropellerEquipHookPatched == wantPropEquipHook &&
            mStats.CoinCounterHookPatched == alwaysShowCoins &&
            mStats.InvincibleHookPatched == invincible &&
            mStats.AnalogMovementHookPatched == analogMovement;
        if (allSatisfied) {
            if (!analogMovement) {
                mPendingAnalogPlayer = 0U;
            }
            return;
        }

        PatchSlotIfMatched(memory, mBuild->PartsMakeActorDeadSlot, mBuild->PartsMakeActorDeadPc,
                           kStageInitPrePc, wantStageHook, mStats.StageInitHookPatched);
        PatchSlotIfMatched(memory, mBuild->CoinCollectKillSlot, mBuild->CoinCollectKillOrigPc,
                           kCoinCollectKillPc, wantStageHook, mStats.CoinCollectKillHookPatched);
        if (mBuild->AreaObjIsInVolumeSlot != 0U) {
            PatchSlotIfMatched(memory, mBuild->AreaObjIsInVolumeSlot,
                               mBuild->AreaObjIsInVolumeOrigPc,
                               kHookViewCtrlAreaIsInVolumePc, wantStageHook,
                               mStats.ViewCtrlAreaHookPatched);
        } else {
            mStats.ViewCtrlAreaHookPatched = false;
        }
        PatchSlotIfMatched(memory, mBuild->KinokoAppearFromStockSlot, mBuild->KinokoAppearFromStockPc,
                           kReserveDropPrePc, wantDropHook, mStats.ReserveDropHookPatched);
        PatchSlotIfMatched(memory, mBuild->CounterTimeLimitMovementSlot, mBuild->LayoutActorMovementPc,
                           kTimerLayoutMovementPc, wantTimerHook, mStats.TimerLayoutHookPatched);
        bool resultAppearPatched = mStats.StageResultHookPatched;
        bool resultCountPatched = mStats.StageResultHookPatched;
        bool resultEndPatched = mStats.StageResultHookPatched;
        PatchSlotIfMatched(memory, mBuild->StageResultNrvAppearSlot, mBuild->StageResultNrvAppearPc,
                           kStageResultAppearPc, wantStageResultHook, resultAppearPatched);
        PatchSlotIfMatched(memory, mBuild->StageResultNrvCountDownSlot, mBuild->StageResultNrvCountDownPc,
                           kStageResultCountDownPc, wantStageResultHook, resultCountPatched);
        PatchSlotIfMatched(memory, mBuild->StageResultNrvEndSlot, mBuild->StageResultNrvEndPc,
                           kStageResultEndPc, wantStageResultHook, resultEndPatched);
        mStats.StageResultHookPatched = resultAppearPatched || resultCountPatched || resultEndPatched;
        PatchSlotIfMatched(memory, mBuild->ItemStockLayoutMovementSlot, mBuild->LayoutActorMovementPc,
                           kItemStockMovementPrePc, wantItemStockHook, mStats.ItemStockLayoutHookPatched);
        bool attackPatched = mStats.PropellerEquipHookPatched;
        bool recvPatched = mStats.PropellerEquipHookPatched;
        PatchSlotIfMatched(memory, mBuild->BlockPropellerAttackSensorSlot, mBuild->BlockPropellerAttackSensorPc,
                           kPropellerAttackSensorPc, wantPropEquipHook, attackPatched);
        PatchSlotIfMatched(memory, mBuild->BlockPropellerReceiveMsgSlot, mBuild->BlockPropellerReceiveMsgPc,
                           kPropellerReceiveMsgPc, wantPropEquipHook, recvPatched);
        mStats.PropellerEquipHookPatched = (attackPatched || recvPatched);
        bool waitPatched = mStats.CoinCounterHookPatched;
        bool appearPatched = mStats.CoinCounterHookPatched;
        bool hidePatched = mStats.CoinCounterHookPatched;
        PatchSlotIfMatched(memory, mBuild->CoinCounterNrvWaitSlot, mBuild->CoinCounterNrvWaitPc,
                           kCoinCounterKeepAlivePc, alwaysShowCoins, waitPatched);
        PatchSlotIfMatched(memory, mBuild->CoinCounterNrvAppearSlot, mBuild->CoinCounterNrvAppearPc,
                           kCoinCounterKeepAlivePc, alwaysShowCoins, appearPatched);
        PatchSlotIfMatched(memory, mBuild->CoinCounterNrvHideSlot, mBuild->CoinCounterNrvHidePc,
                           kCoinCounterKeepAlivePc, alwaysShowCoins, hidePatched);
        mStats.CoinCounterHookPatched = waitPatched || appearPatched || hidePatched;
        PatchSlotIfMatched(memory, mBuild->PlayerNoDamageIsNoDamageSlot,
                           mBuild->PlayerNoDamageIsNoDamageOrigPc,
                           kHookPlayerNoDamageIsNoDamagePc, invincible,
                           mStats.InvincibleHookPatched);
        bool analogCtrlPatched = mStats.AnalogMovementHookPatched;
        bool analogPostPatched = mStats.AnalogMovementHookPatched;
        PatchSlotIfMatched(memory, mBuild->PlayerControlSlot,
                           mBuild->PlayerControlOrigPc,
                           kHookAnalogPlayerControlPc, analogMovement,
                           analogCtrlPatched);
        PatchSlotIfMatched(memory, mBuild->AnalogPostInputSlot,
                           mBuild->AnalogPostInputOrigPc,
                           kHookAnalogPostInputPc, analogMovement,
                           analogPostPatched);
        mStats.AnalogMovementHookPatched = analogCtrlPatched || analogPostPatched;
        if (!analogMovement) {
            mPendingAnalogPlayer = 0U;
        }
        mLastHookWantMask = wantMask;
    }

    template <typename Memory>
    void PatchSlotIfMatched(Memory& memory, uint32_t slotAddr, uint32_t origPc, uint32_t hookPc,
                            bool wantHook, bool& patchedFlag) noexcept {
        if (!memory.IsMapped(slotAddr, 4U)) {
            patchedFlag = false;
            return;
        }
        (void)StarboardCtr::SyncVtableSlot(
            memory, StarboardCtr::VtableSlotSpec{slotAddr, origPc, hookPc}, wantHook,
            patchedFlag, &mStats.PatchWrites);
    }

    template <typename Memory>
    static bool ReadU32(Memory& memory, uint32_t addr, uint32_t& out) noexcept {
        return memory.IsMapped(addr, 4U) && memory.Read32(addr, &out);
    }

    template <typename Memory>
    static bool WriteHostU32(Memory& memory, uint32_t addr, uint32_t value) noexcept {
        return memory.IsMapped(addr, 4U) && StarboardCtr::WriteGuestU32Host(memory, addr, value);
    }

    template <typename Memory>
    static bool ReadS32(Memory& memory, uint32_t addr, int32_t& out) noexcept {
        uint32_t raw = 0U;
        if (!ReadU32(memory, addr, raw)) return false;
        out = std::bit_cast<int32_t>(raw);
        return true;
    }

    template <typename Memory>
    static bool WriteS32(Memory& memory, uint32_t addr, int32_t value) noexcept {
        return WriteHostU32(memory, addr, std::bit_cast<uint32_t>(value));
    }

    template <typename Memory>
    static bool ReadS16(Memory& memory, uint32_t addr, int16_t& out) noexcept {
        uint16_t raw = 0U;
        if (!memory.IsMapped(addr, 2U) || !memory.Read16(addr, &raw)) return false;
        out = std::bit_cast<int16_t>(raw);
        return true;
    }

    template <typename Memory>
    static bool WriteS16(Memory& memory, uint32_t addr, int16_t value) noexcept {
        if (!memory.IsMapped(addr, 2U)) return false;
        std::array<uint8_t, 2> bytes{};
        StarboardCtr::WriteLe16(bytes.data(), std::bit_cast<uint16_t>(value));
        return memory.WriteHostBytes(addr, bytes);
    }

    template <typename Memory>
    static bool ReadU8(Memory& memory, uint32_t addr, uint8_t& out) noexcept {
        if (!memory.IsMapped(addr, 1U)) return false;
        return memory.Read8(addr, &out);
    }

    template <typename Memory>
    static bool WriteU8(Memory& memory, uint32_t addr, uint8_t value) noexcept {
        if (!memory.IsMapped(addr, 1U)) return false;
        const std::array<uint8_t, 1> bytes{value};
        return memory.WriteHostBytes(addr, bytes);
    }

    template <typename Memory>
    bool EnsureSignatureChecked(Memory& memory) noexcept {
        if (mStats.SignatureChecked) {
            return mStats.SignatureMatches;
        }
        mStats.SignatureChecked = true;
        mBuild = FindMatchingBuild(memory);
        mStats.SignatureMatches = (mBuild != nullptr);
        return mStats.SignatureMatches;
    }

    struct StickyViewCtrlArea {
        uint32_t AreaPtr = 0U;
        float LastX = 0.0F;
        float LastY = 0.0F;
        float LastZ = 0.0F;
        bool Active = false;
    };

    void ClearStickyViewCtrlAreas() noexcept {
        mStickyViewCtrlAreas = {};
        mStickyViewCtrlNextEvict = 0U;
    }

    void RecordStickyViewCtrlArea(uint32_t area, float x, float y, float z) noexcept {
        for (auto& entry : mStickyViewCtrlAreas) {
            if (entry.Active && entry.AreaPtr == area) {
                entry.LastX = x;
                entry.LastY = y;
                entry.LastZ = z;
                return;
            }
        }
        for (auto& entry : mStickyViewCtrlAreas) {
            if (!entry.Active) {
                entry = StickyViewCtrlArea{area, x, y, z, true};
                return;
            }
        }
        mStickyViewCtrlAreas[mStickyViewCtrlNextEvict] = StickyViewCtrlArea{area, x, y, z, true};
        mStickyViewCtrlNextEvict = (mStickyViewCtrlNextEvict + 1U) % kMaxStickyViewCtrlAreas;
    }

    bool TryHoldStickyViewCtrlArea(uint32_t area, float x, float y, float z) noexcept {
        for (auto& entry : mStickyViewCtrlAreas) {
            if (!entry.Active || entry.AreaPtr != area) {
                continue;
            }
            const float dx = x - entry.LastX;
            const float dy = y - entry.LastY;
            const float dz = z - entry.LastZ;
            const float horizDistSq = dx * dx + dz * dz;
            if (horizDistSq <= kViewCtrlStickyHorizRadiusSq &&
                dy >= -kViewCtrlStickyDownMargin &&
                dy <= kViewCtrlStickyUpMargin) {
                return true;
            }
            entry = {};
            return false;
        }
        return false;
    }

    void PublishStageName(const std::array<char, 64>& name) noexcept {
        const uint32_t cur = mPublishedStageNameSlot.load(std::memory_order_relaxed);
        if (std::strncmp(mStageNameSlots[cur].data(), name.data(),
                         mStageNameSlots[cur].size()) == 0) {
            return;
        }
        const uint32_t next = (cur + 1U) % kStageNameRingSlots;
        auto& dst = mStageNameSlots[next];
        std::memcpy(dst.data(), name.data(), dst.size());
        dst.back() = '\0';
        mPublishedStageNameSlot.store(next, std::memory_order_release);
    }

    const BuildInfo* mBuild = nullptr;
    Stats mStats{};
    int32_t mLatchedTimerTicks = 0;
    uint8_t mActiveReserveItem = 0U;
    uint8_t mLatchedCustomReserveItem = 0U;
    bool mActiveHideTimer = false;
    bool mActiveInvincible = false;
    bool mActiveAnalogMovement = false;
    uint32_t mPendingAnalogPlayer = 0U;
    bool mTimerHiddenActive = false;
    bool mStageResultHiddenActive = false;
    bool mTimerRestorePending = false;
    bool mStageResultRestorePending = false;
    bool mInStageInitHook = false;
    bool mInItemStockSync = false;
    uint32_t mStageTimerLayout = 0U;
    uint32_t mStageResultActor = 0U;
    uint32_t mStageItemStock = 0U;
    bool mSeenInCourse = false;
    bool mStageSuperStarReady = false;
    uint32_t mStageSuperStarIconParts = 0U;
    uint32_t mStagePropellerIconParts = 0U;
    uint32_t mStagePropellerBladesIconParts = 0U;
    bool mStagePropellerBladesAlive = false;
    std::array<uint32_t, kBlockPropellerPoolCount> mStageBlockPropellers{};
    std::array<bool, kBlockPropellerPoolCount> mStagePropellerInFlight{};
    std::array<uint32_t, kBlockPropellerPoolCount> mStagePropellerFlightTicks{};
    std::array<uint32_t, kBlockPropellerPoolCount> mStagePropellerVelPtr{};
    uint32_t mIdleStagePollTicks = 0U;
    bool mStagePollPending = false;
    uint32_t mLastHookWantMask = 0xFFFFFFFFU;
    bool mLastStageInCourse = false;
    int32_t mLastStageCourseIndex = -1;
    std::array<char, 64> mLastStageName{};
    StageInfo mLastStageInfo{};
    std::array<std::array<char, 64>, kStageNameRingSlots> mStageNameSlots{};
    std::array<StickyViewCtrlArea, kMaxStickyViewCtrlAreas> mStickyViewCtrlAreas{};
    size_t mStickyViewCtrlNextEvict = 0U;
    std::atomic<uint32_t> mPublishedStageNameSlot{0U};
    std::atomic<bool> mSuppressGameplayHaptics{false};
    std::atomic<uint64_t> mRepeatStarMedalSeq{0U};
    std::atomic<uint64_t> mRepeatStarMedalEvent{0U};
};

inline constexpr std::array<StarboardCtr::TitleCheatOption, 3> kSm3dlFreezeTimerOptions{{
    {"Off", std::nullopt},
    {"Freeze", std::string_view("1")},
    {"Freeze + hide", std::string_view("2")},
}};

inline constexpr std::array<StarboardCtr::TitleCheatOption, 9> kSm3dlReserveItemOptions{{
    {"Off", std::nullopt},
    {"Mushroom", std::string_view("1")},
    {"Fire Flower", std::string_view("2")},
    {"Super Leaf", std::string_view("3")},
    {"Statue Leaf", std::string_view("4")},
    {"Boomerang", std::string_view("5")},
    {"Super Star", std::string_view("6")},
    {"Propeller Box", std::string_view("7")},
    {"P-Wing", std::string_view("8")},
}};

inline constexpr std::array<StarboardCtr::TitleCheatOption, 2> kSm3dlAnalogMovementOptions{{
    {"8-way (Original)", std::nullopt},
    {"Full 360", std::string_view("1")},
}};

inline constexpr std::array<StarboardCtr::TitleCheatRowSpec, 6> kSm3dlCheatRows{{
    {"always_show_coins", "always_show_coins", "SM3DL_ALWAYS_SHOW_COINS", "Always show coins",
     "Keep the coin counter visible in courses", {}, "Display"},
    {"analog_movement", "analog_movement", "SM3DL_ANALOG_MOVEMENT", "Analog movement",
     "Full 360-degree analog stick movement instead of 8-way snapping", kSm3dlAnalogMovementOptions,
     "Controls"},
    {"cheat_inf_lives", "cheat_inf_lives", "SM3DL_CHEAT_INF_LIVES", "Infinite lives",
     "Keep your lives at 99", {}},
    {"cheat_freeze_timer", "cheat_freeze_timer", "SM3DL_CHEAT_FREEZE_TIMER", "Freeze timer",
     "Stop the timer from counting down, or hide it", kSm3dlFreezeTimerOptions},
    {"cheat_reserve_item", "cheat_reserve_item", "SM3DL_CHEAT_RESERVE_ITEM", "Reserve item",
     "Keep this item continuously available in the reserve slot", kSm3dlReserveItemOptions},
    {"cheat_invincible", "cheat_invincible", "SM3DL_CHEAT_INVINCIBLE", "Invincible",
     "Ignore enemy and spike damage (pits and lava still kill)", {}},
}};

namespace detail {

struct Sm3dlCheatsRuntimeState {
    Sm3dlCheatConfig Config{};
    Sm3dlCheats Engine{};
};

Sm3dlCheatsRuntimeState& CheatsState() noexcept;

} // namespace detail

} // namespace Sm3dlSwitch

#include "sm3dl_cheats_entry.h"
