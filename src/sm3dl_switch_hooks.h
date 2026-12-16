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
inline constexpr std::array<StarboardCtr::DspHapticRule, 57> kSm3dlDspHaptics{{
    {0x0072df0005636569ULL, StarboardCtr::HdRumblePreset::GoalFanfare,  0.75F, 180U},
    {0x08f56fa977169806ULL, StarboardCtr::HdRumblePreset::GoalFanfare,  0.90F, 180U},
    {0x0b47ab070f921785ULL, StarboardCtr::HdRumblePreset::HeavyThud,    0.90F,  90U},
    {0x139d15998837ce79ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.80F, 140U},
    {0x1b7b0ab07158ea14ULL, StarboardCtr::HdRumblePreset::WallClink,    0.62F,  60U},
    {0x1c488b5b18747cb0ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.80F,  60U},
    {0x1cedd20a3e8160beULL, StarboardCtr::HdRumblePreset::WallClink,    0.65F,  60U},
    {0x1dc45c22b5ae0b48ULL, StarboardCtr::HdRumblePreset::HeavyThud,    0.85F,  80U},
    {0x277b214986914647ULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.60F,  55U},
    {0x2782a128b87408b5ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.75F,  55U},
    {0x2fcadbd70ee24b14ULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.78F,  65U},
    {0x329b7f1730f5317cULL, StarboardCtr::HdRumblePreset::HeavyThud,    0.88F,  90U},
    {0x332e5afa5369cba3ULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.85F,  65U},
    {0x37858f9a798930afULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.75F,  55U},
    {0x38344a6c9533c3b9ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.78F, 140U},
    {0x38b63f2989f6a775ULL, StarboardCtr::HdRumblePreset::Explosion,    0.90F, 100U},
    {0x419fa8b0d93c1ed9ULL, StarboardCtr::HdRumblePreset::Explosion,    0.95F,  95U},
    {0x438469ab5b8ba449ULL, StarboardCtr::HdRumblePreset::Explosion,    0.95F, 100U},
    {0x43efd8623b5fd9c3ULL, StarboardCtr::HdRumblePreset::GoalFanfare,  0.88F, 180U},
    {0x46533803934cba89ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.65F,  55U},
    {0x48cf418ee62ce607ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.72F,  55U},
    {0x49e6468b8100d366ULL, StarboardCtr::HdRumblePreset::Explosion,    0.90F, 100U},
    {0x4d8f352d9c61d3d1ULL, StarboardCtr::HdRumblePreset::LightTap,     0.55F,  65U},
    {0x553b967f89f2bdc9ULL, StarboardCtr::HdRumblePreset::HeavyThud,    0.85F,  90U},
    {0x5c38c28fbf397b81ULL, StarboardCtr::HdRumblePreset::GoalFanfare,  0.80F, 160U},
    {0x70ca7957354f8e88ULL, StarboardCtr::HdRumblePreset::Explosion,    0.85F,  90U},
    {0x7182918f0911d168ULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.65F,  50U},
    {0x7de09beffa4ccd78ULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.65F,  50U},
    {0x7f0aed2cce17d820ULL, StarboardCtr::HdRumblePreset::HeavyThud,    0.85F,  85U},
    {0x87dfe5763d92f7d4ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.65F,  70U},
    {0x8954aca7260a0b40ULL, StarboardCtr::HdRumblePreset::DamageHit,    0.80F, 110U},
    {0x8af7e562bb077f19ULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.80F,  65U},
    {0x95e05166931b0d93ULL, StarboardCtr::HdRumblePreset::DamageHit,    0.90F, 120U},
    {0x9be37f9eae2034beULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.75F,  65U},
    {0x9ce1fe77b8f7990dULL, StarboardCtr::HdRumblePreset::WarpShimmer,  0.65F, 140U},
    {0x9db8e9fa1cace952ULL, StarboardCtr::HdRumblePreset::Explosion,    0.85F,  90U},
    {0x9fdb30e8acbb1856ULL, StarboardCtr::HdRumblePreset::HeavyThud,    0.80F,  90U},
    {0xa3b55494e404f0faULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.78F,  55U},
    {0xae7e03320befab17ULL, StarboardCtr::HdRumblePreset::HeavyThud,    0.90F,  95U},
    {0xb1b1b1a488d91792ULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.55F,  55U},
    {0xb21021481ee55153ULL, StarboardCtr::HdRumblePreset::CoinSparkle,  0.52F,  38U},
    {0xb2f3b7fa65f5767eULL, StarboardCtr::HdRumblePreset::WarpShimmer,  0.72F, 140U},
    {0xb3c355776a580046ULL, StarboardCtr::HdRumblePreset::PowerUpSweep, 0.80F, 140U},
    {0xb61a5b92a63de095ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.70F,  60U},
    {0xb6590d1e7cdb23f3ULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.75F,  55U},
    {0xbd88fc3a6330c3caULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.78F,  55U},
    {0xc2548720ebe3d00fULL, StarboardCtr::HdRumblePreset::Explosion,    0.85F,  90U},
    {0xc2f7caae8ed2526fULL, StarboardCtr::HdRumblePreset::LightTap,     0.40F,  65U},
    {0xc8a0d528c8cdea07ULL, StarboardCtr::HdRumblePreset::BreakShatter, 0.80F,  65U},
    {0xcb75f84394f42fd4ULL, StarboardCtr::HdRumblePreset::CoinSparkle,  0.52F,  38U},
    {0xcf45abd503628ffdULL, StarboardCtr::HdRumblePreset::MediumImpact, 0.75F,  55U},
    {0xd31881d179196eceULL, StarboardCtr::HdRumblePreset::Explosion,    0.95F,  95U},
    {0xdf6fbf68b4e3980bULL, StarboardCtr::HdRumblePreset::LightTap,     0.42F,  65U},
    {0xead244c1793b020aULL, StarboardCtr::HdRumblePreset::WallClink,    0.68F,  60U},
    {0xec594efc8534a854ULL, StarboardCtr::HdRumblePreset::HeavyThud,    0.88F,  90U},
    {0xf58a79186a4b14b5ULL, StarboardCtr::HdRumblePreset::LightTap,     0.44F,  65U},
    {0xfe55111a5517224bULL, StarboardCtr::HdRumblePreset::CrispSnap,    0.55F,  55U},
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
