#pragma once

// Super Mario 3D Land title hook registration for starboard-ctr.

#include "ctr_title_profile.h"
#include "sm3dl_cheats.h"
#include "starboard_hd_rumble.h"
#include "starboard_title_hooks.h"

#include <array>

namespace Sm3dlSwitch {

// Region-independent 64-bit DSP waveform fingerprints mapped to Switch LRA
// HD Rumble presets. Sorted strictly ascending by WaveformHash for O(log N)
// binary lookup with zero audio-thread overhead.
inline constexpr std::array<StarboardCtr::DspHapticRule, 112> kSm3dlDspHaptics{{
    {0x0397ee678512f203ULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.84F,  80U}, // SeOjWarpCubeGoOutEnd
    {0x08df6b80c8830c5bULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.82F,  65U}, // SeOjTrampleSwitchOff / PatanBoardStarterOn / WarpDoorOpen
    {0x08f56fa977169806ULL, StarboardCtr::HdRumblePreset::GoalFanfare,  1.00F, 180U}, // SeSyGoalPoleFlagChangeBig (top of flagpole)
    {0x0b47ab070f921785ULL, StarboardCtr::HdRumblePreset::HeavyThud,    1.00F,  90U}, // SePmLandHipDrop / LandHeavy / LauncherHitWall / SwimHipDrop
    {0x139d15998837ce79ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.95F, 150U}, // SeSyPowerUpInRoom
    {0x191e74f48a8a865cULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.82F,  65U}, // SeSyCoinBoxPopCoin / EquipItem / TimerClockGet / PresentBoxOpen
    {0x1ad27be2b9fd2fa4ULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.85F,  85U}, // SePmJumpTurnAdd / JumpTurnAdd2 (side somersault)
    {0x1b7b0ab07158ea14ULL, StarboardCtr::HdRumblePreset::WallClink,    0.82F,  65U}, // SeOjPatanPanelOpen
    {0x1c488b5b18747cb0ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.90F,  70U}, // SeEmKuriboTailBigTailBlowDown
    {0x1cedd20a3e8160beULL, StarboardCtr::HdRumblePreset::LightTap,     0.80F,  60U}, // SePmFireBound
    {0x1d30609055037224ULL, StarboardCtr::HdRumblePreset::CoinSparkle,  0.90F,  45U}, // SeSyRedCoin / RedCoinStarterComplete
    {0x1dc45c22b5ae0b48ULL, StarboardCtr::HdRumblePreset::HeavyThud,    0.95F,  85U}, // SeBmBunbunStomped / BmPunpunPressDown / EmTogeMetboAttack
    {0x223985305a44bcd5ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.84F,  65U}, // SePmBoomerangHit / Catch / SeOjBlockNoteBoundBig
    {0x277b214986914647ULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.85F,  75U}, // SePmRollingJumpLong2 / Long3 / LongMini
    {0x2782a128b87408b5ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.86F,  65U}, // SeEmSamboBodyBlow / HeadBlow
    {0x2caa205350a7f090ULL, StarboardCtr::HdRumblePreset::LightTap,     0.88F,  75U}, // SeSyNoteBlockJumpNormal [3]
    {0x2f88f67668d4a40eULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.98F, 160U}, // SeSy1Up / GetCollectCoinEmpty
    {0x2fb0954effd6f7aaULL, StarboardCtr::HdRumblePreset::LightTap,     0.80F,  65U}, // SePmFireVanish / FireBound / FireBallBreak
    {0x326d8a56f71f2404ULL, StarboardCtr::HdRumblePreset::LightTap,     0.82F,  80U}, // SePmJumpSAtSnow
    {0x329b7f1730f5317cULL, StarboardCtr::HdRumblePreset::HeavyThud,    0.95F,  90U}, // SeBvBunbunDiePressDown0
    {0x332e5afa5369cba3ULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.95F,  70U}, // SS_OJ_S_BLOCK_BREAK / BlockBreakWater / KabeheiBreak
    {0x3407534d88817712ULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.85F,  85U}, // SePmJump3rdAdd (triple jump)
    {0x34dc5c98f6365395ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.86F,  75U}, // SeEmStompedS / StompedS2 / BunbunStomped / PunpunPressDown
    {0x34fac77b28269449ULL, StarboardCtr::HdRumblePreset::DamageHit,    1.00F, 160U}, // SePmDieOverAtDamageFire / DieOverAtPoison
    {0x37858f9a798930afULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.85F,  65U}, // SeEmPukupukuSwimTrample
    {0x38344a6c9533c3b9ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.92F, 150U}, // SeSyPowerUp (layer 2)
    {0x38b63f2989f6a775ULL, StarboardCtr::HdRumblePreset::Explosion,    0.98F, 100U}, // SeBvBunbunDiePressDown2
    {0x419fa8b0d93c1ed9ULL, StarboardCtr::HdRumblePreset::Explosion,    1.02F, 100U}, // SeEmBombHeiExplode / KillerMagnumExplode / MagnumFire
    {0x438469ab5b8ba449ULL, StarboardCtr::HdRumblePreset::Explosion,    1.02F, 110U}, // SeBmKoopaLastRumble / FloorBroken / FallAttack
    {0x43efd8623b5fd9c3ULL, StarboardCtr::HdRumblePreset::GoalFanfare,  0.98F, 180U}, // SePmGrabPole / GrabPoleTop / GrabPoleRotate
    {0x462d955dcf49a81aULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.95F,  70U}, // SeOjWoodBoxBreak / BoardBreak / PukupukuBreakBridgeBreak
    {0x46533803934cba89ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.86F,  65U}, // SeOjTrampleSwitchOn
    {0x469ad3cbd6538077ULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.80F,  65U}, // SeEmCommonDie / CommonDieL / CommonDieWater
    {0x4713dc7e233e4a1aULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.85F,  75U}, // SeOjBlockNoteBound / BoundBig / TrampolineBound
    {0x4825dab3a6486477ULL, StarboardCtr::HdRumblePreset::WarpShimmer,  0.86F, 200U}, // SePmLvSlidePole (flagpole slide)
    {0x48b8c58f26ef91fdULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.88F,  70U}, // SeOjKickStoneBreak / KickStoneBound
    {0x48cf418ee62ce607ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.84F,  65U}, // SeEmPooStomped / JumpFlipBoardFlipEd
    {0x49e6468b8100d366ULL, StarboardCtr::HdRumblePreset::Explosion,    0.98F, 100U}, // SeBvPunpunDiePressDown2
    {0x4d8f352d9c61d3d1ULL, StarboardCtr::HdRumblePreset::LightTap,     0.88F,  75U}, // SeSyNoteBlockJumpNormal [0]
    {0x5211288b4724a751ULL, StarboardCtr::HdRumblePreset::LightTap,     0.88F,  75U}, // SeSyNoteBlockJumpNormal [1]
    {0x553b967f89f2bdc9ULL, StarboardCtr::HdRumblePreset::HeavyThud,    0.98F,  90U}, // SePmLandHipDrop / SwimHipDrop (layer 2)
    {0x55b280779d6ad990ULL, StarboardCtr::HdRumblePreset::HeavyThud,    0.98F,  95U}, // SeOjKoopaSwitchPressed / Heavy Metal Lift Stop
    {0x59b668f5c7f179deULL, StarboardCtr::HdRumblePreset::LightTap,     0.82F,  80U}, // SeOjWarpDoorKinopioOpen
    {0x5c38c28fbf397b81ULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.86F,  80U}, // SeSyGoalPoleFlagChange / SeOjItemLand
    {0x5cb6e55ba8070e53ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 1.00F, 160U}, // SeSySuperStarGet
    {0x5d74eb67e533eef4ULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.88F,  80U}, // SeSyNoteBlockJumpHigh / NoteBlockJumpHighNote
    {0x5e1eb638e4983446ULL, StarboardCtr::HdRumblePreset::WarpShimmer,  0.92F, 220U}, // SeSyDokanIn / DokanOut / DokanOrg (warp pipes)
    {0x5eaa5519826a214cULL, StarboardCtr::HdRumblePreset::LightTap,     0.88F,  75U}, // SeSyNoteBlockJumpNormal [9]
    {0x673e953d98843eb4ULL, StarboardCtr::HdRumblePreset::LightTap,     0.85F,  80U}, // SePmJumpSAtStone
    {0x6afa09a1792dd4edULL, StarboardCtr::HdRumblePreset::LightTap,     0.90F,  80U}, // SePmJump2ndAdd (double jump)
    {0x6afccaec82273f3fULL, StarboardCtr::HdRumblePreset::LightTap,     0.88F,  75U}, // SeSyNoteBlockJumpNormal [4]
    {0x70512ba72bdcdffcULL, StarboardCtr::HdRumblePreset::LightTap,     0.82F,  80U}, // SePmJumpSAtShallow / InWater
    {0x70ca7957354f8e88ULL, StarboardCtr::HdRumblePreset::Explosion,    0.92F,  95U}, // SeOjCourseClearCracker / CrackerLast
    {0x73810665376a9924ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.98F, 160U}, // SeSy1000Up / KinoGiftBoxOpenGold
    {0x738c446326b61953ULL, StarboardCtr::HdRumblePreset::LightTap,     0.82F,  80U}, // SeOjWarpDoorOpen
    {0x7c7675658ef66924ULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.82F,  65U}, // SePmShootFire / ThrowBoomerang / FireVanish
    {0x7de09beffa4ccd78ULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.85F,  60U}, // SePmTailAttack / TailAttackSquat
    {0x7f0aed2cce17d820ULL, StarboardCtr::HdRumblePreset::HeavyThud,    0.92F,  85U}, // SeBmBunbunChangeShellLand / EmIndyHitDamage / LiftMoveEnd
    {0x8144f819507c7432ULL, StarboardCtr::HdRumblePreset::HeavyThud,    0.95F, 100U}, // SeOjGyroLauncherFire / SeEmKillerFire / KillerMagnumFire
    {0x85fac00d51d41264ULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.88F,  85U}, // SePmTwistStartGroundJump
    {0x8663026e18901c43ULL, StarboardCtr::HdRumblePreset::LightTap,     0.88F,  75U}, // SeSyNoteBlockJumpNormal [2]
    {0x86e910e0235d0393ULL, StarboardCtr::HdRumblePreset::LightTap,     0.88F,  75U}, // SeSyNoteBlockJumpNormal [7]
    {0x87dfe5763d92f7d4ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.90F,  80U}, // SeSyNoteBlockSuperJumpNormal / High
    {0x8af7e562bb077f19ULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.88F,  70U}, // SeOjBalanceTruckBreak / NeedleBlockBreak / JumpFlipBoardFlipSt
    {0x8e428d7ea0ec61d0ULL, StarboardCtr::HdRumblePreset::LightTap,     0.88F,  75U}, // SeSyNoteBlockJumpNormal [8]
    {0x916ca476f2080eddULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.88F,  75U}, // SeOjTrampolineBoundHigh / WarpCubeEnterEnd / WarpPorterBoxInEnd
    {0x95e05166931b0d93ULL, StarboardCtr::HdRumblePreset::DamageHit,    0.98F, 120U}, // SePmDamageS / DamageSWater / WallHit / RemovedItem
    {0x9c71c13772735d8fULL, StarboardCtr::HdRumblePreset::LightTap,     0.88F,  80U}, // SePmJumpSAtMetal
    {0x9db8e9fa1cace952ULL, StarboardCtr::HdRumblePreset::Explosion,    0.92F,  95U}, // SeOjCourseClearFirework / FireworksBreak
    {0x9dea47d96d0dace5ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.88F, 140U}, // SeSyPropellerBlockAppear
    {0xa3b55494e404f0faULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.88F,  70U}, // SeOjGeneratorEnemyBroken / NoteObjComplete / RedCoinStarterComplete
    {0xa96e2ca179e94c17ULL, StarboardCtr::HdRumblePreset::LightTap,     0.85F,  80U}, // SePmJumpS / Soil / Lawn / InWater / SePmWallJump
    {0xadb6aba93451828fULL, StarboardCtr::HdRumblePreset::LightTap,     0.88F,  75U}, // SeSyNoteBlockJumpNormal [6]
    {0xae1b209ac8ef18a2ULL, StarboardCtr::HdRumblePreset::LightTap,     0.85F,  80U}, // SePmJumpSAtWoodThin
    {0xae7e03320befab17ULL, StarboardCtr::HdRumblePreset::HeavyThud,    0.98F,  95U}, // SeDmKoopaDownRockHit / KoopaLastGateBlockMove
    {0xb1b1b1a488d91792ULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.80F,  65U}, // SePmBoomerangSwing1 / Swing2
    {0xb21021481ee55153ULL, StarboardCtr::HdRumblePreset::CoinSparkle,  0.85F,  42U}, // SeSyCoin / CoinThree / CoinFive / CoinMany / CoinSequential
    {0xb2f3b7fa65f5767eULL, StarboardCtr::HdRumblePreset::WarpShimmer,  0.92F, 150U}, // SeSyWarpPorterStart / WarpPorterEnd
    {0xb3c355776a580046ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.95F, 150U}, // SeSyPowerUp (layer 1)
    {0xb61a5b92a63de095ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.88F,  65U}, // SeOjTrampolineBound / EmIndyBlowHit / BmBunbunBlowDamage / PunpunTailDown
    {0xb834cf362012edceULL, StarboardCtr::HdRumblePreset::LightTap,     0.88F,  75U}, // SeSyNoteBlockJumpNormal [10]
    {0xb9d6a72465f33e20ULL, StarboardCtr::HdRumblePreset::HeavyThud,    0.98F,  95U}, // SeBmBunbunLastDamage / PunpunLastDamage / BossBlowDamage
    {0xbabb8c988927196bULL, StarboardCtr::HdRumblePreset::DamageHit,    0.96F, 140U}, // SePmDamageFallDown (pit fall)
    {0xbd88fc3a6330c3caULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.88F,  65U}, // SeEmKuriboTailBigTailStomped / PukupukuSwimTrample / DossunTailTrample
    {0xbdf521a58c5d6a2dULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.85F,  80U}, // SeOjWarpPorterBoxOutEnd / PlayerStageIn
    {0xbf8508d60469f18bULL, StarboardCtr::HdRumblePreset::LightTap,     0.82F,  80U}, // SeOjWarpDoorKinopioClose
    {0xc2548720ebe3d00fULL, StarboardCtr::HdRumblePreset::Explosion,    0.92F,  95U}, // SeOjCourseClearFirework / FireworksBreak (layer 2)
    {0xc2d016175fc5b838ULL, StarboardCtr::HdRumblePreset::DamageHit,    1.02F, 180U}, // SeSyPlayerDec (lose a life)
    {0xc39e277ec068a72eULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.90F,  70U}, // SeOjNeedlePlantBreak / BurnBreak
    {0xc8a0d528c8cdea07ULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.92F,  70U}, // SeOjKickKouraBreak
    {0xcca3883cd3956e92ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.84F,  75U}, // SeOjBlockHittedHead / Solid / UpperPunched / SeEmBlowHitCommon / KickKouraKicked
    {0xcf45abd503628ffdULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.88F,  65U}, // SeEmUtsuboDead / Attack
    {0xd00d313e1b0590e6ULL, StarboardCtr::HdRumblePreset::LightTap,     0.90F,  80U}, // SePmJumpSAtMetalHeavy
    {0xd08905ea30fbc56aULL, StarboardCtr::HdRumblePreset::LightTap,     0.88F,  75U}, // SeSyNoteBlockJumpNormal [5]
    {0xd1773a592325a620ULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.88F,  85U}, // SePmJumpSquatHigh / RollingJumpLong / RollingJumpShort
    {0xd25934fec25f8445ULL, StarboardCtr::HdRumblePreset::LightTap,     0.88F,  75U}, // SeSyNoteBlockJumpNormal [11]
    {0xd31881d179196eceULL, StarboardCtr::HdRumblePreset::Explosion,    1.00F, 100U}, // SeEmKillerExplode / KillerMagnumExplode
    {0xd3c09061c184e1aeULL, StarboardCtr::HdRumblePreset::WarpShimmer,  0.90F, 150U}, // SeOjWarpCubeEnter / WarpPorterEnter / SeSyItemGet
    {0xd9335e19b8708db8ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.80F,  80U}, // SeOjWarpDoorClose / DoorOpenClose
    {0xdc4b28a6eacd4196ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.88F, 140U}, // SeSyEquipItem / EquipCoinBox / PatapataWingWarp
    {0xdfc96e24e775bab4ULL, StarboardCtr::HdRumblePreset::LightTap,     0.82F,  80U}, // SePmJumpSAtSand / Beach
    {0xe17e6ba8633b53a4ULL, StarboardCtr::HdRumblePreset::LightTap,     0.85F,  80U}, // SePmJumpSAtWoodThick
    {0xe1dd9bedcacaf140ULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.85F,  85U}, // SePmJumpBackAdd / JumpTurnAdd3 (backflip)
    {0xeaa711a2d7fa0f16ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.92F, 150U}, // SeSyGetCollectCoin / CollectCoinComplete / RestartFlagGet
    {0xead244c1793b020aULL, StarboardCtr::HdRumblePreset::WallClink,    0.85F,  65U}, // SePmBoomerangHitInvalid / WoodFallBoardHitWall
    {0xec594efc8534a854ULL, StarboardCtr::HdRumblePreset::HeavyThud,    0.95F,  90U}, // SeBvBunbunDiePressDown1
    {0xf055ec30897a0d57ULL, StarboardCtr::HdRumblePreset::LightTap,     0.88F,  75U}, // SeSyNoteBlockJumpNormal [12]
    {0xf39e69373cf3bb33ULL, StarboardCtr::HdRumblePreset::WarpShimmer,  0.88F, 160U}, // SePmPropellerFlyStart
    {0xf4093a415597044fULL, StarboardCtr::HdRumblePreset::LightTap,     0.85F,  80U}, // SeOjRopeJump / RestartFlagShake
    {0xf74452dd6ed3faa0ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.88F,  65U}, // SeEmReactionFire / BmBunbunFireDamage / BmPunpunFireDamage
    {0xf87e50c85541c112ULL, StarboardCtr::HdRumblePreset::LightTap,     0.85F,  80U}, // SePmJumpSAtGlass / Marble
    {0xfe55111a5517224bULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.82F,  65U}, // SePmRollingLong / RollingShort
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
    hooks.Identity.PluginFilename = "sm3dl_title_aot.so";
    hooks.Identity.WindowsPluginFilename = "sm3dl_title_aot.dll";
    hooks.Identity.ProcessManifestFilename = "sm3dl_native_process_manifest.json";
    hooks.Identity.DefaultUpdaterManifestUrl =
        "https://github.com/starboard-nx/sm3dl-switch/releases/latest/download/sm3dl-switch-release.json";
    hooks.Identity.PcSetupToolName = "sm3dl-switch-setup";
    hooks.Identity.GameFontArchive = "LocalizedData/EuEnglish/LayoutData/Font.szs";
    // North America (UsEnglish/UsFrench/UsSpanish) and Japan (JpJapanese) have
    // the same font files under their own folders.
    hooks.Identity.GameFontArchiveFallbacks = {"LocalizedData/UsEnglish/LayoutData/Font.szs",
                                               "LocalizedData/JpJapanese/LayoutData/Font.szs", {}};
    hooks.Identity.TitleFontName = "MarioFont32.bcfnt";
    hooks.Identity.TextFontName = "MessageFont18.bcfnt";
    hooks.Identity.SmallFontName = "MessageFont14.bcfnt";
    // Warm Sunshine Gold navigation rail + Ivory-Cream sheet with MarioFont32 glyphs.
    hooks.MenuTheme.Dim = StarboardCtr::PackRgba32(18, 12, 4, 142);
    hooks.MenuTheme.Shadow = StarboardCtr::PackRgba32(36, 16, 0, 122);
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
    hooks.MenuTheme.BoldGameBodyFont = true;
    hooks.MenuTheme.TitleDropShadow = false;
    hooks.SelectProfile = &Sm3dlNativeGame::SelectCtrTitleProfile;
    hooks.EnableRightEyeSkip = true;
    hooks.EnableWidescreenFrustum = true;
    hooks.UseNw4cViewMatrixUniforms = true;
    hooks.Cheats = MakeSm3dlCheatsProvider();
    hooks.DspHaptics = kSm3dlDspHaptics;
    return hooks;
}

inline void RegisterTitleHooks() noexcept {
    StarboardCtr::SetTitleHooks(MakeSm3dlTitleHooks());
}

} // namespace Sm3dlSwitch
