#pragma once

// Super Mario 3D Land title hook registration for starboard-ctr.

#include "ctr_title_profile.h"
#include "sm3dl_boot_romfs.h"
#include "sm3dl_cheats_entry.h"
#include "sm3dl_coop_entry.h"
#include "sm3dl_coop_overlay.h"
#include "sm3dl_extra_fragment_states.h"
#include "sm3dl_graphics_defaults.h"
#include "starboard_hd_rumble.h"
#include "starboard_title_hooks.h"

#include <array>

namespace Sm3dlSwitch {

// Region-independent 64-bit DSP waveform fingerprints mapped to Switch LRA
// HD Rumble presets. Sorted strictly ascending by WaveformHash for O(log N)
// binary lookup with zero audio-thread overhead.
inline constexpr std::array<StarboardCtr::DspHapticRule, 154> kSm3dlDspHaptics{{
    {0x00f4453992175165ULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteRAtCarpet (suppressor Wave-B)
    {0x0397ee678512f203ULL, StarboardCtr::HdRumblePreset::CrispSnap   , 0.56F,  80U, StarboardCtr::kDspHapticFlagArmLanding}, // SeOjWarpCubeGoOutEnd
    {0x08df6b80c8830c5bULL, StarboardCtr::HdRumblePreset::CrispSnap   , 0.66F,  75U}, // SeOjTrampleSwitchOff / PatanBoardStarterOn / WarpDoorOpen
    {0x08f56fa977169806ULL, StarboardCtr::HdRumblePreset::GoalFanfare , 0.88F, 180U}, // SeSyGoalPoleFlagChangeBig (top of flagpole)
    {0x0aeaad23e2830b7cULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteRAtMetalHeavy (suppressor)
    {0x0b47ab070f921785ULL, StarboardCtr::HdRumblePreset::HeavyThud   , 0.86F,  90U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmLandHipDrop / LandHeavy / LauncherHitWall / SwimHipDrop
    {0x0f717efbc6b948f6ULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteRAtCloud (suppressor Wave-B)
    {0x139d15998837ce79ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.80F, 150U}, // SeSyPowerUpInRoom
    {0x181805265d568623ULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.72F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandS / Soil / Lawn / InWater
    {0x191e74f48a8a865cULL, StarboardCtr::HdRumblePreset::LightTap    , 0.48F,  75U}, // SeSyCoinBoxPopCoin / EquipItem / TimerClockGet / PresentBoxOpen
    {0x1ad27be2b9fd2fa4ULL, StarboardCtr::HdRumblePreset::CrispSnap   , 0.44F,  85U, StarboardCtr::kDspHapticFlagArmLanding}, // SePmJumpTurnAdd / JumpTurnAdd2 (side somersault)
    {0x1b7b0ab07158ea14ULL, StarboardCtr::HdRumblePreset::WallClink   , 0.72F,  55U}, // SeOjPatanPanelOpen
    {0x1c488b5b18747cb0ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.72F,  75U}, // SeEmKuriboTailBigTailBlowDown
    {0x1d30609055037224ULL, StarboardCtr::HdRumblePreset::CoinSparkle , 0.62F,  55U}, // SeSyRedCoin / RedCoinStarterComplete
    {0x1dc45c22b5ae0b48ULL, StarboardCtr::HdRumblePreset::HeavyThud   , 0.82F,  85U}, // SeBmBunbunStomped / BmPunpunPressDown / EmTogeMetboAttack
    {0x223985305a44bcd5ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.62F,  70U, StarboardCtr::kDspHapticFlagArmLanding}, // SePmBoomerangHit / Catch / SeOjBlockNoteBoundBig
    {0x277b214986914647ULL, StarboardCtr::HdRumblePreset::CrispSnap   , 0.42F,  75U, StarboardCtr::kDspHapticFlagArmLanding}, // SePmRollingJumpLong2 / Long3 / LongMini
    {0x2782a128b87408b5ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.68F,  70U}, // SeEmSamboBodyBlow / HeadBlow
    {0x29a233c5c21b9c41ULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteRAtMarble / Glass (suppressor Wave-B)
    {0x2caa205350a7f090ULL, StarboardCtr::HdRumblePreset::LightTap    , 0.54F,  75U, StarboardCtr::kDspHapticFlagArmLanding}, // SeSyNoteBlockJumpNormal [3]
    {0x2e2d657414f39cc5ULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.75F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandSAtStone (Wave-B)
    {0x2f88f67668d4a40eULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.84F, 160U}, // SeSy1Up / GetCollectCoinEmpty
    {0x308f0d8eaab5c653ULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteR (Soil/Lawn/InWater suppressor Wave-B)
    {0x326d8a56f71f2404ULL, StarboardCtr::HdRumblePreset::MicroTick   , 0.30F,  80U, StarboardCtr::kDspHapticFlagArmLanding}, // SePmJumpSAtSnow
    {0x329b7f1730f5317cULL, StarboardCtr::HdRumblePreset::HeavyThud   , 0.84F,  90U}, // SeBvBunbunDiePressDown0
    {0x332e5afa5369cba3ULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.78F,  70U}, // SS_OJ_S_BLOCK_BREAK / BlockBreakWater / KabeheiBreak
    {0x3407534d88817712ULL, StarboardCtr::HdRumblePreset::CrispSnap   , 0.46F,  85U, StarboardCtr::kDspHapticFlagArmLanding}, // SePmJump3rdAdd (triple jump)
    {0x34dc5c98f6365395ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.68F,  75U, StarboardCtr::kDspHapticFlagArmLanding}, // SeEmStompedS / StompedS2 / BunbunStomped / PunpunPressDown
    {0x34fac77b28269449ULL, StarboardCtr::HdRumblePreset::DamageHit   , 0.90F, 160U}, // SePmDieOverAtDamageFire / DieOverAtPoison
    {0x35be5a7bcd3fa0a9ULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteRAtSand / Beach (suppressor Wave-B)
    {0x37858f9a798930afULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.64F,  70U, StarboardCtr::kDspHapticFlagArmLanding}, // SeEmPukupukuSwimTrample
    {0x38344a6c9533c3b9ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.78F, 150U}, // SeSyPowerUp (layer 2)
    {0x38b63f2989f6a775ULL, StarboardCtr::HdRumblePreset::Explosion   , 0.88F, 100U}, // SeBvBunbunDiePressDown2
    {0x3ce9e156c508d582ULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.70F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandSAtSand / Beach
    {0x3e16d8ecc48dbaeaULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteRAtWoodThick (suppressor)
    {0x3e30c2eb81cfd1d0ULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.77F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandSAtMetal
    {0x419fa8b0d93c1ed9ULL, StarboardCtr::HdRumblePreset::Explosion   , 0.90F, 100U}, // SeEmBombHeiExplode / KillerMagnumExplode / MagnumFire
    {0x438469ab5b8ba449ULL, StarboardCtr::HdRumblePreset::Explosion   , 0.92F, 110U}, // SeBmKoopaLastRumble / FloorBroken / FallAttack
    {0x43efd8623b5fd9c3ULL, StarboardCtr::HdRumblePreset::LightTap    , 0.36F, 120U}, // SePmGrabPole / GrabPoleTop / GrabPoleRotate (trees/poles; flagpole top has SeSyGoalPoleFlagChangeBig)
    {0x462d955dcf49a81aULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.78F,  70U}, // SeOjWoodBoxBreak / BoardBreak / PukupukuBreakBridgeBreak
    {0x46533803934cba89ULL, StarboardCtr::HdRumblePreset::CrispSnap   , 0.58F,  70U}, // SeOjTrampleSwitchOn
    {0x469ad3cbd6538077ULL, StarboardCtr::HdRumblePreset::CrispSnap   , 0.58F,  70U}, // SeEmCommonDie / CommonDieL / CommonDieWater
    {0x4713dc7e233e4a1aULL, StarboardCtr::HdRumblePreset::CrispSnap   , 0.60F,  75U, StarboardCtr::kDspHapticFlagArmLanding}, // SeOjBlockNoteBound / BoundBig / TrampolineBound
    {0x476985ce90e66e2cULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteRAtWoodThin (suppressor)
    {0x4825dab3a6486477ULL, StarboardCtr::HdRumblePreset::WarpShimmer , 0.58F, 200U}, // SePmLvSlidePole (flagpole slide)
    {0x4828bd04543f6881ULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteR (Soil/Lawn/InWater suppressor)
    {0x48b8c58f26ef91fdULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.70F,  75U}, // SeOjKickStoneBreak / KickStoneBound
    {0x48cf418ee62ce607ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.62F,  70U, StarboardCtr::kDspHapticFlagArmLanding}, // SeEmPooStomped / JumpFlipBoardFlipEd
    {0x49e6468b8100d366ULL, StarboardCtr::HdRumblePreset::Explosion   , 0.88F, 100U}, // SeBvPunpunDiePressDown2
    {0x4cef2a91fe598974ULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteRAtShallow / InWater (suppressor)
    {0x4d8f352d9c61d3d1ULL, StarboardCtr::HdRumblePreset::LightTap    , 0.54F,  75U, StarboardCtr::kDspHapticFlagArmLanding}, // SeSyNoteBlockJumpNormal [0]
    {0x5211288b4724a751ULL, StarboardCtr::HdRumblePreset::LightTap    , 0.54F,  75U, StarboardCtr::kDspHapticFlagArmLanding}, // SeSyNoteBlockJumpNormal [1]
    {0x527873b7ef118f59ULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteRAtStone (suppressor Wave-B)
    {0x5453bba0d775c4d1ULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteRAtMetalHeavy (suppressor Wave-B)
    {0x553b967f89f2bdc9ULL, StarboardCtr::HdRumblePreset::HeavyThud   , 0.82F,  90U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmLandHipDrop / SwimHipDrop (layer 2)
    {0x55b280779d6ad990ULL, StarboardCtr::HdRumblePreset::HeavyThud   , 0.60F, 120U}, // SeOjKoopaSwitchPressed / Heavy Metal Lift Stop
    {0x598dce29daf2d608ULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.70F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandSAtShallow / InWater
    {0x59a05f1435bddf14ULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteRAtSand / Beach (suppressor)
    {0x59b668f5c7f179deULL, StarboardCtr::HdRumblePreset::LightTap    , 0.46F,  85U}, // SeOjWarpDoorKinopioOpen
    {0x5c38c28fbf397b81ULL, StarboardCtr::HdRumblePreset::LightTap    , 0.50F,  90U}, // SeSyGoalPoleFlagChange / SeOjItemLand
    {0x5cb6e55ba8070e53ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.88F, 160U}, // SeSySuperStarGet
    {0x5d74eb67e533eef4ULL, StarboardCtr::HdRumblePreset::CrispSnap   , 0.62F,  80U, StarboardCtr::kDspHapticFlagArmLanding}, // SeSyNoteBlockJumpHigh / NoteBlockJumpHighNote
    {0x5e1eb638e4983446ULL, StarboardCtr::HdRumblePreset::WarpShimmer , 0.66F, 220U, StarboardCtr::kDspHapticFlagArmLanding}, // SeSyDokanIn / DokanOut / DokanOrg (warp pipes)
    {0x5eaa5519826a214cULL, StarboardCtr::HdRumblePreset::LightTap    , 0.54F,  75U, StarboardCtr::kDspHapticFlagArmLanding}, // SeSyNoteBlockJumpNormal [9]
    {0x65908b26da02456fULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.75F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandSAtMarble / Glass (Wave-B)
    {0x673e953d98843eb4ULL, StarboardCtr::HdRumblePreset::MicroTick   , 0.34F,  80U, StarboardCtr::kDspHapticFlagArmLanding}, // SePmJumpSAtStone
    {0x696d74777cbc9804ULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.70F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandSAtCarpet (Wave-B)
    {0x6afa09a1792dd4edULL, StarboardCtr::HdRumblePreset::LightTap    , 0.40F,  80U, StarboardCtr::kDspHapticFlagArmLanding}, // SePmJump2ndAdd (double jump)
    {0x6afccaec82273f3fULL, StarboardCtr::HdRumblePreset::LightTap    , 0.54F,  75U, StarboardCtr::kDspHapticFlagArmLanding}, // SeSyNoteBlockJumpNormal [4]
    {0x70512ba72bdcdffcULL, StarboardCtr::HdRumblePreset::MicroTick   , 0.30F,  80U, StarboardCtr::kDspHapticFlagArmLanding}, // SePmJumpSAtShallow / InWater
    {0x70ca7957354f8e88ULL, StarboardCtr::HdRumblePreset::Explosion   , 0.68F,  95U}, // SeOjCourseClearCracker / CrackerLast
    {0x712434ae4d67cb0aULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteRAtCarpet (suppressor)
    {0x73810665376a9924ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.84F, 160U}, // SeSy1000Up / KinoGiftBoxOpenGold
    {0x738c446326b61953ULL, StarboardCtr::HdRumblePreset::LightTap    , 0.46F,  85U}, // SeOjWarpDoorOpen
    {0x75085a79704d7830ULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.75F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandSAtStone
    {0x7966a9d989024a40ULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.70F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandSAtCarpet (shares wave with FootNoteL/JumpS)
    {0x7ab346df431f45aaULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteRAtSnow (suppressor)
    {0x7c7675658ef66924ULL, StarboardCtr::HdRumblePreset::LightTap    , 0.44F,  85U}, // SePmShootFire / ThrowBoomerang
    {0x7de09beffa4ccd78ULL, StarboardCtr::HdRumblePreset::LightTap    , 0.46F,  85U}, // SePmTailAttack / TailAttackSquat
    {0x7f0aed2cce17d820ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.56F, 110U}, // SeBmBunbunChangeShellLand / EmIndyHitDamage / LiftMoveEnd
    {0x8144f819507c7432ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.62F, 120U}, // SeOjGyroLauncherFire / SeEmKillerFire / KillerMagnumFire
    {0x85fac00d51d41264ULL, StarboardCtr::HdRumblePreset::CrispSnap   , 0.46F,  85U, StarboardCtr::kDspHapticFlagArmLanding}, // SePmTwistStartGroundJump
    {0x8663026e18901c43ULL, StarboardCtr::HdRumblePreset::LightTap    , 0.54F,  75U, StarboardCtr::kDspHapticFlagArmLanding}, // SeSyNoteBlockJumpNormal [2]
    {0x86e910e0235d0393ULL, StarboardCtr::HdRumblePreset::LightTap    , 0.54F,  75U, StarboardCtr::kDspHapticFlagArmLanding}, // SeSyNoteBlockJumpNormal [7]
    {0x87dfe5763d92f7d4ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.68F,  80U, StarboardCtr::kDspHapticFlagArmLanding}, // SeSyNoteBlockSuperJumpNormal / High
    {0x8854f7f2525028b4ULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteRAtMetal (suppressor Wave-B)
    {0x88826474d71df0ccULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteRAtCloud (suppressor)
    {0x8af7e562bb077f19ULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.62F,  75U, StarboardCtr::kDspHapticFlagArmLanding}, // SeOjBalanceTruckBreak / NeedleBlockBreak / JumpFlipBoardFlipSt
    {0x8e428d7ea0ec61d0ULL, StarboardCtr::HdRumblePreset::LightTap    , 0.54F,  75U, StarboardCtr::kDspHapticFlagArmLanding}, // SeSyNoteBlockJumpNormal [8]
    {0x916ca476f2080eddULL, StarboardCtr::HdRumblePreset::CrispSnap   , 0.62F,  75U, StarboardCtr::kDspHapticFlagArmLanding}, // SeOjTrampolineBoundHigh / WarpCubeEnterEnd / WarpPorterBoxInEnd
    {0x9416620e178123dfULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.70F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandSAtSnow (Wave-B)
    {0x95e05166931b0d93ULL, StarboardCtr::HdRumblePreset::DamageHit   , 0.82F, 120U, StarboardCtr::kDspHapticFlagArmLanding}, // SePmDamageS / DamageSWater / WallHit / RemovedItem
    {0x9c71c13772735d8fULL, StarboardCtr::HdRumblePreset::MicroTick   , 0.36F,  80U, StarboardCtr::kDspHapticFlagArmLanding}, // SePmJumpSAtMetal
    {0x9db8e9fa1cace952ULL, StarboardCtr::HdRumblePreset::Explosion   , 0.68F,  95U}, // SeOjCourseClearFirework / FireworksBreak
    {0x9dea47d96d0dace5ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.74F, 140U}, // SeSyPropellerBlockAppear
    {0xa1c84c423563431bULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.72F,  70U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmRopeLand (tightrope landing)
    {0xa3b55494e404f0faULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.68F,  75U}, // SeOjGeneratorEnemyBroken / NoteObjComplete / RedCoinStarterComplete
    {0xa96e2ca179e94c17ULL, StarboardCtr::HdRumblePreset::MicroTick   , 0.32F,  80U, StarboardCtr::kDspHapticFlagArmLanding}, // SePmJumpS / Soil / Lawn / InWater / SePmWallJump
    {0xadb6aba93451828fULL, StarboardCtr::HdRumblePreset::LightTap    , 0.54F,  75U, StarboardCtr::kDspHapticFlagArmLanding}, // SeSyNoteBlockJumpNormal [6]
    {0xadcd9ababc88615bULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.70F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandSAtSnow
    {0xae1b209ac8ef18a2ULL, StarboardCtr::HdRumblePreset::MicroTick   , 0.32F,  80U, StarboardCtr::kDspHapticFlagArmLanding}, // SePmJumpSAtWoodThin
    {0xae7e03320befab17ULL, StarboardCtr::HdRumblePreset::HeavyThud   , 0.80F, 105U}, // SeDmKoopaDownRockHit / KoopaLastGateBlockMove
    {0xaf189714f8ba0037ULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteRAtSnow (suppressor Wave-B)
    {0xb014531c0fc2d696ULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.78F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandSAtMetalHeavy (Wave-B)
    {0xb21021481ee55153ULL, StarboardCtr::HdRumblePreset::CoinSparkle , 0.46F,  60U}, // SeSyCoin / CoinThree / CoinFive / CoinMany / CoinSequential
    {0xb2f3b7fa65f5767eULL, StarboardCtr::HdRumblePreset::WarpShimmer , 0.64F, 150U, StarboardCtr::kDspHapticFlagArmLanding}, // SeSyWarpPorterStart / WarpPorterEnd
    {0xb3c355776a580046ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.80F, 150U}, // SeSyPowerUp (layer 1)
    {0xb5060cd4a4e8ea75ULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.74F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandSAtWoodThin
    {0xb61a5b92a63de095ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.66F,  70U, StarboardCtr::kDspHapticFlagArmLanding}, // SeOjTrampolineBound / EmIndyBlowHit / BmBunbunBlowDamage / PunpunTailDown
    {0xb79e05885c02ebfaULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteRAtMarble / Glass (suppressor)
    {0xb834cf362012edceULL, StarboardCtr::HdRumblePreset::LightTap    , 0.54F,  75U, StarboardCtr::kDspHapticFlagArmLanding}, // SeSyNoteBlockJumpNormal [10]
    {0xb9d6a72465f33e20ULL, StarboardCtr::HdRumblePreset::HeavyThud   , 0.88F,  95U}, // SeBmBunbunLastDamage / PunpunLastDamage / BossBlowDamage
    {0xbabb8c988927196bULL, StarboardCtr::HdRumblePreset::DamageHit   , 0.86F, 140U}, // SePmDamageFallDown (pit fall)
    {0xbd88fc3a6330c3caULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.66F,  70U, StarboardCtr::kDspHapticFlagArmLanding}, // SeEmKuriboTailBigTailStomped / PukupukuSwimTrample / DossunTailTrample
    {0xbdf521a58c5d6a2dULL, StarboardCtr::HdRumblePreset::CrispSnap   , 0.56F,  80U, StarboardCtr::kDspHapticFlagArmLanding}, // SeOjWarpPorterBoxOutEnd / PlayerStageIn
    {0xbf8508d60469f18bULL, StarboardCtr::HdRumblePreset::LightTap    , 0.44F,  85U}, // SeOjWarpDoorKinopioClose
    {0xc2548720ebe3d00fULL, StarboardCtr::HdRumblePreset::Explosion   , 0.68F,  95U}, // SeOjCourseClearFirework / FireworksBreak (layer 2)
    {0xc2c10cd4c92376a8ULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.78F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandSAtMetalHeavy
    {0xc2d016175fc5b838ULL, StarboardCtr::HdRumblePreset::DamageHit   , 0.92F, 180U}, // SeSyPlayerDec (lose a life)
    {0xc39e277ec068a72eULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.72F,  75U}, // SeOjNeedlePlantBreak / BurnBreak
    {0xc7083b04661f784eULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.74F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandSAtWoodThick
    {0xc7b0c85284828201ULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteRAtStone (suppressor)
    {0xc8a0d528c8cdea07ULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.74F,  75U}, // SeOjKickKouraBreak
    {0xc9c288368c894e18ULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.70F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandSAtSand / Beach (Wave-B)
    {0xcca3883cd3956e92ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.62F,  75U}, // SeOjBlockHittedHead / Solid / UpperPunched / SeEmBlowHitCommon / KickKouraKicked
    {0xce2ac306c21effedULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.68F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandSAtCloud (Wave-B)
    {0xcf45abd503628ffdULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.70F,  75U}, // SeEmUtsuboDead / Attack
    {0xd00d313e1b0590e6ULL, StarboardCtr::HdRumblePreset::MicroTick   , 0.38F,  80U, StarboardCtr::kDspHapticFlagArmLanding}, // SePmJumpSAtMetalHeavy
    {0xd08905ea30fbc56aULL, StarboardCtr::HdRumblePreset::LightTap    , 0.54F,  75U, StarboardCtr::kDspHapticFlagArmLanding}, // SeSyNoteBlockJumpNormal [5]
    {0xd1773a592325a620ULL, StarboardCtr::HdRumblePreset::CrispSnap   , 0.46F,  85U, StarboardCtr::kDspHapticFlagArmLanding}, // SePmJumpSquatHigh / RollingJumpLong / RollingJumpShort
    {0xd25934fec25f8445ULL, StarboardCtr::HdRumblePreset::LightTap    , 0.54F,  75U, StarboardCtr::kDspHapticFlagArmLanding}, // SeSyNoteBlockJumpNormal [11]
    {0xd31881d179196eceULL, StarboardCtr::HdRumblePreset::Explosion   , 0.86F, 100U}, // SeEmKillerExplode / KillerMagnumExplode
    {0xd3c09061c184e1aeULL, StarboardCtr::HdRumblePreset::WarpShimmer , 0.60F, 150U}, // SeOjWarpCubeEnter / WarpPorterEnter / SeSyItemGet
    {0xd6142c8deb327f3fULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.77F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandSAtMetal (Wave-B)
    {0xd64de93ad5a44994ULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteRAtMetal (suppressor)
    {0xd72de40eb098b06fULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.68F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandSAtCloud (shares wave with FootNoteL/JumpS)
    {0xd9335e19b8708db8ULL, StarboardCtr::HdRumblePreset::LightTap    , 0.48F,  85U}, // SeOjWarpDoorClose / DoorOpenClose
    {0xdc4b28a6eacd4196ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.74F, 140U}, // SeSyEquipItem / EquipCoinBox / PatapataWingWarp
    {0xdfc96e24e775bab4ULL, StarboardCtr::HdRumblePreset::MicroTick   , 0.30F,  80U, StarboardCtr::kDspHapticFlagArmLanding}, // SePmJumpSAtSand / Beach
    {0xe17e6ba8633b53a4ULL, StarboardCtr::HdRumblePreset::MicroTick   , 0.32F,  80U, StarboardCtr::kDspHapticFlagArmLanding}, // SePmJumpSAtWoodThick
    {0xe1dd9bedcacaf140ULL, StarboardCtr::HdRumblePreset::CrispSnap   , 0.46F,  85U, StarboardCtr::kDspHapticFlagArmLanding}, // SePmJumpBackAdd / JumpTurnAdd3 (backflip)
    {0xeaa711a2d7fa0f16ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.78F, 150U}, // SeSyGetCollectCoin / CollectCoinComplete / RestartFlagGet
    {0xead244c1793b020aULL, StarboardCtr::HdRumblePreset::WallClink   , 0.48F,  80U}, // SePmBoomerangHitInvalid / WoodFallBoardHitWall
    {0xec594efc8534a854ULL, StarboardCtr::HdRumblePreset::HeavyThud   , 0.84F,  90U}, // SeBvBunbunDiePressDown1
    {0xf055ec30897a0d57ULL, StarboardCtr::HdRumblePreset::LightTap    , 0.54F,  75U, StarboardCtr::kDspHapticFlagArmLanding}, // SeSyNoteBlockJumpNormal [12]
    {0xf0c95a1c38016787ULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.74F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandSAtWoodThick (Wave-B)
    {0xf39e69373cf3bb33ULL, StarboardCtr::HdRumblePreset::WarpShimmer , 0.62F, 160U, StarboardCtr::kDspHapticFlagArmLanding}, // SePmPropellerFlyStart
    {0xf4093a415597044fULL, StarboardCtr::HdRumblePreset::LightTap    , 0.54F,  80U, StarboardCtr::kDspHapticFlagArmLanding}, // SeOjRopeJump / RestartFlagShake
    {0xf6d76552fff1eec7ULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.72F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandS / Soil / Lawn / InWater (Wave-B)
    {0xf74452dd6ed3faa0ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.68F,  75U}, // SeEmReactionFire / BmBunbunFireDamage / BmPunpunFireDamage
    {0xf87e50c85541c112ULL, StarboardCtr::HdRumblePreset::MicroTick   , 0.34F,  80U, StarboardCtr::kDspHapticFlagArmLanding}, // SePmJumpSAtGlass / Marble
    {0xf935f43c90398bd1ULL, StarboardCtr::HdRumblePreset::None        , 0.00F,   0U, StarboardCtr::kDspHapticFlagDisarmLanding}, // SePmFootNoteRAtWoodThick (suppressor Wave-B)
    {0xfe4a913597b72aa3ULL, StarboardCtr::HdRumblePreset::SoftLand    , 0.75F,  70U, StarboardCtr::kDspHapticFlagConsumeLanding}, // SePmLandSAtMarble / Glass
    {0xfe55111a5517224bULL, StarboardCtr::HdRumblePreset::LightTap    , 0.46F,  85U, StarboardCtr::kDspHapticFlagArmLanding}, // SePmRollingLong / RollingShort
}};

static_assert([]() constexpr {
    for (size_t i = 1U; i < kSm3dlDspHaptics.size(); ++i) {
        if (kSm3dlDspHaptics[i - 1U].WaveformHash >=
            kSm3dlDspHaptics[i].WaveformHash) {
            return false;
        }
    }
    return true;
}(), "kSm3dlDspHaptics must be strictly sorted ascending by WaveformHash");

// Non-streaming WaveSound (CWSD) BGM tracks in RedPepperSound.bcsar so they
// follow the Music volume slider instead of the SFX volume slider.
inline constexpr std::array<uint64_t, 14> kSm3dlDspMusicWaveHashes{{
    0x188121c04dcafb9bULL, // WSD_BGM_TITLE loop body (WARC[3] var ch0)
    0x3e433b89ebecab3bULL, // WSD_BGM_TITLE loop body (WARC[3] ch1)
    0x40382d51cfd4b032ULL, // WSD_COURSE_IN / COURSE_IN_B (WARC[2] var ch1)
    0x49d7de0fdebfc836ULL, // WSD_BGM_TITLE / TITLE_HEAD (WARC[3] var ch0)
    0x5dac4ad89200ec71ULL, // WSD_BGM_DEMO01_B (WARC[4])
    0x5e6a29276df57071ULL, // WSD_COURSE_IN / COURSE_IN_B (WARC[2] ch0)
    0x79f028475a449dcfULL, // WSD_COURSE_IN / COURSE_IN_B (WARC[2] var ch0)
    0x7c799f2e62737511ULL, // WSD_BGM_TITLE loop body (WARC[3] ch0)
    0x8cd4ce4a9996fed1ULL, // WSD_BGM_TITLE / TITLE_HEAD (WARC[3] var ch1)
    0xaa7ee58bbfe995a9ULL, // WSD_BGM_TITLE / TITLE_HEAD (WARC[3] ch1)
    0xcd375d346eca9145ULL, // WSD_COURSE_IN / COURSE_IN_B (WARC[2] ch1)
    0xe2f0011dabf98663ULL, // WSD_BGM_TITLE loop body (WARC[3] var ch1)
    0xe8b5e0c1a34be765ULL, // WSD_BGM_DEMO01_B loop body (WARC[4])
    0xfcb3dc7215ced1d9ULL, // WSD_BGM_TITLE / TITLE_HEAD (WARC[3] ch0)
}};

static_assert([]() constexpr {
    for (size_t i = 1U; i < kSm3dlDspMusicWaveHashes.size(); ++i) {
        if (kSm3dlDspMusicWaveHashes[i - 1U] >= kSm3dlDspMusicWaveHashes[i]) {
            return false;
        }
    }
    return true;
}(), "kSm3dlDspMusicWaveHashes must be strictly sorted ascending");

// First-boot config/ files seeded only when missing so .nro-only OTA
// upgraders receive SM3DL's calibrated defaults without overwriting user edits.
// Must match kit/config-defaults/{deko3d_aniso,dynamic_resolution,fxaa,post_ao,post_grade,post_tune}.
inline constexpr std::array<StarboardCtr::TitleDefaultConfigFile, 6> kSm3dlDefaultConfigFiles{{
    {"deko3d_aniso", "8\n"},
    {"dynamic_resolution", "2.5\n"},
    {"fxaa", "2\n"},
    {"post_ao", "0\n"},
    {"post_grade", "1\n"},
    {"post_tune", kSm3dlDefaultPostTune},
}};

// Cold-boot TitleStage / FileSelect / WorldMap / Binoculars / Common 3D HD
// texture-pack seeds (captured from pack_boot_prewarm.txt and verified against
// RomFS LayoutData/*.szs BCLIMs, Font.szs BCFNTs, TitleStage ObjectData/*.szs,
// and common WorldMap/Castle/Enemy CGFX TXOBs). The first 55 blocking UI seeds
// (<= 64 blocking cap) decode during the loading screen (< 1 s on Switch),
// while the 105 trailing 3D world/character/castle seeds (UiTexture=false,
// Blocking=false) decode asynchronously on background workers after boot starts
// (zero extra loading screen delay; hashes absent from the installed pack are
// skipped before counting against the cap).
inline constexpr size_t kSm3dlBlockingBootPrewarmCount = 55U;
inline constexpr std::array<StarboardCtr::BootPrewarmTextureSeed, 160> kSm3dlBootPrewarmTextures{{
    // Blocking UI seeds (55 entries <= 64 blocking cap):
    // TitleStage, TitleLogo, MessageFont14, MarioFont32, PictureFont20, FileSelect A/B/C/Info
    {0xc8ea95d872d389efULL, true, 64U, 128U, 11U, true, true},
    {0xb6cbc001f4b0d184ULL, true, 64U, 128U, 11U, true, true},
    {0x0e2ce0da9f407ae6ULL, true, 64U, 128U, 11U, true, true},
    {0x21abcf916bcae8a5ULL, true, 64U, 128U, 11U, true, true},
    {0x9ab6fcd4bab4d869ULL, true, 64U, 64U, 4U, true, true},
    {0x8da5929531577accULL, true, 64U, 64U, 0U, true, true},
    {0x22e0866d529a5e02ULL, true, 256U, 128U, 4U, true, true},
    {0x115846a028a71f0aULL, true, 256U, 64U, 4U, true, true},
    {0x4a258bb0bc96a8bbULL, true, 128U, 64U, 0U, true, true},
    {0x36034be5bfdfa094ULL, true, 256U, 128U, 0U, true, true},
    {0x5855c3577b0aaa46ULL, true, 256U, 32U, 0U, true, true},
    {0x6bc9f26549cb054bULL, true, 16U, 8U, 11U, true, true},
    {0x6b21e851fd7e05abULL, true, 128U, 128U, 9U, true, true},
    {0x63748a9d8c45099eULL, true, 128U, 128U, 9U, true, true},
    {0xb0e5299b13441dfcULL, true, 128U, 128U, 9U, true, true},
    {0x7fc4bc6cffb93654ULL, true, 128U, 128U, 9U, true, true},
    {0x2134d8e34aeca271ULL, true, 128U, 128U, 9U, true, true},
    {0x9d4be06d8b8c724cULL, true, 32U, 32U, 9U, true, true},
    {0x894518a9f18fe0fbULL, true, 128U, 128U, 9U, true, true},
    {0x3a26962361291953ULL, true, 16U, 32U, 9U, true, true},
    {0x1011c9eff0b8ce30ULL, true, 32U, 32U, 9U, true, true},
    {0xcbed62b2f03ed157ULL, true, 32U, 64U, 9U, true, true},
    {0xe6c0fcfb8fedf7e9ULL, true, 32U, 32U, 9U, true, true},
    {0x83c9bf0261b1211aULL, true, 16U, 64U, 9U, true, true},
    {0x5481fdbe1e4a128dULL, true, 32U, 32U, 11U, true, true},
    {0x6e3c61409df9ac13ULL, true, 32U, 32U, 11U, true, true},
    {0xa7407c0c1f31f5edULL, true, 32U, 256U, 4U, true, true},
    {0xb48a276bbe9074b6ULL, true, 32U, 256U, 4U, true, true},
    {0xecf326fa9f0bb6a9ULL, true, 32U, 32U, 9U, true, true},
    {0xaa89ed9167aebe1cULL, true, 32U, 256U, 4U, true, true},
    {0xb93e0442b564a484ULL, true, 64U, 64U, 4U, true, true},
    // FileSelect / TitleStart / FileInfo / PauseMenu UI buttons & MessageFont18 sheets
    {0x5811254e7d4f5210ULL, true, 16U, 64U, 9U, true, true},   // MyButtonBasic16x64
    {0xeb1f90d731a9df27ULL, true, 64U, 64U, 11U, true, true},  // MessageFont18 sheet
    {0x284c0fe7f456e652ULL, true, 64U, 64U, 11U, true, true},  // MessageFont18 sheet 0
    {0x9b9443ef678860f1ULL, true, 64U, 64U, 11U, true, true},  // MessageFont18 sheet
    {0x76f30968b9d51da8ULL, true, 64U, 64U, 11U, true, true},  // MessageFont18 sheet
    {0xdaddb9eb0edd35beULL, true, 64U, 64U, 11U, true, true},  // MessageFont18 sheet
    {0xd20e1b26a9cdd0ffULL, true, 64U, 64U, 11U, true, true},  // MessageFont18 sheet
    {0x4120550645efc43fULL, true, 64U, 64U, 11U, true, true},  // MessageFont18 sheet
    {0xc33556383fc39a82ULL, true, 64U, 64U, 9U, true, true},   // TitleStart: MyGuideB
    {0xd2ae87eb27b80ffaULL, true, 64U, 64U, 9U, true, true},   // TitleStart: MyStreetPassSettingIcon
    // World Map (CourseSelectFrame / CourseSelectMap / ButtonLuigi / GuideView3D / ButtonItemStock)
    {0xd38d928bfc5344dfULL, true, 32U, 32U, 4U, true, true},   // CourseSelectFrame: MyIconGoldFlag
    {0x111d3258e1f6f1d2ULL, true, 64U, 64U, 4U, true, true},   // CourseSelectMap: MyMapPointBlue
    {0x68a968a1d7ab0902ULL, true, 64U, 64U, 4U, true, true},   // CourseSelectMap node
    {0x7fc831b513cd1b92ULL, true, 32U, 64U, 9U, true, true},   // ButtonLuigi / TitleStart: MyCameraButtonBasic32x64
    {0xf0e0213def4d97faULL, true, 32U, 32U, 5U, true, true},   // GuideView3D: MyGuideViewIcon
    {0xaaf562a971b86089ULL, true, 64U, 128U, 9U, true, true},  // ButtonItemStock: MyItemFrame
    // Binoculars (GameTelescopeArrow)
    {0x2f59a5d191b3c527ULL, true, 64U, 32U, 9U, true, true},   // GameTelescopeArrow: MYTelescopeArrow
    // Remaining TitleLogo / TitleStart UI sheets (HD UI Pack / multi-pack coverage)
    {0x984577c6a535afafULL, true, 256U, 16U, 11U, true, true},  // TitleLogo: MyTitleDepth1
    {0x417005c674ff86f8ULL, true, 256U, 128U, 11U, true, true}, // TitleLogo: MyTitleShadow
    {0x997c1bded88ad3c0ULL, true, 32U, 32U, 11U, true, true},   // TitleLogo / TitleStart: MyWipeCurtain
    {0x747d5f2b93852bbaULL, true, 32U, 64U, 9U, true, true},    // TitleStart: MyCameraButton32x64
    {0xaa61216af8cb5508ULL, true, 32U, 32U, 9U, true, true},    // TitleStart: MyGuideL
    {0xad59732c2a07024cULL, true, 64U, 64U, 9U, true, true},    // TitleStart: MyGuidePad
    {0xdcc7047f06224c25ULL, true, 64U, 64U, 9U, true, true},    // TitleStart: MyGuideY
    // Non-blocking background TitleStage 3D/world seeds (33 entries; UiTexture=false, Blocking=false):
    // Verified community HD pack ENVIRONMENT & MARIO textures on TitleStage (14 PNGs, ~4.0 MiB)
    {0x660f89d824a98f25ULL, true, 128U, 128U, 12U, false, false}, // TitleField/StepB: HedgeLeefBasicNoPattern
    {0x1f7a3a26dcb0ebe4ULL, true, 256U, 256U, 12U, false, false}, // TitleField/StepB: SoilLayerB_LC_dif
    {0x21f90eb3b034368cULL, true, 128U, 128U, 12U, false, false}, // TitleFieldStepB: FieldWalk_dif
    {0xce649e4b5c3c795cULL, true, 128U, 64U, 12U, false, false},  // TitleFieldStepB/BlockBrick: object_sm01_BlockBrick001_dif.0
    {0x9fb40f050232eb64ULL, true, 64U, 64U, 13U, false, false},   // TitleField/StepB: xx_TreeLeaf01Small_dif
    {0xaac1c727c5ba0206ULL, true, 128U, 128U, 13U, false, false}, // TitleField/StepB: etc_nm01_Neji01_dif
    {0x694b11fe5b5d7c01ULL, true, 128U, 128U, 12U, false, false}, // Mario/MarioMini: player_dw01_MarioBody_dif
    {0x72af8d125f5845d3ULL, true, 128U, 128U, 12U, false, false}, // Mario: player_dw01_MarioHead_dif
    {0x5b2dcbff4466c640ULL, true, 32U, 128U, 12U, false, false},  // Mario/MarioRaccoonDog: player_dw01_MarioEye_dif.0
    {0x5ccdab6d24237e52ULL, true, 32U, 128U, 12U, false, false},  // Mario/MarioRaccoonDog: player_dw01_MarioEye_dif.1
    {0xfd52b6edbdec30a5ULL, true, 32U, 128U, 12U, false, false},  // Mario/MarioRaccoonDog: player_dw01_MarioEye_dif.2
    {0x30ecaa97409d2aa1ULL, true, 32U, 128U, 12U, false, false},  // Mario/MarioRaccoonDog: player_dw01_MarioEye_dif.3
    {0x363235dd83406a75ULL, true, 128U, 128U, 12U, false, false}, // MarioFire: player_dw01_MarioBody_dif
    {0xffb3a9b8bd789fe5ULL, true, 128U, 128U, 12U, false, false}, // MarioFire: player_dw01_MarioHead_dif
    // Core TitleStage sky/grass/cloud/prop/actor diffuse textures (zero cost when absent from a pack)
    {0x3374fc3edefb9be4ULL, true, 16U, 16U, 12U, false, false},   // TitleField: env_nm01_sky001_dif
    {0x46af91e5bf3a7705ULL, true, 256U, 256U, 12U, false, false}, // TitleField: LawnPattern00Mask
    {0x92ebf165e190b29cULL, true, 64U, 64U, 12U, false, false},   // TitleField: SandPattern000
    {0x02687b8d98c5fc5eULL, true, 64U, 64U, 12U, false, false},   // TitleField: etc_my03_cloudnoise_dif
    {0xcfd82c831f67f45dULL, true, 128U, 64U, 13U, false, false},  // TitleField: plant_my03_DemoGrass02_dif
    {0xbdeccd91a2c15782ULL, true, 64U, 64U, 12U, false, false},   // TitleFieldStepB: Lawn_ms01_LawnPattern02
    {0x49768cdd081cf77dULL, true, 32U, 32U, 12U, false, false},   // TitleFieldStepB: StoneEdge
    {0xc72a0f1ed571a9afULL, true, 32U, 32U, 12U, false, false},   // SkyLayerCloud: LineCloud
    {0x08a9d50489d96770ULL, true, 16U, 16U, 12U, false, false},   // Dokan: object_xx01_Dokan_dif
    {0xfd92b2c8a9961644ULL, true, 16U, 16U, 12U, false, false},   // BlockQuestion: object_sm01_BlockQuestion00_dif
    {0xe1b1345c9f7e91ddULL, true, 64U, 64U, 13U, false, false},   // BlockQuestion: object_sm01_BlockQuestion01_dif
    {0x0330d19bb7d7d306ULL, true, 32U, 32U, 12U, false, false},   // BlockEmpty: object_sm01_BlockEmpty_dif
    {0x8e2495fb90bac361ULL, true, 32U, 32U, 12U, false, false},   // BlockNote: object_sm01_BlockNote_dif
    {0x2b0721d977c7b0f6ULL, true, 64U, 64U, 12U, false, false},   // Coin: object_dw01_Coin_dif
    {0xcbb0bac8bc68f8ffULL, true, 32U, 64U, 12U, false, false},   // SuperLeaf: object_xx01_SuperLeaf_dif
    {0x51269d276c07447eULL, true, 64U, 64U, 12U, false, false},   // Kinopio: npc_xx01_Kinopio01_dif
    {0x36bba27fc1bffa9fULL, true, 32U, 64U, 12U, false, false},   // PeraKuribo: object_xx01_PeraKuribo_dif
    {0x5b5b8edcf48ded48ULL, true, 64U, 64U, 12U, false, false},   // UsefulStepWoodBlock1x1x1M: Wood_my03_WoodBox_dif
    {0xe4189ac25a02b682ULL, true, 64U, 64U, 12U, false, false},   // MarioRaccoonDog: player_dw01_MarioBody_dif
    // Remaining TitleStage 3D world, prop, Mario, and normal/specular TXOBs (36 entries;
    // zero cost when absent from a pack, full coverage for complete TitleStage packs)
    {0x90f9b3064e406e42ULL, true, 128U, 128U, 6U, false, false},  // TitleField: etc_nm01_Neji01_nrm
    {0x20992b5f5eef4637ULL, true, 128U, 128U, 6U, false, false},  // TitleField: lawn_nm01_Lawn001_nrm
    {0xa0203814dd10f862ULL, true, 128U, 128U, 12U, false, false}, // TitleField: lawn_nm01_Lawn001_spc
    {0x0daa52e8570fa313ULL, true, 128U, 128U, 12U, false, false}, // TitleField: SoilLayerToonTest001_Norm
    {0x816a8fa46ccc282fULL, true, 64U, 64U, 12U, false, false},   // TitleField: etc_my03_Noise001_spc
    {0x6e5f1dd8ec49a82fULL, true, 64U, 32U, 12U, false, false},   // TitleFieldStepB: object_nm01_BlockBrick001_spc
    {0x6d85ff93aebd9bccULL, true, 64U, 64U, 6U, false, false},    // TitleFieldStepB: stone_nm01_PyramidBrick001_nrm
    {0xbdcbb2451f557651ULL, true, 32U, 32U, 12U, false, false},   // TitleFlag: pole
    {0x10ac46d183340b74ULL, true, 32U, 32U, 12U, false, false},   // TitleFlag: Flag_twotone
    {0x124d2becdc6d45f2ULL, true, 64U, 64U, 6U, false, false},    // UsefulStepWoodBlock1x1x1M: Wood_my03_WoodBox_nrm
    {0xe4414b76b7eede63ULL, true, 64U, 64U, 12U, false, false},   // UsefulStepWoodBlock1x1x1M: Wood_my03_WoodBox_spc
    {0x650984b8ec5cf0ffULL, true, 64U, 64U, 13U, false, false},   // DemoObjectFlowerOrangeA: Flower_Twotone_Orange
    {0x54acd4588b74c7f8ULL, true, 64U, 64U, 13U, false, false},   // DemoObjectFlowerPinkA: Flower_Twotone_Pink
    {0x2630c722144936afULL, true, 64U, 64U, 13U, false, false},   // DemoObjectFlowerBlueA: Flower_Twotone_Blue
    {0xe36b19c17ae2220eULL, true, 32U, 32U, 12U, false, false},   // PeraKuriboBreak: object_xx01_PeraKuriboBreak_dif
    {0x8cef56a499cb3bbbULL, true, 32U, 64U, 12U, false, false},   // LiftKeyMove3x3: object_xx01_BaseColor002_dif
    {0x5f7f8ab7b409fd01ULL, true, 64U, 32U, 12U, false, false},   // BlockBrickBreak: object_sm01_BlockBrickBreak_dif
    {0x54a637f8113b0074ULL, true, 16U, 16U, 12U, false, false},   // BlockQuestionLong: object_sm01_BlockQuestion00_dif
    {0xca504f89cc4bc944ULL, true, 32U, 32U, 12U, false, false},   // Koura: object_xx01_Koura_dif
    {0x5841a1b9433bab88ULL, true, 32U, 32U, 12U, false, false},   // Koura: object_xx01_Koura_spc
    {0x416ba6e4df531ffdULL, true, 16U, 16U, 12U, false, false},   // Bird: BirdBody.0
    {0xb31b71e19fb51ed6ULL, true, 16U, 16U, 12U, false, false},   // Bird: BirdBody.1
    {0xcda221570a1ace1eULL, true, 32U, 32U, 12U, false, false},   // FootPrint: player_dw01_FootPrint_dif
    {0x360cfd92ede76216ULL, true, 16U, 32U, 12U, false, false},   // Kinopio: npc_xx01_Kinopio02_dif.0
    {0xe4956710350553c6ULL, true, 16U, 32U, 12U, false, false},   // Kinopio: npc_xx01_Kinopio02_dif.1
    {0xa34b9a485a501ccfULL, true, 16U, 32U, 12U, false, false},   // Kinopio: npc_xx01_Kinopio02_dif.2
    {0x31819f46e0beedb1ULL, true, 16U, 32U, 12U, false, false},   // Kinopio: npc_xx01_Kinopio02_dif.3
    {0x0639558fb5102341ULL, true, 256U, 64U, 13U, false, false},  // SkyLayerCloud: SkyNightCloud
    {0xe0e41b5bb9e285c9ULL, true, 32U, 32U, 12U, false, false},   // Coin: object_dw01_Coin_spc
    {0x0e79a129f8d99886ULL, true, 32U, 32U, 12U, false, false},   // CoinCollect: object_dw01_CoinCollect01_spc
    {0x965068fb0af12fc8ULL, true, 32U, 128U, 12U, false, false},  // Mario: player_dw01_MarioEye_dif.4
    {0x3f129365b1e0af47ULL, true, 32U, 128U, 12U, false, false},  // Mario: player_dw01_MarioEye_dif.5
    {0x52f588693c6e0788ULL, true, 16U, 32U, 12U, false, false},   // Mario: player_dw01_MarioHand_dif
    {0xc4cb739fb8442bc2ULL, true, 32U, 32U, 12U, false, false},   // MarioRaccoonDogTail: player_dw01_MarioRaccoonDogTail_dif
    {0xf126ffcfc3603bf8ULL, true, 32U, 128U, 12U, false, false},  // MarioMini: player_dw01_MarioEye_dif.3
    {0xde2ebb32237c0985ULL, true, 128U, 128U, 12U, false, false}, // MarioMini: player_dw01_MarioHead_dif
    // Common Castle (5-Castle / KoopaSecondStage), Boss, Enemy, WorldMap, and
    // high-reuse Environment HD textures (36 entries; async background decode
    // eliminates first-frame stage-entry PNG decode bursts)
    {0x75551afaa3c7aa1eULL, true, 64U, 64U, 12U, false, false},   // Castle/Common: rock_xx01_StoneEdge001
    {0x38594da39fe603b5ULL, true, 64U, 64U, 12U, false, false},   // Castle/Common: rock_xx01_stonewall01_dif
    {0x5569d00a613bec6aULL, true, 64U, 64U, 12U, false, false},   // Castle/Common: cloth_xx01_Carpet001
    {0x6767134141462528ULL, true, 64U, 64U, 12U, false, false},   // Castle/Common: rock_xx01_StoneFloor001_spc
    {0x76dfdf58a9b83963ULL, true, 64U, 64U, 12U, false, false},   // Castle/Common: rock_xx01_StoneFloor001
    {0xe789aed640a8496aULL, true, 64U, 64U, 12U, false, false},   // Castle/Lava: lava_xx01_Lava001_dif
    {0xd494b79ebb256b4cULL, true, 128U, 128U, 12U, false, false}, // Castle/Wood: Wood_my03_TeresaWoodBoard001_dif
    {0x054707fcf0d5b648ULL, true, 64U, 64U, 12U, false, false},   // Castle/Lava: lava_xx01_Lava002_dif
    {0xd3b62ff12aba8f7bULL, true, 64U, 64U, 12U, false, false},   // Castle/Wood: wood_xx01_WoodPlate002_dif
    {0x7087ee33dbe7f635ULL, true, 32U, 64U, 12U, false, false},   // Kuribo: enemy_xx01_Kuribo_dif.1
    {0x80d1fab12408f5e3ULL, true, 32U, 64U, 12U, false, false},   // Kuribo: enemy_xx01_Kuribo_dif.0
    {0xd20c2d24d5e202eeULL, true, 32U, 64U, 12U, false, false},   // Kuribo: enemy_xx01_Kuribo_dif.2
    {0x2f394f415734a2eeULL, true, 32U, 64U, 12U, false, false},   // Kuribo: enemy_xx01_Kuribo_dif.3
    {0x9a17c5b72f72e600ULL, true, 64U, 64U, 12U, false, false},   // KoopaPillar: rock_xx01_stonewall01_dif
    {0x2c5b1ae370aab199ULL, true, 64U, 128U, 12U, false, false},  // PoleGoalSuper/Last: object_dw01_PoleGoal001_spc.0
    {0x64458efe5c62c86cULL, true, 64U, 64U, 13U, false, false},   // LavaGeyser: LavaGayser01
    {0x8e4b0e4851e34e12ULL, true, 128U, 128U, 12U, false, false}, // Dossun (Thwomp): enemy_xx01_Dossun_dif
    {0x4897d5b5a2300cc6ULL, true, 128U, 128U, 12U, false, false}, // RestartObj: object_xx01_Flag_dif.1
    {0x5e8e12285c64c9acULL, true, 256U, 256U, 12U, false, false}, // KoopaFake (Bowser): enemy_xx01_KoopaBody_dif
    {0xaa7b1afe05b6637dULL, true, 128U, 128U, 12U, false, false}, // KoopaCommonFlag: KoopaCommonFlag
    {0xdcf0aa60c7fba183ULL, true, 64U, 64U, 12U, false, false},   // RestartObj: object_xx01_Flag_dif.0
    {0xf6d06c363619b53eULL, true, 256U, 256U, 12U, false, false}, // KoopaFake (Bowser): enemy_xx01_KoopaBody_spc
    {0x0a79c132d46e2733ULL, true, 64U, 128U, 12U, false, false},  // KuriboTailBig: enemy_xx01_KuriboTail_dif.2
    {0x251a405191ef3a52ULL, true, 64U, 128U, 12U, false, false},  // KuriboTailBig: enemy_xx01_KuriboTail_dif.3
    {0x849744dc2426c132ULL, true, 64U, 128U, 12U, false, false},  // KuriboTailBig: enemy_xx01_KuriboTail_dif.1
    {0xfe969abcc0feaab3ULL, true, 128U, 128U, 12U, false, false}, // Common Environment: SandPattern000
    {0xc896000ff275e28eULL, true, 256U, 256U, 12U, false, false}, // Common Environment: Rock09 (256)
    {0x19e147a5aa670a3fULL, true, 128U, 128U, 12U, false, false}, // Common Environment: Wood_kh02_dif
    {0x87617ea9a9a6bcadULL, true, 128U, 128U, 12U, false, false}, // WorldMap: worldmap_nm01_BasicFloor001_dif
    {0xfe7d5faadbaf94ffULL, true, 256U, 256U, 12U, false, false}, // Common Environment: Snow00
    {0xcdd78384f83040e2ULL, true, 128U, 128U, 12U, false, false}, // Common Environment: SoilLayerToonTest001
    {0xd57f553e41e320ffULL, true, 128U, 128U, 12U, false, false}, // Common Environment: rock_xx01_Rock03_spc
    {0xeb3fc994ec372b81ULL, true, 128U, 128U, 12U, false, false}, // Common Environment: wood_xx01_Grain00
    {0x44be299ac4d0ce9cULL, true, 64U, 128U, 3U, false, false},   // Common Environment: PaintWood06
    {0x829fcc7a5e416b39ULL, true, 64U, 64U, 12U, false, false},   // Common Environment: Rock09 (64)
    {0x0216e08c99f66e25ULL, true, 256U, 256U, 12U, false, false}, // Common Environment: Rock_kh02_dif
}};

static_assert([]() constexpr {
    if (kSm3dlBootPrewarmTextures.size() > 160U || kSm3dlBlockingBootPrewarmCount > 64U ||
        kSm3dlBlockingBootPrewarmCount > kSm3dlBootPrewarmTextures.size()) {
        return false;
    }
    const auto isPow2 = [](uint16_t v) constexpr {
        return v != 0U && (v & static_cast<uint16_t>(v - 1U)) == 0U && v <= 1024U;
    };
    size_t blockingUiCount = 0U;
    for (size_t i = 0; i < kSm3dlBootPrewarmTextures.size(); ++i) {
        const auto& e = kSm3dlBootPrewarmTextures[i];
        if (e.Hash == 0ULL || !isPow2(e.Width) || !isPow2(e.Height) || e.NativeFormat > 13U) {
            return false;
        }
        if (i < kSm3dlBlockingBootPrewarmCount) {
            if (!e.UiTexture || !e.Blocking) {
                return false;
            }
            ++blockingUiCount;
        } else if (e.UiTexture || e.Blocking) {
            return false;
        }
        for (size_t j = i + 1U; j < kSm3dlBootPrewarmTextures.size(); ++j) {
            if (kSm3dlBootPrewarmTextures[j].Hash == e.Hash &&
                kSm3dlBootPrewarmTextures[j].UseNewHash == e.UseNewHash) {
                return false;
            }
        }
    }
    return blockingUiCount == kSm3dlBlockingBootPrewarmCount;
}(), "kSm3dlBootPrewarmTextures must put 55 unique blocking UI seeds first followed by 105 non-blocking world/castle seeds");

[[nodiscard]] inline bool Sm3dlGameplayHapticsSuppressed() noexcept {
    return IsSm3dlGameplayHapticsSuppressed();
}

[[nodiscard]] inline Sm3dlNativeGame::CtrTitleProfile SelectSm3dlProfile(
    std::optional<uint64_t> titleId) noexcept {
    auto profile = Sm3dlNativeGame::GenericTitleProfile(titleId);
    profile.Name = "sm3dl";
    profile.SingleScreen = true;
    profile.BottomScreenPictureInPicture = true;
    profile.ReserveItemShortcut = {1U << 6U, 160U, 131U, 3U, false};
    profile.MapCharacterShortcut = {1U << 2U, 292U, 192U, 3U, true};
    profile.MapWorldTabShortcut = true;
    profile.ZlZrAsShoulders = true;
    profile.RightStickTurnsCamera = true;
    profile.ForegroundSpinSlices = 0U;
    profile.AsyncBackgroundFileReads = true;
    profile.CrouchJumpBuffer = true;
    return profile;
}

[[nodiscard]] inline StarboardCtr::TitleHooks MakeSm3dlTitleHooks() noexcept {
    StarboardCtr::TitleHooks hooks{};
    hooks.Identity.Slug = "sm3dl";
    hooks.Identity.DisplayName = "Super Mario 3D Land";
    hooks.Identity.AppId = "sm3dl_native_game";
    hooks.Identity.ConfigFilename = "sm3dl_native_game.json";
    hooks.Identity.ControlsConfigFilename = "sm3dl_controls.json";
    hooks.Identity.UiProfile = "sm3dl";
    hooks.Identity.SwitchRootDir = "sdmc:/switch/sm3dl";
    hooks.Identity.NroFilename = "sm3dl.nro";
    hooks.Identity.MinCompatibleShaderRecipeVersion = 2U;
    hooks.Identity.CanonicalizeVertexNormalQuaternion = true;
    hooks.Identity.PluginFilename = "sm3dl_title_aot.so";
    hooks.Identity.WindowsPluginFilename = "sm3dl_title_aot.dll";
    hooks.Identity.ProcessManifestFilename = "sm3dl_native_process_manifest.json";
    hooks.Identity.DefaultUpdaterManifestUrl =
        "https://github.com/starboard-nx/sm3dl-switch/releases/latest/download/sm3dl-switch-release.json";
    hooks.Identity.PcSetupToolName = "sm3dl-switch-setup";
    hooks.Identity.GameFontArchive = "LocalizedData/EuEnglish/LayoutData/Font.szs";
    // North America, China, Taiwan, Korea, and Japan store the same font files
    // under their own LocalizedData folders. Keep CnSimpChinese (and TW/KR)
    // ahead of JpJapanese so regional ROMs that ship a leftover JpJapanese stub
    // still select their native font archive first.
    hooks.Identity.GameFontArchiveFallbacks = {
        "LocalizedData/UsEnglish/LayoutData/Font.szs",
        "LocalizedData/CnSimpChinese/LayoutData/Font.szs",
        "LocalizedData/TwTradChinese/LayoutData/Font.szs",
        "LocalizedData/KrKorean/LayoutData/Font.szs",
        "LocalizedData/JpJapanese/LayoutData/Font.szs",
        {}};
    hooks.Identity.TitleFontName = "MarioFont32.bcfnt";
    hooks.Identity.TextFontName = "MessageFont18.bcfnt";
    hooks.Identity.SmallFontName = "MessageFont14.bcfnt";
    // Warm Sunshine Gold navigation rail + Ivory-Cream sheet with MarioFont32 glyphs.
    // Deep backdrop scrim (alpha 212) keeps paused bright skies calm behind Settings.
    hooks.MenuTheme.Dim = StarboardCtr::PackRgba32(18, 12, 4, 212);
    hooks.MenuTheme.Shadow = StarboardCtr::PackRgba32(36, 16, 0, 168);
    hooks.MenuTheme.Rim = StarboardCtr::PackRgba32(255, 255, 255, 248);
    hooks.MenuTheme.Panel = StarboardCtr::PackRgba32(255, 252, 240, 253);
    hooks.MenuTheme.PanelLight = StarboardCtr::PackRgba32(255, 246, 214, 255);
    hooks.MenuTheme.Button = StarboardCtr::PackRgba32(255, 248, 224, 255);
    hooks.MenuTheme.ButtonSelected = StarboardCtr::PackRgba32(255, 255, 255, 255);
    hooks.MenuTheme.SelectRim = StarboardCtr::PackRgba32(232, 82, 24, 255);
    hooks.MenuTheme.TitleText = StarboardCtr::PackRgba32(255, 255, 255, 255);
    hooks.MenuTheme.Text = StarboardCtr::PackRgba32(58, 34, 14, 255);
    hooks.MenuTheme.SelectedText = StarboardCtr::PackRgba32(42, 20, 6, 255);
    hooks.MenuTheme.NoteText = StarboardCtr::PackRgba32(114, 76, 36, 255);
    hooks.MenuTheme.AccentOn = StarboardCtr::PackRgba32(38, 166, 72, 255);
    hooks.MenuTheme.AccentOff = StarboardCtr::PackRgba32(198, 186, 160, 255);
    hooks.MenuTheme.AccentOther = StarboardCtr::PackRgba32(34, 114, 228, 255);
    hooks.MenuTheme.TabInactive = StarboardCtr::PackRgba32(236, 178, 12, 225);
    hooks.MenuTheme.TabInactiveText = StarboardCtr::PackRgba32(104, 52, 8, 235);
    hooks.MenuTheme.Divider = StarboardCtr::PackRgba32(186, 152, 92, 92);
    hooks.MenuTheme.Sidebar = StarboardCtr::PackRgba32(248, 198, 28, 255);
    hooks.MenuTheme.SidebarActive = StarboardCtr::PackRgba32(255, 253, 245, 255);
    hooks.MenuTheme.SidebarText = StarboardCtr::PackRgba32(94, 46, 6, 235);
    hooks.MenuTheme.SidebarActiveText = StarboardCtr::PackRgba32(186, 52, 12, 255);
    hooks.MenuTheme.FooterBg = StarboardCtr::PackRgba32(249, 241, 214, 255);
    hooks.MenuTheme.ControlSurface = StarboardCtr::PackRgba32(240, 231, 204, 255);
    hooks.MenuTheme.ControlSurfaceSelected = StarboardCtr::PackRgba32(255, 242, 226, 255);
    hooks.MenuTheme.ControlText = StarboardCtr::PackRgba32(64, 36, 12, 255);
    hooks.MenuTheme.BadgeBg = StarboardCtr::PackRgba32(255, 253, 248, 255);
    hooks.MenuTheme.BadgeBorder = StarboardCtr::PackRgba32(66, 40, 18, 255);
    hooks.MenuTheme.ThumbFill = StarboardCtr::PackRgba32(255, 255, 255, 255);
    hooks.MenuTheme.UseMarioFontIcons = true;
    hooks.MenuTheme.UseGameTitleFont = true;
    hooks.MenuTheme.UseGameOverlayTitleFont = true;
    hooks.MenuTheme.BoldGameBodyFont = true;
    hooks.MenuTheme.TitleDropShadow = false;
    hooks.SelectProfile = &SelectSm3dlProfile;
#if defined(__SWITCH__)
    hooks.InstallGraphicsDefaults = &Sm3dlInstallGraphicsDefaultsOutOfLine;
#endif
    hooks.MiiSaveSlots = {0x2B90U, 0x0983U, 3U};
    hooks.EnableRightEyeSkip = true;
    hooks.EnableWidescreenFrustum = true;
    hooks.UseNw4cViewMatrixUniforms = true;
    hooks.Settings.TranslateText = &TranslateSm3dlUiText;
    hooks.Cheats = WithSm3dlCoop(MakeSm3dlCheatsProvider());
    hooks.NativeOverlay = MakeSm3dlCoopOverlayProvider();
    hooks.CutsceneSkip = MakeSm3dlCutsceneSkipProvider();
    hooks.DspHaptics = kSm3dlDspHaptics;
    hooks.IsGameplayHapticsSuppressed = &Sm3dlGameplayHapticsSuppressed;
    hooks.DspMusicWaveHashes = kSm3dlDspMusicWaveHashes;
    hooks.DefaultPostAoOff = true;
    // Docked: 2x hardware MSAA (768 MHz GPU); Handheld: Fused SMAA 1x (fxaa=2)
    // so SM3DL holds locked 3.0x 720p60 and steps clocks below 460 MHz cleanly.
    hooks.DefaultDeko3dMsaa = 10U;
    hooks.StartDepthPrepassEnabled = true;
    hooks.InitialDockedDrsScale = 0.0F;
    hooks.DefaultTitleLogoScale = 0.75F;
    hooks.DefaultIntroCounterScale = 0.80F;
    hooks.BootPrewarmTextures = kSm3dlBootPrewarmTextures;
    hooks.BuildVirtualRomFsFiles = &BuildSm3dlBootVirtualRomFsFiles;
    hooks.PlanBootRomFsWarmRanges = &PlanSm3dlBootRomFsWarmRanges;
    hooks.GpuScaleForceLargeUnreplaced2d = true;
    hooks.GpuScaleForceWorldTextures = true;
    // Phase 54B vertex-stage optimizations: SM3DL's 153 vertex shaders all use
    // sanitize_mul (0 addr_reg, 0 EX2) and heavy lava/castle stages issue 160+
    // depth-only/stencil position-only draws/frame. Opt into FastVertexMul (with
    // automatic non-finite uniform fallback) and CFG-sliced PositionOnly VS
    // (paired with invariant gl_Position on both stages). Guarded via C++20
    // requires so builds stay compatible across starboard-ctr revisions.
    [&](auto& h) noexcept {
        if constexpr (requires { h.EnableFastVertexMul; }) {
            h.EnableFastVertexMul = true;
        }
        if constexpr (requires { h.EnablePositionOnlyVertexSlicing; }) {
            h.EnablePositionOnlyVertexSlicing = true;
        }
    }(hooks);
    hooks.DefaultConfigFiles = kSm3dlDefaultConfigFiles;
    return hooks;
}

inline void RegisterTitleHooks() noexcept {
    StarboardCtr::SetTitleHooks(MakeSm3dlTitleHooks());
    // Seed captured SM3DL PICA fragment states into shadercache/ BEFORE
    // RunSwitchShaderPrecompileIfNeeded() scans the directory so recipe=9
    // precompiles W1-1, Mystery Box, and World Map fragment shaders ahead of
    // time.
    Sm3dlSeedExtraFragmentStatesOnSwitch();
}

} // namespace Sm3dlSwitch
