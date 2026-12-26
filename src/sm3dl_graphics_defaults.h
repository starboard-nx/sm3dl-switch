#pragma once

// Super Mario 3D Land graphics config defaults and one-time safe OTA migration.
//
// Upgrades existing Switch SD cards that received the v0.4.2 / early 0.4.3-dev
// stock defaults (fxaa=0, legacy cas=0.6 post_tune without edgeaa) to SM3DL's
// calibrated defaults (fxaa=1, natural cas=0.20 clarity + edgeaa=0.85 for
// smooth Hardware MSAA silhouettes) while preserving any user-customized
// post_tune verbatim and writing a one-time marker so later Settings edits are
// never overwritten.

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <string_view>

namespace Sm3dlSwitch {

// Exact legacy v1 stock post_tune string shipped prior to v0.4.3 (trimmed).
inline constexpr std::string_view kSm3dlLegacyPostTuneV1 =
    "look=neutral vib=0.12 cas=0.6 bloom=0.10 bloomth=0.75 gi=0.12";

// Gold-standard SM3DL remaster clarity preset:
// - look=neutral: preserves Nintendo's original Mario palette with zero dark crush
// - vib=0.12, gi=0.12, bloom=0.10 bloomth=0.75: gentle highlight bloom & warmth
// - cas=0.20: crisp remaster clarity without harsh cas=0.6 ringing/halos
// - edgeaa=0.85: edge-only silhouette post-AA (subpix=0, active on MSAA targets
//   when full FXAA is disabled so Hardware MSAA stays smooth without stair-steps)
inline constexpr std::string_view kSm3dlDefaultPostTune =
    "look=neutral vib=0.12 cas=0.20 bloom=0.10 bloomth=0.75 gi=0.12 edgeaa=0.85\n";

inline constexpr std::string_view kSm3dlGraphicsMigrationMarker =
    ".sm3dl_v043_fxaa_post_v2";

// One-time safe migration inside an existing config directory.
// Returns true if migration ran (and wrote the marker), false if already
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
        if (std::filesystem::exists(markerPath, ec) && !ec) {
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

        const auto writeFile = [](const std::filesystem::path& path, std::string_view contents) noexcept {
            try {
                std::ofstream out(path, std::ios::out | std::ios::binary | std::ios::trunc);
                if (out.good()) {
                    out.write(contents.data(), static_cast<std::streamsize>(contents.size()));
                    out.flush();
                }
            } catch (...) {
            }
        };

        std::string cur;
        const std::filesystem::path fxaaPath = dir / "fxaa";
        if (!readTrimmed(fxaaPath, cur) || cur.empty() || cur == "0") {
            writeFile(fxaaPath, "1\n");
        }

        const std::filesystem::path postTunePath = dir / "post_tune";
        if (!readTrimmed(postTunePath, cur) || cur.empty() || cur == kSm3dlLegacyPostTuneV1) {
            writeFile(postTunePath, kSm3dlDefaultPostTune);
        }

        writeFile(markerPath, "1\n");
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace Sm3dlSwitch
