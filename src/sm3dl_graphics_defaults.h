#pragma once

// Super Mario 3D Land graphics config defaults and one-time safe OTA migration.
//
// Upgrades existing Switch SD cards that received the v0.4.2 / early 0.4.3-dev
// stock defaults to SM3DL's calibrated Wave 13C defaults (8x AF, 2x MSAA via
// TitleHooks, 2.5x DRS floor for locked 3.0x 720p60 handheld / 4.5x 1080p60
// docked, and natural cas=0.20 casfar=0.0 bloom=0.09 bloomth=0.82 gi=0.12
// post_tune that preserves Maxwell Z24S8 CBC depth compression + HW ZCULL)
// while preserving any user-customized settings verbatim and writing one-time
// markers so later Settings edits are never overwritten.

#include "sm3dl_atomic_file.h"

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace Sm3dlSwitch {

// Exact legacy v1 stock post_tune string shipped prior to v0.4.3 (trimmed).
inline constexpr std::string_view kSm3dlLegacyPostTuneV1 =
    "look=neutral vib=0.12 cas=0.6 bloom=0.10 bloomth=0.75 gi=0.12";

// Exact legacy v2 stock post_tune string shipped in early v0.4.3 (trimmed).
inline constexpr std::string_view kSm3dlLegacyPostTuneV2 =
    "look=neutral vib=0.12 cas=0.20 bloom=0.10 bloomth=0.75 gi=0.12 edgeaa=0.85";

// Gold-standard SM3DL remaster clarity preset (Wave 13C):
// - look=neutral: preserves Nintendo's original Mario palette with zero dark crush
// - vib=0.12, gi=0.12: clean Mario warmth and bounce contrast
// - cas=0.20, casfar=0.0: crisp remaster clarity while keeping depth sampling off
//   so Maxwell Z24S8 CBC depth compression and HW ZCULL remain active
// - bloom=0.09, bloomth=0.82: crisp bright sky clouds and flowers without haze
// - msaa_edgeaa remains off by default on 2x MSAA (zero moving edge-bars)
inline constexpr std::string_view kSm3dlDefaultPostTune =
    "look=neutral vib=0.12 cas=0.20 casfar=0.0 bloom=0.09 bloomth=0.82 gi=0.12\n";

inline constexpr std::string_view kSm3dlGraphicsMigrationMarker =
    ".sm3dl_v043_fxaa_post_v2";

inline constexpr std::string_view kSm3dlAnisoMigrationMarker =
    ".sm3dl_v043_aniso_8x_v1";

inline constexpr std::string_view kSm3dlWave13cMigrationMarker =
    ".sm3dl_v043_w13c_post_drs_v3";

inline constexpr std::string_view kSm3dlWave18SmaaMigrationMarker =
    ".sm3dl_v043_w18_smaa_handheld_v4";

// One-time safe migration inside an existing config directory.
// Returns true if any migration ran (and wrote its marker), false if already
// migrated or if configDir does not exist.
[[nodiscard]] inline bool Sm3dlMigrateGraphicsDefaultsInDir(const char* configDir) noexcept {
    if (configDir == nullptr || configDir[0] == '\0') {
        return false;
    }
    try {
        const std::filesystem::path dir(configDir);
        std::error_code ec;
        if (!std::filesystem::is_directory(dir, ec) || ec) {
            return false;
        }
        const std::filesystem::path markerPath = dir / std::string(kSm3dlGraphicsMigrationMarker);
        const std::filesystem::path anisoMarkerPath = dir / std::string(kSm3dlAnisoMigrationMarker);
        const std::filesystem::path w13cMarkerPath = dir / std::string(kSm3dlWave13cMigrationMarker);
        const std::filesystem::path w18MarkerPath = dir / std::string(kSm3dlWave18SmaaMigrationMarker);
        const bool needFxaaPost = !(std::filesystem::exists(markerPath, ec) && !ec);
        ec.clear();
        const bool needAniso = !(std::filesystem::exists(anisoMarkerPath, ec) && !ec);
        ec.clear();
        const bool needW13c = !(std::filesystem::exists(w13cMarkerPath, ec) && !ec);
        ec.clear();
        const bool needW18 = !(std::filesystem::exists(w18MarkerPath, ec) && !ec);
        if (!needFxaaPost && !needAniso && !needW13c && !needW18) {
            return false;
        }

        const auto readTrimmed = [](const std::filesystem::path& path, std::string& out) noexcept -> bool {
            try {
                std::ifstream in(path, std::ios::in | std::ios::binary);
                if (!in.good()) {
                    return false;
                }
                out.assign((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                size_t start = 0U;
                while (start < out.size() &&
                       (out[start] == ' ' || out[start] == '\t' ||
                        out[start] == '\r' || out[start] == '\n')) {
                    ++start;
                }
                if (start > 0U) {
                    out.erase(0U, start);
                }
                while (!out.empty() &&
                       (out.back() == '\n' || out.back() == '\r' ||
                        out.back() == ' ' || out.back() == '\t')) {
                    out.pop_back();
                }
                return true;
            } catch (...) {
                return false;
            }
        };

        // Temp file + rename: a power loss mid-write must not leave a cut-short
        // post_tune or fxaa value that every later boot would keep as the user's.
        const auto writeFile = [](const std::filesystem::path& path, std::string_view contents) noexcept {
            (void)Sm3dlWriteFileAtomic(path, contents);
        };

        std::string cur;
        if (needFxaaPost) {
            const std::filesystem::path fxaaPath = dir / "fxaa";
            if (!readTrimmed(fxaaPath, cur) || cur.empty() || cur == "0") {
                writeFile(fxaaPath, "1\n");
            }

            const std::filesystem::path postTunePath = dir / "post_tune";
            if (!readTrimmed(postTunePath, cur) || cur.empty() || cur == kSm3dlLegacyPostTuneV1) {
                writeFile(postTunePath, kSm3dlDefaultPostTune);
            }

            writeFile(markerPath, "1\n");
        }

        if (needAniso) {
            const std::filesystem::path anisoPath = dir / "deko3d_aniso";
            if (!readTrimmed(anisoPath, cur) || cur.empty() || cur == "4") {
                writeFile(anisoPath, "8\n");
            }
            writeFile(anisoMarkerPath, "1\n");
        }

        if (needW13c) {
            const std::filesystem::path postTunePath = dir / "post_tune";
            if (!readTrimmed(postTunePath, cur) || cur.empty() ||
                cur == kSm3dlLegacyPostTuneV1 || cur == kSm3dlLegacyPostTuneV2) {
                writeFile(postTunePath, kSm3dlDefaultPostTune);
            }

            const std::filesystem::path drsPath = dir / "dynamic_resolution";
            if (!readTrimmed(drsPath, cur) || cur.empty()) {
                writeFile(drsPath, "2.5\n");
            }

            writeFile(w13cMarkerPath, "1\n");
        }

        if (needW18) {
            // Upgrade untouched stock fxaa=1 (when no explicit deko3d_msaa
            // override exists) to Fused SMAA 1x (fxaa=2) to pair with
            // DefaultDeko3dMsaa=10 (Docked 2x MSAA / Handheld Fused SMAA 1x).
            std::string msaaCur;
            const bool hasExplicitMsaa = readTrimmed(dir / "deko3d_msaa", msaaCur) && !msaaCur.empty();
            if (!hasExplicitMsaa) {
                const std::filesystem::path fxaaPath = dir / "fxaa";
                if (!readTrimmed(fxaaPath, cur) || cur.empty() || cur == "1") {
                    writeFile(fxaaPath, "2\n");
                }
            }
            writeFile(w18MarkerPath, "1\n");
        }
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace Sm3dlSwitch
